#include "desktop_host.h"
#include "i18n.h"

#include <algorithm>
#include <cstdio>

namespace {

constexpr wchar_t kWallpaperClassName[] = L"ZeroWall_WallpaperHost";

struct EnumClassicCtx {
    HWND workerW = nullptr;
};

BOOL CALLBACK EnumWindowsFindWorkerW(HWND topHandle, LPARAM lParam) {
    HWND defView = FindWindowExW(topHandle, nullptr, L"SHELLDLL_DefView", nullptr);
    if (defView != nullptr) {
        auto* ctx = reinterpret_cast<EnumClassicCtx*>(lParam);
        ctx->workerW = FindWindowExW(nullptr, topHandle, L"WorkerW", nullptr);
        if (ctx->workerW != nullptr) {
            return FALSE;
        }
    }
    return TRUE;
}

RECT GetPrimaryMonitorRect(RECT* outWork = nullptr) {
    POINT pt{0, 0};
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi)) {
        if (outWork) *outWork = mi.rcWork;
        return mi.rcMonitor;
    }
    RECT fallback{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    if (outWork) *outWork = fallback;
    return fallback;
}

}  // namespace

std::vector<MonitorDesc> DesktopHost::EnumerateMonitors() {
    std::vector<MonitorDesc> list;
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR hMon, HDC, LPRECT, LPARAM lp) -> BOOL {
            auto* out = reinterpret_cast<std::vector<MonitorDesc>*>(lp);
            MONITORINFO mi{};
            mi.cbSize = sizeof(mi);
            if (GetMonitorInfoW(hMon, &mi)) {
                MonitorDesc d;
                d.rect = mi.rcMonitor;
                d.workRect = mi.rcWork;
                d.isPrimary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
                out->push_back(std::move(d));
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&list));

    // Stable left-to-right, top-to-bottom ordering with primary first
    std::sort(list.begin(), list.end(), [](const MonitorDesc& a, const MonitorDesc& b) {
        if (a.isPrimary != b.isPrimary) return a.isPrimary;
        if (a.rect.left != b.rect.left) return a.rect.left < b.rect.left;
        return a.rect.top < b.rect.top;
    });

    for (size_t i = 0; i < list.size(); ++i) {
        list[i].index = static_cast<int>(i) + 1;
        long w = list[i].rect.right - list[i].rect.left;
        long h = list[i].rect.bottom - list[i].rect.top;
        wchar_t buf[96]{};
        swprintf_s(buf, L"Monitor %d (%ldx%ld)%s", list[i].index, w, h,
                   list[i].isPrimary ? Tr(L" [Primary]", L" [Utama]") : L"");
        list[i].label = buf;
    }
    return list;
}

RECT DesktopHost::ResolveTargetRect(RECT* outWorkRect) const {
    if (m_displayMode == -1) {
        // Span across entire virtual multi-monitor desktop
        int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
        int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
        int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
        int vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
        if (vw > 0 && vh > 0) {
            RECT virt{vx, vy, vx + vw, vy + vh};
            if (outWorkRect) {
                GetPrimaryMonitorRect(outWorkRect);
            }
            return virt;
        }
    } else if (m_displayMode >= 1) {
        auto mons = EnumerateMonitors();
        int idx = m_displayMode - 1;
        if (idx >= 0 && idx < static_cast<int>(mons.size())) {
            if (outWorkRect) *outWorkRect = mons[idx].workRect;
            return mons[idx].rect;
        }
    }
    return GetPrimaryMonitorRect(outWorkRect);
}

void DesktopHost::SetDisplayMode(int mode) {
    m_displayMode = mode;
    UpdateBounds();
}

DesktopHost::~DesktopHost() {
    Destroy();
}

LRESULT CALLBACK DesktopHost::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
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

bool DesktopHost::CreateAndAttach(HINSTANCE hInstance) {
    m_hInstance = hInstance;

    if (!m_classRegistered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = WndProc;
        wc.hInstance = m_hInstance;
        wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
        wc.lpszClassName = kWallpaperClassName;
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            return false;
        }
        m_classRegistered = true;
    }

    m_monitorRect = ResolveTargetRect(&m_workRect);
    int w = m_monitorRect.right - m_monitorRect.left;
    int h = m_monitorRect.bottom - m_monitorRect.top;

    // IMPORTANT: Do NOT set WS_EX_LAYERED on a DXGI FLIP_DISCARD child window.
    // On Win11 24H2/25H2 Progman, SHELLDLL_DefView (icons) is WS_EX_LAYERED on top while
    // our child surface uses FLIP_DISCARD (no WS_EX_LAYERED) just like WorkerW, allowing
    // CreateSwapChainForHwnd to succeed reliably on startup and across every pause/resume.
    m_hwnd = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
        kWallpaperClassName,
        L"ZeroWall Surface",
        WS_POPUP | WS_CLIPSIBLINGS | WS_CLIPCHILDREN,
        m_monitorRect.left, m_monitorRect.top, w, h,
        nullptr, nullptr, m_hInstance, nullptr);

    if (!m_hwnd) {
        return false;
    }

    return AttachToDesktop();
}

bool DesktopHost::IsDesktopShellReady() {
    HWND progman = FindWindowW(L"Progman", nullptr);
    if (!progman || !IsWindow(progman)) return false;
    if (FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr) != nullptr) {
        return true;
    }
    EnumClassicCtx ctx{};
    EnumWindows(EnumWindowsFindWorkerW, reinterpret_cast<LPARAM>(&ctx));
    return ctx.workerW != nullptr;
}

bool DesktopHost::EnsureAttached() {
    if (!m_hwnd || !IsWindow(m_hwnd)) {
        return m_hInstance ? CreateAndAttach(m_hInstance) : false;
    }
    HWND progman = FindWindowW(L"Progman", nullptr);
    if (!progman || !IsWindow(progman)) {
        return false;
    }
    HWND curParent = GetParent(m_hwnd);
    if (!m_parentHwnd || !IsWindow(m_parentHwnd) || curParent != m_parentHwnd) {
        return AttachToDesktop();
    }
    if (m_raisedDesktop) {
        HWND curDefView = FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr);
        if (curDefView && (curDefView != m_defViewHwnd || GetWindow(curDefView, GW_HWNDNEXT) != m_hwnd)) {
            m_defViewHwnd = curDefView;
            UpdateBounds();
            return true;
        }
    }
    return false;
}

bool DesktopHost::AttachToDesktop() {
    if (!m_hwnd) {
        return false;
    }

    HWND progman = FindWindowW(L"Progman", nullptr);
    if (!progman) {
        return false;
    }

    DWORD_PTR result = 0;
    SendMessageTimeoutW(progman, 0x052C, 0x0000000D, 0x00000001, SMTO_NORMAL, 1000, &result);

    m_defViewHwnd = FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr);
    if (m_defViewHwnd != nullptr) {
        // Windows 11 24H2/25H2 Raised Desktop:
        // Place our FLIP_DISCARD child directly behind SHELLDLL_DefView and above WorkerW.
        m_raisedDesktop = true;
        m_parentHwnd = progman;
        m_workerWHwnd = FindWindowExW(progman, nullptr, L"WorkerW", nullptr);
        if (!m_workerWHwnd) {
            SendMessageTimeoutW(progman, 0x052C, 0, 0, SMTO_NORMAL, 1000, &result);
            m_workerWHwnd = FindWindowExW(progman, nullptr, L"WorkerW", nullptr);
        }

        LONG_PTR style = GetWindowLongPtrW(m_hwnd, GWL_STYLE);
        style = (style & ~(WS_POPUP | WS_VISIBLE)) | WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN;
        SetWindowLongPtrW(m_hwnd, GWL_STYLE, style);

        LONG_PTR exStyle = GetWindowLongPtrW(m_hwnd, GWL_EXSTYLE);
        exStyle = (exStyle & ~WS_EX_LAYERED) | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT;
        SetWindowLongPtrW(m_hwnd, GWL_EXSTYLE, exStyle);

        SetParent(m_hwnd, m_parentHwnd);
        UpdateBounds();
        return true;
    }

    // Classic Windows 10 / Windows 11 <= 23H2 desktop
    m_raisedDesktop = false;
    EnumClassicCtx ctx{};
    EnumWindows(EnumWindowsFindWorkerW, reinterpret_cast<LPARAM>(&ctx));
    m_workerWHwnd = ctx.workerW;
    m_parentHwnd = m_workerWHwnd ? m_workerWHwnd : progman;

    LONG_PTR style = GetWindowLongPtrW(m_hwnd, GWL_STYLE);
    style = (style & ~(WS_POPUP | WS_VISIBLE)) | WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN;
    SetWindowLongPtrW(m_hwnd, GWL_STYLE, style);

    LONG_PTR exStyle = GetWindowLongPtrW(m_hwnd, GWL_EXSTYLE);
    exStyle = (exStyle & ~WS_EX_LAYERED) | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT;
    SetWindowLongPtrW(m_hwnd, GWL_EXSTYLE, exStyle);

    SetParent(m_hwnd, m_parentHwnd);
    UpdateBounds();
    return true;
}

bool DesktopHost::Reattach() {
    if (!m_hwnd) {
        return CreateAndAttach(m_hInstance);
    }
    return AttachToDesktop();
}

void DesktopHost::UpdateBounds() {
    if (!m_hwnd || !m_parentHwnd) {
        return;
    }

    m_monitorRect = ResolveTargetRect(&m_workRect);
    RECT localRect = m_monitorRect;
    MapWindowPoints(nullptr, m_parentHwnd, reinterpret_cast<LPPOINT>(&localRect), 2);

    int x = localRect.left;
    int y = localRect.top;
    int w = localRect.right - localRect.left;
    int h = localRect.bottom - localRect.top;

    if (m_raisedDesktop && m_defViewHwnd && IsWindow(m_defViewHwnd)) {
        SetWindowPos(m_hwnd, m_defViewHwnd, x, y, w, h,
                     SWP_NOACTIVATE | SWP_FRAMECHANGED);
        if (m_workerWHwnd && IsWindow(m_workerWHwnd)) {
            SetWindowPos(m_workerWHwnd, m_hwnd, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
    } else {
        SetWindowPos(m_hwnd, HWND_TOP, x, y, w, h,
                     SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
}

void DesktopHost::RefreshDesktopShell() {
    if (m_workerWHwnd && IsWindow(m_workerWHwnd)) {
        InvalidateRect(m_workerWHwnd, nullptr, TRUE);
        UpdateWindow(m_workerWHwnd);
    }
    if (m_parentHwnd && IsWindow(m_parentHwnd)) {
        RedrawWindow(m_parentHwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
    }
}

void DesktopHost::Destroy() {
    if (m_hwnd) {
        ShowWindow(m_hwnd, SW_HIDE);
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    RefreshDesktopShell();
    m_parentHwnd = nullptr;
    m_defViewHwnd = nullptr;
    m_workerWHwnd = nullptr;
}
