#pragma once

#include <windows.h>

#include <functional>
#include <string>
#include <vector>

#include "config.h"
#include "desktop_host.h"
#include "desktop_pods.h"

struct StudioUiCallbacks {
    std::function<const AppConfig&()> getConfig;
    std::function<bool()> isManualPaused;
    std::function<bool()> hasVideo;
    std::function<void(const std::wstring&)> selectVideo;
    std::function<void(const std::vector<std::wstring>&)> addVideos;
    std::function<void(const std::wstring&)> removeLibraryVideo;
    std::function<void()> openVideoPicker;
    std::function<void()> openWebUrlPicker;
    std::function<void()> togglePause;
    std::function<void(int)> setMaxFps;
    std::function<void(int)> setScaleMode;
    std::function<void(int)> setRenderHeight;
    std::function<void(int)> setDisplayMode;
    std::function<void(int)> setLanguage;
    std::function<void(bool)> setPauseOnFullscreen;
    std::function<void(bool)> setPauseOnBattery;
    std::function<void(bool)> setWebInteractive;
    std::function<void(bool)> setAutoStart;
    std::function<void()> restoreAllVault;

    std::function<DesktopPodsManager*()> getPods;
    std::function<void()> onClosed;
};

class StudioUI {
public:
    StudioUI() = default;
    ~StudioUI();

    StudioUI(const StudioUI&) = delete;
    StudioUI& operator=(const StudioUI&) = delete;

    void Configure(HINSTANCE hInstance, const StudioUiCallbacks& callbacks);
    void Show();
    void Close();
    bool IsOpen() const;
    HWND GetHwnd() const { return m_hwnd; }
    void Refresh();
    void InvalidateWebThumbnails();

    static bool PromptWebUrl(HINSTANCE hInstance, HWND ownerHwnd, std::wstring& outUrl);

private:
    enum class DropdownId : int {
        None = 0,
        AddWallpaper,
        WidgetPosition,
        WidgetScale,
        PodScale,
        FpsLimit,
        Resolution,
        VideoScale,
        DisplayTarget,
        Language,
    };

    enum class HitAction : int {
        None = 0,
        SelectTab,
        AddVideo,
        TogglePause,
        SelectVideo,
        RemoveVideo,
        OpenDropdown,
        PickDropdownItem,
        TogglePods,
        SetPodStyle,
        NewPod,
        ResetPodPos,
        ToggleMoveDesktop,
        ToggleLockPos,
        ToggleHideNative,
        RestoreVault,
        ToggleWidget,
        SetWidgetModel,
        ToggleAutoStart,
        TogglePauseFs,
        TogglePauseBat,
        ToggleWebInteractive,
    };

    struct HitRegion {
        RECT rect{};
        HitAction action = HitAction::None;
        int param = 0;
        std::wstring strParam;
    };

    struct DropdownItem {
        std::wstring label;
        int value = 0;
        bool selected = false;
    };

    struct ThumbEntry {
        std::wstring path;
        void* bmp = nullptr;  // Gdiplus::Bitmap*
        bool attempted = false;
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    void Render();
    void EnsureBackBuffer(int w, int h);
    void ReleaseBackBuffer();
    void ClearThumbnails();
    void* GetOrLoadThumbnail(const std::wstring& path);
    void ExecuteHit(const HitRegion& hit);
    std::vector<DropdownItem> BuildDropdownItems(DropdownId id) const;
    void ApplyDropdownSelection(DropdownId id, int value);

    int S(int px) const;
    float DpiScale() const;

    HINSTANCE m_hInstance = nullptr;
    StudioUiCallbacks m_cb;
    HWND m_hwnd = nullptr;
    bool m_classRegistered = false;
    ULONG_PTR m_gdiplusToken = 0;

    int m_activeTab = 0;  // 0 = Wallpaper, 1 = Pod, 2 = Widget, 3 = Settings
    int m_scrollY = 0;
    int m_maxScrollY = 0;
    int m_hoverIdx = -1;
    int m_hoverCardIdx = -1;
    POINT m_mousePt{-1, -1};
    bool m_mouseTracking = false;

    DropdownId m_openDropdown = DropdownId::None;
    RECT m_dropdownAnchor{};
    RECT m_dropdownPopupRect{};

    std::vector<HitRegion> m_hits;
    std::vector<RECT> m_cardRects;
    std::vector<ThumbEntry> m_thumbs;

    HDC m_backDc = nullptr;
    HBITMAP m_backDib = nullptr;
    HGDIOBJ m_backOldBmp = nullptr;
    int m_backW = 0;
    int m_backH = 0;
};
