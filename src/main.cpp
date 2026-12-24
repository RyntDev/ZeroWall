#include <windows.h>

#include <commdlg.h>
#include <ole2.h>
#include <psapi.h>
#include <shellapi.h>
#include <wtsapi32.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <string>

#include "config.h"
#include "desktop_host.h"
#include "desktop_pods.h"
#include "i18n.h"
#include "power_monitor.h"
#include "studio_ui.h"
#include "video_engine.h"
#include "web_engine.h"

namespace {

constexpr wchar_t kTrayClassName[] = L"ZeroWall_TrayController";
constexpr wchar_t kSingleInstanceMutex[] =
    L"Local\\ZeroWall_SingleInstance_Mutex";

constexpr UINT WM_APP_TRAY = WM_APP + 1;
constexpr UINT WM_APP_SHOW_UI = WM_APP + 2;
constexpr UINT WM_APP_REFRESH_WEB_THUMBS = WM_APP + 3;
constexpr UINT_PTR kTimerAutoPause = 1;
constexpr UINT_PTR kTimerDisplaySettle = 2;
constexpr UINT kAutoPauseIntervalMs = 850;
constexpr ULONG_PTR kCopyDataVideoPath = 0x5A575650;

constexpr UINT kTrayIconId = 1;
constexpr UINT kAppIconResId = 101;
constexpr wchar_t kAppVersion[] = L"1.0.0";

enum MenuId : UINT {
  IDM_OPEN_UI = 1000,
  IDM_OPEN_VIDEO = 1001,
  IDM_OPEN_WEB = 1015,
  IDM_WEB_INTERACTIVE = 1016,
  IDM_TOGGLE_PAUSE = 1002,
  IDM_PAUSE_FULLSCREEN = 1003,
  IDM_PAUSE_BATTERY = 1004,
  IDM_FILL_SCREEN = 1005,
  IDM_FPS_15 = 1011,
  IDM_FPS_24 = 1006,
  IDM_FPS_30 = 1007,
  IDM_FPS_NATIVE = 1008,
  IDM_AUTOSTART = 1009,
  IDM_PODS_TOGGLE = 1020,
  IDM_PODS_NEW = 1021,
  IDM_PODS_HIDE_NATIVE = 1023,
  IDM_PODS_RESET_POS = 1024,
  IDM_PODS_STYLE_HUD = 1025,
  IDM_PODS_STYLE_CHAMFER = 1026,
  IDM_PODS_STYLE_GHOST = 1027,
  IDM_PODS_STYLE_MINIMAL_HUD = 1034,
  IDM_PODS_LOCK_POS = 1028,
  IDM_PODS_MOVE_DESKTOP = 1029,
  IDM_PODS_RESTORE_ALL = 1030,
  IDM_PODS_CLOCK = 1033,
  IDM_PODS_CLOCK_DETACH = 1048,
  IDM_WIDGET_MODEL_BASE = 1080,  // 1080..1091 -> WidgetModel 0..11
  IDM_WIDGET_ANCHOR_BASE = 1110, // 1110..1117 -> WidgetAnchor 0..7
  IDM_WIDGET_SCALE_BASE = 1120,  // 1120..1125 -> 75/100/125/150/175/200%
  IDM_PODS_SCALE_AUTO = 1035,
  IDM_PODS_SCALE_75 = 1036,
  IDM_PODS_SCALE_90 = 1037,
  IDM_PODS_SCALE_100 = 1038,
  IDM_PODS_SCALE_115 = 1039,
  IDM_PODS_SCALE_130 = 1040,
  IDM_SCALE_FILL = 1041,
  IDM_SCALE_FIT = 1042,
  IDM_SCALE_STRETCH = 1043,
  IDM_RES_AUTO = 1044,
  IDM_RES_720 = 1045,
  IDM_RES_1080 = 1046,
  IDM_RES_1440 = 1047,
  IDM_DISP_PRIMARY = 1050,
  IDM_DISP_SPAN = 1051,
  IDM_DISP_MON_BASE = 1060, // 1060..1075 -> Monitor 1..16
  IDM_LANG_EN = 1013,
  IDM_LANG_ID = 1014,
  IDM_ABOUT = 1012,
  IDM_EXIT = 1010,
};

constexpr GUID kGuidConsoleDisplayState = {
    0x6fe69556,
    0x704a,
    0x47a0,
    {0x8f, 0x24, 0xc2, 0x8d, 0x93, 0x6f, 0xda, 0x47}};

struct AppState {
  HINSTANCE hInstance = nullptr;
  HWND trayHwnd = nullptr;
  HICON trayIcon = nullptr;
  HPOWERNOTIFY powerNotify = nullptr;
  UINT wmTaskbarCreated = 0;

  AppConfig config;
  DesktopHost desktop;
  DesktopPodsManager pods;
  VideoEngine video;
  WebEngine web;
  StudioUI studioUi;

  bool manualPaused = false;
  bool sessionLocked = false;
  bool displayOff = false;
  bool systemSuspended = false;
  bool effectivelyPaused = false;
  bool trayIconAdded = false;
  bool videoEngineReady = false;
  bool ecoQosActive = false;
  bool isAutoStartLaunch = false;
};

AppState g_app;

void EnablePerMonitorDpiAwareness() {
  HMODULE user32 = GetModuleHandleW(L"user32.dll");
  if (user32) {
    using SetDpiCtxFn = BOOL(WINAPI *)(HANDLE);
    auto fn = reinterpret_cast<SetDpiCtxFn>(
        GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
    if (fn && fn(reinterpret_cast<HANDLE>(static_cast<intptr_t>(-4)))) {
      return;
    }
  }
  SetProcessDPIAware();
}

HICON CreateZeroWallFallbackIcon() {
  constexpr int W = 32;
  constexpr int H = 32;

  BITMAPV5HEADER bi{};
  bi.bV5Size = sizeof(bi);
  bi.bV5Width = W;
  bi.bV5Height = -H;
  bi.bV5Planes = 1;
  bi.bV5BitCount = 32;
  bi.bV5Compression = BI_BITFIELDS;
  bi.bV5RedMask = 0x00FF0000;
  bi.bV5GreenMask = 0x0000FF00;
  bi.bV5BlueMask = 0x000000FF;
  bi.bV5AlphaMask = 0xFF000000;

  void *bits = nullptr;
  HDC screenDc = GetDC(nullptr);
  HBITMAP colorBmp =
      CreateDIBSection(screenDc, reinterpret_cast<BITMAPINFO *>(&bi),
                       DIB_RGB_COLORS, &bits, nullptr, 0);
  ReleaseDC(nullptr, screenDc);
  if (!colorBmp || !bits)
    return LoadIconW(nullptr, IDI_APPLICATION);

  auto *px = static_cast<DWORD *>(bits);
  auto setPixel = [&](int x, int y, BYTE r, BYTE g, BYTE b, BYTE a) {
    if (x < 0 || x >= W || y < 0 || y >= H)
      return;
    px[y * W + x] = (static_cast<DWORD>(a) << 24) |
                    (static_cast<DWORD>(r) << 16) |
                    (static_cast<DWORD>(g) << 8) | static_cast<DWORD>(b);
  };

  for (int y = 0; y < H; ++y) {
    for (int x = 0; x < W; ++x) {
      float dx = std::max(0.0f, std::max(6.0f - x, x - 25.0f));
      float dy = std::max(0.0f, std::max(6.0f - y, y - 25.0f));
      float dist = std::sqrt(dx * dx + dy * dy);
      if (dist <= 5.5f) {
        BYTE alpha =
            (dist > 4.5f) ? static_cast<BYTE>((5.5f - dist) * 255.0f) : 255;
        float rDist = std::hypot((x - 15.5f) * 1.25f, y - 15.5f);
        bool onRing = (rDist >= 7.0f && rDist <= 10.8f);
        if (onRing) {
          float ang = std::atan2(y - 15.5f, x - 15.5f);
          float h = std::fmod((ang * 180.0f / 3.14159265f) + 495.0f, 360.0f);
          float c = 1.0f;
          float xv = c * (1.0f - std::fabs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
          float r1 = 0, g1 = 0, b1 = 0;
          if (h < 60) { r1 = c; g1 = xv; }
          else if (h < 120) { r1 = xv; g1 = c; }
          else if (h < 180) { g1 = c; b1 = xv; }
          else if (h < 240) { g1 = xv; b1 = c; }
          else if (h < 300) { r1 = xv; b1 = c; }
          else { r1 = c; b1 = xv; }
          setPixel(x, y, static_cast<BYTE>(r1 * 255), static_cast<BYTE>(g1 * 255),
                   static_cast<BYTE>(b1 * 255), 255);
        } else {
          setPixel(x, y, 16, 18, 26, alpha);
        }
      } else {
        setPixel(x, y, 0, 0, 0, 0);
      }
    }
  }

  HBITMAP maskBmp = CreateBitmap(W, H, 1, 1, nullptr);
  ICONINFO ii{};
  ii.fIcon = TRUE;
  ii.hbmColor = colorBmp;
  ii.hbmMask = maskBmp;
  HICON icon = CreateIconIndirect(&ii);

  DeleteObject(colorBmp);
  DeleteObject(maskBmp);
  return icon ? icon : LoadIconW(nullptr, IDI_APPLICATION);
}

HICON LoadZeroWallTrayIcon(HINSTANCE hInstance) {
  int cx = GetSystemMetrics(SM_CXSMICON);
  int cy = GetSystemMetrics(SM_CYSMICON);
  HICON icon = static_cast<HICON>(LoadImageW(
      hInstance, MAKEINTRESOURCEW(kAppIconResId), IMAGE_ICON, cx, cy,
      LR_DEFAULTCOLOR));
  return icon ? icon : CreateZeroWallFallbackIcon();
}

bool AddTrayIcon() {
  if (!g_app.trayHwnd)
    return false;
  NOTIFYICONDATAW nid{};
  nid.cbSize = sizeof(nid);
  nid.hWnd = g_app.trayHwnd;
  nid.uID = kTrayIconId;
  nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
  nid.uCallbackMessage = WM_APP_TRAY;
  nid.hIcon = g_app.trayIcon;
  wcsncpy(nid.szTip, L"ZeroWall", std::size(nid.szTip) - 1);
  g_app.trayIconAdded = (Shell_NotifyIconW(NIM_ADD, &nid) != FALSE);
  return g_app.trayIconAdded;
}

void EnsureTrayIcon() {
  if (!g_app.trayIconAdded) {
    AddTrayIcon();
  }
}

void RemoveTrayIcon() {
  if (!g_app.trayHwnd)
    return;
  NOTIFYICONDATAW nid{};
  nid.cbSize = sizeof(nid);
  nid.hWnd = g_app.trayHwnd;
  nid.uID = kTrayIconId;
  Shell_NotifyIconW(NIM_DELETE, &nid);
  g_app.trayIconAdded = false;
}

void SetProcessEcoQos(bool enable) {
  if (enable == g_app.ecoQosActive)
    return;
  g_app.ecoQosActive = enable;

  HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
  if (!k32)
    return;
  struct ProcessPowerThrottlingState {
    ULONG Version;
    ULONG ControlMask;
    ULONG StateMask;
  };
  using SetProcInfoFn = BOOL(WINAPI *)(HANDLE, int, LPVOID, DWORD);
  auto fn =
      reinterpret_cast<SetProcInfoFn>(GetProcAddress(k32, "SetProcessInformation"));
  if (fn) {
    // ProcessPowerThrottling = 4, EXECUTION_SPEED = 0x1
    ProcessPowerThrottlingState pts{1u, 1u, enable ? 1u : 0u};
    fn(GetCurrentProcess(), 4, &pts, sizeof(pts));
  }
}

bool EvaluatePlaybackState(bool forceApply = false,
                           bool *outOccluded = nullptr) {
  bool occluded = false;
  bool skipScan =
      g_app.sessionLocked || g_app.displayOff || g_app.systemSuspended;
  if (!skipScan) {
    occluded = PowerMonitor::IsDesktopOccluded(g_app.desktop.GetHwnd(),
                                               g_app.desktop.GetMonitorRect());
  }
  const bool isHidden = (skipScan || occluded);
  if (outOccluded)
    *outOccluded = isHidden;

  SetProcessEcoQos(isHidden);

  bool webActive = g_app.web.IsActive();
  bool hasAny = webActive || (g_app.video.HasVideo() && !g_app.video.HasError());
  if (!hasAny) {
    return false;
  }

  bool shouldPause =
      g_app.manualPaused || g_app.sessionLocked || g_app.displayOff ||
      g_app.systemSuspended ||
      (g_app.config.pauseOnBattery && PowerMonitor::IsOnBattery()) ||
      (g_app.config.pauseOnFullscreen && occluded);

  if (forceApply || shouldPause != g_app.effectivelyPaused) {
    g_app.effectivelyPaused = shouldPause;
    if (webActive) {
      if (shouldPause) {
        g_app.web.Pause();
      } else {
        g_app.web.Play();
      }
    } else {
      if (shouldPause) {
        g_app.video.Pause(true);
      } else {
        g_app.video.Play();
      }
    }
  }
  return shouldPause;
}

void LoadAndPlayVideo(const std::wstring &path) {
  if (path.empty())
    return;

  g_app.config.videoPath = path;
  ConfigManager::EnsureInLibrary(g_app.config, path);
  ConfigManager::Save(g_app.config);
  g_app.manualPaused = false;

  if (WebEngine::IsWebSource(path)) {
    g_app.video.Shutdown();
    g_app.web.SetHostHwnd(g_app.desktop.GetHwnd());
    g_app.web.SetMaxFps(g_app.config.maxFps);
    g_app.web.SetInteractive(g_app.config.webInteractive);
    if (g_app.web.LoadUrl(path)) {
      g_app.effectivelyPaused = false;
      EvaluatePlaybackState(true);
    }
    g_app.studioUi.Refresh();
    return;
  }

  if (g_app.web.IsActive()) {
    g_app.web.Unload();
  }
  if (g_app.desktop.GetHwnd() && !g_app.video.HasVideo()) {
    g_app.video.Initialize(g_app.desktop.GetHwnd(), g_app.trayHwnd);
  }

  g_app.video.SetScaleMode(g_app.config.scaleMode);
  g_app.video.SetRenderMaxHeight(g_app.config.renderHeight);
  g_app.video.SetMaxFps(g_app.config.maxFps);

  if (g_app.video.LoadVideo(path)) {
    g_app.effectivelyPaused = false;
    EvaluatePlaybackState(true);
  }
  g_app.studioUi.Refresh();
}

void OpenWebUrlDialog(HWND ownerHwnd = nullptr) {
  std::wstring url;
  if (StudioUI::PromptWebUrl(g_app.hInstance, ownerHwnd, url) && !url.empty()) {
    LoadAndPlayVideo(url);
  }
}

void OpenVideoDialog(HWND ownerHwnd = nullptr) {
  std::vector<wchar_t> fileBuf(65536, L'\0');
  OPENFILENAMEW ofn{};
  ofn.lStructSize = sizeof(ofn);
  ofn.hwndOwner = ownerHwnd ? ownerHwnd : g_app.trayHwnd;
  ofn.lpstrFilter = L"Video (*.mp4;*.mkv;*.mov;*.wmv;*.m4v;*.avi;*.webm)\0"
                    L"*.mp4;*.mkv;*.mov;*.wmv;*.m4v;*.avi;*.webm\0"
                    L"All (*.*)\0*.*\0";
  ofn.lpstrFile = fileBuf.data();
  ofn.nMaxFile = static_cast<DWORD>(fileBuf.size());
  ofn.lpstrTitle = Tr(L"Add Video", L"Tambah Video");
  ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER |
              OFN_ALLOWMULTISELECT;

  if (GetOpenFileNameW(&ofn)) {
    const wchar_t *p = fileBuf.data();
    std::wstring first = p;
    p += first.size() + 1;
    if (*p == L'\0') {
      LoadAndPlayVideo(first);
    } else {
      std::wstring firstSelected;
      while (*p != L'\0') {
        std::wstring fname = p;
        p += fname.size() + 1;
        std::wstring full = first + L"\\" + fname;
        ConfigManager::EnsureInLibrary(g_app.config, full);
        if (firstSelected.empty()) {
          firstSelected = full;
        }
      }
      if (!firstSelected.empty()) {
        LoadAndPlayVideo(firstSelected);
      }
    }
  }
}

void RestoreAllVaultInteractive() {
  int ans = MessageBoxW(
      nullptr,
      Tr(L"Restore all apps and files from Pods back to Desktop?",
         L"Kembalikan semua aplikasi dan file dari Pod kembali ke Desktop?"),
      L"ZeroWall", MB_YESNO | MB_ICONQUESTION);
  if (ans == IDYES) {
    int count = g_app.pods.RestoreAllItemsToDesktop();
    wchar_t msg[160]{};
    swprintf_s(msg,
               Tr(L"%d items restored to Desktop.",
                  L"%d item berhasil dikembalikan ke Desktop."),
               count);
    MessageBoxW(nullptr, msg, L"ZeroWall", MB_OK | MB_ICONINFORMATION);
  }
}

void ApplyLanguageChange(int langCode) {
  int v = (langCode == 1) ? 1 : 0;
  g_app.config.language = v;
  SetAppLanguage(v);
  ConfigManager::Save(g_app.config);
  g_app.pods.OnLanguageChanged();
  g_app.studioUi.Refresh();
}

void ShowTrayMenu() {
  HMENU menu = CreatePopupMenu();
  if (!menu)
    return;

  AppendMenuW(menu, MF_STRING, IDM_OPEN_UI,
              Tr(L"Open ZeroWall", L"Buka ZeroWall"));
  SetMenuDefaultItem(menu, IDM_OPEN_UI, FALSE);
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, IDM_OPEN_VIDEO,
              Tr(L"Add Video...", L"Tambah Video..."));
  AppendMenuW(menu, MF_STRING, IDM_OPEN_WEB,
              Tr(L"Add Web URL...", L"Tambah URL Web..."));
  AppendMenuW(menu,
              MF_STRING |
                  ((g_app.video.HasVideo() || g_app.web.IsActive()) ? 0 : MF_GRAYED),
              IDM_TOGGLE_PAUSE,
              g_app.manualPaused ? Tr(L"Resume", L"Lanjut")
                                 : Tr(L"Pause", L"Jeda"));

  HMENU podsMenu = CreatePopupMenu();
  AppendMenuW(podsMenu, MF_STRING | (g_app.pods.IsEnabled() ? MF_CHECKED : 0),
              IDM_PODS_TOGGLE, Tr(L"Show", L"Tampilkan"));

  HMENU styleMenu = CreatePopupMenu();
  AppendMenuW(
      styleMenu,
      MF_STRING |
          (g_app.pods.GetStyle() == PodStyle::MinimalHud ? MF_CHECKED : 0),
      IDM_PODS_STYLE_MINIMAL_HUD, L"Minimal HUD");
  AppendMenuW(styleMenu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(
      styleMenu,
      MF_STRING |
          (g_app.pods.GetStyle() == PodStyle::ObsidianHud ? MF_CHECKED : 0),
      IDM_PODS_STYLE_HUD, L"Obsidian HUD");
  AppendMenuW(
      styleMenu,
      MF_STRING |
          (g_app.pods.GetStyle() == PodStyle::ChamferStealth ? MF_CHECKED : 0),
      IDM_PODS_STYLE_CHAMFER, L"Chamfer Stealth");
  AppendMenuW(
      styleMenu,
      MF_STRING |
          (g_app.pods.GetStyle() == PodStyle::FrostedGhost ? MF_CHECKED : 0),
      IDM_PODS_STYLE_GHOST, L"Frosted Ghost");
  AppendMenuW(podsMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(styleMenu),
              Tr(L"Style", L"Gaya"));

  HMENU podScaleMenu = CreatePopupMenu();
  int curUiScale = g_app.pods.GetUiScalePercent();
  AppendMenuW(podScaleMenu,
              MF_STRING | (curUiScale == 0 ? MF_CHECKED : 0),
              IDM_PODS_SCALE_AUTO, Tr(L"Auto", L"Otomatis"));
  AppendMenuW(podScaleMenu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(podScaleMenu, MF_STRING | (curUiScale == 75 ? MF_CHECKED : 0),
              IDM_PODS_SCALE_75, L"75%");
  AppendMenuW(podScaleMenu, MF_STRING | (curUiScale == 90 ? MF_CHECKED : 0),
              IDM_PODS_SCALE_90, L"90%");
  AppendMenuW(podScaleMenu, MF_STRING | (curUiScale == 100 ? MF_CHECKED : 0),
              IDM_PODS_SCALE_100, L"100%");
  AppendMenuW(podScaleMenu, MF_STRING | (curUiScale == 115 ? MF_CHECKED : 0),
              IDM_PODS_SCALE_115, L"115%");
  AppendMenuW(podScaleMenu, MF_STRING | (curUiScale == 130 ? MF_CHECKED : 0),
              IDM_PODS_SCALE_130, L"130%");
  AppendMenuW(podsMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(podScaleMenu),
              Tr(L"Scale", L"Skala UI"));

  AppendMenuW(podsMenu, MF_STRING, IDM_PODS_NEW, Tr(L"New Pod", L"Buat Pod"));
  AppendMenuW(podsMenu,
              MF_STRING |
                  (g_app.pods.IsMoveFromDesktopEnabled() ? MF_CHECKED : 0),
              IDM_PODS_MOVE_DESKTOP,
              Tr(L"Move from Desktop", L"Pindah dari Desktop"));
  AppendMenuW(podsMenu,
              MF_STRING | (g_app.pods.IsPositionLocked() ? MF_CHECKED : 0),
              IDM_PODS_LOCK_POS, Tr(L"Lock Position", L"Kunci Posisi"));
  AppendMenuW(podsMenu,
              MF_STRING | (!DesktopPodsManager::AreNativeDesktopIconsVisible()
                               ? MF_CHECKED
                               : 0),
              IDM_PODS_HIDE_NATIVE,
              Tr(L"Hide Desktop Icons", L"Sembunyikan Ikon Desktop"));
  AppendMenuW(podsMenu, MF_STRING, IDM_PODS_RESET_POS,
              Tr(L"Reset Position", L"Reset Posisi"));
  AppendMenuW(podsMenu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(podsMenu, MF_STRING, IDM_PODS_RESTORE_ALL,
              Tr(L"Restore All to Desktop", L"Kembalikan Semua ke Desktop"));
  AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(podsMenu), L"Pod");

  HMENU widgetMenu = CreatePopupMenu();
  AppendMenuW(widgetMenu,
              MF_STRING | (g_app.pods.IsClockEnabled() ? MF_CHECKED : 0),
              IDM_PODS_CLOCK, Tr(L"Show Widget", L"Tampilkan Widget"));

  HMENU wModelMenu = CreatePopupMenu();
  const wchar_t *kModelNames[12] = {
      Tr(L"HUD Telemetry", L"HUD Telemetri"),
      L"Mond Editorial",
      Tr(L"Analog Clock", L"Jam Analog"),
      Tr(L"System Monitor", L"Monitor Sistem"),
      Tr(L"Compact", L"Ringkas"),
      Tr(L"Japanese (Modern)", L"Jam Jepang (Modern)"),
      Tr(L"Japanese Vertical", L"Jam Jepang Vertikal"),
      Tr(L"Music Player", L"Pemutar Musik"),
      Tr(L"Clock + Music", L"Jam + Musik"),
      Tr(L"Flip Clock", L"Jam Flip"),
      Tr(L"Audio Visualizer", L"Visualizer Audio"),
      Tr(L"Weekly Calendar", L"Kalender Mingguan")};
  const int kModelOrder[12] = {0, 1, 9, 2, 11, 3, 4, 5, 6, 7, 8, 10};
  for (int i = 0; i < 12; ++i) {
    if (i == 7 || i == 9) {
      AppendMenuW(wModelMenu, MF_SEPARATOR, 0, nullptr);
    }
    int m = kModelOrder[i];
    AppendMenuW(
        wModelMenu,
        MF_STRING | (g_app.pods.GetWidgetModel() == static_cast<WidgetModel>(m)
                         ? MF_CHECKED
                         : 0),
        IDM_WIDGET_MODEL_BASE + static_cast<UINT>(m), kModelNames[m]);
  }
  AppendMenuW(widgetMenu,
              MF_POPUP | (g_app.pods.IsClockEnabled() ? 0 : MF_GRAYED),
              reinterpret_cast<UINT_PTR>(wModelMenu), L"Model");

  HMENU wSizeMenu = CreatePopupMenu();
  const int kWSizes[6] = {75, 100, 125, 150, 175, 200};
  const int curWScale = g_app.pods.GetWidgetScalePercent();
  for (int i = 0; i < 6; ++i) {
    wchar_t buf[32]{};
    swprintf_s(buf, L"%d%%", kWSizes[i]);
    AppendMenuW(wSizeMenu,
                MF_STRING | (curWScale == kWSizes[i] ? MF_CHECKED : 0),
                IDM_WIDGET_SCALE_BASE + static_cast<UINT>(i), buf);
  }
  AppendMenuW(widgetMenu,
              MF_POPUP | (g_app.pods.IsClockEnabled() ? 0 : MF_GRAYED),
              reinterpret_cast<UINT_PTR>(wSizeMenu), Tr(L"Scale", L"Ukuran"));

  HMENU wPosMenu = CreatePopupMenu();
  const WidgetAnchor curAnchor = g_app.pods.GetWidgetAnchor();
  AppendMenuW(
      wPosMenu,
      MF_STRING | (curAnchor == WidgetAnchor::DockedPod ? MF_CHECKED : 0),
      IDM_WIDGET_ANCHOR_BASE + static_cast<UINT>(WidgetAnchor::DockedPod),
      Tr(L"Docked to Pod", L"Menyatu dengan Pod"));
  AppendMenuW(wPosMenu, MF_SEPARATOR, 0, nullptr);
  struct AnchorOpt {
    WidgetAnchor anchor;
    const wchar_t *label;
  };
  const AnchorOpt kAnchorOpts[] = {
      {WidgetAnchor::Center, Tr(L"Center", L"Tengah Layar")},
      {WidgetAnchor::TopCenter, Tr(L"Top Center", L"Tengah Atas")},
      {WidgetAnchor::TopLeft, Tr(L"Top Left", L"Kiri Atas")},
      {WidgetAnchor::TopRight, Tr(L"Top Right", L"Kanan Atas")},
      {WidgetAnchor::BottomLeft, Tr(L"Bottom Left", L"Kiri Bawah")},
      {WidgetAnchor::BottomRight, Tr(L"Bottom Right", L"Kanan Bawah")},
      {WidgetAnchor::Free, Tr(L"Free (Manual Drag)", L"Bebas (Geser Manual)")},
  };
  for (const auto &opt : kAnchorOpts) {
    AppendMenuW(wPosMenu,
                MF_STRING | (curAnchor == opt.anchor ? MF_CHECKED : 0),
                IDM_WIDGET_ANCHOR_BASE + static_cast<UINT>(opt.anchor),
                opt.label);
  }
  AppendMenuW(widgetMenu,
              MF_POPUP | (g_app.pods.IsClockEnabled() ? 0 : MF_GRAYED),
              reinterpret_cast<UINT_PTR>(wPosMenu), Tr(L"Position", L"Posisi"));
  AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(widgetMenu),
              L"Widget");

  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu,
              MF_STRING | (g_app.config.pauseOnFullscreen ? MF_CHECKED : 0),
              IDM_PAUSE_FULLSCREEN,
              Tr(L"Pause on Fullscreen", L"Pause Fullscreen"));
  AppendMenuW(menu, MF_STRING | (g_app.config.pauseOnBattery ? MF_CHECKED : 0),
              IDM_PAUSE_BATTERY, Tr(L"Pause on Battery", L"Pause Baterai"));
  AppendMenuW(menu,
              MF_STRING | (g_app.config.webInteractive ? MF_CHECKED : 0),
              IDM_WEB_INTERACTIVE, Tr(L"Interactive Web", L"Web Interaktif"));

  HMENU dispMenu = CreatePopupMenu();

  HMENU monMenu = CreatePopupMenu();
  AppendMenuW(monMenu,
              MF_STRING | (g_app.config.displayMode == 0 ? MF_CHECKED : 0),
              IDM_DISP_PRIMARY, Tr(L"Primary Monitor", L"Monitor Utama"));
  auto monitors = DesktopHost::EnumerateMonitors();
  if (monitors.size() > 1) {
    AppendMenuW(monMenu,
                MF_STRING | (g_app.config.displayMode == -1 ? MF_CHECKED : 0),
                IDM_DISP_SPAN, Tr(L"Span All Monitors", L"Semua Monitor (Span)"));
    AppendMenuW(monMenu, MF_SEPARATOR, 0, nullptr);
    for (size_t i = 0; i < monitors.size() && i < 16; ++i) {
      int monIdx = monitors[i].index;
      AppendMenuW(monMenu,
                  MF_STRING |
                      (g_app.config.displayMode == monIdx ? MF_CHECKED : 0),
                  IDM_DISP_MON_BASE + static_cast<UINT>(i),
                  monitors[i].label.c_str());
    }
  } else if (monitors.size() == 1) {
    AppendMenuW(monMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(monMenu, MF_STRING | MF_GRAYED, 0, monitors[0].label.c_str());
  }
  AppendMenuW(dispMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(monMenu),
              Tr(L"Display", L"Target Layar"));

  HMENU resMenu = CreatePopupMenu();
  AppendMenuW(resMenu,
              MF_STRING | (g_app.config.renderHeight == 0 ? MF_CHECKED : 0),
              IDM_RES_AUTO, Tr(L"Auto", L"Otomatis"));
  AppendMenuW(resMenu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(resMenu,
              MF_STRING | (g_app.config.renderHeight == 720 ? MF_CHECKED : 0),
              IDM_RES_720, L"720p");
  AppendMenuW(resMenu,
              MF_STRING | (g_app.config.renderHeight == 1080 ? MF_CHECKED : 0),
              IDM_RES_1080, L"1080p");
  AppendMenuW(resMenu,
              MF_STRING | (g_app.config.renderHeight == 1440 ? MF_CHECKED : 0),
              IDM_RES_1440, L"1440p");
  AppendMenuW(dispMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(resMenu),
              Tr(L"Resolution", L"Resolusi"));

  HMENU scaleMenu = CreatePopupMenu();
  AppendMenuW(scaleMenu,
              MF_STRING | (g_app.config.scaleMode == 0 ? MF_CHECKED : 0),
              IDM_SCALE_FILL, Tr(L"Fill", L"Penuh"));
  AppendMenuW(scaleMenu,
              MF_STRING | (g_app.config.scaleMode == 1 ? MF_CHECKED : 0),
              IDM_SCALE_FIT, Tr(L"Fit", L"Utuh"));
  AppendMenuW(scaleMenu,
              MF_STRING | (g_app.config.scaleMode == 2 ? MF_CHECKED : 0),
              IDM_SCALE_STRETCH, Tr(L"Stretch", L"Regangkan"));
  AppendMenuW(dispMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(scaleMenu),
              Tr(L"Video Scale", L"Skala Video"));

  AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(dispMenu),
              Tr(L"Display & Quality", L"Resolusi & Layar"));

  HMENU fpsMenu = CreatePopupMenu();
  AppendMenuW(fpsMenu, MF_STRING | (g_app.config.maxFps == 15 ? MF_CHECKED : 0),
              IDM_FPS_15, L"15");
  AppendMenuW(fpsMenu, MF_STRING | (g_app.config.maxFps == 24 ? MF_CHECKED : 0),
              IDM_FPS_24, L"24");
  AppendMenuW(fpsMenu, MF_STRING | (g_app.config.maxFps == 30 ? MF_CHECKED : 0),
              IDM_FPS_30, L"30");
  AppendMenuW(fpsMenu, MF_STRING | (g_app.config.maxFps == 0 ? MF_CHECKED : 0),
              IDM_FPS_NATIVE, Tr(L"Native", L"Asli"));
  AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(fpsMenu), L"FPS");

  HMENU langMenu = CreatePopupMenu();
  AppendMenuW(langMenu,
              MF_STRING | (g_app.config.language == 0 ? MF_CHECKED : 0),
              IDM_LANG_EN, L"English");
  AppendMenuW(langMenu,
              MF_STRING | (g_app.config.language == 1 ? MF_CHECKED : 0),
              IDM_LANG_ID, L"Bahasa Indonesia");
  AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(langMenu),
              Tr(L"Language", L"Bahasa"));

  AppendMenuW(menu, MF_STRING | (g_app.config.autoStart ? MF_CHECKED : 0),
              IDM_AUTOSTART, L"Auto-Start");

  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, IDM_ABOUT,
              Tr(L"About ZeroWall...", L"Tentang ZeroWall..."));
  AppendMenuW(menu, MF_STRING, IDM_EXIT, Tr(L"Exit", L"Keluar"));

  POINT pt{};
  GetCursorPos(&pt);
  SetForegroundWindow(g_app.trayHwnd);
  TrackPopupMenuEx(menu, TPM_RIGHTALIGN | TPM_BOTTOMALIGN | TPM_LEFTBUTTON,
                   pt.x, pt.y, g_app.trayHwnd, nullptr);
  PostMessageW(g_app.trayHwnd, WM_NULL, 0, 0);
  DestroyMenu(menu);
}

void ApplyDisplayModeChange(int newMode) {
  g_app.config.displayMode = newMode;
  ConfigManager::Save(g_app.config);
  g_app.desktop.SetDisplayMode(newMode);
  g_app.video.UpdateVideoRect();
  g_app.web.UpdateBounds();
  g_app.pods.SetTargetWorkArea(g_app.desktop.GetActiveWorkRect());
}

void HandleMenuCommand(UINT id) {
  if (id >= IDM_DISP_MON_BASE && id < IDM_DISP_MON_BASE + 16) {
    ApplyDisplayModeChange(static_cast<int>(id - IDM_DISP_MON_BASE) + 1);
    return;
  }
  if (id >= IDM_WIDGET_MODEL_BASE && id <= IDM_WIDGET_MODEL_BASE + 11) {
    g_app.pods.SetWidgetModel(
        static_cast<WidgetModel>(id - IDM_WIDGET_MODEL_BASE));
    return;
  }
  if (id >= IDM_WIDGET_SCALE_BASE && id <= IDM_WIDGET_SCALE_BASE + 5) {
    const int kWSizes[6] = {75, 100, 125, 150, 175, 200};
    g_app.pods.SetWidgetScalePercent(kWSizes[id - IDM_WIDGET_SCALE_BASE]);
    return;
  }
  if (id >= IDM_WIDGET_ANCHOR_BASE && id <= IDM_WIDGET_ANCHOR_BASE + 7) {
    g_app.pods.SetWidgetAnchor(
        static_cast<WidgetAnchor>(id - IDM_WIDGET_ANCHOR_BASE));
    return;
  }

  switch (id) {
  case IDM_OPEN_UI:
    g_app.studioUi.Show();
    break;

  case IDM_OPEN_VIDEO:
    OpenVideoDialog();
    break;

  case IDM_OPEN_WEB:
    OpenWebUrlDialog(g_app.studioUi.GetHwnd());
    break;

  case IDM_TOGGLE_PAUSE:
    g_app.manualPaused = !g_app.manualPaused;
    EvaluatePlaybackState(true);
    break;

  case IDM_PAUSE_FULLSCREEN:
    g_app.config.pauseOnFullscreen = !g_app.config.pauseOnFullscreen;
    ConfigManager::Save(g_app.config);
    EvaluatePlaybackState(false);
    break;

  case IDM_PAUSE_BATTERY:
    g_app.config.pauseOnBattery = !g_app.config.pauseOnBattery;
    ConfigManager::Save(g_app.config);
    EvaluatePlaybackState(false);
    break;

  case IDM_WEB_INTERACTIVE:
    g_app.config.webInteractive = !g_app.config.webInteractive;
    ConfigManager::Save(g_app.config);
    g_app.web.SetInteractive(g_app.config.webInteractive);
    g_app.studioUi.Refresh();
    break;

  case IDM_FILL_SCREEN:
  case IDM_SCALE_FILL:
    g_app.config.scaleMode = 0;
    g_app.config.fillScreen = true;
    ConfigManager::Save(g_app.config);
    g_app.video.SetScaleMode(0);
    break;

  case IDM_SCALE_FIT:
    g_app.config.scaleMode = 1;
    g_app.config.fillScreen = false;
    ConfigManager::Save(g_app.config);
    g_app.video.SetScaleMode(1);
    break;

  case IDM_SCALE_STRETCH:
    g_app.config.scaleMode = 2;
    g_app.config.fillScreen = false;
    ConfigManager::Save(g_app.config);
    g_app.video.SetScaleMode(2);
    break;

  case IDM_RES_AUTO:
    g_app.config.renderHeight = 0;
    ConfigManager::Save(g_app.config);
    g_app.video.SetRenderMaxHeight(0);
    break;

  case IDM_RES_720:
    g_app.config.renderHeight = 720;
    ConfigManager::Save(g_app.config);
    g_app.video.SetRenderMaxHeight(720);
    break;

  case IDM_RES_1080:
    g_app.config.renderHeight = 1080;
    ConfigManager::Save(g_app.config);
    g_app.video.SetRenderMaxHeight(1080);
    break;

  case IDM_RES_1440:
    g_app.config.renderHeight = 1440;
    ConfigManager::Save(g_app.config);
    g_app.video.SetRenderMaxHeight(1440);
    break;

  case IDM_DISP_PRIMARY:
    ApplyDisplayModeChange(0);
    break;

  case IDM_DISP_SPAN:
    ApplyDisplayModeChange(-1);
    break;

  case IDM_FPS_15:
    g_app.config.maxFps = 15;
    ConfigManager::Save(g_app.config);
    g_app.video.SetMaxFps(15);
    g_app.web.SetMaxFps(15);
    break;

  case IDM_FPS_24:
    g_app.config.maxFps = 24;
    ConfigManager::Save(g_app.config);
    g_app.video.SetMaxFps(24);
    g_app.web.SetMaxFps(24);
    break;

  case IDM_FPS_30:
    g_app.config.maxFps = 30;
    ConfigManager::Save(g_app.config);
    g_app.video.SetMaxFps(30);
    g_app.web.SetMaxFps(30);
    break;

  case IDM_FPS_NATIVE:
    g_app.config.maxFps = 0;
    ConfigManager::Save(g_app.config);
    g_app.video.SetMaxFps(0);
    g_app.web.SetMaxFps(0);
    break;

  case IDM_AUTOSTART:
    if (ConfigManager::SetAutoStartEnabled(!g_app.config.autoStart)) {
      g_app.config.autoStart = ConfigManager::IsAutoStartEnabled();
    }
    break;

  case IDM_PODS_TOGGLE:
    g_app.pods.SetEnabled(!g_app.pods.IsEnabled());
    break;

  case IDM_PODS_CLOCK:
    g_app.pods.SetClockEnabled(!g_app.pods.IsClockEnabled());
    break;

  case IDM_PODS_CLOCK_DETACH:
    g_app.pods.SetClockDetached(!g_app.pods.IsClockDetached());
    break;

  case IDM_PODS_SCALE_AUTO:
    g_app.pods.SetUiScalePercent(0);
    break;

  case IDM_PODS_SCALE_75:
    g_app.pods.SetUiScalePercent(75);
    break;

  case IDM_PODS_SCALE_90:
    g_app.pods.SetUiScalePercent(90);
    break;

  case IDM_PODS_SCALE_100:
    g_app.pods.SetUiScalePercent(100);
    break;

  case IDM_PODS_SCALE_115:
    g_app.pods.SetUiScalePercent(115);
    break;

  case IDM_PODS_SCALE_130:
    g_app.pods.SetUiScalePercent(130);
    break;

  case IDM_PODS_STYLE_HUD:
    g_app.pods.SetStyle(PodStyle::ObsidianHud);
    break;

  case IDM_PODS_STYLE_CHAMFER:
    g_app.pods.SetStyle(PodStyle::ChamferStealth);
    break;

  case IDM_PODS_STYLE_GHOST:
    g_app.pods.SetStyle(PodStyle::FrostedGhost);
    break;

  case IDM_PODS_STYLE_MINIMAL_HUD:
    g_app.pods.SetStyle(PodStyle::MinimalHud);
    break;

  case IDM_PODS_NEW:
    g_app.pods.CreateNewPodInteractive();
    break;

  case IDM_PODS_MOVE_DESKTOP:
    g_app.pods.SetMoveFromDesktopEnabled(
        !g_app.pods.IsMoveFromDesktopEnabled());
    break;

  case IDM_PODS_LOCK_POS:
    g_app.pods.SetPositionLocked(!g_app.pods.IsPositionLocked());
    break;

  case IDM_PODS_HIDE_NATIVE:
    DesktopPodsManager::ToggleNativeDesktopIcons();
    g_app.pods.EnsurePodsAboveListView();
    break;

  case IDM_PODS_RESET_POS:
    g_app.pods.ResetPositions();
    break;

  case IDM_PODS_RESTORE_ALL:
    RestoreAllVaultInteractive();
    break;

  case IDM_LANG_EN:
    ApplyLanguageChange(0);
    break;

  case IDM_LANG_ID:
    ApplyLanguageChange(1);
    break;

  case IDM_ABOUT: {
    PROCESS_MEMORY_COUNTERS pmc{};
    double ramMb = 0.0;
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
      ramMb = static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);
    }
    wchar_t info[512]{};
    swprintf_s(
        info,
        Tr(L"ZeroWall v%s\n"
           L"RAM Usage: %.2f MB\n\n"
           L"Shortcuts:\n"
           L"  Alt + Drag : Move Pod or Widget\n"
           L"  Ctrl + Scroll : Resize Widget\n"
           L"  Horizontal Swipe : Switch Pod category\n\n"
           L"MIT License (2026)",
           L"ZeroWall v%s\n"
           L"RAM saat ini: %.2f MB\n\n"
           L"Pintasan:\n"
           L"  Alt + Drag : Geser Pod / Widget\n"
           L"  Ctrl + Scroll : Ukuran Widget\n"
           L"  Geser Horizontal : Pindah kategori Pod\n\n"
           L"MIT License (2026)"),
        kAppVersion, ramMb);
    MessageBoxW(nullptr, info,
                Tr(L"About ZeroWall", L"Tentang ZeroWall"),
                MB_OK | MB_ICONINFORMATION);
    break;
  }

  case IDM_EXIT:
    PostQuitMessage(0);
    break;

  default:
    break;
  }
}

LRESULT CALLBACK TrayWndProc(HWND hwnd, UINT msg, WPARAM wParam,
                             LPARAM lParam) {
  if (msg == g_app.wmTaskbarCreated && g_app.wmTaskbarCreated != 0) {
    g_app.trayIconAdded = false;
    AddTrayIcon();
    g_app.desktop.Reattach();
    g_app.video.UpdateVideoRect();
    g_app.web.UpdateBounds();
    g_app.pods.OnDisplayOrShellChanged();
    return 0;
  }

  switch (msg) {
  case WM_APP_TRAY:
    if (lParam == WM_RBUTTONUP) {
      ShowTrayMenu();
    } else if (lParam == WM_LBUTTONUP) {
      g_app.studioUi.Show();
    } else if (lParam == WM_LBUTTONDBLCLK) {
      g_app.studioUi.Show();
    }
    return 0;

  case WM_APP_SHOW_UI:
    g_app.studioUi.Show();
    return 0;

  case WM_APP_REFRESH_WEB_THUMBS:
    g_app.studioUi.InvalidateWebThumbnails();
    return 0;

  case WM_COMMAND:
    HandleMenuCommand(LOWORD(wParam));
    return 0;

  case WM_APP_MEDIA_ERROR:
    EvaluatePlaybackState(false);
    return 0;

  case WM_TIMER:
    if (wParam == kTimerAutoPause) {
      EnsureTrayIcon();
      if (!g_app.videoEngineReady && DesktopHost::IsDesktopShellReady()) {
        g_app.desktop.SetDisplayMode(g_app.config.displayMode);
        if (g_app.desktop.CreateAndAttach(g_app.hInstance) &&
            g_app.video.Initialize(g_app.desktop.GetHwnd(), g_app.trayHwnd)) {
          g_app.videoEngineReady = true;
          g_app.video.SetScaleMode(g_app.config.scaleMode);
          g_app.video.SetRenderMaxHeight(g_app.config.renderHeight);
          g_app.video.SetMaxFps(g_app.config.maxFps);
          g_app.pods.SetTargetWorkArea(g_app.desktop.GetActiveWorkRect());
          if (!g_app.config.videoPath.empty() &&
              (WebEngine::IsWebSource(g_app.config.videoPath) ||
               GetFileAttributesW(g_app.config.videoPath.c_str()) !=
                   INVALID_FILE_ATTRIBUTES)) {
            LoadAndPlayVideo(g_app.config.videoPath);
          }
        }
      } else if (g_app.desktop.EnsureAttached()) {
        g_app.video.UpdateVideoRect();
        g_app.web.UpdateBounds();
      }
      bool occluded = false;
      EvaluatePlaybackState(false, &occluded);
      g_app.web.OnMaintenanceTick();
      g_app.pods.OnDesktopGuardTick(!occluded);
    } else if (wParam == kTimerDisplaySettle) {
      KillTimer(hwnd, kTimerDisplaySettle);
      g_app.desktop.UpdateBounds();
      g_app.video.UpdateVideoRect();
      g_app.web.UpdateBounds();
      g_app.pods.SetTargetWorkArea(g_app.desktop.GetActiveWorkRect());
      g_app.pods.OnDisplayOrShellChanged();
    }
    return 0;

  case WM_DISPLAYCHANGE:
  case 0x02E0: // WM_DPICHANGED
    g_app.desktop.UpdateBounds();
    g_app.video.UpdateVideoRect();
    g_app.web.UpdateBounds();
    g_app.pods.SetTargetWorkArea(g_app.desktop.GetActiveWorkRect());
    g_app.pods.OnDisplayOrShellChanged();
    // Re-settle once Explorer/Taskbar finishes restoring native work area after
    // exiting fullscreen games or changing Windows display scale
    SetTimer(hwnd, kTimerDisplaySettle, 650, nullptr);
    return 0;

  case WM_SETTINGCHANGE: {
    constexpr WPARAM kSpiSetLogicalDpiOverride = 0x009F;
    if (wParam == SPI_SETWORKAREA || wParam == kSpiSetLogicalDpiOverride) {
      g_app.desktop.UpdateBounds();
      g_app.video.UpdateVideoRect();
      g_app.web.UpdateBounds();
      g_app.pods.SetTargetWorkArea(g_app.desktop.GetActiveWorkRect());
      g_app.pods.OnDisplayOrShellChanged();
    }
    return 0;
  }

  case WM_WTSSESSION_CHANGE:
    if (wParam == WTS_SESSION_LOCK) {
      g_app.sessionLocked = true;
      EvaluatePlaybackState(false);
    } else if (wParam == WTS_SESSION_UNLOCK) {
      g_app.sessionLocked = false;
      EvaluatePlaybackState(false);
    }
    return 0;

  case WM_POWERBROADCAST:
    if (wParam == PBT_APMSUSPEND) {
      g_app.systemSuspended = true;
      EvaluatePlaybackState(false);
    } else if (wParam == PBT_APMRESUMEAUTOMATIC ||
               wParam == PBT_APMRESUMESUSPEND) {
      g_app.systemSuspended = false;
      EvaluatePlaybackState(false);
    } else if (wParam == PBT_APMPOWERSTATUSCHANGE) {
      EvaluatePlaybackState(false);
    } else if (wParam == PBT_POWERSETTINGCHANGE && lParam != 0) {
      const auto *pbs =
          reinterpret_cast<const POWERBROADCAST_SETTING *>(lParam);
      if (IsEqualGUID(pbs->PowerSetting, kGuidConsoleDisplayState) &&
          pbs->DataLength >= sizeof(DWORD)) {
        DWORD state = 1;
        std::memcpy(&state, pbs->Data, sizeof(DWORD));
        g_app.displayOff = (state == 0);
        EvaluatePlaybackState(false);
      }
    }
    return TRUE;

  case WM_COPYDATA: {
    const auto *cds = reinterpret_cast<const COPYDATASTRUCT *>(lParam);
    if (cds && cds->dwData == kCopyDataVideoPath && cds->lpData &&
        cds->cbData >= sizeof(wchar_t)) {
      size_t chars = cds->cbData / sizeof(wchar_t);
      std::wstring newPath(static_cast<const wchar_t *>(cds->lpData), chars);
      while (!newPath.empty() && newPath.back() == L'\0') {
        newPath.pop_back();
      }
      if (!newPath.empty()) {
        LoadAndPlayVideo(newPath);
      }
      return TRUE;
    }
    return FALSE;
  }

  case WM_DESTROY:
    PostQuitMessage(0);
    return 0;

  default:
    return DefWindowProcW(hwnd, msg, wParam, lParam);
  }
}

struct CliOptions {
  bool isAutoStart = false;
  bool restoreVault = false;
  bool uninstallCleanup = false;
  std::wstring videoPath;
};

CliOptions ParseCliArgs() {
  CliOptions opts;
  int argc = 0;
  LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  if (argv) {
    for (int i = 1; i < argc; ++i) {
      if (!argv[i])
        continue;
      if (_wcsicmp(argv[i], L"--autostart") == 0) {
        opts.isAutoStart = true;
      } else if (_wcsicmp(argv[i], L"--restore-vault") == 0) {
        opts.restoreVault = true;
      } else if (_wcsicmp(argv[i], L"--uninstall-cleanup") == 0) {
        opts.uninstallCleanup = true;
      } else if (argv[i][0] != L'-' && opts.videoPath.empty()) {
        opts.videoPath = argv[i];
      }
    }
    LocalFree(argv);
  }
  return opts;
}

void CloseRunningInstanceGracefully() {
  HWND existing = FindWindowW(kTrayClassName, nullptr);
  if (!existing)
    return;
  DWORD_PTR res = 0;
  SendMessageTimeoutW(existing, WM_CLOSE, 0, 0, SMTO_ABORTIFHUNG, 2000, &res);
  for (int i = 0; i < 30 && IsWindow(existing); ++i) {
    Sleep(100);
  }
}

void WaitForDesktopShellOnBoot(int maxWaitMs) {
  int waited = 0;
  while (waited < maxWaitMs && !DesktopHost::IsDesktopShellReady()) {
    Sleep(100);
    waited += 100;
  }
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int) {
  EnablePerMonitorDpiAwareness();

  CliOptions cli = ParseCliArgs();
  if (cli.restoreVault || cli.uninstallCleanup) {
    CloseRunningInstanceGracefully();
    HRESULT hr = OleInitialize(nullptr);
    DesktopPodsManager::RestoreAllVaultItemsHeadless();
    if (cli.uninstallCleanup) {
      if (!DesktopPodsManager::AreNativeDesktopIconsVisible()) {
        DesktopPodsManager::ToggleNativeDesktopIcons();
      }
      ConfigManager::SetAutoStartEnabled(false);
    }
    if (SUCCEEDED(hr)) {
      OleUninitialize();
    }
    return 0;
  }

  bool isAutoStart = cli.isAutoStart;
  std::wstring cliVideo = cli.videoPath;
  g_app.isAutoStartLaunch = isAutoStart;

  HANDLE singleMutex = CreateMutexW(nullptr, TRUE, kSingleInstanceMutex);
  if (singleMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
    HWND existing = FindWindowW(kTrayClassName, nullptr);
    if (existing) {
      if (!cliVideo.empty()) {
        COPYDATASTRUCT cds{};
        cds.dwData = kCopyDataVideoPath;
        cds.cbData =
            static_cast<DWORD>((cliVideo.size() + 1) * sizeof(wchar_t));
        cds.lpData = const_cast<wchar_t *>(cliVideo.c_str());
        SendMessageW(existing, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&cds));
      } else if (!isAutoStart) {
        PostMessageW(existing, WM_APP_SHOW_UI, 0, 0);
      }
    }
    CloseHandle(singleMutex);
    return 0;
  }

  // Register with Windows Restart Manager so Windows Update reboots restore
  // ZeroWall cleanly
  RegisterApplicationRestart(L"--autostart",
                             RESTART_NO_CRASH | RESTART_NO_HANG);

  HRESULT oleHr = OleInitialize(nullptr);
  if (FAILED(oleHr)) {
    if (singleMutex)
      CloseHandle(singleMutex);
    return 1;
  }

  // On early Windows logon (0-delay Task Scheduler), wait cleanly until Progman
  // + SHELLDLL_DefView exist
  if (isAutoStart) {
    WaitForDesktopShellOnBoot(15000);
  }

  g_app.hInstance = hInstance;
  g_app.config = ConfigManager::Load();
  g_app.wmTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = TrayWndProc;
  wc.hInstance = hInstance;
  wc.lpszClassName = kTrayClassName;
  RegisterClassExW(&wc);

  g_app.trayHwnd = CreateWindowExW(0, kTrayClassName, L"ZeroWall", 0, 0, 0, 0,
                                   0, nullptr, nullptr, hInstance, nullptr);

  if (!g_app.trayHwnd) {
    OleUninitialize();
    if (singleMutex)
      CloseHandle(singleMutex);
    return 1;
  }

  g_app.trayIcon = LoadZeroWallTrayIcon(hInstance);
  AddTrayIcon();

  WTSRegisterSessionNotification(g_app.trayHwnd, NOTIFY_FOR_THIS_SESSION);
  g_app.powerNotify = RegisterPowerSettingNotification(
      g_app.trayHwnd, &kGuidConsoleDisplayState, DEVICE_NOTIFY_WINDOW_HANDLE);

  // Configure ZeroWall Studio UI (lazy-created, zero background RAM when closed)
  {
    StudioUiCallbacks cb;
    cb.getConfig = []() -> const AppConfig & { return g_app.config; };
    cb.isManualPaused = []() { return g_app.manualPaused; };
    cb.hasVideo = []() { return g_app.video.HasVideo() || g_app.web.IsActive(); };
    cb.selectVideo = [](const std::wstring &p) { LoadAndPlayVideo(p); };
    cb.addVideos = [](const std::vector<std::wstring> &paths) {
      for (const auto &p : paths) {
        ConfigManager::EnsureInLibrary(g_app.config, p);
      }
      if (!paths.empty()) {
        LoadAndPlayVideo(paths.front());
      }
    };
    cb.removeLibraryVideo = [](const std::wstring &p) {
      ConfigManager::RemoveFromLibrary(g_app.config, p);
      ConfigManager::Save(g_app.config);
    };
    cb.openVideoPicker = []() { OpenVideoDialog(g_app.studioUi.GetHwnd()); };
    cb.openWebUrlPicker = []() { OpenWebUrlDialog(g_app.studioUi.GetHwnd()); };
    cb.togglePause = []() {
      g_app.manualPaused = !g_app.manualPaused;
      EvaluatePlaybackState(true);
    };
    cb.setMaxFps = [](int fps) {
      g_app.config.maxFps = fps;
      ConfigManager::Save(g_app.config);
      g_app.video.SetMaxFps(fps);
      g_app.web.SetMaxFps(fps);
    };
    cb.setScaleMode = [](int mode) {
      g_app.config.scaleMode = mode;
      g_app.config.fillScreen = (mode == 0);
      ConfigManager::Save(g_app.config);
      g_app.video.SetScaleMode(mode);
    };
    cb.setRenderHeight = [](int h) {
      g_app.config.renderHeight = h;
      ConfigManager::Save(g_app.config);
      g_app.video.SetRenderMaxHeight(h);
    };
    cb.setDisplayMode = [](int mode) { ApplyDisplayModeChange(mode); };
    cb.setLanguage = [](int lang) { ApplyLanguageChange(lang); };
    cb.setPauseOnFullscreen = [](bool en) {
      g_app.config.pauseOnFullscreen = en;
      ConfigManager::Save(g_app.config);
      EvaluatePlaybackState(false);
    };
    cb.setPauseOnBattery = [](bool en) {
      g_app.config.pauseOnBattery = en;
      ConfigManager::Save(g_app.config);
      EvaluatePlaybackState(false);
    };
    cb.setWebInteractive = [](bool en) {
      g_app.config.webInteractive = en;
      ConfigManager::Save(g_app.config);
      g_app.web.SetInteractive(en);
    };
    cb.setAutoStart = [](bool en) {
      if (ConfigManager::SetAutoStartEnabled(en)) {
        g_app.config.autoStart = ConfigManager::IsAutoStartEnabled();
      }
    };
    cb.restoreAllVault = []() { RestoreAllVaultInteractive(); };
    cb.getPods = []() { return &g_app.pods; };
    cb.onClosed = []() {
      SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1),
                               static_cast<SIZE_T>(-1));
    };
    g_app.studioUi.Configure(hInstance, cb);
  }

  g_app.web.SetThumbnailReadyCallback([]() {
    if (g_app.trayHwnd)
      PostMessageW(g_app.trayHwnd, WM_APP_REFRESH_WEB_THUMBS, 0, 0);
  });

  g_app.desktop.SetDisplayMode(g_app.config.displayMode);

  // Initialize Pods immediately so desktop organizer appears instantly right at
  // logon
  g_app.pods.Initialize(hInstance, g_app.trayHwnd);

  if (g_app.desktop.CreateAndAttach(hInstance) &&
      g_app.video.Initialize(g_app.desktop.GetHwnd(), g_app.trayHwnd)) {
    g_app.videoEngineReady = true;
    g_app.web.SetHostHwnd(g_app.desktop.GetHwnd());
    g_app.web.SetMaxFps(g_app.config.maxFps);
    g_app.web.SetInteractive(g_app.config.webInteractive);
    g_app.video.SetScaleMode(g_app.config.scaleMode);
    g_app.video.SetRenderMaxHeight(g_app.config.renderHeight);
    g_app.video.SetMaxFps(g_app.config.maxFps);
    g_app.pods.SetTargetWorkArea(g_app.desktop.GetActiveWorkRect());

    std::wstring initialVideo =
        !cliVideo.empty() ? cliVideo : g_app.config.videoPath;
    if (!initialVideo.empty() &&
        (WebEngine::IsWebSource(initialVideo) ||
         GetFileAttributesW(initialVideo.c_str()) != INVALID_FILE_ATTRIBUTES)) {
      LoadAndPlayVideo(initialVideo);
    }
  }

  // Open the clean ZeroWall UI whenever launched interactively (after install
  // or by user click); stay silent in background on --autostart logon.
  if (!isAutoStart && cliVideo.empty()) {
    g_app.studioUi.Show();
  }

  SetTimer(g_app.trayHwnd, kTimerAutoPause, kAutoPauseIntervalMs, nullptr);

  MSG msg{};
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }

  g_app.studioUi.Close();

  KillTimer(g_app.trayHwnd, kTimerAutoPause);
  KillTimer(g_app.trayHwnd, kTimerDisplaySettle);
  if (g_app.powerNotify) {
    UnregisterPowerSettingNotification(g_app.powerNotify);
  }
  WTSUnRegisterSessionNotification(g_app.trayHwnd);

  g_app.pods.Shutdown();
  g_app.web.Unload();
  g_app.video.Shutdown();
  g_app.desktop.Destroy();
  RemoveTrayIcon();

  if (g_app.trayIcon)
    DestroyIcon(g_app.trayIcon);
  if (g_app.trayHwnd)
    DestroyWindow(g_app.trayHwnd);

  OleUninitialize();
  if (singleMutex) {
    ReleaseMutex(singleMutex);
    CloseHandle(singleMutex);
  }
  return 0;
}
