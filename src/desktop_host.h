#pragma once

#include <windows.h>

#include <string>
#include <vector>

struct MonitorDesc {
    int index = 1;       // 1-based index
    RECT rect{};
    RECT workRect{};
    bool isPrimary = false;
    std::wstring label;  // e.g. "Monitor 1 (1920x1080)"
};

class DesktopHost {
public:
    DesktopHost() = default;
    ~DesktopHost();

    DesktopHost(const DesktopHost&) = delete;
    DesktopHost& operator=(const DesktopHost&) = delete;

    bool CreateAndAttach(HINSTANCE hInstance);
    bool Reattach();
    bool EnsureAttached();
    void UpdateBounds();
    void Destroy();

    void SetDisplayMode(int mode);  // 0 = Primary, -1 = Span All, 1..N = Monitor index
    int GetDisplayMode() const { return m_displayMode; }

    static bool IsDesktopShellReady();
    static std::vector<MonitorDesc> EnumerateMonitors();

    HWND GetHwnd() const { return m_hwnd; }
    RECT GetMonitorRect() const { return m_monitorRect; }
    RECT GetActiveWorkRect() const { return m_workRect; }
    bool IsRaisedDesktop() const { return m_raisedDesktop; }

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    RECT ResolveTargetRect(RECT* outWorkRect = nullptr) const;
    bool AttachToDesktop();
    void RefreshDesktopShell();

    HINSTANCE m_hInstance = nullptr;
    HWND m_hwnd = nullptr;
    HWND m_parentHwnd = nullptr;
    HWND m_defViewHwnd = nullptr;
    HWND m_workerWHwnd = nullptr;
    RECT m_monitorRect{};
    RECT m_workRect{};
    int m_displayMode = 0;
    bool m_raisedDesktop = false;
    bool m_classRegistered = false;
};

