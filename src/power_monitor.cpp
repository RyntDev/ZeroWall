#include "power_monitor.h"

#include <dwmapi.h>

#include <algorithm>
#include <cwchar>
#include <iterator>

namespace {

bool IsIgnoredShellClass(const wchar_t* cls) {
    static const wchar_t* kIgnored[] = {
        L"Progman",
        L"WorkerW",
        L"Shell_TrayWnd",
        L"Shell_SecondaryTrayWnd",
        L"NotifyIconOverflowWindow",
        L"TopLevelWindowForOverflowXamlIsland",
        L"Shell_InputSwitchTopLevelWindow",
        L"Windows.UI.Core.CoreWindow",
        L"ForegroundStaging",
        L"ApplicationManager_DesktopShellWindow",
        L"EdgeUiInputTopWndClass",
        L"NativeHWNDHost",
        L"ZeroWall_WallpaperHost",
        L"ZeroWall_TrayController",
        L"ZeroWall_PodWindow",
        L"ZeroWall_PodClock",
        L"ZeroWall_PodPanel",
        L"ZeroWall_NamePrompt",
    };
    for (const wchar_t* name : kIgnored) {
        if (wcscmp(cls, name) == 0) {
            return true;
        }
    }
    return false;
}

struct OcclusionCtx {
    HWND ignoreHwnd = nullptr;
    RECT monitorRect{};
    RECT workRect{};
    bool occluded = false;
};

BOOL CALLBACK EnumOcclusionProc(HWND hwnd, LPARAM lParam) {
    auto* ctx = reinterpret_cast<OcclusionCtx*>(lParam);
    if (hwnd == ctx->ignoreHwnd) {
        return TRUE;
    }

    if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) {
        return TRUE;
    }

    LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (exStyle & WS_EX_TOOLWINDOW) {
        return TRUE;
    }
    if ((exStyle & WS_EX_TRANSPARENT) && (exStyle & WS_EX_LAYERED)) {
        return TRUE;
    }
    if (exStyle & WS_EX_LAYERED) {
        BYTE alpha = 255;
        DWORD flags = 0;
        if (GetLayeredWindowAttributes(hwnd, nullptr, &alpha, &flags)) {
            if ((flags & LWA_ALPHA) && alpha < 20) {
                return TRUE;
            }
        }
    }

    // Ignore DWM-cloaked UWP / other-virtual-desktop windows on Windows 10/11
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
        return TRUE;
    }

    wchar_t cls[128]{};
    if (GetClassNameW(hwnd, cls, static_cast<int>(std::size(cls))) <= 0) {
        return TRUE;
    }
    if (IsIgnoredShellClass(cls)) {
        return TRUE;
    }

    RECT rc{};
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &rc, sizeof(rc)))) {
        if (!GetWindowRect(hwnd, &rc)) {
            return TRUE;
        }
    }

    RECT inter{};
    if (!IntersectRect(&inter, &rc, &ctx->workRect)) {
        return TRUE;
    }

    long long workW = std::max<long long>(1, ctx->workRect.right - ctx->workRect.left);
    long long workH = std::max<long long>(1, ctx->workRect.bottom - ctx->workRect.top);
    long long interW = std::max<long long>(0, inter.right - inter.left);
    long long interH = std::max<long long>(0, inter.bottom - inter.top);

    double coverage = static_cast<double>(interW * interH) / static_cast<double>(workW * workH);
    if ((IsZoomed(hwnd) && coverage >= 0.80) || coverage >= 0.90) {
        ctx->occluded = true;
        return FALSE;
    }

    return TRUE;
}

}  // namespace

bool PowerMonitor::IsDesktopOccluded(HWND ignoreHwnd, const RECT& monitorRect) {
    POINT center{
        (monitorRect.left + monitorRect.right) / 2,
        (monitorRect.top + monitorRect.bottom) / 2
    };
    HMONITOR mon = MonitorFromPoint(center, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);

    OcclusionCtx ctx{};
    ctx.ignoreHwnd = ignoreHwnd;
    ctx.monitorRect = monitorRect;
    if (GetMonitorInfoW(mon, &mi)) {
        ctx.workRect = mi.rcWork;
    } else {
        ctx.workRect = monitorRect;
    }

    // Fast-path: 95% of the time the foreground window itself already covers the desktop
    HWND fg = GetForegroundWindow();
    if (fg && !EnumOcclusionProc(fg, reinterpret_cast<LPARAM>(&ctx))) {
        return true;
    }

    EnumWindows(EnumOcclusionProc, reinterpret_cast<LPARAM>(&ctx));
    return ctx.occluded;
}

bool PowerMonitor::IsOnBattery() {
    SYSTEM_POWER_STATUS sps{};
    if (GetSystemPowerStatus(&sps)) {
        return (sps.ACLineStatus == 0);
    }
    return false;
}

