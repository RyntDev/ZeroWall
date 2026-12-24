#include "video_engine.h"

#include <codecapi.h>
#include <mfapi.h>
#include <mferror.h>
#include <psapi.h>
#include <shlobj.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <iterator>
#include <memory>

namespace {

// MF_LOW_LATENCY = {9c27891a-ed7a-40e1-88e8-b22727a024ee}
constexpr GUID kMfLowLatency = {
    0x9c27891a, 0xed7a, 0x40e1, {0x88, 0xe8, 0xb2, 0x27, 0x27, 0xa0, 0x24, 0xee}
};

constexpr ULONGLONG kMaxMappedVideoBytes = 128ULL * 1024ULL * 1024ULL;  // 128 MB cap for file-backed mapping

const wchar_t* GuessVideoMimeType(const std::wstring& path) {
    size_t dot = path.find_last_of(L'.');
    if (dot == std::wstring::npos) return L"video/mp4";
    std::wstring ext = path.substr(dot);
    for (wchar_t& ch : ext) ch = static_cast<wchar_t>(towlower(ch));
    if (ext == L".mp4" || ext == L".m4v") return L"video/mp4";
    if (ext == L".mov") return L"video/quicktime";
    if (ext == L".mkv") return L"video/x-matroska";
    if (ext == L".wmv") return L"video/x-ms-wmv";
    if (ext == L".avi") return L"video/avi";
    return L"video/mp4";
}

// Tiny token carrying async read byte count for IMFByteStream::BeginRead/EndRead
class ReadCountToken final : public IUnknown {
public:
    explicit ReadCountToken(ULONG readBytes) : m_ref(1), m_read(readBytes) {}
    ULONG GetReadBytes() const { return m_read; }

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown) {
            *ppv = static_cast<IUnknown*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(++m_ref); }
    STDMETHODIMP_(ULONG) Release() override {
        LONG r = --m_ref;
        if (r == 0) delete this;
        return static_cast<ULONG>(r);
    }

private:
    std::atomic<LONG> m_ref;
    ULONG m_read = 0;
};

// Zero-Disk-I/O memory-mapped IMFByteStream backed by OS Standby File Cache (adds 0 MB to Private RAM!)
class MappedVideoByteStream final : public IMFByteStream, public IMFAttributes {
public:
    static MappedVideoByteStream* Create(const std::wstring& path) {
        HANDLE hFile = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                   nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (hFile == INVALID_HANDLE_VALUE) return nullptr;

        LARGE_INTEGER fsz{};
        if (!GetFileSizeEx(hFile, &fsz) || fsz.QuadPart <= 0 ||
            static_cast<ULONGLONG>(fsz.QuadPart) > kMaxMappedVideoBytes) {
            CloseHandle(hFile);
            return nullptr;
        }

        HANDLE hMap = CreateFileMappingW(hFile, nullptr, PAGE_READONLY, 0, 0, nullptr);
        if (!hMap) {
            CloseHandle(hFile);
            return nullptr;
        }

        const BYTE* view = static_cast<const BYTE*>(MapViewOfFile(hMap, FILE_MAP_READ, 0, 0, 0));
        if (!view) {
            CloseHandle(hMap);
            CloseHandle(hFile);
            return nullptr;
        }

        IMFAttributes* attrs = nullptr;
        if (FAILED(MFCreateAttributes(&attrs, 2)) || !attrs) {
            UnmapViewOfFile(view);
            CloseHandle(hMap);
            CloseHandle(hFile);
            return nullptr;
        }
        attrs->SetString(MF_BYTESTREAM_ORIGIN_NAME, path.c_str());
        attrs->SetString(MF_BYTESTREAM_CONTENT_TYPE, GuessVideoMimeType(path));

        return new MappedVideoByteStream(hFile, hMap, view, static_cast<QWORD>(fsz.QuadPart), attrs);
    }

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == __uuidof(IMFByteStream)) {
            *ppv = static_cast<IMFByteStream*>(this);
            AddRef();
            return S_OK;
        }
        if (riid == __uuidof(IMFAttributes)) {
            *ppv = static_cast<IMFAttributes*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(++m_ref); }
    STDMETHODIMP_(ULONG) Release() override {
        LONG r = --m_ref;
        if (r == 0) delete this;
        return static_cast<ULONG>(r);
    }

    // IMFByteStream
    STDMETHODIMP GetCapabilities(DWORD* pdwCapabilities) override {
        if (!pdwCapabilities) return E_POINTER;
        *pdwCapabilities = MFBYTESTREAM_IS_READABLE | MFBYTESTREAM_IS_SEEKABLE;
        return S_OK;
    }

    STDMETHODIMP GetLength(QWORD* pqwLength) override {
        if (!pqwLength) return E_POINTER;
        *pqwLength = m_size;
        return S_OK;
    }

    STDMETHODIMP SetLength(QWORD) override { return E_NOTIMPL; }

    STDMETHODIMP GetCurrentPosition(QWORD* pqwPosition) override {
        if (!pqwPosition) return E_POINTER;
        std::lock_guard<std::mutex> lk(m_mtx);
        *pqwPosition = m_pos;
        return S_OK;
    }

    STDMETHODIMP SetCurrentPosition(QWORD qwPosition) override {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_pos = std::min(qwPosition, m_size);
        return S_OK;
    }

    STDMETHODIMP IsEndOfStream(BOOL* pfEndOfStream) override {
        if (!pfEndOfStream) return E_POINTER;
        std::lock_guard<std::mutex> lk(m_mtx);
        *pfEndOfStream = (m_pos >= m_size) ? TRUE : FALSE;
        return S_OK;
    }

    STDMETHODIMP Read(BYTE* pb, ULONG cb, ULONG* pcbRead) override {
        if (!pb || !pcbRead) return E_POINTER;
        std::lock_guard<std::mutex> lk(m_mtx);
        if (!m_view || m_pos >= m_size) {
            *pcbRead = 0;
            return S_OK;
        }
        QWORD avail = m_size - m_pos;
        ULONG toRead = static_cast<ULONG>(std::min<QWORD>(avail, cb));
        if (toRead > 0) {
            std::memcpy(pb, m_view + m_pos, toRead);
            m_pos += toRead;
        }
        *pcbRead = toRead;
        return S_OK;
    }

    STDMETHODIMP BeginRead(BYTE* pb, ULONG cb, IMFAsyncCallback* pCallback, IUnknown* punkState) override {
        if (!pb || !pCallback) return E_POINTER;
        ULONG readBytes = 0;
        HRESULT hr = Read(pb, cb, &readBytes);
        auto* tok = new ReadCountToken(readBytes);
        IMFAsyncResult* result = nullptr;
        HRESULT hrRes = MFCreateAsyncResult(tok, pCallback, punkState, &result);
        tok->Release();
        if (FAILED(hrRes) || !result) return hrRes;
        result->SetStatus(hr);
        hrRes = MFInvokeCallback(result);
        result->Release();
        return hrRes;
    }

    STDMETHODIMP EndRead(IMFAsyncResult* pResult, ULONG* pcbRead) override {
        if (!pResult || !pcbRead) return E_POINTER;
        *pcbRead = 0;
        IUnknown* unk = nullptr;
        if (SUCCEEDED(pResult->GetObject(&unk)) && unk) {
            *pcbRead = static_cast<ReadCountToken*>(unk)->GetReadBytes();
            unk->Release();
        }
        return pResult->GetStatus();
    }

    STDMETHODIMP Write(const BYTE*, ULONG, ULONG*) override { return E_NOTIMPL; }
    STDMETHODIMP BeginWrite(const BYTE*, ULONG, IMFAsyncCallback*, IUnknown*) override { return E_NOTIMPL; }
    STDMETHODIMP EndWrite(IMFAsyncResult*, ULONG*) override { return E_NOTIMPL; }

    STDMETHODIMP Seek(MFBYTESTREAM_SEEK_ORIGIN SeekOrigin, LONGLONG llSeekOffset, DWORD, QWORD* pqwCurrentPosition) override {
        std::lock_guard<std::mutex> lk(m_mtx);
        LONGLONG base = (SeekOrigin == msoBegin) ? 0 : static_cast<LONGLONG>(m_pos);
        LONGLONG next = std::clamp<LONGLONG>(base + llSeekOffset, 0, static_cast<LONGLONG>(m_size));
        m_pos = static_cast<QWORD>(next);
        if (pqwCurrentPosition) *pqwCurrentPosition = m_pos;
        return S_OK;
    }

    STDMETHODIMP Flush() override { return S_OK; }

    STDMETHODIMP Close() override {
        std::lock_guard<std::mutex> lk(m_mtx);
        UnmapLocked();
        return S_OK;
    }

    // IMFAttributes delegation
    STDMETHODIMP GetItem(REFGUID k, PROPVARIANT* v) override { return m_attrs->GetItem(k, v); }
    STDMETHODIMP GetItemType(REFGUID k, MF_ATTRIBUTE_TYPE* t) override { return m_attrs->GetItemType(k, t); }
    STDMETHODIMP CompareItem(REFGUID k, REFPROPVARIANT v, BOOL* r) override { return m_attrs->CompareItem(k, v, r); }
    STDMETHODIMP Compare(IMFAttributes* o, MF_ATTRIBUTES_MATCH_TYPE t, BOOL* r) override { return m_attrs->Compare(o, t, r); }
    STDMETHODIMP GetUINT32(REFGUID k, UINT32* v) override { return m_attrs->GetUINT32(k, v); }
    STDMETHODIMP GetUINT64(REFGUID k, UINT64* v) override { return m_attrs->GetUINT64(k, v); }
    STDMETHODIMP GetDouble(REFGUID k, double* v) override { return m_attrs->GetDouble(k, v); }
    STDMETHODIMP GetGUID(REFGUID k, GUID* v) override { return m_attrs->GetGUID(k, v); }
    STDMETHODIMP GetStringLength(REFGUID k, UINT32* l) override { return m_attrs->GetStringLength(k, l); }
    STDMETHODIMP GetString(REFGUID k, LPWSTR s, UINT32 c, UINT32* l) override { return m_attrs->GetString(k, s, c, l); }
    STDMETHODIMP GetAllocatedString(REFGUID k, LPWSTR* s, UINT32* l) override { return m_attrs->GetAllocatedString(k, s, l); }
    STDMETHODIMP GetBlobSize(REFGUID k, UINT32* s) override { return m_attrs->GetBlobSize(k, s); }
    STDMETHODIMP GetBlob(REFGUID k, UINT8* b, UINT32 sz, UINT32* s) override { return m_attrs->GetBlob(k, b, sz, s); }
    STDMETHODIMP GetAllocatedBlob(REFGUID k, UINT8** b, UINT32* s) override { return m_attrs->GetAllocatedBlob(k, b, s); }
    STDMETHODIMP GetUnknown(REFGUID k, REFIID r, LPVOID* p) override { return m_attrs->GetUnknown(k, r, p); }
    STDMETHODIMP SetItem(REFGUID k, REFPROPVARIANT v) override { return m_attrs->SetItem(k, v); }
    STDMETHODIMP DeleteItem(REFGUID k) override { return m_attrs->DeleteItem(k); }
    STDMETHODIMP DeleteAllItems() override { return m_attrs->DeleteAllItems(); }
    STDMETHODIMP SetUINT32(REFGUID k, UINT32 v) override { return m_attrs->SetUINT32(k, v); }
    STDMETHODIMP SetUINT64(REFGUID k, UINT64 v) override { return m_attrs->SetUINT64(k, v); }
    STDMETHODIMP SetDouble(REFGUID k, double v) override { return m_attrs->SetDouble(k, v); }
    STDMETHODIMP SetGUID(REFGUID k, REFGUID v) override { return m_attrs->SetGUID(k, v); }
    STDMETHODIMP SetString(REFGUID k, LPCWSTR v) override { return m_attrs->SetString(k, v); }
    STDMETHODIMP SetBlob(REFGUID k, const UINT8* b, UINT32 s) override { return m_attrs->SetBlob(k, b, s); }
    STDMETHODIMP SetUnknown(REFGUID k, IUnknown* p) override { return m_attrs->SetUnknown(k, p); }
    STDMETHODIMP LockStore() override { return m_attrs->LockStore(); }
    STDMETHODIMP UnlockStore() override { return m_attrs->UnlockStore(); }
    STDMETHODIMP GetCount(UINT32* c) override { return m_attrs->GetCount(c); }
    STDMETHODIMP GetItemByIndex(UINT32 i, GUID* k, PROPVARIANT* v) override { return m_attrs->GetItemByIndex(i, k, v); }
    STDMETHODIMP CopyAllItems(IMFAttributes* d) override { return m_attrs->CopyAllItems(d); }

private:
    MappedVideoByteStream(HANDLE hFile, HANDLE hMap, const BYTE* view, QWORD size, IMFAttributes* attrs)
        : m_ref(1), m_hFile(hFile), m_hMap(hMap), m_view(view), m_size(size), m_attrs(attrs) {}

    ~MappedVideoByteStream() {
        UnmapLocked();
        if (m_attrs) {
            m_attrs->Release();
            m_attrs = nullptr;
        }
    }

    void UnmapLocked() {
        if (m_view) { UnmapViewOfFile(m_view); m_view = nullptr; }
        if (m_hMap) { CloseHandle(m_hMap); m_hMap = nullptr; }
        if (m_hFile != INVALID_HANDLE_VALUE) { CloseHandle(m_hFile); m_hFile = INVALID_HANDLE_VALUE; }
    }

    std::atomic<LONG> m_ref;
    std::mutex m_mtx;
    HANDLE m_hFile = INVALID_HANDLE_VALUE;
    HANDLE m_hMap = nullptr;
    const BYTE* m_view = nullptr;
    QWORD m_size = 0;
    QWORD m_pos = 0;
    IMFAttributes* m_attrs = nullptr;
};

void EnableThreadEcoQos(HANDLE hThread) {
    SetThreadPriority(hThread, THREAD_PRIORITY_BELOW_NORMAL);
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    if (!k32) return;
    struct ThreadPowerThrottlingState {
        ULONG Version;
        ULONG ControlMask;
        ULONG StateMask;
    };
    using SetThreadInfoFn = BOOL(WINAPI*)(HANDLE, int, LPVOID, DWORD);
    auto fn = reinterpret_cast<SetThreadInfoFn>(GetProcAddress(k32, "SetThreadInformation"));
    if (fn) {
        ThreadPowerThrottlingState pts{1u, 1u, 1u};  // ThreadPowerThrottling = 3, EXECUTION_SPEED = 1
        fn(hThread, 3, &pts, sizeof(pts));
    }
}

template <typename T>
void SafeRelease(T*& ptr) {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

LONGLONG QueryQpcNow() {
    LARGE_INTEGER li{};
    QueryPerformanceCounter(&li);
    return li.QuadPart;
}

LONGLONG QueryQpcFreq() {
    LARGE_INTEGER li{};
    QueryPerformanceFrequency(&li);
    return li.QuadPart > 0 ? li.QuadPart : 10000000LL;
}

SIZE_T GetCurrentWorkingSetBytes() {
    PROCESS_MEMORY_COUNTERS pmc{};
    pmc.cb = sizeof(pmc);
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
        return pmc.WorkingSetSize;
    }
    return 0;
}

void ComputeFitOrFillRects(const RECT& rawSrc, UINT dstW, UINT dstH, int scaleMode,
                           RECT& outSrc, RECT& outDst) {
    outSrc = rawSrc;
    outDst = RECT{0, 0, static_cast<LONG>(dstW), static_cast<LONG>(dstH)};

    // Mode 2 = Stretch (full screen, ignore aspect ratio for ultrawide/4:3)
    if (scaleMode == 2) {
        return;
    }

    double srcW = std::max(1.0, static_cast<double>(outSrc.right - outSrc.left));
    double srcH = std::max(1.0, static_cast<double>(outSrc.bottom - outSrc.top));
    double videoAspect = srcW / srcH;
    double screenAspect = std::max(1.0, static_cast<double>(dstW)) / std::max(1.0, static_cast<double>(dstH));

    if (scaleMode == 0) {  // Fill
        if (videoAspect > screenAspect) {
            double keepW = srcH * screenAspect;
            LONG crop = static_cast<LONG>((srcW - keepW) * 0.5);
            outSrc.left += crop;
            outSrc.right -= crop;
        } else if (screenAspect > videoAspect) {
            double keepH = srcW / screenAspect;
            LONG crop = static_cast<LONG>((srcH - keepH) * 0.5);
            outSrc.top += crop;
            outSrc.bottom -= crop;
        }
    } else {  // Fit
        if (videoAspect > screenAspect) {
            LONG fitH = static_cast<LONG>(static_cast<double>(dstW) / videoAspect);
            LONG pad = (static_cast<LONG>(dstH) - fitH) / 2;
            outDst.top = pad;
            outDst.bottom = pad + fitH;
        } else if (screenAspect > videoAspect) {
            LONG fitW = static_cast<LONG>(static_cast<double>(dstH) * videoAspect);
            LONG pad = (static_cast<LONG>(dstW) - fitW) / 2;
            outDst.left = pad;
            outDst.right = pad + fitW;
        }
    }
}

void ApplyRenderResolutionCap(UINT& width, UINT& height, int maxH) {
    if (maxH <= 0 || height <= static_cast<UINT>(maxH) || width == 0 || height == 0) {
        return;
    }
    double scale = static_cast<double>(maxH) / static_cast<double>(height);
    UINT cappedW = static_cast<UINT>(std::lround(static_cast<double>(width) * scale));
    // Keep even dimensions for clean hardware video processor scaling
    cappedW = std::max<UINT>(16, cappedW & ~1u);
    UINT cappedH = std::max<UINT>(16, static_cast<UINT>(maxH) & ~1u);
    width = cappedW;
    height = cappedH;
}

std::wstring GetProxyCacheDirectory() {
    PWSTR localApp = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &localApp)) && localApp) {
        std::wstring base = std::wstring(localApp) + L"\\ZeroWall";
        CoTaskMemFree(localApp);
        CreateDirectoryW(base.c_str(), nullptr);
        std::wstring cache = base + L"\\Cache";
        CreateDirectoryW(cache.c_str(), nullptr);
        return cache;
    }
    return L"";
}

void PruneOldProxyCache(const std::wstring& dir, const std::wstring& keepPath) {
    if (dir.empty()) return;
    struct Entry {
        std::wstring path;
        ULONGLONG writeTime = 0;
    };
    std::vector<Entry> files;
    WIN32_FIND_DATAW fd{};
    HANDLE hFind = FindFirstFileW((dir + L"\\zw_*.mp4").c_str(), &fd);
    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                std::wstring full = dir + L"\\" + fd.cFileName;
                ULARGE_INTEGER ui{};
                ui.LowPart = fd.ftLastWriteTime.dwLowDateTime;
                ui.HighPart = fd.ftLastWriteTime.dwHighDateTime;
                files.push_back({std::move(full), ui.QuadPart});
            }
        } while (FindNextFileW(hFind, &fd));
        FindClose(hFind);
    }
    if (files.size() <= 4) return;
    std::sort(files.begin(), files.end(), [](const Entry& a, const Entry& b) {
        return a.writeTime > b.writeTime;
    });
    for (size_t i = 4; i < files.size(); ++i) {
        if (_wcsicmp(files[i].path.c_str(), keepPath.c_str()) != 0) {
            DeleteFileW(files[i].path.c_str());
        }
    }
}

uint64_t Fnv1a64(const void* data, size_t len, uint64_t seed = 14695981039346656037ULL) {
    const auto* p = static_cast<const BYTE*>(data);
    uint64_t h = seed;
    for (size_t i = 0; i < len; ++i) {
        h ^= p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

}  // namespace

VideoEngine::~VideoEngine() {
    Shutdown();
}

bool VideoEngine::Initialize(HWND videoHwnd, HWND notifyHwnd) {
    Shutdown();
    m_videoHwnd = videoHwnd;
    m_notifyHwnd = notifyHwnd;

    if (FAILED(MFStartup(MF_VERSION, MFSTARTUP_LITE))) {
        std::lock_guard<std::mutex> lock(m_stateMutex);
        m_lastError = L"Gagal menginisialisasi Windows Media Foundation.";
        return false;
    }
    m_mfStarted = true;

    m_wakeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!m_wakeEvent) {
        Shutdown();
        return false;
    }

    m_stopRequested.store(false, std::memory_order_release);
    m_workerThread = CreateThread(nullptr, 0, WorkerThreadProc, this, 0, nullptr);
    if (!m_workerThread) {
        Shutdown();
        return false;
    }

    return true;
}

bool VideoEngine::InitD3D11() {
    if (m_d3dDevice && m_swapChain) {
        return true;
    }
    ShutdownD3D11();

    static const D3D_FEATURE_LEVEL levels[] = {
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0
    };

    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT;
    HRESULT hr = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
        levels, static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION,
        &m_d3dDevice, nullptr, &m_d3dContext);

    if (FAILED(hr)) {
        flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        hr = D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
            levels, static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION,
            &m_d3dDevice, nullptr, &m_d3dContext);
    }
    if (FAILED(hr) || !m_d3dDevice || !m_d3dContext) {
        ShutdownD3D11();
        return false;
    }

    ID3D10Multithread* mt = nullptr;
    if (SUCCEEDED(m_d3dDevice->QueryInterface(__uuidof(ID3D10Multithread), reinterpret_cast<void**>(&mt))) && mt) {
        mt->SetMultithreadProtected(TRUE);
        mt->Release();
    }

    IDXGIDevice1* dxgiDevice1 = nullptr;
    if (SUCCEEDED(m_d3dDevice->QueryInterface(__uuidof(IDXGIDevice1), reinterpret_cast<void**>(&dxgiDevice1))) && dxgiDevice1) {
        dxgiDevice1->SetMaximumFrameLatency(1);
        dxgiDevice1->SetGPUThreadPriority(-7);  // Lowest WDDM GPU priority: never competes with games/UI
        dxgiDevice1->Release();
    }

    if (FAILED(m_d3dDevice->QueryInterface(__uuidof(ID3D11VideoDevice), reinterpret_cast<void**>(&m_videoDevice))) || !m_videoDevice) {
        ShutdownD3D11();
        return false;
    }
    if (FAILED(m_d3dContext->QueryInterface(__uuidof(ID3D11VideoContext), reinterpret_cast<void**>(&m_videoContext))) || !m_videoContext) {
        ShutdownD3D11();
        return false;
    }

    if (FAILED(MFCreateDXGIDeviceManager(&m_dxgiResetToken, &m_dxgiManager)) || !m_dxgiManager ||
        FAILED(m_dxgiManager->ResetDevice(m_d3dDevice, m_dxgiResetToken))) {
        ShutdownD3D11();
        return false;
    }

    RECT rc{};
    GetClientRect(m_videoHwnd, &rc);
    UINT w = static_cast<UINT>(std::max<LONG>(16, rc.right - rc.left));
    UINT h = static_cast<UINT>(std::max<LONG>(16, rc.bottom - rc.top));
    if (!CreateOrResizeSwapChain(w, h)) {
        ShutdownD3D11();
        return false;
    }
    return true;
}

void VideoEngine::ShutdownD3D11() {
    ReleaseVideoProcessor();
    ReleaseSwapChainViews();
    SafeRelease(m_swTex);
    m_swTexW = m_swTexH = 0;
    m_swTexFmt = DXGI_FORMAT_UNKNOWN;

    SafeRelease(m_swapChain);
    SafeRelease(m_dxgiManager);
    SafeRelease(m_videoContext);
    SafeRelease(m_videoDevice);

    if (m_d3dContext) {
        m_d3dContext->ClearState();
        m_d3dContext->Flush();
    }
    if (m_d3dDevice) {
        IDXGIDevice3* dxgi3 = nullptr;
        if (SUCCEEDED(m_d3dDevice->QueryInterface(__uuidof(IDXGIDevice3), reinterpret_cast<void**>(&dxgi3))) && dxgi3) {
            dxgi3->Trim();
            dxgi3->Release();
        }
    }

    SafeRelease(m_d3dContext);
    SafeRelease(m_d3dDevice);
    m_swapW = m_swapH = 0;
}

void VideoEngine::ReleaseSwapChainViews() {
    SafeRelease(m_outputView);
    SafeRelease(m_backBuffer);
}

void VideoEngine::ReleaseVideoProcessor() {
    for (auto& entry : m_vpInputCache) {
        SafeRelease(entry.view);
    }
    m_vpInputCache.clear();
    SafeRelease(m_videoProc);
    SafeRelease(m_vpEnum);
    m_vpInW = m_vpInH = m_vpOutW = m_vpOutH = 0;
    m_vpRectsValid = false;
}

bool VideoEngine::CreateOrResizeSwapChain(UINT width, UINT height) {
    width = std::max<UINT>(16, width);
    height = std::max<UINT>(16, height);
    m_windowW = width;
    m_windowH = height;

    int capH = m_renderMaxHeight.load(std::memory_order_relaxed);
    if (capH <= 0 && m_videoH > 0 && m_videoH < height) {
        // Avoid wasteful GPU 3D upscaling: let DWM fixed-function display hardware stretch cleanly!
        capH = static_cast<int>(std::max<UINT>(720u, m_videoH));
    }
    ApplyRenderResolutionCap(width, height, capH);

    if (m_swapChain && m_swapW == width && m_swapH == height && m_backBuffer) {
        return true;
    }

    ReleaseSwapChainViews();
    ReleaseVideoProcessor();

    if (!m_swapChain) {
        IDXGIDevice* dxgiDevice = nullptr;
        IDXGIAdapter* adapter = nullptr;
        IDXGIFactory2* factory = nullptr;

        HRESULT hr = m_d3dDevice->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgiDevice));
        if (SUCCEEDED(hr) && dxgiDevice) {
            hr = dxgiDevice->GetAdapter(&adapter);
            dxgiDevice->Release();
        }
        if (SUCCEEDED(hr) && adapter) {
            hr = adapter->GetParent(__uuidof(IDXGIFactory2), reinterpret_cast<void**>(&factory));
            adapter->Release();
        }
        if (FAILED(hr) || !factory) {
            return false;
        }

        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = width;
        desc.Height = height;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.Stereo = FALSE;
        desc.SampleDesc.Count = 1;
        desc.SampleDesc.Quality = 0;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.Scaling = DXGI_SCALING_STRETCH;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;

        hr = factory->CreateSwapChainForHwnd(m_d3dDevice, m_videoHwnd, &desc, nullptr, nullptr, &m_swapChain);
        if (SUCCEEDED(hr)) {
            factory->MakeWindowAssociation(m_videoHwnd, DXGI_MWA_NO_ALT_ENTER);
        }
        factory->Release();
        if (FAILED(hr) || !m_swapChain) {
            return false;
        }
    } else {
        if (FAILED(m_swapChain->ResizeBuffers(2, width, height, DXGI_FORMAT_B8G8R8A8_UNORM, 0))) {
            return false;
        }
    }

    m_swapW = width;
    m_swapH = height;
    return SUCCEEDED(m_swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&m_backBuffer))) && m_backBuffer;
}

bool VideoEngine::EnsureVideoProcessor(UINT inW, UINT inH, UINT outW, UINT outH) {
    if (m_videoProc && m_vpEnum && m_outputView &&
        m_vpInW == inW && m_vpInH == inH && m_vpOutW == outW && m_vpOutH == outH) {
        return true;
    }

    SafeRelease(m_outputView);
    ReleaseVideoProcessor();

    D3D11_VIDEO_PROCESSOR_CONTENT_DESC vpDesc{};
    vpDesc.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
    vpDesc.InputWidth = inW;
    vpDesc.InputHeight = inH;
    vpDesc.OutputWidth = outW;
    vpDesc.OutputHeight = outH;
    vpDesc.Usage = D3D11_VIDEO_USAGE_OPTIMAL_SPEED;

    if (FAILED(m_videoDevice->CreateVideoProcessorEnumerator(&vpDesc, &m_vpEnum)) || !m_vpEnum) {
        return false;
    }
    if (FAILED(m_videoDevice->CreateVideoProcessor(m_vpEnum, 0, &m_videoProc)) || !m_videoProc) {
        ReleaseVideoProcessor();
        return false;
    }

    D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC ovDesc{};
    ovDesc.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
    ovDesc.Texture2D.MipSlice = 0;

    if (FAILED(m_videoDevice->CreateVideoProcessorOutputView(m_backBuffer, m_vpEnum, &ovDesc, &m_outputView)) || !m_outputView) {
        ReleaseVideoProcessor();
        return false;
    }

    m_videoContext->VideoProcessorSetStreamFrameFormat(m_videoProc, 0, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
    m_videoContext->VideoProcessorSetStreamAutoProcessingMode(m_videoProc, 0, FALSE);
    m_videoContext->VideoProcessorSetStreamStereoFormat(m_videoProc, 0, FALSE, D3D11_VIDEO_PROCESSOR_STEREO_FORMAT_MONO,
                                                        FALSE, FALSE, D3D11_VIDEO_PROCESSOR_STEREO_FLIP_NONE, 0);
    D3D11_VIDEO_COLOR bg{};
    bg.RGBA = {0.0f, 0.0f, 0.0f, 1.0f};
    m_videoContext->VideoProcessorSetOutputBackgroundColor(m_videoProc, FALSE, &bg);

    m_vpInW = inW;
    m_vpInH = inH;
    m_vpOutW = outW;
    m_vpOutH = outH;
    return true;
}

bool VideoEngine::OpenReader(const std::wstring& path, LONGLONG seekPts) {
    CloseReader();

    if (!InitD3D11()) {
        return false;
    }

    UINT monH = (m_windowH > 0) ? m_windowH : static_cast<UINT>(std::max(720, GetSystemMetrics(SM_CYSCREEN)));
    int reqMaxH = m_renderMaxHeight.load(std::memory_order_relaxed);
    UINT desiredH = (reqMaxH > 0) ? static_cast<UINT>(reqMaxH) : std::min<UINT>(monH, 1080u);
    int desiredFps = m_maxFps.load(std::memory_order_relaxed);

    std::wstring openPath = path;
    bool usingProxy = false;
    std::wstring cachedProxy = ComputeProxyCachePath(path, desiredH, desiredFps);
    if (!cachedProxy.empty() && GetFileAttributesW(cachedProxy.c_str()) != INVALID_FILE_ATTRIBUTES) {
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (GetFileAttributesExW(cachedProxy.c_str(), GetFileExInfoStandard, &fad) &&
            (fad.nFileSizeHigh > 0 || fad.nFileSizeLow > 4096)) {
            openPath = cachedProxy;
            usingProxy = true;
        }
    }
    m_activePlaybackPath = openPath;

    IMFAttributes* attrs = nullptr;
    if (FAILED(MFCreateAttributes(&attrs, 4)) || !attrs) {
        return false;
    }

    attrs->SetUnknown(MF_SOURCE_READER_D3D_MANAGER, m_dxgiManager);
    attrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
    attrs->SetUINT32(kMfLowLatency, TRUE);
    attrs->SetUINT32(MF_SOURCE_READER_DISABLE_DXVA, FALSE);

    // Prefer file-backed memory-mapped stream (0 MB/s Disk I/O after warmup, 0 MB added to Private RAM!)
    HRESULT hr = E_FAIL;
    m_mappedStream = MappedVideoByteStream::Create(openPath);
    if (m_mappedStream) {
        hr = MFCreateSourceReaderFromByteStream(m_mappedStream, attrs, &m_reader);
        if (FAILED(hr) || !m_reader) {
            m_mappedStream->Close();
            SafeRelease(m_mappedStream);
        }
    }
    if (FAILED(hr) || !m_reader) {
        hr = MFCreateSourceReaderFromURL(openPath.c_str(), attrs, &m_reader);
    }
    attrs->Release();
    if (FAILED(hr) || !m_reader) {
        // If cached proxy was corrupted, delete it and fall back cleanly to original video!
        if (usingProxy) {
            DeleteFileW(cachedProxy.c_str());
            return OpenReader(path, seekPts);
        }
        return false;
    }

    // Video stream only — never load audio decoder/renderer
    m_reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE);
    if (FAILED(m_reader->SetStreamSelection(MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE))) {
        CloseReader();
        return false;
    }

    // Read native source FPS before changing output media type
    m_videoFps = 0.0;
    {
        IMFMediaType* natType = nullptr;
        if (SUCCEEDED(m_reader->GetNativeMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &natType)) && natType) {
            UINT32 num = 0, den = 0;
            if (SUCCEEDED(MFGetAttributeRatio(natType, MF_MT_FRAME_RATE, &num, &den)) && num > 0 && den > 0) {
                m_videoFps = static_cast<double>(num) / static_cast<double>(den);
            }
            natType->Release();
        }
    }

    // Native GPU hardware NV12 output first, RGB32 fallback
    IMFMediaType* outType = nullptr;
    if (SUCCEEDED(MFCreateMediaType(&outType)) && outType) {
        outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        outType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
        hr = m_reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, outType);
        outType->Release();
        m_readerIsNV12 = SUCCEEDED(hr);
    }

    if (!m_readerIsNV12) {
        if (SUCCEEDED(MFCreateMediaType(&outType)) && outType) {
            outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            outType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
            hr = m_reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, outType);
            outType->Release();
            if (FAILED(hr)) {
                CloseReader();
                return false;
            }
        }
    }

    IMFMediaType* curType = nullptr;
    if (SUCCEEDED(m_reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, &curType)) && curType) {
        UINT32 w = 0, h = 0;
        if (SUCCEEDED(MFGetAttributeSize(curType, MF_MT_FRAME_SIZE, &w, &h)) && w > 0 && h > 0) {
            m_videoW = w;
            m_videoH = h;
        }
        if (m_videoFps <= 0.1) {
            UINT32 num = 0, den = 0;
            if (SUCCEEDED(MFGetAttributeRatio(curType, MF_MT_FRAME_RATE, &num, &den)) && num > 0 && den > 0) {
                m_videoFps = static_cast<double>(num) / static_cast<double>(den);
            }
        }

        MFVideoArea area{};
        UINT32 blobSize = 0;
        m_hasAperture = false;
        if (SUCCEEDED(curType->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE,
                                       reinterpret_cast<UINT8*>(&area), sizeof(area), &blobSize)) &&
            blobSize == sizeof(area) && area.Area.cx > 0 && area.Area.cy > 0) {
            m_apertureRect.left = area.OffsetX.value;
            m_apertureRect.top = area.OffsetY.value;
            m_apertureRect.right = area.OffsetX.value + area.Area.cx;
            m_apertureRect.bottom = area.OffsetY.value + area.Area.cy;
            m_hasAperture = true;
        }

        curType->Release();
    }

    // Match swapchain resolution cleanly to avoid GPU 3D upscaling
    if (m_windowW > 0 && m_windowH > 0) {
        CreateOrResizeSwapChain(m_windowW, m_windowH);
    }

    // If playing an oversized (e.g. 4K or 60fps) original file, build a tiny GPU-matched proxy ONCE in background!
    if (!usingProxy && m_videoW > 0 && m_videoH > 0) {
        MaybeStartProxyBuild(path, m_videoW, m_videoH, m_videoFps);
    }

    if (seekPts > 0) {
        PROPVARIANT var{};
        var.vt = VT_I8;
        var.hVal.QuadPart = seekPts;
        m_reader->SetCurrentPosition(GUID_NULL, var);
    }

    return true;
}

void VideoEngine::CloseReader() {
    for (auto& entry : m_vpInputCache) {
        SafeRelease(entry.view);
    }
    m_vpInputCache.clear();
    SafeRelease(m_reader);
    if (m_mappedStream) {
        m_mappedStream->Close();
        SafeRelease(m_mappedStream);
    }
}

std::wstring VideoEngine::ComputeProxyCachePath(const std::wstring& srcPath, UINT targetH, int targetFps) const {
    if (srcPath.empty()) return L"";
    std::wstring cacheDir = GetProxyCacheDirectory();
    if (cacheDir.empty()) return L"";

    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(srcPath.c_str(), GetFileExInfoStandard, &fad)) {
        return L"";
    }

    std::wstring low = srcPath;
    for (wchar_t& ch : low) ch = static_cast<wchar_t>(towlower(ch));

    uint64_t h = Fnv1a64(low.data(), low.size() * sizeof(wchar_t));
    h = Fnv1a64(&fad.nFileSizeHigh, sizeof(fad.nFileSizeHigh), h);
    h = Fnv1a64(&fad.nFileSizeLow, sizeof(fad.nFileSizeLow), h);
    h = Fnv1a64(&fad.ftLastWriteTime, sizeof(fad.ftLastWriteTime), h);
    h = Fnv1a64(&targetH, sizeof(targetH), h);
    h = Fnv1a64(&targetFps, sizeof(targetFps), h);

    wchar_t nameBuf[64]{};
    swprintf(nameBuf, std::size(nameBuf), L"zw_%016llx.mp4", static_cast<unsigned long long>(h));
    return cacheDir + L"\\" + nameBuf;
}

void VideoEngine::CancelProxyBuild() {
    m_proxyCancel.store(true, std::memory_order_release);
    if (m_proxyThread) {
        WaitForSingleObject(m_proxyThread, 4000);
        CloseHandle(m_proxyThread);
        m_proxyThread = nullptr;
    }
    m_proxyCancel.store(false, std::memory_order_release);
    m_proxyActiveDst.clear();
}

void VideoEngine::MaybeStartProxyBuild(const std::wstring& srcPath, UINT srcW, UINT srcH, double srcFps) {
    UINT monH = (m_windowH > 0) ? m_windowH : static_cast<UINT>(std::max(720, GetSystemMetrics(SM_CYSCREEN)));
    int reqMaxH = m_renderMaxHeight.load(std::memory_order_relaxed);
    UINT desiredH = (reqMaxH > 0) ? static_cast<UINT>(reqMaxH) : std::min<UINT>(monH, 1080u);
    int reqFps = m_maxFps.load(std::memory_order_relaxed);

    bool needScale = (srcH > desiredH + 16);
    bool needFpsDrop = (reqFps > 0 && srcFps > static_cast<double>(reqFps) + 3.0);
    if (!needScale && !needFpsDrop) {
        return;  // Already GPU-optimal!
    }

    int targetFps = (reqFps > 0) ? reqFps : std::clamp(static_cast<int>(std::lround(srcFps > 1.0 ? srcFps : 30.0)), 15, 60);
    UINT outH = needScale ? desiredH : srcH;
    UINT outW = static_cast<UINT>(std::lround(static_cast<double>(srcW) * (static_cast<double>(outH) / static_cast<double>(std::max<UINT>(1, srcH)))));
    outW = std::max<UINT>(16, (outW + 1u) & ~1u);
    outH = std::max<UINT>(16, (outH + 1u) & ~1u);

    std::wstring dstPath = ComputeProxyCachePath(srcPath, desiredH, reqFps);
    if (dstPath.empty() || dstPath == m_proxyFailedDst || dstPath == m_proxyActiveDst) {
        return;
    }
    if (GetFileAttributesW(dstPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
        return;
    }

    if (m_proxyThread) {
        if (WaitForSingleObject(m_proxyThread, 0) == WAIT_TIMEOUT) {
            return;  // Another proxy transcode is already running
        }
        CloseHandle(m_proxyThread);
        m_proxyThread = nullptr;
    }

    m_proxyCancel.store(false, std::memory_order_release);
    m_proxyActiveDst = dstPath;

    auto* job = new ProxyJob{this, srcPath, dstPath, outW, outH, targetFps};
    m_proxyThread = CreateThread(nullptr, 0, ProxyWorkerProc, job, 0, nullptr);
    if (!m_proxyThread) {
        delete job;
        m_proxyActiveDst.clear();
    }
}

DWORD WINAPI VideoEngine::ProxyWorkerProc(LPVOID param) {
    std::unique_ptr<ProxyJob> job(static_cast<ProxyJob*>(param));
    if (!job || !job->self) return 0;

    EnableThreadEcoQos(GetCurrentThread());
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    bool ok = job->self->BuildGpuOptimizedProxy(
        job->srcPath, job->dstPath, job->targetW, job->targetH, job->targetFps);

    if (ok && !job->self->m_proxyCancel.load(std::memory_order_acquire)) {
        PruneOldProxyCache(GetProxyCacheDirectory(), job->dstPath);
        job->self->m_reloadNeeded.store(true, std::memory_order_release);
        if (job->self->m_wakeEvent) {
            SetEvent(job->self->m_wakeEvent);
        }
    } else if (!ok && !job->self->m_proxyCancel.load(std::memory_order_acquire)) {
        job->self->m_proxyFailedDst = job->dstPath;
    }

    CoUninitialize();
    return 0;
}

static void DownscaleNv12Frame(const BYTE* srcY, const BYTE* srcUV, int srcW, int srcH, int srcStride,
                               BYTE* dstY, BYTE* dstUV, int dstW, int dstH) {
    if (srcW == dstW && srcH == dstH) {
        for (int y = 0; y < dstH; ++y) {
            std::memcpy(dstY + static_cast<size_t>(y) * dstW,
                        srcY + static_cast<size_t>(y) * srcStride, static_cast<size_t>(dstW));
        }
        int uvH = dstH / 2;
        for (int y = 0; y < uvH; ++y) {
            std::memcpy(dstUV + static_cast<size_t>(y) * dstW,
                        srcUV + static_cast<size_t>(y) * srcStride, static_cast<size_t>(dstW));
        }
        return;
    }

    if (srcW == dstW * 2 && srcH == dstH * 2) {
        // Ultra-fast exact 2x2 box average (4K -> 1080p!)
        for (int y = 0; y < dstH; ++y) {
            const BYTE* r0 = srcY + static_cast<size_t>(y * 2) * srcStride;
            const BYTE* r1 = r0 + srcStride;
            BYTE* out = dstY + static_cast<size_t>(y) * dstW;
            for (int x = 0; x < dstW; ++x) {
                int sx = x * 2;
                out[x] = static_cast<BYTE>((r0[sx] + r0[sx + 1] + r1[sx] + r1[sx + 1] + 2) >> 2);
            }
        }
        int dstUvH = dstH / 2;
        int dstUvW = dstW / 2;
        for (int y = 0; y < dstUvH; ++y) {
            const BYTE* r0 = srcUV + static_cast<size_t>(y * 2) * srcStride;
            const BYTE* r1 = r0 + srcStride;
            BYTE* out = dstUV + static_cast<size_t>(y) * dstW;
            for (int x = 0; x < dstUvW; ++x) {
                int sx = x * 4;
                int u = (r0[sx] + r0[sx + 2] + r1[sx] + r1[sx + 2] + 2) >> 2;
                int v = (r0[sx + 1] + r0[sx + 3] + r1[sx + 1] + r1[sx + 3] + 2) >> 2;
                out[x * 2] = static_cast<BYTE>(u);
                out[x * 2 + 1] = static_cast<BYTE>(v);
            }
        }
        return;
    }

    // General fixed-point bilinear NV12 downscaler (4K -> 720p, 1440p -> 1080p, etc.)
    const int64_t stepX = (static_cast<int64_t>(srcW) << 16) / std::max(1, dstW);
    const int64_t stepY = (static_cast<int64_t>(srcH) << 16) / std::max(1, dstH);
    const int maxSX = srcW - 1;
    const int maxSY = srcH - 1;

    for (int y = 0; y < dstH; ++y) {
        int64_t fy = y * stepY;
        int sy0 = static_cast<int>(fy >> 16);
        int sy1 = std::min(maxSY, sy0 + 1);
        int wy1 = static_cast<int>((fy >> 8) & 255);
        int wy0 = 256 - wy1;
        const BYTE* r0 = srcY + static_cast<size_t>(sy0) * srcStride;
        const BYTE* r1 = srcY + static_cast<size_t>(sy1) * srcStride;
        BYTE* out = dstY + static_cast<size_t>(y) * dstW;
        for (int x = 0; x < dstW; ++x) {
            int64_t fx = x * stepX;
            int sx0 = static_cast<int>(fx >> 16);
            int sx1 = std::min(maxSX, sx0 + 1);
            int wx1 = static_cast<int>((fx >> 8) & 255);
            int wx0 = 256 - wx1;
            int top = r0[sx0] * wx0 + r0[sx1] * wx1;
            int bot = r1[sx0] * wx0 + r1[sx1] * wx1;
            out[x] = static_cast<BYTE>((top * wy0 + bot * wy1 + 32768) >> 16);
        }
    }

    const int srcUvW = srcW / 2;
    const int srcUvH = srcH / 2;
    const int dstUvW = dstW / 2;
    const int dstUvH = dstH / 2;
    const int64_t uvStepX = (static_cast<int64_t>(srcUvW) << 16) / std::max(1, dstUvW);
    const int64_t uvStepY = (static_cast<int64_t>(srcUvH) << 16) / std::max(1, dstUvH);
    const int maxUvX = srcUvW - 1;
    const int maxUvY = srcUvH - 1;

    for (int y = 0; y < dstUvH; ++y) {
        int64_t fy = y * uvStepY;
        int sy0 = static_cast<int>(fy >> 16);
        int sy1 = std::min(maxUvY, sy0 + 1);
        int wy1 = static_cast<int>((fy >> 8) & 255);
        int wy0 = 256 - wy1;
        const BYTE* r0 = srcUV + static_cast<size_t>(sy0) * srcStride;
        const BYTE* r1 = srcUV + static_cast<size_t>(sy1) * srcStride;
        BYTE* out = dstUV + static_cast<size_t>(y) * dstW;
        for (int x = 0; x < dstUvW; ++x) {
            int64_t fx = x * uvStepX;
            int sx0 = static_cast<int>(fx >> 16);
            int sx1 = std::min(maxUvX, sx0 + 1);
            int wx1 = static_cast<int>((fx >> 8) & 255);
            int wx0 = 256 - wx1;
            int uTop = r0[sx0 * 2] * wx0 + r0[sx1 * 2] * wx1;
            int uBot = r1[sx0 * 2] * wx0 + r1[sx1 * 2] * wx1;
            int vTop = r0[sx0 * 2 + 1] * wx0 + r0[sx1 * 2 + 1] * wx1;
            int vBot = r1[sx0 * 2 + 1] * wx0 + r1[sx1 * 2 + 1] * wx1;
            out[x * 2] = static_cast<BYTE>((uTop * wy0 + uBot * wy1 + 32768) >> 16);
            out[x * 2 + 1] = static_cast<BYTE>((vTop * wy0 + vBot * wy1 + 32768) >> 16);
        }
    }
}

bool VideoEngine::BuildGpuOptimizedProxy(const std::wstring& srcPath, const std::wstring& dstPath,
                                         UINT targetW, UINT targetH, int targetFps) {
    std::wstring tmpPath = dstPath + L".tmp.mp4";
    DeleteFileW(tmpPath.c_str());

    auto runTranscode = [&](bool allowHardware) -> bool {
        IMFSourceReader* reader = nullptr;
        IMFSinkWriter* writer = nullptr;
        bool success = false;

        IMFAttributes* rAttrs = nullptr;
        if (SUCCEEDED(MFCreateAttributes(&rAttrs, 2)) && rAttrs) {
            rAttrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, allowHardware ? TRUE : FALSE);
            rAttrs->SetUINT32(MF_SOURCE_READER_DISABLE_DXVA, allowHardware ? FALSE : TRUE);
        }

        HRESULT hr = MFCreateSourceReaderFromURL(srcPath.c_str(), rAttrs, &reader);
        SafeRelease(rAttrs);
        if (FAILED(hr) || !reader) {
            return false;
        }

        reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE);
        reader->SetStreamSelection(MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);

        // Decode at native NV12 (IMFSourceReader does not accept resized MF_MT_FRAME_SIZE directly)
        IMFMediaType* decType = nullptr;
        if (SUCCEEDED(MFCreateMediaType(&decType)) && decType) {
            decType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            decType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
            hr = reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, decType);
            decType->Release();
        }
        if (FAILED(hr)) {
            SafeRelease(reader);
            return false;
        }

        IMFMediaType* curDecType = nullptr;
        if (FAILED(reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, &curDecType)) || !curDecType) {
            SafeRelease(reader);
            return false;
        }
        UINT32 srcW = 0, srcH = 0;
        MFGetAttributeSize(curDecType, MF_MT_FRAME_SIZE, &srcW, &srcH);
        UINT32 defaultStrideU = 0;
        int defaultStride = (SUCCEEDED(curDecType->GetUINT32(MF_MT_DEFAULT_STRIDE, &defaultStrideU)))
                                ? static_cast<int>(defaultStrideU)
                                : static_cast<int>(srcW);
        if (defaultStride < static_cast<int>(srcW)) defaultStride = static_cast<int>(srcW);
        curDecType->Release();
        if (srcW < 16 || srcH < 16) {
            SafeRelease(reader);
            return false;
        }

        IMFAttributes* wAttrs = nullptr;
        if (SUCCEEDED(MFCreateAttributes(&wAttrs, 2)) && wAttrs) {
            wAttrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, allowHardware ? TRUE : FALSE);
            wAttrs->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
        }
        hr = MFCreateSinkWriterFromURL(tmpPath.c_str(), nullptr, wAttrs, &writer);
        SafeRelease(wAttrs);
        if (FAILED(hr) || !writer) {
            SafeRelease(reader);
            return false;
        }

        DWORD outStreamIdx = 0;
        IMFMediaType* outType = nullptr;
        if (SUCCEEDED(MFCreateMediaType(&outType)) && outType) {
            outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            outType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
            // Crisp bitrate calibrated for desktop loop (dramatically lowers GPU VCN decode & RAM!)
            UINT32 bitrate = (targetH <= 720) ? 2600000u : ((targetH <= 1080) ? 4800000u : 7800000u);
            if (targetFps >= 30) bitrate = (bitrate * 12) / 10;
            outType->SetUINT32(MF_MT_AVG_BITRATE, bitrate);
            outType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
            MFSetAttributeSize(outType, MF_MT_FRAME_SIZE, targetW, targetH);
            MFSetAttributeRatio(outType, MF_MT_FRAME_RATE, static_cast<UINT32>(targetFps), 1);
            MFSetAttributeRatio(outType, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
            hr = writer->AddStream(outType, &outStreamIdx);
            outType->Release();
        }
        if (SUCCEEDED(hr)) {
            IMFMediaType* inType = nullptr;
            if (SUCCEEDED(MFCreateMediaType(&inType)) && inType) {
                inType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
                inType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
                inType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
                inType->SetUINT32(MF_MT_DEFAULT_STRIDE, targetW);
                MFSetAttributeSize(inType, MF_MT_FRAME_SIZE, targetW, targetH);
                MFSetAttributeRatio(inType, MF_MT_FRAME_RATE, static_cast<UINT32>(targetFps), 1);
                MFSetAttributeRatio(inType, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
                hr = writer->SetInputMediaType(outStreamIdx, inType, nullptr);
                inType->Release();
            }
        }

        if (SUCCEEDED(hr)) {
            hr = writer->BeginWriting();
        }

        if (SUCCEEDED(hr)) {
            const LONGLONG frameStep = 10000000LL / static_cast<LONGLONG>(std::max(1, targetFps));
            const DWORD dstBufSize = static_cast<DWORD>(targetW * targetH * 3 / 2);
            LONGLONG nextWantedPts = 0;
            LONGLONG outPts = 0;
            int writtenFrames = 0;

            while (!m_proxyCancel.load(std::memory_order_acquire)) {
                DWORD sIdx = 0, flags = 0;
                LONGLONG pts = 0;
                IMFSample* samp = nullptr;
                hr = reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &sIdx, &flags, &pts, &samp);
                if (FAILED(hr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM)) {
                    SafeRelease(samp);
                    break;
                }
                if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) {
                    IMFMediaType* nt = nullptr;
                    if (SUCCEEDED(reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, &nt)) && nt) {
                        MFGetAttributeSize(nt, MF_MT_FRAME_SIZE, &srcW, &srcH);
                        UINT32 ds = 0;
                        if (SUCCEEDED(nt->GetUINT32(MF_MT_DEFAULT_STRIDE, &ds)) && ds >= srcW) {
                            defaultStride = static_cast<int>(ds);
                        } else {
                            defaultStride = static_cast<int>(srcW);
                        }
                        nt->Release();
                    }
                }
                if (!samp) continue;

                // Physically decimate high-FPS source (e.g. 60fps -> 24fps) BEFORE downscaling!
                if (writtenFrames == 0 || pts >= nextWantedPts - (frameStep / 4)) {
                    IMFMediaBuffer* srcBuf = nullptr;
                    if (SUCCEEDED(samp->ConvertToContiguousBuffer(&srcBuf)) && srcBuf) {
                        const BYTE* srcPtr = nullptr;
                        int srcStride = defaultStride;
                        DWORD curLen = 0;
                        IMF2DBuffer* buf2d = nullptr;
                        bool locked2d = false;
                        if (SUCCEEDED(srcBuf->QueryInterface(__uuidof(IMF2DBuffer), reinterpret_cast<void**>(&buf2d))) && buf2d) {
                            BYTE* p2d = nullptr;
                            LONG pitch2d = 0;
                            if (SUCCEEDED(buf2d->Lock2D(&p2d, &pitch2d)) && p2d && pitch2d > 0) {
                                srcPtr = p2d;
                                srcStride = static_cast<int>(pitch2d);
                                locked2d = true;
                            }
                        }
                        if (!locked2d) {
                            BYTE* p1d = nullptr;
                            DWORD maxLen = 0;
                            if (SUCCEEDED(srcBuf->Lock(&p1d, &maxLen, &curLen)) && p1d) {
                                srcPtr = p1d;
                            }
                        }

                        if (srcPtr && srcStride >= static_cast<int>(srcW)) {
                            int planeH = static_cast<int>(srcH);
                            if (!locked2d && curLen > 0) {
                                int paddedH = (static_cast<int>(srcH) + 15) & ~15;
                                if (static_cast<size_t>(curLen) >= static_cast<size_t>(srcStride) * static_cast<size_t>(paddedH) * 3 / 2) {
                                    planeH = paddedH;
                                }
                            }
                            const BYTE* srcUV = srcPtr + static_cast<size_t>(srcStride) * static_cast<size_t>(planeH);

                            IMFMediaBuffer* dstBuf = nullptr;
                            IMFSample* outSamp = nullptr;
                            if (SUCCEEDED(MFCreateMemoryBuffer(dstBufSize, &dstBuf)) && dstBuf &&
                                SUCCEEDED(MFCreateSample(&outSamp)) && outSamp) {
                                BYTE* dstPtr = nullptr;
                                if (SUCCEEDED(dstBuf->Lock(&dstPtr, nullptr, nullptr)) && dstPtr) {
                                    DownscaleNv12Frame(srcPtr, srcUV, static_cast<int>(srcW), static_cast<int>(srcH),
                                                       srcStride, dstPtr, dstPtr + static_cast<size_t>(targetW) * targetH,
                                                       static_cast<int>(targetW), static_cast<int>(targetH));
                                    dstBuf->Unlock();
                                    dstBuf->SetCurrentLength(dstBufSize);
                                    outSamp->AddBuffer(dstBuf);
                                    outSamp->SetSampleTime(outPts);
                                    outSamp->SetSampleDuration(frameStep);
                                    if (SUCCEEDED(writer->WriteSample(outStreamIdx, outSamp))) {
                                        outPts += frameStep;
                                        nextWantedPts = (writtenFrames == 0) ? (pts + frameStep) : (nextWantedPts + frameStep);
                                        writtenFrames++;
                                    } else {
                                        writtenFrames = 0;
                                        SafeRelease(outSamp);
                                        SafeRelease(dstBuf);
                                        if (locked2d && buf2d) buf2d->Unlock2D();
                                        else srcBuf->Unlock();
                                        SafeRelease(buf2d);
                                        SafeRelease(srcBuf);
                                        SafeRelease(samp);
                                        break;
                                    }
                                }
                            }
                            SafeRelease(outSamp);
                            SafeRelease(dstBuf);
                        }

                        if (locked2d && buf2d) {
                            buf2d->Unlock2D();
                        } else if (srcPtr) {
                            srcBuf->Unlock();
                        }
                        SafeRelease(buf2d);
                        SafeRelease(srcBuf);
                    }
                }
                SafeRelease(samp);
            }

            if (writtenFrames > 4 && !m_proxyCancel.load(std::memory_order_acquire)) {
                if (SUCCEEDED(writer->Finalize())) {
                    success = true;
                }
            }
        }

        SafeRelease(writer);
        SafeRelease(reader);
        return success;
    };

    bool ok = runTranscode(true);
    if (!ok && !m_proxyCancel.load(std::memory_order_acquire)) {
        DeleteFileW(tmpPath.c_str());
        ok = runTranscode(false);
    }

    if (ok && !m_proxyCancel.load(std::memory_order_acquire)) {
        if (MoveFileExW(tmpPath.c_str(), dstPath.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            return true;
        }
    }
    DeleteFileW(tmpPath.c_str());
    return false;
}

void VideoEngine::TrimRamAndGpu() {
    if (m_d3dDevice) {
        IDXGIDevice3* dxgi3 = nullptr;
        if (SUCCEEDED(m_d3dDevice->QueryInterface(__uuidof(IDXGIDevice3), reinterpret_cast<void**>(&dxgi3))) && dxgi3) {
            dxgi3->Trim();
            dxgi3->Release();
        }
    }
    struct HeapOptimizeInfo {
        DWORD Version;
        DWORD Flags;
    };
    HeapOptimizeInfo hoi{1u, 0u};
    HeapSetInformation(nullptr, static_cast<HEAP_INFORMATION_CLASS>(3), &hoi, sizeof(hoi));
    SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
}

void VideoEngine::RenderSample(IMFSample* sample) {
    if (!sample || !m_swapChain || !m_backBuffer) {
        return;
    }

    IMFMediaBuffer* mediaBuf = nullptr;
    if (FAILED(sample->GetBufferByIndex(0, &mediaBuf)) || !mediaBuf) {
        return;
    }

    ID3D11Texture2D* srcTex = nullptr;
    UINT subIdx = 0;
    bool releaseSrcTex = false;

    IMFDXGIBuffer* dxgiBuf = nullptr;
    if (SUCCEEDED(mediaBuf->QueryInterface(__uuidof(IMFDXGIBuffer), reinterpret_cast<void**>(&dxgiBuf))) && dxgiBuf) {
        if (SUCCEEDED(dxgiBuf->GetResource(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&srcTex))) && srcTex) {
            dxgiBuf->GetSubresourceIndex(&subIdx);
            releaseSrcTex = true;
        }
        dxgiBuf->Release();
    }

    if (!srcTex && m_videoW > 0 && m_videoH > 0) {
        DXGI_FORMAT fmt = m_readerIsNV12 ? DXGI_FORMAT_NV12 : DXGI_FORMAT_B8G8R8A8_UNORM;
        if (!m_swTex || m_swTexW != m_videoW || m_swTexH != m_videoH || m_swTexFmt != fmt) {
            SafeRelease(m_swTex);
            D3D11_TEXTURE2D_DESC td{};
            td.Width = m_videoW;
            td.Height = m_videoH;
            td.MipLevels = 1;
            td.ArraySize = 1;
            td.Format = fmt;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT;
            if (SUCCEEDED(m_d3dDevice->CreateTexture2D(&td, nullptr, &m_swTex))) {
                m_swTexW = m_videoW;
                m_swTexH = m_videoH;
                m_swTexFmt = fmt;
            }
        }
        if (m_swTex) {
            BYTE* data = nullptr;
            DWORD maxLen = 0, curLen = 0;
            if (SUCCEEDED(mediaBuf->Lock(&data, &maxLen, &curLen)) && data) {
                UINT pitch = m_readerIsNV12 ? m_videoW : (m_videoW * 4);
                m_d3dContext->UpdateSubresource(m_swTex, 0, nullptr, data, pitch, 0);
                mediaBuf->Unlock();
                srcTex = m_swTex;
                subIdx = 0;
            }
        }
    }

    if (srcTex) {
        D3D11_TEXTURE2D_DESC td{};
        srcTex->GetDesc(&td);

        if (EnsureVideoProcessor(td.Width, td.Height, m_swapW, m_swapH)) {
            ID3D11VideoProcessorInputView* inputView = nullptr;
            for (const auto& cached : m_vpInputCache) {
                if (cached.tex == srcTex && cached.subIdx == subIdx) {
                    inputView = cached.view;
                    break;
                }
            }
            if (!inputView) {
                D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC ivDesc{};
                ivDesc.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
                ivDesc.Texture2D.MipSlice = 0;
                ivDesc.Texture2D.ArraySlice = subIdx;
                if (SUCCEEDED(m_videoDevice->CreateVideoProcessorInputView(srcTex, m_vpEnum, &ivDesc, &inputView)) && inputView) {
                    if (m_vpInputCache.size() >= 32) {
                        for (auto& e : m_vpInputCache) SafeRelease(e.view);
                        m_vpInputCache.clear();
                    }
                    m_vpInputCache.push_back({srcTex, subIdx, inputView});
                }
            }
            if (inputView) {
                RECT rawSrc{0, 0, static_cast<LONG>(m_videoW > 0 ? m_videoW : td.Width),
                            static_cast<LONG>(m_videoH > 0 ? m_videoH : td.Height)};
                if (m_hasAperture) {
                    rawSrc = m_apertureRect;
                }
                rawSrc.right = std::min<LONG>(rawSrc.right, static_cast<LONG>(td.Width));
                rawSrc.bottom = std::min<LONG>(rawSrc.bottom, static_cast<LONG>(td.Height));

                RECT srcRect{}, dstRect{};
                ComputeFitOrFillRects(rawSrc, m_swapW, m_swapH, m_scaleMode.load(std::memory_order_relaxed), srcRect, dstRect);

                if (!m_vpRectsValid ||
                    !EqualRect(&srcRect, &m_lastVpSrc) ||
                    !EqualRect(&dstRect, &m_lastVpDst)) {
                    RECT targetRect{0, 0, static_cast<LONG>(m_swapW), static_cast<LONG>(m_swapH)};
                    m_videoContext->VideoProcessorSetStreamSourceRect(m_videoProc, 0, TRUE, &srcRect);
                    m_videoContext->VideoProcessorSetStreamDestRect(m_videoProc, 0, TRUE, &dstRect);
                    m_videoContext->VideoProcessorSetOutputTargetRect(m_videoProc, TRUE, &targetRect);
                    m_lastVpSrc = srcRect;
                    m_lastVpDst = dstRect;
                    m_vpRectsValid = true;
                }

                D3D11_VIDEO_PROCESSOR_STREAM stream{};
                stream.Enable = TRUE;
                stream.pInputSurface = inputView;

                if (SUCCEEDED(m_videoContext->VideoProcessorBlt(m_videoProc, m_outputView, 0, 1, &stream))) {
                    m_swapChain->Present(0, 0);
                }
            }
        }

        if (releaseSrcTex) {
            srcTex->Release();
        }
    }

    mediaBuf->Release();
}

DWORD WINAPI VideoEngine::WorkerThreadProc(LPVOID param) {
    auto* self = static_cast<VideoEngine*>(param);
    EnableThreadEcoQos(GetCurrentThread());
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    self->RunPlaybackLoop();
    CoUninitialize();
    return 0;
}

void VideoEngine::RunPlaybackLoop() {
    const LONGLONG qpcFreq = QueryQpcFreq();
    LONGLONG clockStartQpc = 0;
    LONGLONG clockStartPts = 0;
    bool clockSynced = false;
    LONGLONG lastPresentQpc = 0;
    LONGLONG lastRamCheckQpc = QueryQpcNow();
    bool windowShown = false;
    int framesSinceOpen = 0;
    bool didWarmupTrim = false;

    while (!m_stopRequested.load(std::memory_order_acquire)) {
        if (m_resizeNeeded.exchange(false, std::memory_order_acq_rel)) {
            if (m_d3dDevice && m_videoHwnd) {
                RECT rc{};
                if (GetClientRect(m_videoHwnd, &rc)) {
                    CreateOrResizeSwapChain(static_cast<UINT>(std::max<LONG>(16, rc.right - rc.left)),
                                            static_cast<UINT>(std::max<LONG>(16, rc.bottom - rc.top)));
                }
            }
        }

        if (m_reloadNeeded.exchange(false, std::memory_order_acq_rel)) {
            CloseReader();
            clockSynced = false;
            lastPresentQpc = 0;
            framesSinceOpen = 0;
            didWarmupTrim = false;
        }

        std::wstring currentPath;
        {
            std::lock_guard<std::mutex> lock(m_stateMutex);
            currentPath = m_videoPath;
        }

        if (!m_wantPlay.load(std::memory_order_acquire) || currentPath.empty()) {
            // Release decoder & GPU device while paused -> ~0.2-2 MB RAM & 0% CPU!
            if (m_reader || m_d3dDevice) {
                CloseReader();
                ShutdownD3D11();
                if (m_videoHwnd && windowShown) {
                    ShowWindowAsync(m_videoHwnd, SW_HIDE);
                    windowShown = false;
                }
                TrimRamAndGpu();
            }
            clockSynced = false;
            WaitForSingleObject(m_wakeEvent, INFINITE);
            continue;
        }

        if (!m_reader) {
            if (!OpenReader(currentPath, m_lastPts100ns)) {
                m_hasError.store(true, std::memory_order_release);
                {
                    std::lock_guard<std::mutex> lock(m_stateMutex);
                    m_lastError = L"Gagal membuka video GPU (pastikan file .mp4 H.264/HEVC valid).";
                }
                if (m_notifyHwnd && IsWindow(m_notifyHwnd)) {
                    PostMessageW(m_notifyHwnd, WM_APP_MEDIA_ERROR, 0, 0);
                }
                m_wantPlay.store(false, std::memory_order_release);
                continue;
            }
            m_hasError.store(false, std::memory_order_release);
            clockSynced = false;
            framesSinceOpen = 0;
            didWarmupTrim = false;
        }

        DWORD streamIdx = 0;
        DWORD flags = 0;
        LONGLONG samplePts = 0;
        IMFSample* sample = nullptr;

        HRESULT hr = m_reader->ReadSample(
            MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0,
            &streamIdx, &flags, &samplePts, &sample);

        if (FAILED(hr)) {
            SafeRelease(sample);
            CloseReader();
            m_hasError.store(true, std::memory_order_release);
            if (m_notifyHwnd && IsWindow(m_notifyHwnd)) {
                PostMessageW(m_notifyHwnd, WM_APP_MEDIA_ERROR, 0, 0);
            }
            m_wantPlay.store(false, std::memory_order_release);
            continue;
        }

        if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) {
            IMFMediaType* curType = nullptr;
            if (SUCCEEDED(m_reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, &curType)) && curType) {
                UINT32 w = 0, h = 0;
                if (SUCCEEDED(MFGetAttributeSize(curType, MF_MT_FRAME_SIZE, &w, &h)) && w > 0 && h > 0) {
                    m_videoW = w;
                    m_videoH = h;
                }
                curType->Release();
            }
        }

        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
            SafeRelease(sample);
            PROPVARIANT posZero{};
            posZero.vt = VT_I8;
            posZero.hVal.QuadPart = 0;
            m_reader->SetCurrentPosition(GUID_NULL, posZero);
            m_lastPts100ns = 0;
            clockSynced = false;
            continue;
        }

        if (!sample) {
            continue;
        }

        m_lastPts100ns = samplePts;

        LONGLONG nowQpc = QueryQpcNow();
        if (!clockSynced) {
            clockStartQpc = nowQpc;
            clockStartPts = samplePts;
            clockSynced = true;
        } else {
            LONGLONG ptsDelta100ns = samplePts - clockStartPts;
            if (ptsDelta100ns < 0 || ptsDelta100ns > 50000000LL) {
                clockStartQpc = nowQpc;
                clockStartPts = samplePts;
            } else {
                LONGLONG targetQpc = clockStartQpc + (ptsDelta100ns * qpcFreq) / 10000000LL;
                LONGLONG waitTicks = targetQpc - nowQpc;
                if (waitTicks > 0) {
                    DWORD waitMs = static_cast<DWORD>((waitTicks * 1000LL) / qpcFreq);
                    if (waitMs > 0) {
                        WaitForSingleObject(m_wakeEvent, std::min<DWORD>(waitMs, 250));
                        if (m_stopRequested.load(std::memory_order_acquire) ||
                            !m_wantPlay.load(std::memory_order_acquire) ||
                            m_reloadNeeded.load(std::memory_order_acquire)) {
                            SafeRelease(sample);
                            continue;
                        }
                    }
                }
            }
        }

        int capFps = m_maxFps.load(std::memory_order_relaxed);
        LONGLONG presentNow = QueryQpcNow();
        bool shouldPresent = true;
        if (capFps > 0 && lastPresentQpc > 0) {
            LONGLONG minIntervalTicks = (qpcFreq * 95LL) / (static_cast<LONGLONG>(capFps) * 100LL);
            if ((presentNow - lastPresentQpc) < minIntervalTicks) {
                shouldPresent = false;
            }
        }

        if (shouldPresent) {
            RenderSample(sample);
            // Zero-flash reveal: show wallpaper window only AFTER frame #1 is on the swap chain!
            if (m_videoHwnd && !windowShown) {
                ShowWindowAsync(m_videoHwnd, SW_SHOWNA);
                windowShown = true;
            }
            lastPresentQpc = presentNow;
            framesSinceOpen++;

            // Earlier post-warmup trim evicts GPU driver init & shader-compiler pages quickly
            if (!didWarmupTrim && framesSinceOpen >= 8) {
                didWarmupTrim = true;
                TrimRamAndGpu();
                lastRamCheckQpc = presentNow;
            } else if (didWarmupTrim && (presentNow - lastRamCheckQpc) > (qpcFreq * 15LL)) {
                lastRamCheckQpc = presentNow;
                if (GetCurrentWorkingSetBytes() > (5ULL * 1024ULL * 1024ULL)) {
                    TrimRamAndGpu();
                }
            }
        }

        SafeRelease(sample);
    }

    CloseReader();
    ShutdownD3D11();
}

bool VideoEngine::LoadVideo(const std::wstring& filePath) {
    if (filePath.empty() || GetFileAttributesW(filePath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        m_hasError.store(true, std::memory_order_release);
        std::lock_guard<std::mutex> lock(m_stateMutex);
        m_lastError = L"File video tidak ditemukan.";
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(m_stateMutex);
        m_videoPath = filePath;
        m_lastError.clear();
    }
    m_lastPts100ns = 0;
    m_proxyFailedDst.clear();
    m_hasError.store(false, std::memory_order_release);
    m_reloadNeeded.store(true, std::memory_order_release);
    if (m_wakeEvent) {
        SetEvent(m_wakeEvent);
    }
    return true;
}

void VideoEngine::Play() {
    m_wantPlay.store(true, std::memory_order_release);
    if (m_wakeEvent) {
        SetEvent(m_wakeEvent);
    }
}

void VideoEngine::Pause(bool /*trimMemory*/) {
    m_wantPlay.store(false, std::memory_order_release);
    if (m_wakeEvent) {
        SetEvent(m_wakeEvent);
    }
}

void VideoEngine::SetFillScreen(bool fill) {
    m_fillScreen.store(fill, std::memory_order_relaxed);
    m_scaleMode.store(fill ? 0 : 1, std::memory_order_relaxed);
}

void VideoEngine::SetScaleMode(int mode) {
    int clamped = std::clamp(mode, 0, 2);
    m_scaleMode.store(clamped, std::memory_order_relaxed);
    m_fillScreen.store(clamped == 0, std::memory_order_relaxed);
}

void VideoEngine::SetRenderMaxHeight(int maxH) {
    int prev = m_renderMaxHeight.exchange(maxH, std::memory_order_relaxed);
    m_resizeNeeded.store(true, std::memory_order_release);
    if (prev != maxH) {
        m_reloadNeeded.store(true, std::memory_order_release);
    }
    if (m_wakeEvent) {
        SetEvent(m_wakeEvent);
    }
}

void VideoEngine::SetMaxFps(int maxFps) {
    int prev = m_maxFps.exchange(maxFps, std::memory_order_relaxed);
    if (prev != maxFps) {
        m_reloadNeeded.store(true, std::memory_order_release);
        if (m_wakeEvent) {
            SetEvent(m_wakeEvent);
        }
    }
}

void VideoEngine::UpdateVideoRect() {
    m_resizeNeeded.store(true, std::memory_order_release);
    if (m_wakeEvent) {
        SetEvent(m_wakeEvent);
    }
}

bool VideoEngine::HasVideo() const {
    std::lock_guard<std::mutex> lock(m_stateMutex);
    return !m_videoPath.empty();
}

std::wstring VideoEngine::GetLastErrorText() const {
    std::lock_guard<std::mutex> lock(m_stateMutex);
    return m_lastError;
}

void VideoEngine::Shutdown() {
    CancelProxyBuild();
    m_stopRequested.store(true, std::memory_order_release);
    m_wantPlay.store(false, std::memory_order_release);
    if (m_wakeEvent) {
        SetEvent(m_wakeEvent);
    }
    if (m_workerThread) {
        WaitForSingleObject(m_workerThread, 3000);
        CloseHandle(m_workerThread);
        m_workerThread = nullptr;
    }
    if (m_wakeEvent) {
        CloseHandle(m_wakeEvent);
        m_wakeEvent = nullptr;
    }

    CloseReader();
    ShutdownD3D11();

    if (m_mfStarted) {
        MFShutdown();
        m_mfStarted = false;
    }
}
