#include "web_engine.h"

#include <shlobj.h>
#include <shlwapi.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cwctype>
#include <vector>

#include "webview2_min.h"

namespace {

constexpr wchar_t kWebHostClassName[] = L"ZeroWall_WebHost";

LRESULT CALLBACK WebHostWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_NCHITTEST:
            return HTTRANSPARENT;
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        default:
            return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

using CreateWebViewEnvInternalFn = HRESULT(STDAPICALLTYPE*)(
    bool checkRunning,
    int runtimeType,
    PCWSTR userDataFolder,
    IUnknown* environmentOptions,
    ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler* handler);

uint64_t Fnv1a64W(const std::wstring& s) {
    uint64_t h = 14695981039346656037ULL;
    for (wchar_t c : s) {
        wchar_t lc = static_cast<wchar_t>(towlower(c));
        h ^= static_cast<uint64_t>(lc & 0xFF);
        h *= 1099511628211ULL;
        h ^= static_cast<uint64_t>((lc >> 8) & 0xFF);
        h *= 1099511628211ULL;
    }
    return h;
}

LPWSTR AllocCoTaskStr(const std::wstring& s) {
    size_t bytes = (s.size() + 1) * sizeof(wchar_t);
    auto* out = static_cast<LPWSTR>(CoTaskMemAlloc(bytes));
    if (out) {
        memcpy(out, s.c_str(), bytes);
    }
    return out;
}

std::wstring ReadRegString(HKEY root, const wchar_t* subKey, const wchar_t* valueName) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(root, subKey, 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return L"";
    }
    wchar_t buf[1024]{};
    DWORD cb = sizeof(buf);
    DWORD type = 0;
    std::wstring res;
    if (RegQueryValueExW(hKey, valueName, nullptr, &type, reinterpret_cast<BYTE*>(buf), &cb) == ERROR_SUCCESS &&
        (type == REG_SZ || type == REG_EXPAND_SZ)) {
        res = buf;
    }
    RegCloseKey(hKey);
    return res;
}

std::wstring ProbeWebViewDllFromReg(HKEY root, const wchar_t* clientSubKey) {
    std::wstring pv = ReadRegString(root, clientSubKey, L"pv");
    std::wstring loc = ReadRegString(root, clientSubKey, L"location");
    if (!pv.empty() && pv != L"0.0.0.0" && !loc.empty()) {
        std::wstring cand = loc + L"\\" + pv + L"\\EBWebView\\x64\\EmbeddedBrowserWebView.dll";
        if (GetFileAttributesW(cand.c_str()) != INVALID_FILE_ATTRIBUTES) {
            return cand;
        }
    }
    return L"";
}

std::wstring ScanFolderForWebViewDll(const std::wstring& baseAppDir) {
    WIN32_FIND_DATAW fd{};
    HANDLE hFind = FindFirstFileW((baseAppDir + L"\\*").c_str(), &fd);
    if (hFind == INVALID_HANDLE_VALUE) return L"";

    std::wstring best;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
            fd.cFileName[0] >= L'0' && fd.cFileName[0] <= L'9') {
            std::wstring cand = baseAppDir + L"\\" + fd.cFileName + L"\\EBWebView\\x64\\EmbeddedBrowserWebView.dll";
            if (GetFileAttributesW(cand.c_str()) != INVALID_FILE_ATTRIBUTES) {
                best = cand;
            }
        }
    } while (FindNextFileW(hFind, &fd));
    FindClose(hFind);
    return best;
}

// Minimal COM implementation of ICoreWebView2EnvironmentOptions
class EnvOptionsImpl final : public ICoreWebView2EnvironmentOptions {
public:
    explicit EnvOptionsImpl(std::wstring args) : m_args(std::move(args)) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ICoreWebView2EnvironmentOptions)) {
            *ppv = static_cast<ICoreWebView2EnvironmentOptions*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++m_ref; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --m_ref;
        if (r == 0) delete this;
        return r;
    }

    HRESULT STDMETHODCALLTYPE get_AdditionalBrowserArguments(LPWSTR* value) override {
        if (!value) return E_POINTER;
        *value = AllocCoTaskStr(m_args);
        return *value ? S_OK : E_OUTOFMEMORY;
    }
    HRESULT STDMETHODCALLTYPE put_AdditionalBrowserArguments(LPCWSTR value) override {
        m_args = value ? value : L"";
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_Language(LPWSTR* value) override {
        if (!value) return E_POINTER;
        *value = AllocCoTaskStr(m_lang);
        return *value ? S_OK : E_OUTOFMEMORY;
    }
    HRESULT STDMETHODCALLTYPE put_Language(LPCWSTR value) override {
        m_lang = value ? value : L"";
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_TargetCompatibleBrowserVersion(LPWSTR* value) override {
        if (!value) return E_POINTER;
        *value = AllocCoTaskStr(m_ver);
        return *value ? S_OK : E_OUTOFMEMORY;
    }
    HRESULT STDMETHODCALLTYPE put_TargetCompatibleBrowserVersion(LPCWSTR value) override {
        m_ver = value ? value : L"";
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_AllowSingleSignOnUsingOSPrimaryAccount(BOOL* allow) override {
        if (!allow) return E_POINTER;
        *allow = FALSE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE put_AllowSingleSignOnUsingOSPrimaryAccount(BOOL) override {
        return S_OK;
    }

private:
    std::atomic<ULONG> m_ref{1};
    std::wstring m_args;
    std::wstring m_lang;
    std::wstring m_ver = L"100.0.0.0";
};

class EnvCompletedHandler final : public ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler {
public:
    EnvCompletedHandler(WebEngine* owner, int gen) : m_owner(owner), m_gen(gen) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (IsEqualIID(riid, IID_IUnknown) ||
            IsEqualIID(riid, IID_ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler)) {
            *ppv = static_cast<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++m_ref; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --m_ref;
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE Invoke(HRESULT hr, ICoreWebView2Environment* env) override {
        if (m_owner) {
            (void)m_gen;
            m_owner->OnEnvironmentCreated(hr, env);
        }
        return S_OK;
    }

private:
    std::atomic<ULONG> m_ref{1};
    WebEngine* m_owner = nullptr;
    int m_gen = 0;
};

class CtrlCompletedHandler final : public ICoreWebView2CreateCoreWebView2ControllerCompletedHandler {
public:
    CtrlCompletedHandler(WebEngine* owner, int gen) : m_owner(owner), m_gen(gen) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (IsEqualIID(riid, IID_IUnknown) ||
            IsEqualIID(riid, IID_ICoreWebView2CreateCoreWebView2ControllerCompletedHandler)) {
            *ppv = static_cast<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++m_ref; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --m_ref;
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE Invoke(HRESULT hr, ICoreWebView2Controller* ctrl) override {
        if (m_owner) {
            (void)m_gen;
            m_owner->OnControllerCreated(hr, ctrl);
        }
        return S_OK;
    }

private:
    std::atomic<ULONG> m_ref{1};
    WebEngine* m_owner = nullptr;
    int m_gen = 0;
};

class NavCompletedHandler final : public ICoreWebView2NavigationCompletedEventHandler {
public:
    explicit NavCompletedHandler(WebEngine* owner) : m_owner(owner) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (IsEqualIID(riid, IID_IUnknown) ||
            IsEqualIID(riid, IID_ICoreWebView2NavigationCompletedEventHandler)) {
            *ppv = static_cast<ICoreWebView2NavigationCompletedEventHandler*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++m_ref; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --m_ref;
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs*) override {
        if (m_owner) {
            m_owner->OnNavigationCompleted();
        }
        return S_OK;
    }

private:
    std::atomic<ULONG> m_ref{1};
    WebEngine* m_owner = nullptr;
};

class NoopSuspendHandler final : public ICoreWebView2TrySuspendCompletedHandler {
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (IsEqualIID(riid, IID_IUnknown) ||
            IsEqualIID(riid, IID_ICoreWebView2TrySuspendCompletedHandler)) {
            *ppv = static_cast<ICoreWebView2TrySuspendCompletedHandler*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++m_ref; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --m_ref;
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE Invoke(HRESULT, BOOL) override { return S_OK; }

private:
    std::atomic<ULONG> m_ref{1};
};

class PreviewDoneHandler final : public ICoreWebView2CapturePreviewCompletedHandler {
public:
    PreviewDoneHandler(IStream* stream, std::function<void()> cb)
        : m_stream(stream), m_cb(std::move(cb)) {}
    ~PreviewDoneHandler() {
        if (m_stream) {
            m_stream->Release();
            m_stream = nullptr;
        }
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (IsEqualIID(riid, IID_IUnknown) ||
            IsEqualIID(riid, IID_ICoreWebView2CapturePreviewCompletedHandler)) {
            *ppv = static_cast<ICoreWebView2CapturePreviewCompletedHandler*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++m_ref; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --m_ref;
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE Invoke(HRESULT hr) override {
        if (m_stream) {
            m_stream->Commit(STGC_DEFAULT);
            m_stream->Release();
            m_stream = nullptr;
        }
        if (SUCCEEDED(hr) && m_cb) {
            m_cb();
        }
        return S_OK;
    }

private:
    std::atomic<ULONG> m_ref{1};
    IStream* m_stream = nullptr;
    std::function<void()> m_cb;
};

}  // namespace

WebEngine::~WebEngine() {
    Unload();
}

bool WebEngine::IsWebSource(const std::wstring& pathOrUrl) {
    if (pathOrUrl.empty()) return false;
    if (_wcsnicmp(pathOrUrl.c_str(), L"http://", 7) == 0 ||
        _wcsnicmp(pathOrUrl.c_str(), L"https://", 8) == 0 ||
        _wcsnicmp(pathOrUrl.c_str(), L"file://", 7) == 0) {
        return true;
    }
    size_t dot = pathOrUrl.find_last_of(L'.');
    if (dot != std::wstring::npos) {
        std::wstring ext = pathOrUrl.substr(dot);
        for (auto& c : ext) c = static_cast<wchar_t>(towlower(c));
        if (ext == L".html" || ext == L".htm") return true;
    }
    return false;
}

std::wstring WebEngine::GetWebDataDirectory() {
    PWSTR localApp = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &localApp)) && localApp) {
        std::wstring base = std::wstring(localApp) + L"\\ZeroWall";
        CoTaskMemFree(localApp);
        CreateDirectoryW(base.c_str(), nullptr);
        std::wstring dir = base + L"\\WebCache";
        CreateDirectoryW(dir.c_str(), nullptr);
        return dir;
    }
    return L"";
}

std::wstring WebEngine::GetWebThumbsDirectory() {
    PWSTR localApp = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &localApp)) && localApp) {
        std::wstring base = std::wstring(localApp) + L"\\ZeroWall";
        CoTaskMemFree(localApp);
        CreateDirectoryW(base.c_str(), nullptr);
        std::wstring dir = base + L"\\WebThumbs";
        CreateDirectoryW(dir.c_str(), nullptr);
        return dir;
    }
    return L"";
}

std::wstring WebEngine::GetCachedThumbnailPath(const std::wstring& sourceUrl) {
    std::wstring dir = GetWebThumbsDirectory();
    if (dir.empty() || sourceUrl.empty()) return L"";
    wchar_t buf[64]{};
    swprintf(buf, std::size(buf), L"wt_%016llx.png", static_cast<unsigned long long>(Fnv1a64W(sourceUrl)));
    return dir + L"\\" + buf;
}

std::wstring WebEngine::FormatDisplayTitle(const std::wstring& sourceUrl) {
    if (sourceUrl.empty()) return L"Web";
    std::wstring s = sourceUrl;
    if (_wcsnicmp(s.c_str(), L"https://", 8) == 0) s = s.substr(8);
    else if (_wcsnicmp(s.c_str(), L"http://", 7) == 0) s = s.substr(7);
    else if (_wcsnicmp(s.c_str(), L"file:///", 8) == 0) {
        s = s.substr(8);
        size_t sl = s.find_last_of(L"\\/");
        if (sl != std::wstring::npos) s = s.substr(sl + 1);
        return s;
    }
    if (_wcsnicmp(s.c_str(), L"www.", 4) == 0) s = s.substr(4);
    while (!s.empty() && s.back() == L'/') s.pop_back();
    size_t q = s.find(L'?');
    if (q != std::wstring::npos && q > 4) s = s.substr(0, q);
    if (s.find(L'\\') != std::wstring::npos) {
        size_t sl = s.find_last_of(L"\\/");
        if (sl != std::wstring::npos) s = s.substr(sl + 1);
    }
    return s.empty() ? L"Web" : s;
}

std::wstring WebEngine::NormalizeNavigationUri(const std::wstring& sourceUrl) {
    std::wstring s = sourceUrl;
    // Trim leading/trailing whitespace
    while (!s.empty() && iswspace(s.front())) s.erase(s.begin());
    while (!s.empty() && iswspace(s.back())) s.pop_back();
    if (s.empty()) return L"";

    // Convert standard YouTube links into clean fullscreen autoplay looping embeds
    std::wstring ytId;
    size_t posWatch = s.find(L"youtube.com/watch?v=");
    size_t posShort = s.find(L"youtu.be/");
    if (posWatch != std::wstring::npos) {
        ytId = s.substr(posWatch + 20);
    } else if (posShort != std::wstring::npos) {
        ytId = s.substr(posShort + 9);
    }
    if (!ytId.empty()) {
        size_t cut = ytId.find_first_of(L"&?#/");
        if (cut != std::wstring::npos) ytId = ytId.substr(0, cut);
        if (ytId.size() >= 8 && ytId.size() <= 16) {
            return L"https://www.youtube.com/embed/" + ytId +
                   L"?autoplay=1&mute=1&loop=1&playlist=" + ytId +
                   L"&controls=0&rel=0&modestbranding=1";
        }
    }

    if (_wcsnicmp(s.c_str(), L"http://", 7) == 0 ||
        _wcsnicmp(s.c_str(), L"https://", 8) == 0 ||
        _wcsnicmp(s.c_str(), L"file://", 7) == 0) {
        return s;
    }

    // Local HTML file path -> file:/// URI
    if (GetFileAttributesW(s.c_str()) != INVALID_FILE_ATTRIBUTES) {
        wchar_t urlBuf[4096]{};
        DWORD len = static_cast<DWORD>(std::size(urlBuf));
        if (SUCCEEDED(UrlCreateFromPathW(s.c_str(), urlBuf, &len, 0))) {
            return urlBuf;
        }
        std::wstring fileUri = L"file:///";
        for (wchar_t c : s) fileUri.push_back(c == L'\\' ? L'/' : c);
        return fileUri;
    }

    // Bare domain like "louie.co.nz/25th_hour/" -> prepend https://
    return L"https://" + s;
}

std::wstring WebEngine::FindEmbeddedWebViewDll() {
    static constexpr wchar_t kWebView2GuidKey[] =
        L"SOFTWARE\\WOW6432Node\\Microsoft\\EdgeUpdate\\Clients\\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}";
    static constexpr wchar_t kWebView2GuidKeyNative[] =
        L"SOFTWARE\\Microsoft\\EdgeUpdate\\Clients\\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}";

    std::wstring dll = ProbeWebViewDllFromReg(HKEY_LOCAL_MACHINE, kWebView2GuidKey);
    if (!dll.empty()) return dll;
    dll = ProbeWebViewDllFromReg(HKEY_CURRENT_USER, kWebView2GuidKeyNative);
    if (!dll.empty()) return dll;
    dll = ProbeWebViewDllFromReg(HKEY_LOCAL_MACHINE, kWebView2GuidKeyNative);
    if (!dll.empty()) return dll;

    // Fallback filesystem scan
    dll = ScanFolderForWebViewDll(L"C:\\Program Files (x86)\\Microsoft\\EdgeWebView\\Application");
    if (!dll.empty()) return dll;
    dll = ScanFolderForWebViewDll(L"C:\\Program Files\\Microsoft\\EdgeWebView\\Application");
    if (!dll.empty()) return dll;
    dll = ScanFolderForWebViewDll(L"C:\\Program Files (x86)\\Microsoft\\Edge\\Application");
    return dll;
}

void WebEngine::SetHostHwnd(HWND hostHwnd) {
    m_hostHwnd = hostHwnd;
}

void WebEngine::SetThumbnailReadyCallback(std::function<void()> cb) {
    m_onThumbReady = std::move(cb);
}

bool WebEngine::EnsureWebChildWindow() {
    if (!m_hostHwnd || !IsWindow(m_hostHwnd)) return false;
    if (m_webHwnd && IsWindow(m_webHwnd)) return true;

    HINSTANCE hInst = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(m_hostHwnd, GWLP_HINSTANCE));
    if (!m_webClassRegistered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = WebHostWndProc;
        wc.hInstance = hInst;
        wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
        wc.lpszClassName = kWebHostClassName;
        RegisterClassExW(&wc);
        m_webClassRegistered = true;
    }

    RECT rc{};
    GetClientRect(m_hostHwnd, &rc);
    int w = std::max<int>(1, rc.right - rc.left);
    int h = std::max<int>(1, rc.bottom - rc.top);

    m_webHwnd = CreateWindowExW(
        WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
        kWebHostClassName,
        L"ZeroWall Web",
        WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN,
        0, 0, w, h,
        m_hostHwnd, nullptr, hInst, nullptr);
    return m_webHwnd != nullptr;
}

void WebEngine::DestroyWebChildWindow() {
    if (m_webHwnd) {
        if (IsWindow(m_webHwnd)) {
            DestroyWindow(m_webHwnd);
        }
        m_webHwnd = nullptr;
    }
}

bool WebEngine::LoadUrl(const std::wstring& sourceUrl) {
    if (!m_hostHwnd || !IsWindow(m_hostHwnd) || sourceUrl.empty()) {
        return false;
    }
    if (!EnsureWebChildWindow()) {
        return false;
    }

    m_sourceUrl = sourceUrl;
    m_navUri = NormalizeNavigationUri(sourceUrl);
    m_lastError.clear();
    m_active = true;
    m_paused = false;
    m_thumbCountdown = 3;

    ShowWindow(m_hostHwnd, SW_SHOWNOACTIVATE);

    // If WebView2 controller is already alive, navigate instantly!
    if (m_webview && m_controller) {
        ApplyVisibilityAndSuspendState();
        UpdateBounds();
        m_webview->Navigate(m_navUri.c_str());
        return true;
    }

    if (m_initializing) {
        return true;
    }

    if (!m_ebDll) {
        std::wstring dllPath = FindEmbeddedWebViewDll();
        if (dllPath.empty()) {
            m_lastError = L"Microsoft Edge WebView2 Runtime not found.";
            m_active = false;
            return false;
        }
        m_ebDll = LoadLibraryExW(dllPath.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (!m_ebDll) {
            m_lastError = L"Failed to load EmbeddedBrowserWebView.dll.";
            m_active = false;
            return false;
        }
    }

    auto createEnvFn = reinterpret_cast<CreateWebViewEnvInternalFn>(
        GetProcAddress(m_ebDll, "CreateWebViewEnvironmentWithOptionsInternal"));
    if (!createEnvFn) {
        m_lastError = L"WebView2 entry point missing.";
        m_active = false;
        return false;
    }

    m_initializing = true;
    int gen = ++m_generation;

    std::wstring userDataDir = GetWebDataDirectory();
    auto* opts = new EnvOptionsImpl(
        L"--autoplay-policy=no-user-gesture-required "
        L"--disable-background-timer-throttling "
        L"--disable-renderer-backgrounding "
        L"--disable-features=msWebOOUI,msPdfOOUI");
    auto* handler = new EnvCompletedHandler(this, gen);

    HRESULT hr = createEnvFn(true, 0, userDataDir.c_str(), opts, handler);
    opts->Release();
    handler->Release();

    if (FAILED(hr)) {
        m_initializing = false;
        m_lastError = L"Failed to initialize WebView2 environment.";
        m_active = false;
        return false;
    }
    return true;
}

void WebEngine::OnEnvironmentCreated(HRESULT hr, ICoreWebView2Environment* env) {
    if (!m_active || FAILED(hr) || !env || !m_webHwnd || !IsWindow(m_webHwnd)) {
        m_initializing = false;
        return;
    }
    if (m_env) m_env->Release();
    m_env = env;
    m_env->AddRef();

    auto* ctrlHandler = new CtrlCompletedHandler(this, m_generation);
    HRESULT hr2 = m_env->CreateCoreWebView2Controller(m_webHwnd, ctrlHandler);
    ctrlHandler->Release();
    if (FAILED(hr2)) {
        m_initializing = false;
    }
}

void WebEngine::OnControllerCreated(HRESULT hr, ICoreWebView2Controller* ctrl) {
    m_initializing = false;
    if (!m_active || FAILED(hr) || !ctrl) {
        if (ctrl) ctrl->Close();
        return;
    }

    if (m_controller) {
        m_controller->Close();
        m_controller->Release();
    }
    if (m_webview) {
        m_webview->Release();
        m_webview = nullptr;
    }

    m_controller = ctrl;
    m_controller->AddRef();
    m_controller->get_CoreWebView2(&m_webview);

    if (m_webview) {
        ICoreWebView2Settings* settings = nullptr;
        if (SUCCEEDED(m_webview->get_Settings(&settings)) && settings) {
            settings->put_IsScriptEnabled(TRUE);
            settings->put_AreDefaultScriptDialogsEnabled(FALSE);
            settings->put_IsStatusBarEnabled(FALSE);
            settings->put_AreDevToolsEnabled(FALSE);
            settings->put_AreDefaultContextMenusEnabled(FALSE);
            settings->put_IsZoomControlEnabled(FALSE);
            settings->put_IsBuiltInErrorPageEnabled(TRUE);
            settings->Release();
        }

        // Hide scrollbars cleanly for edge-to-edge wallpaper rendering
        m_webview->AddScriptToExecuteOnDocumentCreated(
            L"try{const s=document.createElement('style');"
            L"s.textContent='html,body{overflow:hidden!important;scrollbar-width:none!important;}::-webkit-scrollbar{display:none!important;}';"
            L"(document.head||document.documentElement).appendChild(s);}catch(e){}",
            nullptr);

        EventRegistrationToken tok{};
        auto* navHandler = new NavCompletedHandler(this);
        m_webview->add_NavigationCompleted(navHandler, &tok);
        navHandler->Release();

        UpdateBounds();
        ApplyVisibilityAndSuspendState();
        if (!m_navUri.empty()) {
            m_webview->Navigate(m_navUri.c_str());
        }
    }
}

void WebEngine::OnNavigationCompleted() {
    if (!m_active || !m_webview) return;
    // Wait ~2.5s (3 guard ticks) so WebGL/CSS animations render their first frames
    m_thumbCountdown = 3;
}

void WebEngine::OnThumbnailCaptureTimer() {
    if (!m_active || !m_webview || m_thumbCountdown <= 0 || m_paused) return;
    --m_thumbCountdown;
    if (m_thumbCountdown == 0) {
        CapturePreviewToCache();
    }
}

void WebEngine::CapturePreviewToCache() {
    if (!m_webview || m_sourceUrl.empty()) return;
    std::wstring outPath = GetCachedThumbnailPath(m_sourceUrl);
    if (outPath.empty()) return;

    IStream* stream = nullptr;
    if (FAILED(SHCreateStreamOnFileEx(outPath.c_str(),
                                      STGM_CREATE | STGM_WRITE | STGM_SHARE_DENY_WRITE,
                                      FILE_ATTRIBUTE_NORMAL, TRUE, nullptr, &stream)) ||
        !stream) {
        return;
    }

    auto* done = new PreviewDoneHandler(stream, m_onThumbReady);
    HRESULT hr = m_webview->CapturePreview(COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG, stream, done);
    done->Release();
    if (FAILED(hr)) {
        DeleteFileW(outPath.c_str());
    }
}

void WebEngine::UpdateBounds() {
    if (!m_hostHwnd || !IsWindow(m_hostHwnd)) return;
    RECT rc{};
    GetClientRect(m_hostHwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;

    if (m_webHwnd && IsWindow(m_webHwnd)) {
        SetWindowPos(m_webHwnd, nullptr, 0, 0, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    if (m_controller) {
        RECT local{0, 0, w, h};
        m_controller->put_Bounds(local);
        m_controller->NotifyParentWindowPositionChanged();
    }
}

void WebEngine::ApplyVisibilityAndSuspendState() {
    if (!m_controller || !m_webview) return;

    ICoreWebView2_8* wv8 = nullptr;
    if (SUCCEEDED(m_webview->QueryInterface(IID_ICoreWebView2_8, reinterpret_cast<void**>(&wv8))) && wv8) {
        wv8->put_IsMuted(m_paused ? TRUE : FALSE);
        wv8->Release();
    }

    ICoreWebView2_3* wv3 = nullptr;
    bool hasWv3 = SUCCEEDED(m_webview->QueryInterface(IID_ICoreWebView2_3, reinterpret_cast<void**>(&wv3))) && wv3;

    if (m_paused) {
        m_controller->put_IsVisible(FALSE);
        if (hasWv3) {
            auto* sh = new NoopSuspendHandler();
            wv3->TrySuspend(sh);
            sh->Release();
        }
    } else {
        if (hasWv3) {
            wv3->Resume();
        }
        m_controller->put_IsVisible(TRUE);
        UpdateBounds();
    }

    if (wv3) wv3->Release();
}

void WebEngine::Play() {
    if (!m_active) return;
    m_paused = false;
    if (m_hostHwnd && IsWindow(m_hostHwnd)) {
        ShowWindow(m_hostHwnd, SW_SHOWNOACTIVATE);
    }
    ApplyVisibilityAndSuspendState();
}

void WebEngine::Pause() {
    if (!m_active) return;
    m_paused = true;
    ApplyVisibilityAndSuspendState();
}

void WebEngine::Unload() {
    ++m_generation;
    m_active = false;
    m_paused = false;
    m_initializing = false;
    m_thumbCountdown = 0;
    m_sourceUrl.clear();
    m_navUri.clear();

    if (m_webview) {
        m_webview->Release();
        m_webview = nullptr;
    }
    if (m_controller) {
        m_controller->Close();
        m_controller->Release();
        m_controller = nullptr;
    }
    if (m_env) {
        m_env->Release();
        m_env = nullptr;
    }
    DestroyWebChildWindow();
    if (m_ebDll) {
        FreeLibrary(m_ebDll);
        m_ebDll = nullptr;
    }
    if (m_hostHwnd && IsWindow(m_hostHwnd)) {
        ShowWindow(m_hostHwnd, SW_HIDE);
    }
}
