#pragma once

#include <windows.h>

#include <functional>
#include <string>

struct ICoreWebView2;
struct ICoreWebView2Controller;
struct ICoreWebView2Environment;

class WebEngine {
public:
    WebEngine() = default;
    ~WebEngine();

    WebEngine(const WebEngine&) = delete;
    WebEngine& operator=(const WebEngine&) = delete;

    // Returns true for http://, https://, file://, or local .html/.htm files
    static bool IsWebSource(const std::wstring& pathOrUrl);

    // Deterministic thumbnail cache path under %LOCALAPPDATA%\ZeroWall\WebThumbs\wt_<hash>.png
    static std::wstring GetCachedThumbnailPath(const std::wstring& sourceUrl);

    // Friendly compact display title (e.g. "louie.co.nz/25th_hour")
    static std::wstring FormatDisplayTitle(const std::wstring& sourceUrl);

    void SetHostHwnd(HWND hostHwnd);
    void SetMaxFps(int maxFps);
    void SetInteractive(bool interactive);
    bool IsInteractive() const { return m_interactive; }
    void SetThumbnailReadyCallback(std::function<void()> cb);

    bool LoadUrl(const std::wstring& sourceUrl);
    void Unload();

    void Play();
    void Pause();
    void UpdateBounds();
    void OnMaintenanceTick();

    bool IsActive() const { return m_active; }
    bool IsReady() const { return m_webview != nullptr && m_controller != nullptr; }
    bool IsPaused() const { return m_paused; }
    bool IsHibernated() const { return m_hibernated; }
    const std::wstring& GetCurrentSource() const { return m_sourceUrl; }
    const std::wstring& GetLastError() const { return m_lastError; }

    // Internal COM & Raw Input callbacks
    void OnEnvironmentCreated(int gen, HRESULT hr, ICoreWebView2Environment* env);
    void OnControllerCreated(int gen, HRESULT hr, ICoreWebView2Controller* ctrl);
    void OnNavigationCompleted();
    void OnRawMouseInput(HRAWINPUT hRawInput);

private:
    static std::wstring FindEmbeddedWebViewDll();
    static std::wstring ExtractYouTubeVideoId(const std::wstring& url);
    static std::wstring NormalizeNavigationUri(const std::wstring& sourceUrl);
    static std::wstring GetWebDataDirectory();
    static std::wstring GetWebHostDirectory();
    static std::wstring GetWebThumbsDirectory();
    static bool EnsureYouTubeHostPage();

    void ApplyVisibilityAndSuspendState();
    void ApplyLowMemoryTarget();
    void ApplyFpsLimitScript();
    void CapturePreviewToCache();
    void TrimProcessTree(bool enableEcoQos);
    void Hibernate();
    bool StartWebViewRuntime();
    bool EnsureWebChildWindow();
    void DestroyWebChildWindow();
    void SyncRawInputState();
    void DestroyRawInputWindow();
    void DispatchWebMouseEvent(const wchar_t* type, double cssX, double cssY,
                               const wchar_t* button, int buttons, int clickCount,
                               double wheelDeltaY = 0.0);
    double GetHostDpiScale() const;

    HWND m_hostHwnd = nullptr;
    HWND m_webHwnd = nullptr;
    HWND m_inputHwnd = nullptr;
    bool m_webClassRegistered = false;
    bool m_inputClassRegistered = false;
    bool m_rawInputRegistered = false;
    HMODULE m_ebDll = nullptr;
    ICoreWebView2Environment* m_env = nullptr;
    ICoreWebView2Controller* m_controller = nullptr;
    ICoreWebView2* m_webview = nullptr;
    DWORD m_browserPid = 0;

    std::wstring m_sourceUrl;
    std::wstring m_navUri;
    std::wstring m_lastError;
    std::function<void()> m_onThumbReady;

    bool m_active = false;
    bool m_paused = false;
    bool m_hibernated = false;
    bool m_initializing = false;
    bool m_interactive = true;
    bool m_leftBtnDown = false;
    int m_lastMouseX = -1;
    int m_lastMouseY = -1;
    ULONGLONG m_lastMoveForwardTick = 0;
    int m_maxFps = 24;
    int m_thumbCountdown = 0;
    int m_thumbRetries = 2;
    int m_warmupTrimCountdown = 0;
    int m_secondTrimCountdown = 0;
    ULONGLONG m_pausedSinceTick = 0;
    ULONGLONG m_lastTrimTick = 0;
    int m_generation = 0;
};
