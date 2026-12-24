#include "media_controller.h"

#include <algorithm>
#include <cstring>

namespace {

// ── AIMP Official Remote IPC Constants (AIMP 2/3/4/5) ──
constexpr wchar_t kAimpRemoteName[] = L"AIMP2_RemoteInfo";
constexpr UINT kWmAimpCommand = WM_USER + 0x75;
constexpr UINT kWmAimpProperty = WM_USER + 0x77;
constexpr WPARAM kAimpPropPosition = 0x20;
constexpr WPARAM kAimpPropDuration = 0x30;
constexpr WPARAM kAimpPropState = 0x40; // 0=Stopped, 1=Paused, 2=Playing
constexpr UINT kAimpCmdPlayPause = 14;
constexpr UINT kAimpCmdNext = 17;
constexpr UINT kAimpCmdPrev = 18;

// ── WinRT SMTC Minimal COM ABI (Verified against Windows 11 Windows.Media.winmd) ──
using HSTRING = void*;
struct HSTRING_HEADER {
    union {
        void* Reserved1;
        char Reserved2[24];
    } Reserved;
};

using RoInitializeFn = HRESULT(WINAPI*)(int initType);
using RoUninitializeFn = void(WINAPI*)();
using RoGetActivationFactoryFn = HRESULT(WINAPI*)(HSTRING activatableClassId,
                                                  REFIID iid, void** factory);
using WindowsCreateStringReferenceFn = HRESULT(WINAPI*)(
    PCWSTR sourceString, UINT32 length, HSTRING_HEADER* hstringHeader,
    HSTRING* string);
using WindowsGetStringRawBufferFn = PCWSTR(WINAPI*)(HSTRING string,
                                                    UINT32* length);
using WindowsDeleteStringFn = HRESULT(WINAPI*)(HSTRING string);

struct CombaseApi {
    RoInitializeFn roInit = nullptr;
    RoUninitializeFn roUninit = nullptr;
    RoGetActivationFactoryFn roGetActivationFactory = nullptr;
    WindowsCreateStringReferenceFn createStringRef = nullptr;
    WindowsGetStringRawBufferFn getStringRaw = nullptr;
    WindowsDeleteStringFn deleteString = nullptr;
};

constexpr GUID kIidManagerStatics = {
    0x2050c4ee, 0x11a0, 0x57de, {0xae, 0xd7, 0xc9, 0x7c, 0x70, 0x33, 0x82, 0x45}};
constexpr GUID kIidAsyncInfo = {
    0x00000036, 0x0000, 0x0000, {0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};

struct IInspectableRaw : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetIids(ULONG*, IID**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetRuntimeClassName(HSTRING*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetTrustLevel(int*) = 0;
};

struct IAsyncInfoRaw : public IInspectableRaw {
    virtual HRESULT STDMETHODCALLTYPE get_Id(UINT32* id) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Status(int* status) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_ErrorCode(HRESULT* err) = 0;
    virtual HRESULT STDMETHODCALLTYPE Cancel() = 0;
    virtual HRESULT STDMETHODCALLTYPE Close() = 0;
};

template <typename TResult>
struct IAsyncOpRaw : public IInspectableRaw {
    virtual HRESULT STDMETHODCALLTYPE put_Completed(void* handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Completed(void** handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetResults(TResult* result) = 0;
};

template <typename TItem>
struct IVectorViewRaw : public IInspectableRaw {
    virtual HRESULT STDMETHODCALLTYPE GetAt(UINT32 index, TItem* item) = 0; // [6]
    virtual HRESULT STDMETHODCALLTYPE get_Size(UINT32* size) = 0;           // [7]
};

struct ISmtcMediaPropsRaw : public IInspectableRaw {
    virtual HRESULT STDMETHODCALLTYPE get_Title(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Subtitle(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AlbumArtist(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Artist(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AlbumTitle(HSTRING* value) = 0;
};

struct ISmtcPlaybackInfoRaw : public IInspectableRaw {
    virtual HRESULT STDMETHODCALLTYPE get_Controls(void** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_PlaybackStatus(int* value) = 0; // 4=Playing, 5=Paused
};

struct ISmtcTimelineRaw : public IInspectableRaw {
    virtual HRESULT STDMETHODCALLTYPE get_StartTime(int64_t* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_EndTime(int64_t* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_MinSeekTime(int64_t* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_MaxSeekTime(int64_t* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Position(int64_t* value) = 0;
};

struct ISmtcSessionRaw : public IInspectableRaw {
    virtual HRESULT STDMETHODCALLTYPE get_SourceAppUserModelId(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryGetMediaPropertiesAsync(IAsyncOpRaw<ISmtcMediaPropsRaw*>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetTimelineProperties(ISmtcTimelineRaw** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPlaybackInfo(ISmtcPlaybackInfoRaw** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryPlayAsync(IAsyncOpRaw<unsigned char>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryPauseAsync(IAsyncOpRaw<unsigned char>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryStopAsync(IAsyncOpRaw<unsigned char>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryRecordAsync(IAsyncOpRaw<unsigned char>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryFastForwardAsync(IAsyncOpRaw<unsigned char>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryRewindAsync(IAsyncOpRaw<unsigned char>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE TrySkipNextAsync(IAsyncOpRaw<unsigned char>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE TrySkipPreviousAsync(IAsyncOpRaw<unsigned char>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryChangeChannelUpAsync(IAsyncOpRaw<unsigned char>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryChangeChannelDownAsync(IAsyncOpRaw<unsigned char>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryTogglePlayPauseAsync(IAsyncOpRaw<unsigned char>** op) = 0;
};

struct ISmtcManagerRaw : public IInspectableRaw {
    virtual HRESULT STDMETHODCALLTYPE GetCurrentSession(ISmtcSessionRaw** session) = 0;               // [6]
    virtual HRESULT STDMETHODCALLTYPE GetSessions(IVectorViewRaw<ISmtcSessionRaw*>** sessions) = 0;   // [7]
};

struct ISmtcManagerStaticsRaw : public IInspectableRaw {
    virtual HRESULT STDMETHODCALLTYPE RequestAsync(IAsyncOpRaw<ISmtcManagerRaw*>** op) = 0;
};

template <typename TResult>
bool WaitAsyncMta(IAsyncOpRaw<TResult>* op, TResult& outResult, DWORD maxWaitMs = 250) {
    if (!op)
        return false;
    IAsyncInfoRaw* info = nullptr;
    if (FAILED(op->QueryInterface(kIidAsyncInfo, reinterpret_cast<void**>(&info))) || !info) {
        return false;
    }
    int status = 0;
    const ULONGLONG deadline = GetTickCount64() + maxWaitMs;
    while (SUCCEEDED(info->get_Status(&status)) && status == 0) {
        if (GetTickCount64() >= deadline)
            break;
        Sleep(3);
    }
    bool ok = false;
    if (status == 1) {
        ok = SUCCEEDED(op->GetResults(&outResult));
    }
    info->Close();
    info->Release();
    return ok;
}

std::wstring ConsumeHString(const CombaseApi& api, HSTRING hs) {
    if (!hs || !api.getStringRaw)
        return L"";
    UINT32 len = 0;
    PCWSTR raw = api.getStringRaw(hs, &len);
    std::wstring res = (raw && len > 0) ? std::wstring(raw, len) : L"";
    if (api.deleteString)
        api.deleteString(hs);
    return res;
}

std::wstring CleanSourceAppName(const std::wstring& aumid) {
    if (aumid.empty())
        return L"";
    std::wstring s = aumid;
    size_t bang = s.find(L'!');
    if (bang != std::wstring::npos)
        s = s.substr(0, bang);
    size_t slash = s.find_last_of(L"\\/");
    if (slash != std::wstring::npos)
        s = s.substr(slash + 1);
    if (s.size() > 4 && _wcsicmp(s.c_str() + s.size() - 4, L".exe") == 0)
        s.resize(s.size() - 4);
    if (s.find(L"Spotify") != std::wstring::npos)
        return L"Spotify";
    if (_wcsicmp(s.c_str(), L"chrome") == 0)
        return L"Chrome";
    if (_wcsicmp(s.c_str(), L"msedge") == 0)
        return L"Edge";
    if (_wcsicmp(s.c_str(), L"firefox") == 0)
        return L"Firefox";
    if (s.find(L"AIMP") != std::wstring::npos || _wcsicmp(s.c_str(), L"aimp") == 0)
        return L"AIMP";
    if (s.find(L"ZuneMusic") != std::wstring::npos)
        return L"Media Player";
    return s;
}

ISmtcSessionRaw* PickBestSmtcSession(ISmtcManagerRaw* mgr) {
    if (!mgr)
        return nullptr;

    ISmtcSessionRaw* bestPlaying = nullptr;
    ISmtcSessionRaw* firstValid = nullptr;

    IVectorViewRaw<ISmtcSessionRaw*>* list = nullptr;
    if (SUCCEEDED(mgr->GetSessions(&list)) && list) {
        UINT32 count = 0;
        if (SUCCEEDED(list->get_Size(&count))) {
            for (UINT32 i = 0; i < count && i < 16; ++i) {
                ISmtcSessionRaw* s = nullptr;
                if (SUCCEEDED(list->GetAt(i, &s)) && s) {
                    bool playing = false;
                    ISmtcPlaybackInfoRaw* pb = nullptr;
                    if (SUCCEEDED(s->GetPlaybackInfo(&pb)) && pb) {
                        int st = 0;
                        if (SUCCEEDED(pb->get_PlaybackStatus(&st))) {
                            playing = (st == 4);
                        }
                        pb->Release();
                    }
                    if (playing && !bestPlaying) {
                        bestPlaying = s; // Keep ref
                    } else if (!firstValid) {
                        firstValid = s; // Keep ref
                    } else {
                        s->Release();
                    }
                }
            }
        }
        list->Release();
    }

    if (bestPlaying) {
        if (firstValid)
            firstValid->Release();
        return bestPlaying;
    }

    ISmtcSessionRaw* cur = nullptr;
    if (SUCCEEDED(mgr->GetCurrentSession(&cur)) && cur) {
        if (firstValid)
            firstValid->Release();
        return cur;
    }
    return firstValid;
}

} // namespace

MediaController::~MediaController() { Shutdown(); }

void MediaController::Shutdown() { SetMonitoringEnabled(false); }

void MediaController::SetMonitoringEnabled(bool enabled) {
    bool cur = m_monitoring.load(std::memory_order_relaxed);
    if (enabled == cur)
        return;

    if (enabled) {
        m_stopReq.store(false, std::memory_order_relaxed);
        m_monitoring.store(true, std::memory_order_relaxed);
        m_smtcThread = std::thread(&MediaController::SmtcWorkerLoop, this);
    } else {
        m_stopReq.store(true, std::memory_order_relaxed);
        if (m_smtcThread.joinable()) {
            m_smtcThread.join();
        }
        m_monitoring.store(false, std::memory_order_relaxed);
        std::lock_guard<std::mutex> lock(m_smtcMutex);
        m_smtcSnap = {};
        m_lastMerged = {};
    }
}

bool MediaController::QueryAimp(MediaSnapshot& outSnap) {
    HWND aimpHwnd = FindWindowW(kAimpRemoteName, kAimpRemoteName);
    if (!aimpHwnd || !IsWindow(aimpHwnd))
        return false;

    DWORD_PTR stateRes = 0;
    if (!SendMessageTimeoutW(aimpHwnd, kWmAimpProperty, kAimpPropState, 0,
                             SMTO_ABORTIFHUNG, 40, &stateRes)) {
        return false;
    }
    const int playerState = static_cast<int>(stateRes); // 0=Stopped, 1=Paused, 2=Playing

    HANDLE hMap = OpenFileMappingW(FILE_MAP_READ, FALSE, kAimpRemoteName);
    if (!hMap)
        return false;

    const BYTE* view = static_cast<const BYTE*>(
        MapViewOfFile(hMap, FILE_MAP_READ, 0, 0, 4096));
    if (!view) {
        CloseHandle(hMap);
        return false;
    }

    // Verified x64 AIMP2_RemoteInfo header layout:
    // int32[0]=headerBytes (88), [1]=Active, [4]=DurationMs,
    // [10]=AlbumLen, [11]=ArtistLen, [12]=DateLen, [13]=FileNameLen, [14]=GenreLen, [15]=TitleLen
    int32_t hdr[16]{};
    std::memcpy(hdr, view, sizeof(hdr));
    const int headerOff = hdr[0];
    const bool active = (hdr[1] != 0);

    std::wstring artist, title, fileName;
    if (active && headerOff >= 64 && headerOff <= 256) {
        const uint32_t albLen = static_cast<uint32_t>(std::max(0, hdr[10]));
        const uint32_t artLen = static_cast<uint32_t>(std::max(0, hdr[11]));
        const uint32_t dateLen = static_cast<uint32_t>(std::max(0, hdr[12]));
        const uint32_t fnLen = static_cast<uint32_t>(std::max(0, hdr[13]));
        const uint32_t genLen = static_cast<uint32_t>(std::max(0, hdr[14]));
        const uint32_t titLen = static_cast<uint32_t>(std::max(0, hdr[15]));

        const uint64_t totalWchars = static_cast<uint64_t>(albLen) + artLen +
                                     dateLen + fnLen + genLen + titLen;
        if (static_cast<uint64_t>(headerOff) + totalWchars * 2ULL <= 4096ULL) {
            const wchar_t* cur = reinterpret_cast<const wchar_t*>(view + headerOff);
            cur += albLen;
            if (artLen > 0)
                artist.assign(cur, artLen);
            cur += artLen;
            cur += dateLen;
            if (fnLen > 0)
                fileName.assign(cur, fnLen);
            cur += fnLen;
            cur += genLen;
            if (titLen > 0)
                title.assign(cur, titLen);
        }
    }

    UnmapViewOfFile(view);
    CloseHandle(hMap);

    // Fallback to filename stem if ID3 title is empty
    if (title.empty() && !fileName.empty()) {
        size_t sl = fileName.find_last_of(L"\\/");
        std::wstring stem = (sl != std::wstring::npos) ? fileName.substr(sl + 1) : fileName;
        size_t dot = stem.find_last_of(L'.');
        if (dot != std::wstring::npos && dot > 0)
            stem.resize(dot);
        title = stem;
    }

    if (title.empty() && playerState == 0)
        return false;

    DWORD_PTR posMs = 0, durMs = 0;
    SendMessageTimeoutW(aimpHwnd, kWmAimpProperty, kAimpPropPosition, 0,
                        SMTO_ABORTIFHUNG, 30, &posMs);
    SendMessageTimeoutW(aimpHwnd, kWmAimpProperty, kAimpPropDuration, 0,
                        SMTO_ABORTIFHUNG, 30, &durMs);

    outSnap.hasSession = true;
    outSnap.isPlaying = (playerState == 2);
    outSnap.backend = MediaBackend::Aimp;
    outSnap.title = std::move(title);
    outSnap.artist = std::move(artist);
    outSnap.sourceApp = L"AIMP";
    outSnap.durationSec = static_cast<int64_t>(durMs > 0 ? durMs : std::max(0, hdr[4])) / 1000LL;
    outSnap.positionSec = std::clamp(static_cast<int64_t>(posMs) / 1000LL, 0LL,
                                     std::max<int64_t>(0, outSnap.durationSec));
    return true;
}

bool MediaController::SendAimpCommand(UINT cmdId) {
    HWND aimpHwnd = FindWindowW(kAimpRemoteName, kAimpRemoteName);
    if (!aimpHwnd || !IsWindow(aimpHwnd))
        return false;
    return PostMessageW(aimpHwnd, kWmAimpCommand, static_cast<WPARAM>(cmdId), 0) != FALSE;
}

void MediaController::SmtcWorkerLoop() {
    HMODULE combase = LoadLibraryW(L"combase.dll");
    if (!combase)
        return;

    CombaseApi api{};
    api.roInit = reinterpret_cast<RoInitializeFn>(GetProcAddress(combase, "RoInitialize"));
    api.roUninit = reinterpret_cast<RoUninitializeFn>(GetProcAddress(combase, "RoUninitialize"));
    api.roGetActivationFactory = reinterpret_cast<RoGetActivationFactoryFn>(
        GetProcAddress(combase, "RoGetActivationFactory"));
    api.createStringRef = reinterpret_cast<WindowsCreateStringReferenceFn>(
        GetProcAddress(combase, "WindowsCreateStringReference"));
    api.getStringRaw = reinterpret_cast<WindowsGetStringRawBufferFn>(
        GetProcAddress(combase, "WindowsGetStringRawBuffer"));
    api.deleteString = reinterpret_cast<WindowsDeleteStringFn>(
        GetProcAddress(combase, "WindowsDeleteString"));

    if (!api.roInit || !api.roGetActivationFactory || !api.createStringRef ||
        !api.getStringRaw || !api.deleteString) {
        FreeLibrary(combase);
        return;
    }

    // RO_INIT_MULTITHREADED = 1 -> WinRT async ops NEVER deadlock on STA!
    HRESULT roHr = api.roInit(1);
    const bool needRoUninit = SUCCEEDED(roHr);

    ISmtcManagerRaw* mgr = nullptr;
    constexpr wchar_t kClassName[] =
        L"Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager";

    ULONGLONG lastPollTick = 0;

    while (!m_stopReq.load(std::memory_order_relaxed)) {
        if (!mgr) {
            HSTRING_HEADER header{};
            HSTRING classId = nullptr;
            if (SUCCEEDED(api.createStringRef(kClassName,
                                              static_cast<UINT32>(wcslen(kClassName)),
                                              &header, &classId))) {
                ISmtcManagerStaticsRaw* statics = nullptr;
                if (SUCCEEDED(api.roGetActivationFactory(
                        classId, kIidManagerStatics,
                        reinterpret_cast<void**>(&statics))) &&
                    statics) {
                    IAsyncOpRaw<ISmtcManagerRaw*>* op = nullptr;
                    if (SUCCEEDED(statics->RequestAsync(&op)) && op) {
                        WaitAsyncMta(op, mgr, 400);
                        op->Release();
                    }
                    statics->Release();
                }
            }
        }

        // Dispatch any queued transport command immediately
        int cmdInt = m_pendingSmtcCmd.exchange(0, std::memory_order_acq_rel);
        if (cmdInt != 0 && mgr) {
            ISmtcSessionRaw* session = PickBestSmtcSession(mgr);
            if (session) {
                IAsyncOpRaw<unsigned char>* op = nullptr;
                if (cmdInt == static_cast<int>(PendingCmd::PlayPause))
                    session->TryTogglePlayPauseAsync(&op);
                else if (cmdInt == static_cast<int>(PendingCmd::Next))
                    session->TrySkipNextAsync(&op);
                else if (cmdInt == static_cast<int>(PendingCmd::Prev))
                    session->TrySkipPreviousAsync(&op);
                if (op) {
                    unsigned char ok = 0;
                    WaitAsyncMta(op, ok, 120);
                    op->Release();
                }
                session->Release();
                lastPollTick = 0; // Trigger immediate metadata refresh
            }
        }

        const ULONGLONG now = GetTickCount64();
        if (mgr && (lastPollTick == 0 || (now - lastPollTick) >= 750ULL)) {
            lastPollTick = now;
            MediaSnapshot snap{};
            ISmtcSessionRaw* session = PickBestSmtcSession(mgr);
            if (session) {
                snap.hasSession = true;
                snap.backend = MediaBackend::Smtc;

                HSTRING appId = nullptr;
                if (SUCCEEDED(session->get_SourceAppUserModelId(&appId))) {
                    snap.sourceApp = CleanSourceAppName(ConsumeHString(api, appId));
                }

                ISmtcPlaybackInfoRaw* pinfo = nullptr;
                if (SUCCEEDED(session->GetPlaybackInfo(&pinfo)) && pinfo) {
                    int pbStatus = 0;
                    if (SUCCEEDED(pinfo->get_PlaybackStatus(&pbStatus))) {
                        snap.isPlaying = (pbStatus == 4);
                    }
                    pinfo->Release();
                }

                ISmtcTimelineRaw* tl = nullptr;
                if (SUCCEEDED(session->GetTimelineProperties(&tl)) && tl) {
                    int64_t startT = 0, endT = 0, posT = 0;
                    tl->get_StartTime(&startT);
                    tl->get_EndTime(&endT);
                    tl->get_Position(&posT);
                    constexpr int64_t kTicksPerSec = 10000000LL;
                    if (endT > startT) {
                        snap.durationSec = (endT - startT) / kTicksPerSec;
                        snap.positionSec = std::clamp((posT - startT) / kTicksPerSec, 0LL,
                                                      snap.durationSec);
                    }
                    tl->Release();
                }

                IAsyncOpRaw<ISmtcMediaPropsRaw*>* propsOp = nullptr;
                if (SUCCEEDED(session->TryGetMediaPropertiesAsync(&propsOp)) && propsOp) {
                    ISmtcMediaPropsRaw* props = nullptr;
                    if (WaitAsyncMta(propsOp, props, 180) && props) {
                        HSTRING hTitle = nullptr, hArtist = nullptr;
                        if (SUCCEEDED(props->get_Title(&hTitle)))
                            snap.title = ConsumeHString(api, hTitle);
                        if (SUCCEEDED(props->get_Artist(&hArtist)))
                            snap.artist = ConsumeHString(api, hArtist);
                        props->Release();
                    }
                    propsOp->Release();
                }
                session->Release();
            }

            std::lock_guard<std::mutex> lock(m_smtcMutex);
            m_smtcSnap = std::move(snap);
        }

        Sleep(60);
    }

    if (mgr)
        mgr->Release();
    if (needRoUninit && api.roUninit)
        api.roUninit();
    FreeLibrary(combase);
}

bool MediaController::Refresh(MediaSnapshot& outSnap, bool force) {
    const ULONGLONG now = GetTickCount64();
    if (!force && m_lastRefreshTick != 0 && (now - m_lastRefreshTick) < 350ULL) {
        outSnap = m_lastMerged;
        return m_lastMerged.hasSession;
    }
    m_lastRefreshTick = now;

    MediaSnapshot aimpSnap{};
    const bool hasAimp = QueryAimp(aimpSnap);

    MediaSnapshot smtcSnap{};
    {
        std::lock_guard<std::mutex> lock(m_smtcMutex);
        smtcSnap = m_smtcSnap;
    }
    const bool hasSmtc = smtcSnap.hasSession && !smtcSnap.title.empty();

    // Smart source priority: Playing always wins; otherwise prefer active session!
    if (hasAimp && aimpSnap.isPlaying) {
        m_lastMerged = std::move(aimpSnap);
    } else if (hasSmtc && smtcSnap.isPlaying) {
        m_lastMerged = std::move(smtcSnap);
    } else if (hasAimp && !aimpSnap.title.empty()) {
        m_lastMerged = std::move(aimpSnap);
    } else if (hasSmtc) {
        m_lastMerged = std::move(smtcSnap);
    } else {
        m_lastMerged = {};
    }

    outSnap = m_lastMerged;
    return m_lastMerged.hasSession;
}

void MediaController::SendMediaVirtualKey(WORD vk) {
    INPUT inputs[2]{};
    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = vk;
    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = vk;
    inputs[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, inputs, sizeof(INPUT));
}

void MediaController::TogglePlayPause() {
    m_lastRefreshTick = 0;
    if (m_lastMerged.backend == MediaBackend::Aimp && SendAimpCommand(kAimpCmdPlayPause)) {
        return;
    }
    if (m_lastMerged.backend == MediaBackend::Smtc && m_monitoring.load(std::memory_order_relaxed)) {
        m_pendingSmtcCmd.store(static_cast<int>(PendingCmd::PlayPause), std::memory_order_release);
        return;
    }
    if (SendAimpCommand(kAimpCmdPlayPause))
        return;
    SendMediaVirtualKey(VK_MEDIA_PLAY_PAUSE);
}

void MediaController::NextTrack() {
    m_lastRefreshTick = 0;
    if (m_lastMerged.backend == MediaBackend::Aimp && SendAimpCommand(kAimpCmdNext)) {
        return;
    }
    if (m_lastMerged.backend == MediaBackend::Smtc && m_monitoring.load(std::memory_order_relaxed)) {
        m_pendingSmtcCmd.store(static_cast<int>(PendingCmd::Next), std::memory_order_release);
        return;
    }
    if (SendAimpCommand(kAimpCmdNext))
        return;
    SendMediaVirtualKey(VK_MEDIA_NEXT_TRACK);
}

void MediaController::PreviousTrack() {
    m_lastRefreshTick = 0;
    if (m_lastMerged.backend == MediaBackend::Aimp && SendAimpCommand(kAimpCmdPrev)) {
        return;
    }
    if (m_lastMerged.backend == MediaBackend::Smtc && m_monitoring.load(std::memory_order_relaxed)) {
        m_pendingSmtcCmd.store(static_cast<int>(PendingCmd::Prev), std::memory_order_release);
        return;
    }
    if (SendAimpCommand(kAimpCmdPrev))
        return;
    SendMediaVirtualKey(VK_MEDIA_PREV_TRACK);
}
