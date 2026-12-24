#include "desktop_pods.h"

#include <dwrite.h>
#include <exdisp.h>
#include <gdiplus.h>
#include <ole2.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <cwctype>
#include <iterator>
#include <memory>

#include "config.h"
#include "i18n.h"

namespace {

constexpr wchar_t kPodClassName[] = L"ZeroWall_PodWindow";
constexpr wchar_t kClockClassName[] = L"ZeroWall_PodClock";
constexpr int kGridCols = 3;
constexpr int kVisibleRows = 3;
constexpr UINT_PTR kTimerCurtainAnim = 88;
constexpr UINT_PTR kTimerSwipeAnim = 89;
constexpr UINT_PTR kTimerHwheelSettle = 90;
constexpr UINT_PTR kTimerClockTick = 91;

enum PodCtxCmd : UINT {
  PC_ITEM_OPEN = 3001,
  PC_ITEM_REVEAL = 3002,
  PC_ITEM_REMOVE = 3003,
  PC_TOGGLE_CURTAIN = 3009,
  PC_TOGGLE_CLOCK = 3010,
  PC_NEW_POD = 3011,
  PC_LOCK_POS = 3012,
  PC_DETACH_CLOCK = 3013,
  PC_CLOCK_RESET_POS = 3014,
  PC_STYLE_HUD = 3020,
  PC_STYLE_CHAMFER = 3021,
  PC_STYLE_GHOST = 3022,
  PC_STYLE_MINIMAL_HUD = 3026,
  PC_SCALE_AUTO = 3040,
  PC_SCALE_75 = 3041,
  PC_SCALE_90 = 3042,
  PC_SCALE_100 = 3043,
  PC_SCALE_115 = 3044,
  PC_SCALE_130 = 3045,
  PC_WIDGET_MODEL_BASE = 3050,  // 3050..3061 -> WidgetModel 0..11
  PC_WIDGET_ANCHOR_BASE = 3070, // 3070..3077 -> WidgetAnchor 0..7
  PC_WIDGET_SCALE_BASE = 3080,  // 3080..3085 -> 75/100/125/150/175/200%
  PC_DELETE_POD = 3030,
  PC_CAT_AUTO = 3100,
  PC_CAT_BASE = 3101, // 3101..3110 map to AppCategory::Game..Other
};

constexpr int kWidgetScaleOptions[6] = {75, 100, 125, 150, 175, 200};
constexpr int kWidgetModelCount = 12;

const wchar_t *GetWidgetModelLabel(WidgetModel m) {
  switch (m) {
  case WidgetModel::HudTelemetry:
    return Tr(L"HUD Telemetry", L"HUD Telemetri");
  case WidgetModel::HeroClock:
    return L"Mond Editorial";
  case WidgetModel::AnalogClock:
    return Tr(L"Analog Clock", L"Jam Analog");
  case WidgetModel::SystemMonitor:
    return Tr(L"System Monitor", L"Monitor Sistem");
  case WidgetModel::CompactStrip:
    return Tr(L"Compact", L"Ringkas");
  case WidgetModel::JapaneseModern:
    return Tr(L"Japanese (Modern)", L"Jam Jepang (Modern)");
  case WidgetModel::JapaneseVertical:
    return Tr(L"Japanese Vertical", L"Jam Jepang Vertikal");
  case WidgetModel::MusicPlayer:
    return Tr(L"Music Player", L"Pemutar Musik");
  case WidgetModel::ClockMusic:
    return Tr(L"Clock + Music", L"Jam + Musik");
  case WidgetModel::FlipClock:
    return Tr(L"Flip Clock", L"Jam Flip");
  case WidgetModel::AudioVisualizer:
    return Tr(L"Audio Visualizer", L"Visualizer Audio");
  case WidgetModel::WeeklyCalendar:
    return Tr(L"Weekly Calendar", L"Kalender Mingguan");
  default:
    return Tr(L"HUD Telemetry", L"HUD Telemetri");
  }
}

void AppendWidgetModelMenuItems(HMENU menu, WidgetModel current, UINT baseId) {
  // Curated logical grouping: Clocks & Editorial | Japanese | Music & Live Audio
  const int order[12] = {0, 1, 9, 2, 11, 3, 4, 5, 6, 7, 8, 10};
  for (int i = 0; i < 12; ++i) {
    if (i == 7 || i == 9) {
      AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    }
    int m = order[i];
    WidgetModel wm = static_cast<WidgetModel>(m);
    AppendMenuW(menu, MF_STRING | (current == wm ? MF_CHECKED : 0),
                baseId + static_cast<UINT>(m), GetWidgetModelLabel(wm));
  }
}

const wchar_t *GetWidgetAnchorLabel(WidgetAnchor a) {
  switch (a) {
  case WidgetAnchor::DockedPod:
    return Tr(L"Docked to Pod", L"Menyatu dengan Pod");
  case WidgetAnchor::Free:
    return Tr(L"Free (Manual Drag)", L"Bebas (Geser Manual)");
  case WidgetAnchor::Center:
    return Tr(L"Center", L"Tengah Layar");
  case WidgetAnchor::TopCenter:
    return Tr(L"Top Center", L"Tengah Atas");
  case WidgetAnchor::TopLeft:
    return Tr(L"Top Left", L"Kiri Atas");
  case WidgetAnchor::TopRight:
    return Tr(L"Top Right", L"Kanan Atas");
  case WidgetAnchor::BottomLeft:
    return Tr(L"Bottom Left", L"Kiri Bawah");
  case WidgetAnchor::BottomRight:
    return Tr(L"Bottom Right", L"Kanan Bawah");
  default:
    return Tr(L"Docked to Pod", L"Menyatu dengan Pod");
  }
}

const wchar_t *GetCategoryLabel(AppCategory cat) {
  switch (cat) {
  case AppCategory::All:
    return Tr(L"All", L"Semua");
  case AppCategory::Game:
    return Tr(L"Games", L"Game");
  case AppCategory::Browser:
    return L"Browser";
  case AppCategory::Video:
    return L"Video";
  case AppCategory::Audio:
    return L"Audio";
  case AppCategory::Design:
    return Tr(L"Design", L"Desain");
  case AppCategory::Code:
    return Tr(L"Code", L"Kode");
  case AppCategory::Office:
    return L"Office";
  case AppCategory::Tools:
    return L"Tools";
  case AppCategory::Folder:
    return Tr(L"Folders", L"Folder");
  default:
    return Tr(L"Other", L"Lainnya");
  }
}

std::wstring ToLowerStr(const std::wstring &s) {
  std::wstring out = s;
  for (wchar_t &ch : out) {
    ch = static_cast<wchar_t>(towlower(ch));
  }
  return out;
}

bool ContainsAny(const std::wstring &hay,
                 std::initializer_list<const wchar_t *> needles) {
  for (const wchar_t *n : needles) {
    if (hay.find(n) != std::wstring::npos)
      return true;
  }
  return false;
}

std::wstring GetExtensionLower(const std::wstring &path) {
  size_t slash = path.find_last_of(L"\\/");
  size_t dot = path.find_last_of(L'.');
  if (dot == std::wstring::npos ||
      (slash != std::wstring::npos && dot < slash)) {
    return L"";
  }
  return ToLowerStr(path.substr(dot));
}

bool IsVirtualShellPath(const std::wstring &path) {
  if (path.size() >= 2 && path[0] == L':' && path[1] == L':')
    return true;
  std::wstring low = ToLowerStr(path);
  return low.rfind(L"shell:", 0) == 0;
}

bool IsRecycleBinPath(const std::wstring &path) {
  return ToLowerStr(path).find(L"645ff040-5081-101b-9f08-00aa002f954e") !=
         std::wstring::npos;
}

std::wstring ExtractShellGuid(const std::wstring &path) {
  size_t open = path.find(L'{');
  size_t close = path.find(L'}');
  if (open != std::wstring::npos && close != std::wstring::npos &&
      close > open) {
    return path.substr(open, close - open + 1);
  }
  return L"";
}

bool SetDesktopSystemIconHidden(const std::wstring &guid, bool hide) {
  if (guid.empty())
    return false;
  HKEY hKey = nullptr;
  const wchar_t *regPath = L"Software\\Microsoft\\Windows\\CurrentVersion\\Expl"
                           L"orer\\HideDesktopIcons\\NewStartPanel";
  if (RegCreateKeyExW(HKEY_CURRENT_USER, regPath, 0, nullptr, 0, KEY_WRITE,
                      nullptr, &hKey, nullptr) != ERROR_SUCCESS) {
    return false;
  }
  DWORD val = hide ? 1u : 0u;
  LONG res = RegSetValueExW(hKey, guid.c_str(), 0, REG_DWORD,
                            reinterpret_cast<const BYTE *>(&val), sizeof(val));
  RegCloseKey(hKey);
  if (res == ERROR_SUCCESS) {
    HWND prog = FindWindowW(L"Progman", nullptr);
    HWND dv = prog ? FindWindowExW(prog, nullptr, L"SHELLDLL_DefView", nullptr)
                   : nullptr;
    if (dv) {
      SendMessageW(dv, WM_COMMAND, 0x7103, 0);
    }
    return true;
  }
  return false;
}

bool PathExistsOrVirtual(const std::wstring &path) {
  if (path.empty())
    return false;
  if (IsVirtualShellPath(path))
    return true;
  return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::wstring ExtractDisplayLabel(const std::wstring &path) {
  if (path.empty())
    return L"Item";
  if (IsVirtualShellPath(path)) {
    PIDLIST_ABSOLUTE pidl = nullptr;
    if (SUCCEEDED(
            SHParseDisplayName(path.c_str(), nullptr, &pidl, 0, nullptr)) &&
        pidl) {
      PWSTR disp = nullptr;
      std::wstring res;
      if (SUCCEEDED(SHGetNameFromIDList(pidl, SIGDN_NORMALDISPLAY, &disp)) &&
          disp) {
        res = disp;
        CoTaskMemFree(disp);
      }
      CoTaskMemFree(pidl);
      if (!res.empty())
        return res;
    }
    if (IsRecycleBinPath(path))
      return L"Recycle Bin";
    return path;
  }
  std::wstring p = path;
  while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/')) {
    p.pop_back();
  }
  size_t slash = p.find_last_of(L"\\/");
  std::wstring name = (slash == std::wstring::npos) ? p : p.substr(slash + 1);
  std::wstring low = ToLowerStr(name);
  if (low.size() > 4 && (low.substr(low.size() - 4) == L".lnk" ||
                         low.substr(low.size() - 4) == L".url")) {
    name = name.substr(0, name.size() - 4);
  }
  return name.empty() ? p : name;
}

std::wstring GetFileNameOnly(const std::wstring &path) {
  std::wstring p = path;
  while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/')) {
    p.pop_back();
  }
  size_t slash = p.find_last_of(L"\\/");
  return (slash == std::wstring::npos) ? p : p.substr(slash + 1);
}

bool IsDirectChildOfKnownFolder(const std::wstring &path,
                                REFKNOWNFOLDERID folderId) {
  PWSTR folder = nullptr;
  bool inside = false;
  if (SUCCEEDED(SHGetKnownFolderPath(folderId, 0, nullptr, &folder)) &&
      folder) {
    std::wstring d = ToLowerStr(folder);
    if (!d.empty() && d.back() != L'\\')
      d += L'\\';
    std::wstring p = ToLowerStr(path);
    while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/'))
      p.pop_back();
    if (p.size() > d.size() && p.compare(0, d.size(), d) == 0) {
      if (p.find(L'\\', d.size()) == std::wstring::npos) {
        inside = true;
      }
    }
    CoTaskMemFree(folder);
  }
  return inside;
}

bool IsProtectedSystemPath(const std::wstring &path) {
  std::wstring low = ToLowerStr(path);
  return (low.find(L"\\start menu\\") != std::wstring::npos ||
          low.find(L"\\windows\\") != std::wstring::npos ||
          low.find(L"\\program files") != std::wstring::npos ||
          low.find(L"\\programdata\\") != std::wstring::npos);
}

bool IsDirectDesktopEntry(const std::wstring &path) {
  if (IsProtectedSystemPath(path))
    return false;
  return IsDirectChildOfKnownFolder(path, FOLDERID_Desktop) ||
         IsDirectChildOfKnownFolder(path, FOLDERID_PublicDesktop);
}

bool IsExecutableExtension(const std::wstring &ext) {
  return ext == L".exe" || ext == L".bat" || ext == L".cmd" || ext == L".com" ||
         ext == L".msi";
}

struct ResolvedTarget {
  std::wstring targetPath;
  std::wstring arguments;
  std::wstring workDir;
  bool isApp = false;
  bool isFolder = false;
};

ResolvedTarget ResolveItemTarget(const std::wstring &path) {
  ResolvedTarget res{};
  res.targetPath = path;

  std::wstring ext = GetExtensionLower(path);
  if (ext == L".lnk") {
    IShellLinkW *psl = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr,
                                   CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&psl))) &&
        psl) {
      IPersistFile *ppf = nullptr;
      if (SUCCEEDED(psl->QueryInterface(IID_PPV_ARGS(&ppf))) && ppf) {
        if (SUCCEEDED(ppf->Load(path.c_str(), STGM_READ))) {
          wchar_t targetBuf[MAX_PATH * 4]{};
          wchar_t argsBuf[4096]{};
          wchar_t dirBuf[MAX_PATH * 4]{};
          if (SUCCEEDED(psl->GetPath(targetBuf,
                                     static_cast<int>(std::size(targetBuf)),
                                     nullptr, SLGP_RAWPATH)) &&
              targetBuf[0] != L'\0') {
            wchar_t expanded[MAX_PATH * 4]{};
            if (ExpandEnvironmentStringsW(
                    targetBuf, expanded,
                    static_cast<DWORD>(std::size(expanded))) > 0) {
              res.targetPath = expanded;
            } else {
              res.targetPath = targetBuf;
            }
          }
          if (SUCCEEDED(psl->GetArguments(
                  argsBuf, static_cast<int>(std::size(argsBuf))))) {
            res.arguments = argsBuf;
          }
          if (SUCCEEDED(psl->GetWorkingDirectory(
                  dirBuf, static_cast<int>(std::size(dirBuf))))) {
            res.workDir = dirBuf;
          }
        }
        ppf->Release();
      }
      psl->Release();
    }
  }

  DWORD attrs = GetFileAttributesW(res.targetPath.c_str());
  if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY)) {
    res.isFolder = true;
  } else if (IsExecutableExtension(GetExtensionLower(res.targetPath))) {
    res.isApp = true;
  }
  return res;
}

std::wstring ReadUrlShortcutTarget(const std::wstring &urlFilePath) {
  wchar_t buf[2048]{};
  GetPrivateProfileStringW(L"InternetShortcut", L"URL", L"", buf,
                           static_cast<DWORD>(std::size(buf)),
                           urlFilePath.c_str());
  return ToLowerStr(buf);
}

// Smart automatic app/file categorization (zero manual setup required,
// overrideable via right-click!)
AppCategory DetectAppCategory(const std::wstring &path,
                              const std::wstring &label) {
  if (IsVirtualShellPath(path)) {
    return AppCategory::Tools;
  }
  ResolvedTarget rt = ResolveItemTarget(path);
  if (rt.isFolder) {
    return AppCategory::Folder;
  }

  std::wstring ext = GetExtensionLower(path);
  std::wstring low = ToLowerStr(label + L" " + path + L" " + rt.targetPath);

  if (ext == L".url") {
    std::wstring url = ReadUrlShortcutTarget(path);
    if (ContainsAny(url, {L"steam://", L"com.epicgames", L"uplay://", L"roblox",
                          L"xbox"})) {
      return AppCategory::Game;
    }
    if (ContainsAny(url, {L"http://", L"https://"})) {
      return AppCategory::Browser;
    }
  }

  // Web Browsers
  if (ContainsAny(low, {L"chrome", L"msedge", L"firefox", L"brave", L"opera",
                        L"vivaldi", L"waterfox", L"thorium", L"tor browser",
                        L"zen browser", L"browser"})) {
    return AppCategory::Browser;
  }

  // Video Editing, Recording, Media Players
  if (ContainsAny(low, {L"premiere",    L"after effects", L"capcut",
                        L"davinci",     L"resolve",       L"vegas",
                        L"filmora",     L"handbrake",     L"obs studio",
                        L"obs64",       L"shotcut",       L"kdenlive",
                        L"clipchamp",   L"bandicam",      L"camtasia",
                        L"effectcraft", L"vlc",           L"mpv",
                        L"potplayer",   L"mpc-hc",        L"media player"}) ||
      ContainsAny(ext, {L".mp4", L".mkv", L".mov", L".avi", L".webm"})) {
    return AppCategory::Video;
  }

  // Audio / Music / Voice
  if (ContainsAny(low, {L"aimp", L"spotify", L"audacity", L"fl studio",
                        L"ableton", L"reaper", L"voicestudio", L"voicemeeter",
                        L"foobar", L"winamp", L"musicbee", L"itunes"}) ||
      ContainsAny(ext, {L".mp3", L".wav", L".flac", L".ogg"})) {
    return AppCategory::Audio;
  }

  // Design / 3D / Graphics
  if (ContainsAny(low, {L"photoshop", L"illustrator", L"figma", L"canva",
                        L"gimp", L"krita", L"inkscape", L"paint.net", L"corel",
                        L"affinity", L"aseprite", L"blender", L"cinema 4d",
                        L"3dsmax", L"maya", L"zbrush", L"lightroom"}) ||
      ContainsAny(ext, {L".psd", L".ai", L".fig", L".svg", L".png", L".jpg",
                        L".jpeg"})) {
    return AppCategory::Design;
  }

  // Coding / Dev / Modding IDEs
  if (ContainsAny(
          low, {L"vscode",   L"visual studio", L"antigravity",    L"cursor",
                L"intellij", L"pycharm",       L"android studio", L"webstorm",
                L"clion",    L"sublime",       L"notepad++",      L"unity",
                L"unreal",   L"godot",         L"github",         L"git bash",
                L"docker",   L"postman",       L"terminal",       L"powershell",
                L"python",   L"cmake"})) {
    return AppCategory::Code;
  }

  // Office / Documents / Print
  if (ContainsAny(low,
                  {L"onlyoffice", L"winword", L"excel", L"powerpnt", L"office",
                   L"wps", L"libreoffice", L"acrobat", L"foxit", L"notion",
                   L"obsidian", L"onenote", L"epson", L"manual", L"pdf"}) ||
      ContainsAny(ext, {L".pdf", L".doc", L".docx", L".xls", L".xlsx", L".ppt",
                        L".pptx", L".txt"})) {
    return AppCategory::Office;
  }

  // Games & Launchers
  if (ContainsAny(low, {L"steam",      L"epic games", L"riot",
                        L"valorant",   L"minecraft",  L"legacy launcher",
                        L"tlauncher",  L"gta",        L"zomboid",
                        L"assetto",    L"overcooked", L"moving out",
                        L"long drive", L"stronghold", L"eurotrucks",
                        L"ets2",       L"gameranger", L"lossless scaling",
                        L"roblox",     L"genshin",    L"honkai",
                        L"dota",       L"cs2",        L"pubg",
                        L"fifa",       L"pes",        L"ea app",
                        L"ubisoft",    L"gog galaxy", L"playnite",
                        L"retroarch",  L"ppsspp",     L"pcsx2",
                        L"rpcs3",      L"dolphin",    L"ucp3",
                        L"game"})) {
    return AppCategory::Game;
  }

  // System Tools & Utilities
  if (ContainsAny(low,
                  {L"afterburner", L"rivatuner",  L"power mode",   L"gpower",
                   L"3utools",     L"freebuff",   L"legendmirror", L"iriun",
                   L"7-zip",       L"winrar",     L"cpu-z",        L"gpu-z",
                   L"hwinfo",      L"everything", L"rufus",        L"anydesk",
                   L"teamviewer",  L"parsec",     L"scrcpy",       L"discord",
                   L"telegram",    L"whatsapp",   L"zerowall",     L"litewall",
                   L"cleaner",     L"switcher",   L"tweaker",      L"utility",
                   L"tool"})) {
    return AppCategory::Tools;
  }

  return AppCategory::Other;
}

bool AreAllAppShortcutsOrExes(const std::vector<std::wstring> &paths) {
  if (paths.empty())
    return false;
  for (const auto &p : paths) {
    std::wstring ext = GetExtensionLower(p);
    if (ext == L".url" || IsExecutableExtension(ext))
      continue;
    if (ext == L".lnk") {
      ResolvedTarget rt = ResolveItemTarget(p);
      if (rt.isApp)
        continue;
    }
    return false;
  }
  return true;
}

std::vector<std::wstring> ExtractPathsFromDataObject(IDataObject *pDataObj) {
  std::vector<std::wstring> paths;
  if (!pDataObj)
    return paths;

  FORMATETC fmt{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
  STGMEDIUM stg{};
  if (SUCCEEDED(pDataObj->GetData(&fmt, &stg))) {
    HDROP hDrop = static_cast<HDROP>(GlobalLock(stg.hGlobal));
    if (hDrop) {
      UINT count = DragQueryFileW(hDrop, 0xFFFFFFFF, nullptr, 0);
      for (UINT i = 0; i < count; ++i) {
        UINT len = DragQueryFileW(hDrop, i, nullptr, 0);
        if (len > 0) {
          std::wstring p(len, L'\0');
          DragQueryFileW(hDrop, i, p.data(), len + 1);
          paths.push_back(std::move(p));
        }
      }
      GlobalUnlock(stg.hGlobal);
    }
    ReleaseStgMedium(&stg);
  }

  if (!paths.empty())
    return paths;

  // Virtual Shell objects (Recycle Bin, This PC, Control Panel) use
  // CFSTR_SHELLIDLIST (CIDA)
  static UINT cfShellIdList = RegisterClipboardFormatW(CFSTR_SHELLIDLIST);
  FORMATETC fmtIdl{static_cast<CLIPFORMAT>(cfShellIdList), nullptr,
                   DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
  STGMEDIUM stgIdl{};
  if (SUCCEEDED(pDataObj->GetData(&fmtIdl, &stgIdl))) {
    auto *cida = static_cast<const CIDA *>(GlobalLock(stgIdl.hGlobal));
    if (cida && cida->cidl > 0) {
      const BYTE *base = reinterpret_cast<const BYTE *>(cida);
      PCIDLIST_ABSOLUTE parentPidl =
          reinterpret_cast<PCIDLIST_ABSOLUTE>(base + cida->aoffset[0]);
      for (UINT i = 0; i < cida->cidl; ++i) {
        PCUIDLIST_RELATIVE childPidl =
            reinterpret_cast<PCUIDLIST_RELATIVE>(base + cida->aoffset[i + 1]);
        PIDLIST_ABSOLUTE fullPidl = ILCombine(parentPidl, childPidl);
        if (fullPidl) {
          PWSTR parseName = nullptr;
          if (SUCCEEDED(SHGetNameFromIDList(
                  fullPidl, SIGDN_DESKTOPABSOLUTEPARSING, &parseName)) &&
              parseName) {
            paths.emplace_back(parseName);
            CoTaskMemFree(parseName);
          }
          CoTaskMemFree(fullPidl);
        }
      }
    }
    GlobalUnlock(stgIdl.hGlobal);
    ReleaseStgMedium(&stgIdl);
  }
  return paths;
}

std::wstring BuildUniqueDestPath(const std::wstring &dir,
                                 const std::wstring &fileName) {
  std::wstring candidate = dir + L"\\" + fileName;
  if (GetFileAttributesW(candidate.c_str()) == INVALID_FILE_ATTRIBUTES) {
    return candidate;
  }
  size_t dot = fileName.find_last_of(L'.');
  std::wstring stem =
      (dot == std::wstring::npos) ? fileName : fileName.substr(0, dot);
  std::wstring ext = (dot == std::wstring::npos) ? L"" : fileName.substr(dot);
  for (int i = 1; i < 999; ++i) {
    candidate = dir + L"\\" + stem + L"_" + std::to_wstring(i) + ext;
    if (GetFileAttributesW(candidate.c_str()) == INVALID_FILE_ATTRIBUTES) {
      return candidate;
    }
  }
  return dir + L"\\" + fileName;
}

bool MovePathToDest(const std::wstring &src, const std::wstring &dst) {
  if (IsProtectedSystemPath(src)) {
    return false; // Safety guard: never move Start Menu or OS system files
  }
  if (MoveFileExW(src.c_str(), dst.c_str(), MOVEFILE_COPY_ALLOWED)) {
    SHChangeNotify(SHCNE_DELETE, SHCNF_PATHW, src.c_str(), nullptr);
    return true;
  }
  if (GetLastError() == ERROR_ACCESS_DENIED) {
    std::wstring fromDoubleNull = src;
    fromDoubleNull.push_back(L'\0');
    fromDoubleNull.push_back(L'\0');
    std::wstring toDoubleNull = dst;
    toDoubleNull.push_back(L'\0');
    toDoubleNull.push_back(L'\0');

    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_MOVE;
    op.pFrom = fromDoubleNull.c_str();
    op.pTo = toDoubleNull.c_str();
    op.fFlags = FOF_NOCONFIRMMKDIR | FOF_ALLOWUNDO | FOF_NOCONFIRMATION;
    if (SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted) {
      return (GetFileAttributesW(dst.c_str()) != INVALID_FILE_ATTRIBUTES);
    }
  }
  return false;
}

void AddRoundedRectPath(Gdiplus::GraphicsPath &path, float x, float y, float w,
                        float h, float r) {
  float d = std::min(r * 2.0f, std::min(w, h));
  path.Reset();
  if (d <= 1.0f) {
    path.AddRectangle(Gdiplus::RectF(x, y, w, h));
    return;
  }
  path.AddArc(x, y, d, d, 180.0f, 90.0f);
  path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
  path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
  path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
  path.CloseFigure();
}

void AddChamferRectPath(Gdiplus::GraphicsPath &path, float x, float y, float w,
                        float h, float cut) {
  Gdiplus::PointF pts[6] = {
      {x + cut, y},         {x + w, y}, {x + w, y + h - cut},
      {x + w - cut, y + h}, {x, y + h}, {x, y + cut},
  };
  path.Reset();
  path.AddPolygon(pts, 6);
}

// Smooth damped harmonic spring integrator
void StepAppleSpring(float &pos, float &vel, float target, float stiffness,
                     float damping, float dt) {
  int subSteps = (dt > 0.016f) ? 2 : 1;
  float h = dt / static_cast<float>(subSteps);
  for (int s = 0; s < subSteps; ++s) {
    float acc = -stiffness * (pos - target) - damping * vel;
    vel += acc * h;
    pos += vel * h;
  }
}

// Smooth asymptotic rubber-band curve for swipe edge bounce
float AppleRubberBand(float offset, float dim) {
  constexpr float c = 0.55f;
  float a = std::fabs(offset);
  float d = std::max(1.0f, dim);
  float res = (a * d * c) / (d + c * a);
  return (offset < 0.0f) ? -res : res;
}

void DrawPodShellSurface(Gdiplus::Graphics &gfx, PodStyle style, int W, int H,
                         float sc, bool podBorderGlow) {
  if (style == PodStyle::MinimalHud) {
    // Borderless Tactical HUD matching Floating Clock above:
    // Alpha=1 interior is 100% invisible visually while remaining fully
    // interactive for hover, drag, wheel-scroll, right-click, and OLE drop!
    const float padX = std::min(8.0f * sc, static_cast<float>(W) * 0.25f);
    const float railW = std::max(2.0f, static_cast<float>(W) - padX * 2.0f);
    Gdiplus::SolidBrush hitFill(
        Gdiplus::Color(podBorderGlow ? 28 : 1, 8, 12, 18));
    gfx.FillRectangle(&hitFill, 0.0f, 0.0f, static_cast<float>(W),
                      static_cast<float>(H));

    const bool collapsedY = (H <= static_cast<int>(std::round(28.0f * sc)));
    const bool collapsedX = (W <= static_cast<int>(std::round(28.0f * sc)));

    if (collapsedY) {
      const float ry = static_cast<float>(H) * 0.5f;
      Gdiplus::Pen shPen(Gdiplus::Color(115, 0, 0, 0), 2.2f * sc);
      Gdiplus::Pen fgPen(
          Gdiplus::Color(podBorderGlow ? 240 : 155, 255, 255, 255), 1.3f * sc);
      gfx.DrawLine(&shPen, padX, ry + 1.0f * sc, padX + railW, ry + 1.0f * sc);
      gfx.DrawLine(&fgPen, padX, ry, padX + railW, ry);
      return;
    }
    if (collapsedX) {
      const float rx = static_cast<float>(W) * 0.5f;
      const float padY = std::min(10.0f * sc, static_cast<float>(H) * 0.2f);
      Gdiplus::Pen shPen(Gdiplus::Color(115, 0, 0, 0), 2.2f * sc);
      Gdiplus::Pen fgPen(
          Gdiplus::Color(podBorderGlow ? 240 : 155, 255, 255, 255), 1.3f * sc);
      gfx.DrawLine(&shPen, rx + 0.8f * sc, padY, rx + 0.8f * sc,
                   static_cast<float>(H) - padY);
      gfx.DrawLine(&fgPen, rx, padY, rx, static_cast<float>(H) - padY);
      return;
    }

    // Top architectural rail (identical visual language to clock 60s hairline)
    const float topY = 9.5f * sc;
    const float th = 3.2f * sc;
    Gdiplus::Pen railSh(Gdiplus::Color(115, 0, 0, 0), 2.2f * sc);
    Gdiplus::Pen railFg(
        Gdiplus::Color(podBorderGlow ? 245 : 150, 255, 255, 255), 1.25f * sc);
    gfx.DrawLine(&railSh, padX, topY + 1.0f * sc, padX + railW,
                 topY + 1.0f * sc);
    gfx.DrawLine(&railFg, padX, topY, padX + railW, topY);

    Gdiplus::Pen tickSh(Gdiplus::Color(120, 0, 0, 0), 1.6f * sc);
    Gdiplus::Pen tickFg(
        Gdiplus::Color(podBorderGlow ? 255 : 225, 255, 255, 255), 1.25f * sc);
    gfx.DrawLine(&tickSh, padX, topY - th + 1.0f * sc, padX,
                 topY + th + 1.0f * sc);
    gfx.DrawLine(&tickSh, padX + railW, topY - th + 1.0f * sc, padX + railW,
                 topY + th + 1.0f * sc);
    gfx.DrawLine(&tickFg, padX, topY - th, padX, topY + th);
    gfx.DrawLine(&tickFg, padX + railW, topY - th, padX + railW, topY + th);

    // Bottom architectural anchor rail + miniature corner L-ticks
    const float botY = static_cast<float>(H) - 5.5f * sc;
    const float cLen = 6.0f * sc;
    Gdiplus::Pen botSh(Gdiplus::Color(108, 0, 0, 0), 2.0f * sc);
    Gdiplus::Pen botFg(
        Gdiplus::Color(podBorderGlow ? 235 : 108, 255, 255, 255), 1.15f * sc);
    gfx.DrawLine(&botSh, padX, botY + 1.0f * sc, padX + railW,
                 botY + 1.0f * sc);
    gfx.DrawLine(&botFg, padX, botY, padX + railW, botY);

    // Crisp bottom-left & bottom-right micro L-brackets
    gfx.DrawLine(&tickSh, padX, botY - cLen + 1.0f * sc, padX,
                 botY + 1.0f * sc);
    gfx.DrawLine(&tickSh, padX, botY + 1.0f * sc, padX + cLen,
                 botY + 1.0f * sc);
    gfx.DrawLine(&tickSh, padX + railW, botY - cLen + 1.0f * sc, padX + railW,
                 botY + 1.0f * sc);
    gfx.DrawLine(&tickSh, padX + railW - cLen, botY + 1.0f * sc, padX + railW,
                 botY + 1.0f * sc);

    gfx.DrawLine(&tickFg, padX, botY - cLen, padX, botY);
    gfx.DrawLine(&tickFg, padX, botY, padX + cLen, botY);
    gfx.DrawLine(&tickFg, padX + railW, botY - cLen, padX + railW, botY);
    gfx.DrawLine(&tickFg, padX + railW - cLen, botY, padX + railW, botY);
    return;
  }

  const float m = 2.0f * sc;
  const float bw = std::max(2.0f, W - m * 2.0f);
  const float bh = std::max(2.0f, H - m * 2.0f);

  Gdiplus::GraphicsPath shellPath;
  if (style == PodStyle::ObsidianHud) {
    AddRoundedRectPath(shellPath, m, m, bw, bh, 3.0f * sc);
  } else if (style == PodStyle::ChamferStealth) {
    float cut = std::min(18.0f * sc, std::min(bw, bh) * 0.42f);
    AddChamferRectPath(shellPath, m, m, bw, bh, cut);
  } else {
    float rad = std::min(20.0f * sc, std::min(bw, bh) * 0.45f);
    AddRoundedRectPath(shellPath, m, m, bw, bh, rad);
  }

  BYTE topAlpha = (style == PodStyle::FrostedGhost)
                      ? 148
                      : (style == PodStyle::ChamferStealth ? 194 : 178);
  BYTE botAlpha = (style == PodStyle::FrostedGhost)
                      ? 166
                      : (style == PodStyle::ChamferStealth ? 210 : 196);
  if (podBorderGlow) {
    topAlpha = static_cast<BYTE>(std::min(232, topAlpha + 28));
    botAlpha = static_cast<BYTE>(std::min(240, botAlpha + 26));
  }

  Gdiplus::LinearGradientBrush bgBrush(
      Gdiplus::PointF(m, m), Gdiplus::PointF(m, m + bh),
      Gdiplus::Color(topAlpha, 9, 11, 16), Gdiplus::Color(botAlpha, 5, 6, 10));
  gfx.FillPath(&bgBrush, &shellPath);

  {
    Gdiplus::GraphicsState gs = gfx.Save();
    gfx.SetClip(&shellPath);
    if (style == PodStyle::ObsidianHud || style == PodStyle::ChamferStealth) {
      Gdiplus::Pen scanPen(Gdiplus::Color(6, 255, 255, 255), 1.0f);
      int step = std::max(3, static_cast<int>(std::round(4.0f * sc)));
      for (int y = static_cast<int>(m); y < H; y += step) {
        gfx.DrawLine(&scanPen, m, static_cast<float>(y), m + bw,
                     static_cast<float>(y));
      }
    } else {
      Gdiplus::LinearGradientBrush sheen(
          Gdiplus::PointF(m, m),
          Gdiplus::PointF(m, m + std::min(52.0f * sc, bh)),
          Gdiplus::Color(24, 255, 255, 255), Gdiplus::Color(0, 255, 255, 255));
      gfx.FillRectangle(&sheen, m, m, bw, std::min(52.0f * sc, bh));
    }
    gfx.Restore(gs);
  }

  if (style == PodStyle::ObsidianHud) {
    Gdiplus::Pen borderPen(
        Gdiplus::Color(podBorderGlow ? 190 : 52, 255, 255, 255), 1.0f * sc);
    gfx.DrawPath(&borderPen, &shellPath);
    Gdiplus::Pen cornerPen(
        Gdiplus::Color(podBorderGlow ? 255 : 225, 255, 255, 255), 1.8f * sc);
    float c = std::min(13.0f * sc, std::min(bw, bh) * 0.42f);
    gfx.DrawLine(&cornerPen, m, m + c, m, m);
    gfx.DrawLine(&cornerPen, m, m, m + c, m);
    gfx.DrawLine(&cornerPen, m + bw - c, m, m + bw, m);
    gfx.DrawLine(&cornerPen, m + bw, m, m + bw, m + c);
    gfx.DrawLine(&cornerPen, m, m + bh - c, m, m + bh);
    gfx.DrawLine(&cornerPen, m, m + bh, m + c, m + bh);
    gfx.DrawLine(&cornerPen, m + bw - c, m + bh, m + bw, m + bh);
    gfx.DrawLine(&cornerPen, m + bw, m + bh - c, m + bw, m + bh);
  } else if (style == PodStyle::ChamferStealth) {
    Gdiplus::Pen borderPen(
        Gdiplus::Color(podBorderGlow ? 215 : 88, 235, 240, 248), 1.25f * sc);
    gfx.DrawPath(&borderPen, &shellPath);
    float cut = std::min(18.0f * sc, std::min(bw, bh) * 0.42f);
    Gdiplus::Pen bevelPen(
        Gdiplus::Color(podBorderGlow ? 255 : 220, 255, 255, 255), 1.8f * sc);
    gfx.DrawLine(&bevelPen, m, m + cut, m + cut, m);
    gfx.DrawLine(&bevelPen, m + bw - cut, m + bh, m + bw, m + bh - cut);
  } else {
    Gdiplus::LinearGradientBrush borderBrush(
        Gdiplus::PointF(m, m), Gdiplus::PointF(m, m + bh),
        Gdiplus::Color(podBorderGlow ? 235 : 84, 255, 255, 255),
        Gdiplus::Color(podBorderGlow ? 165 : 28, 255, 255, 255));
    Gdiplus::Pen borderPen(&borderBrush, (podBorderGlow ? 1.6f : 1.15f) * sc);
    gfx.DrawPath(&borderPen, &shellPath);
  }
}

std::unique_ptr<Gdiplus::Bitmap> CreateArgbBitmapFromHIcon(HICON hIcon) {
  if (!hIcon)
    return nullptr;
  ICONINFO ii{};
  if (!GetIconInfo(hIcon, &ii))
    return nullptr;

  BITMAP bm{};
  int w = 32, h = 32;
  if (ii.hbmColor && GetObjectW(ii.hbmColor, sizeof(bm), &bm) > 0) {
    w = bm.bmWidth;
    h = std::abs(bm.bmHeight);
  }
  if (w <= 0 || h <= 0) {
    if (ii.hbmColor)
      DeleteObject(ii.hbmColor);
    if (ii.hbmMask)
      DeleteObject(ii.hbmMask);
    return nullptr;
  }

  std::vector<DWORD> colorPixels(
      static_cast<size_t>(w) * static_cast<size_t>(h), 0);
  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bi.bmiHeader.biWidth = w;
  bi.bmiHeader.biHeight = -h;
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;

  HDC hdc = GetDC(nullptr);
  bool gotColor =
      ii.hbmColor && GetDIBits(hdc, ii.hbmColor, 0, static_cast<UINT>(h),
                               colorPixels.data(), &bi, DIB_RGB_COLORS) > 0;
  if (gotColor) {
    bool hasAlpha = false;
    for (DWORD px : colorPixels) {
      if ((px & 0xFF000000u) != 0) {
        hasAlpha = true;
        break;
      }
    }
    if (!hasAlpha && ii.hbmMask) {
      std::vector<DWORD> maskPixels(
          static_cast<size_t>(w) * static_cast<size_t>(h), 0);
      if (GetDIBits(hdc, ii.hbmMask, 0, static_cast<UINT>(h), maskPixels.data(),
                    &bi, DIB_RGB_COLORS) > 0) {
        for (size_t i = 0; i < colorPixels.size(); ++i) {
          bool transparent = (maskPixels[i] & 0x00FFFFFFu) != 0;
          colorPixels[i] = transparent ? 0u : (colorPixels[i] | 0xFF000000u);
        }
      }
    }
  }
  ReleaseDC(nullptr, hdc);

  if (ii.hbmColor)
    DeleteObject(ii.hbmColor);
  if (ii.hbmMask)
    DeleteObject(ii.hbmMask);
  if (!gotColor)
    return nullptr;

  auto bmp = std::make_unique<Gdiplus::Bitmap>(w, h, PixelFormat32bppARGB);
  Gdiplus::Rect rect(0, 0, w, h);
  Gdiplus::BitmapData bd{};
  if (bmp->LockBits(&rect, Gdiplus::ImageLockModeWrite, PixelFormat32bppARGB,
                    &bd) == Gdiplus::Ok) {
    for (int y = 0; y < h; ++y) {
      std::memcpy(static_cast<BYTE *>(bd.Scan0) + y * bd.Stride,
                  colorPixels.data() +
                      static_cast<size_t>(y) * static_cast<size_t>(w),
                  static_cast<size_t>(w) * 4);
    }
    bmp->UnlockBits(&bd);
  }
  return bmp;
}

void PresentPodBackBuffer(HWND hwnd, HDC backDc, int w, int h) {
  if (!hwnd || !IsWindow(hwnd) || !backDc || w <= 0 || h <= 0)
    return;
  HDC screenDc = GetDC(nullptr);
  POINT ptSrc{0, 0};
  SIZE sz{w, h};
  BLENDFUNCTION bf{};
  bf.BlendOp = AC_SRC_OVER;
  bf.SourceConstantAlpha = 255;
  bf.AlphaFormat = AC_SRC_ALPHA;
  UpdateLayeredWindow(hwnd, screenDc, nullptr, &sz, backDc, &ptSrc, 0, &bf,
                      ULW_ALPHA);
  ReleaseDC(nullptr, screenDc);
}

Gdiplus::Font *CreateCrispFontRaw(float pxSize, bool bold = false) {
  int style = bold ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular;
  static const wchar_t *kFontPrefs[] = {
      L"SF Pro Text",
      L"SF Pro Display",
      L"Inter",
      L"Segoe UI Semibold",
      L"Segoe UI",
  };
  for (const wchar_t *fam : kFontPrefs) {
    Gdiplus::FontFamily ff(fam);
    if (ff.IsAvailable()) {
      return new Gdiplus::Font(&ff, pxSize, style, Gdiplus::UnitPixel);
    }
  }
  Gdiplus::FontFamily fallback(L"Segoe UI");
  return new Gdiplus::Font(&fallback, pxSize, style, Gdiplus::UnitPixel);
}

struct TextClipRect {
  float left = 0.0f;
  float top = 0.0f;
  float right = 0.0f;
  float bottom = 0.0f;
};

struct RgbaColor {
  BYTE r = 255;
  BYTE g = 255;
  BYTE b = 255;
  BYTE a = 255;
};

struct PendingTextDraw {
  std::wstring text;
  IDWriteTextFormat *fmt = nullptr;
  float x = 0.0f;
  float y = 0.0f;
  float w = 0.0f;
  float h = 0.0f;
  BYTE alpha = 255;
  bool softHalo = false;
  bool strongHalo = false;
  bool hasClip = false;
  TextClipRect clip{};
};

inline void BlendPixelPremul(uint32_t *bits, int bufW, int bufH, int x, int y,
                             BYTE r, BYTE g, BYTE b, BYTE a) {
  if (a == 0 || x < 0 || y < 0 || x >= bufW || y >= bufH)
    return;
  const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(bufW) +
                     static_cast<size_t>(x);
  const uint32_t sa = a;
  if (sa == 255u) {
    bits[idx] = static_cast<uint32_t>(b) | (static_cast<uint32_t>(g) << 8) |
                (static_cast<uint32_t>(r) << 16) | 0xFF000000u;
    return;
  }
  const uint32_t invA = 255u - sa;
  const uint32_t dst = bits[idx];
  const uint32_t dB = dst & 0xFFu;
  const uint32_t dG = (dst >> 8) & 0xFFu;
  const uint32_t dR = (dst >> 16) & 0xFFu;
  const uint32_t dA = (dst >> 24) & 0xFFu;
  const uint32_t oB = (static_cast<uint32_t>(b) * sa + dB * invA + 127u) / 255u;
  const uint32_t oG = (static_cast<uint32_t>(g) * sa + dG * invA + 127u) / 255u;
  const uint32_t oR = (static_cast<uint32_t>(r) * sa + dR * invA + 127u) / 255u;
  const uint32_t oA = sa + ((dA * invA + 127u) / 255u);
  bits[idx] = oB | (oG << 8) | (oR << 16) | (oA << 24);
}

const BYTE *GetAppleCoverageLut() {
  static BYTE lut[256]{};
  static bool init = false;
  if (!init) {
    // Matches Apple CoreText optical gamma 1.8 / enhancedContrast 0.16 stem
    // lift so thin white strokes stay razor-crisp on both bright & dark walls.
    for (int i = 0; i < 256; ++i) {
      double n = static_cast<double>(i) / 255.0;
      double v = std::pow(n, 0.88);
      lut[i] = static_cast<BYTE>(std::clamp(static_cast<int>(std::lround(v * 255.0)), 0, 255));
    }
    init = true;
  }
  return lut;
}

// Pure DirectWrite-to-DIB text renderer (eliminates d2d1.dll + D3D10Warp.dll
// and 4-8 WARP threads while preserving 100% Apple CoreText glyph fidelity!)
class DibTextRenderer final : public IDWriteTextRenderer {
public:
  DibTextRenderer(IDWriteFactory *factory, void *bits, int bufW, int bufH,
                  std::vector<BYTE> &scratch)
      : m_factory(factory), m_bits(static_cast<uint32_t *>(bits)), m_bufW(bufW),
        m_bufH(bufH), m_scratch(scratch), m_lut(GetAppleCoverageLut()) {}

  void SetPass(RgbaColor color, int clipL, int clipT, int clipR, int clipB) {
    m_color = color;
    m_clipL = std::clamp(clipL, 0, m_bufW);
    m_clipT = std::clamp(clipT, 0, m_bufH);
    m_clipR = std::clamp(clipR, 0, m_bufW);
    m_clipB = std::clamp(clipB, 0, m_bufH);
  }

  STDMETHODIMP QueryInterface(REFIID riid, void **ppv) override {
    if (!ppv)
      return E_POINTER;
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IDWritePixelSnapping) ||
        riid == __uuidof(IDWriteTextRenderer)) {
      *ppv = static_cast<IDWriteTextRenderer *>(this);
      return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
  }
  STDMETHODIMP_(ULONG) AddRef() override { return 1; }
  STDMETHODIMP_(ULONG) Release() override { return 1; }

  STDMETHODIMP IsPixelSnappingDisabled(void *, BOOL *isDisabled) override {
    if (!isDisabled)
      return E_POINTER;
    *isDisabled = FALSE;
    return S_OK;
  }

  STDMETHODIMP GetCurrentTransform(void *, DWRITE_MATRIX *transform) override {
    if (!transform)
      return E_POINTER;
    transform->m11 = 1.0f;
    transform->m12 = 0.0f;
    transform->m21 = 0.0f;
    transform->m22 = 1.0f;
    transform->dx = 0.0f;
    transform->dy = 0.0f;
    return S_OK;
  }

  STDMETHODIMP GetPixelsPerDip(void *, FLOAT *pixelsPerDip) override {
    if (!pixelsPerDip)
      return E_POINTER;
    *pixelsPerDip = 1.0f;
    return S_OK;
  }

  STDMETHODIMP DrawGlyphRun(void *, FLOAT baselineOriginX,
                            FLOAT baselineOriginY,
                            DWRITE_MEASURING_MODE measuringMode,
                            DWRITE_GLYPH_RUN const *glyphRun,
                            DWRITE_GLYPH_RUN_DESCRIPTION const *,
                            IUnknown *) override {
    if (!m_factory || !m_bits || !glyphRun || glyphRun->glyphCount == 0 ||
        m_color.a == 0 || m_clipL >= m_clipR || m_clipT >= m_clipB) {
      return S_OK;
    }

    IDWriteGlyphRunAnalysis *analysis = nullptr;
    HRESULT hr = m_factory->CreateGlyphRunAnalysis(
        glyphRun, 1.0f, nullptr, DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC,
        measuringMode, baselineOriginX, baselineOriginY, &analysis);
    if (FAILED(hr) || !analysis)
      return S_OK;

    DWRITE_TEXTURE_TYPE texType = DWRITE_TEXTURE_CLEARTYPE_3x1;
    RECT bounds{};
    hr = analysis->GetAlphaTextureBounds(texType, &bounds);
    if (FAILED(hr) || bounds.right <= bounds.left ||
        bounds.bottom <= bounds.top) {
      texType = DWRITE_TEXTURE_ALIASED_1x1;
      hr = analysis->GetAlphaTextureBounds(texType, &bounds);
      if (FAILED(hr) || bounds.right <= bounds.left ||
          bounds.bottom <= bounds.top) {
        analysis->Release();
        return S_OK;
      }
    }

    const int tw = bounds.right - bounds.left;
    const int th = bounds.bottom - bounds.top;
    const int stride =
        (texType == DWRITE_TEXTURE_CLEARTYPE_3x1) ? (tw * 3) : tw;
    const size_t needed =
        static_cast<size_t>(stride) * static_cast<size_t>(th);
    if (m_scratch.size() < needed) {
      m_scratch.resize(needed);
    }

    hr = analysis->CreateAlphaTexture(texType, &bounds, m_scratch.data(),
                                      static_cast<UINT32>(needed));
    analysis->Release();
    if (FAILED(hr))
      return S_OK;

    const int x0 = std::max(static_cast<int>(bounds.left), m_clipL);
    const int y0 = std::max(static_cast<int>(bounds.top), m_clipT);
    const int x1 = std::min(static_cast<int>(bounds.right), m_clipR);
    const int y1 = std::min(static_cast<int>(bounds.bottom), m_clipB);
    if (x0 >= x1 || y0 >= y1)
      return S_OK;

    const uint32_t cR = m_color.r;
    const uint32_t cG = m_color.g;
    const uint32_t cB = m_color.b;
    const uint32_t cA = m_color.a;
    const bool isRgb3 = (texType == DWRITE_TEXTURE_CLEARTYPE_3x1);

    for (int y = y0; y < y1; ++y) {
      const BYTE *srcRow =
          m_scratch.data() + static_cast<size_t>(y - bounds.top) * stride;
      uint32_t *dstRow =
          m_bits + static_cast<size_t>(y) * static_cast<size_t>(m_bufW);
      for (int x = x0; x < x1; ++x) {
        const int sx = x - bounds.left;
        uint32_t rawCov = 0;
        if (isRgb3) {
          const BYTE *p = srcRow + static_cast<size_t>(sx) * 3;
          rawCov = (static_cast<uint32_t>(p[0]) * 77u +
                    static_cast<uint32_t>(p[1]) * 150u +
                    static_cast<uint32_t>(p[2]) * 29u + 128u) >>
                   8;
        } else {
          rawCov = srcRow[sx];
        }
        if (rawCov == 0u)
          continue;
        const uint32_t cov = m_lut[rawCov];
        const uint32_t sa = (cov * cA + 127u) / 255u;
        if (sa == 0u)
          continue;
        const uint32_t invA = 255u - sa;
        const uint32_t dst = dstRow[x];
        const uint32_t dB = dst & 0xFFu;
        const uint32_t dG = (dst >> 8) & 0xFFu;
        const uint32_t dR = (dst >> 16) & 0xFFu;
        const uint32_t dA = (dst >> 24) & 0xFFu;
        const uint32_t oB = (cB * sa + dB * invA + 127u) / 255u;
        const uint32_t oG = (cG * sa + dG * invA + 127u) / 255u;
        const uint32_t oR = (cR * sa + dR * invA + 127u) / 255u;
        const uint32_t oA = sa + ((dA * invA + 127u) / 255u);
        dstRow[x] = oB | (oG << 8) | (oR << 16) | (oA << 24);
      }
    }
    return S_OK;
  }

  STDMETHODIMP DrawUnderline(void *, FLOAT, FLOAT, DWRITE_UNDERLINE const *,
                             IUnknown *) override {
    return S_OK;
  }
  STDMETHODIMP DrawStrikethrough(void *, FLOAT, FLOAT,
                                 DWRITE_STRIKETHROUGH const *,
                                 IUnknown *) override {
    return S_OK;
  }
  STDMETHODIMP DrawInlineObject(void *clientDrawingContext, FLOAT originX,
                                FLOAT originY,
                                IDWriteInlineObject *inlineObject,
                                BOOL isSideways, BOOL isRightToLeft,
                                IUnknown *clientDrawingEffect) override {
    if (!inlineObject)
      return S_OK;
    return inlineObject->Draw(clientDrawingContext, this, originX, originY,
                              isSideways, isRightToLeft, clientDrawingEffect);
  }

private:
  IDWriteFactory *m_factory = nullptr;
  uint32_t *m_bits = nullptr;
  int m_bufW = 0;
  int m_bufH = 0;
  std::vector<BYTE> &m_scratch;
  const BYTE *m_lut = nullptr;
  RgbaColor m_color{};
  int m_clipL = 0;
  int m_clipT = 0;
  int m_clipR = 0;
  int m_clipB = 0;
};

void DrawAppleTextItem(IDWriteFactory *factory, DibTextRenderer &renderer,
                       const PendingTextDraw &td, float sc) {
  if (!factory || !td.fmt || td.text.empty() || td.w <= 0.0f || td.h <= 0.0f)
    return;

  IDWriteTextLayout *layout = nullptr;
  if (FAILED(factory->CreateTextLayout(
          td.text.c_str(), static_cast<UINT32>(td.text.size()), td.fmt, td.w,
          td.h, &layout)) ||
      !layout) {
    return;
  }

  auto drawPass = [&](float ox, float oy, RgbaColor col) {
    int cL = static_cast<int>(std::floor(ox));
    int cT = static_cast<int>(std::floor(oy));
    int cR = static_cast<int>(std::ceil(ox + td.w));
    int cB = static_cast<int>(std::ceil(oy + td.h));
    if (td.hasClip) {
      cL = std::max(cL, static_cast<int>(std::floor(td.clip.left)));
      cT = std::max(cT, static_cast<int>(std::floor(td.clip.top)));
      cR = std::min(cR, static_cast<int>(std::ceil(td.clip.right)));
      cB = std::min(cB, static_cast<int>(std::ceil(td.clip.bottom)));
    }
    renderer.SetPass(col, cL, cT, cR, cB);
    layout->Draw(nullptr, &renderer, ox, oy);
  };

  const float aNorm = static_cast<float>(td.alpha) / 255.0f;
  if (td.strongHalo) {
    // Rich 5-tap optical shadow matching the Floating Clock HUD so borderless
    // white text stays crisp over bright silver/white AND dark wallpapers.
    const float sx = 0.80f * sc;
    const float syUp = -0.30f * sc;
    const float syMid = 0.80f * sc;
    const float syDrop = 1.45f * sc;
    const BYTE aHalo = static_cast<BYTE>(std::lround(0.24f * aNorm * 255.0f));
    const BYTE aDrop = static_cast<BYTE>(std::lround(0.52f * aNorm * 255.0f));
    drawPass(td.x - sx, td.y + syMid, RgbaColor{4, 6, 11, aHalo});
    drawPass(td.x + sx, td.y + syMid, RgbaColor{4, 6, 11, aHalo});
    drawPass(td.x, td.y + syUp, RgbaColor{4, 6, 11, aHalo});
    drawPass(td.x, td.y + syDrop, RgbaColor{2, 4, 8, aDrop});
  } else if (td.softHalo) {
    const float sx = 0.55f * sc;
    const float sy1 = 0.85f * sc;
    const float sy2 = 1.15f * sc;
    const BYTE aSide = static_cast<BYTE>(std::lround(0.22f * aNorm * 255.0f));
    const BYTE aMain = static_cast<BYTE>(std::lround(0.42f * aNorm * 255.0f));
    drawPass(td.x - sx, td.y + sy1, RgbaColor{0, 0, 0, aSide});
    drawPass(td.x + sx, td.y + sy1, RgbaColor{0, 0, 0, aSide});
    drawPass(td.x, td.y + sy2, RgbaColor{0, 0, 0, aMain});
  } else {
    const float sy = 0.75f * sc;
    const BYTE aSub = static_cast<BYTE>(std::lround(0.26f * aNorm * 255.0f));
    drawPass(td.x, td.y + sy, RgbaColor{0, 0, 0, aSub});
  }

  drawPass(td.x, td.y, RgbaColor{251, 252, 255, td.alpha});
  layout->Release();
}

void TrimProcessMemoryOptimized(bool compactHeaps) {
  if (compactHeaps) {
    // HeapOptimizeResources (3): instruct Windows LFH to decommit unused heap
    // segments back to OS so Private Bytes drop too, not just Working Set!
    struct HeapOptimizeInfo {
      DWORD Version;
      DWORD Flags;
    };
    HeapOptimizeInfo hoi{1u, 0u};
    HeapSetInformation(nullptr, static_cast<HEAP_INFORMATION_CLASS>(3), &hoi,
                       sizeof(hoi));
  }
  SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1),
                           static_cast<SIZE_T>(-1));
}

RECT GetWorkArea() {
  POINT pt{0, 0};
  HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
  MONITORINFO mi{};
  mi.cbSize = sizeof(mi);
  if (GetMonitorInfoW(mon, &mi)) {
    return mi.rcWork;
  }
  return RECT{0, 0, GetSystemMetrics(SM_CXSCREEN),
              GetSystemMetrics(SM_CYSCREEN)};
}

std::wstring GetUserDesktopDirectory() {
  PWSTR desk = nullptr;
  std::wstring res;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &desk)) &&
      desk) {
    res = desk;
    CoTaskMemFree(desk);
  }
  return res;
}

bool GetDesktopFolderView(IFolderView **outView, IShellFolder **outFolder) {
  if (!outView)
    return false;
  *outView = nullptr;
  if (outFolder)
    *outFolder = nullptr;

  IShellWindows *psw = nullptr;
  if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER,
                              IID_PPV_ARGS(&psw))) ||
      !psw) {
    return false;
  }

  bool ok = false;
  VARIANT vEmpty{};
  VariantInit(&vEmpty);
  long lhwnd = 0;
  IDispatch *pdisp = nullptr;
  if (SUCCEEDED(psw->FindWindowSW(&vEmpty, &vEmpty, SWC_DESKTOP, &lhwnd,
                                  SWFO_NEEDDISPATCH, &pdisp)) &&
      pdisp) {
    IServiceProvider *psp = nullptr;
    if (SUCCEEDED(pdisp->QueryInterface(IID_PPV_ARGS(&psp))) && psp) {
      IShellBrowser *psb = nullptr;
      if (SUCCEEDED(
              psp->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&psb))) &&
          psb) {
        IShellView *psv = nullptr;
        if (SUCCEEDED(psb->QueryActiveShellView(&psv)) && psv) {
          if (SUCCEEDED(psv->QueryInterface(IID_PPV_ARGS(outView))) &&
              *outView) {
            if (outFolder) {
              (*outView)->GetFolder(IID_PPV_ARGS(outFolder));
            }
            ok = true;
          }
          psv->Release();
        }
        psb->Release();
      }
      psp->Release();
    }
    pdisp->Release();
  }
  psw->Release();
  return ok;
}

bool RectsOverlap(const RECT &a, const RECT &b) {
  return (a.left < b.right && a.right > b.left && a.top < b.bottom &&
          a.bottom > b.top);
}

HWND FindDesktopDefView() {
  HWND progman = FindWindowW(L"Progman", nullptr);
  HWND defView =
      progman ? FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr)
              : nullptr;
  if (defView)
    return defView;

  HWND found = nullptr;
  EnumWindows(
      [](HWND h, LPARAM lp) -> BOOL {
        HWND dv = FindWindowExW(h, nullptr, L"SHELLDLL_DefView", nullptr);
        if (dv) {
          *reinterpret_cast<HWND *>(lp) = dv;
          return FALSE;
        }
        return TRUE;
      },
      reinterpret_cast<LPARAM>(&found));
  return found;
}

} // namespace

class PodDropTarget final : public IDropTarget {
public:
  PodDropTarget(DesktopPodsManager *mgr, HWND hwnd)
      : m_refCount(1), m_mgr(mgr), m_hwnd(hwnd) {}

  void Detach() {
    m_mgr = nullptr;
    m_hwnd = nullptr;
    m_cachedPaths.clear();
  }

  STDMETHODIMP QueryInterface(REFIID riid, void **ppv) override {
    if (!ppv)
      return E_POINTER;
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IDropTarget)) {
      *ppv = static_cast<IDropTarget *>(this);
      AddRef();
      return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
  }

  STDMETHODIMP_(ULONG) AddRef() override {
    return static_cast<ULONG>(
        m_refCount.fetch_add(1, std::memory_order_relaxed) + 1);
  }

  STDMETHODIMP_(ULONG) Release() override {
    ULONG c = static_cast<ULONG>(
        m_refCount.fetch_sub(1, std::memory_order_acq_rel) - 1);
    if (c == 0)
      delete this;
    return c;
  }

  STDMETHODIMP DragEnter(IDataObject *pDataObj, DWORD /*grfKeyState*/,
                         POINTL pt, DWORD *pdwEffect) override {
    if (!pdwEffect)
      return E_POINTER;
    m_cachedPaths = ExtractPathsFromDataObject(pDataObj);
    if (!m_cachedPaths.empty() && m_mgr && m_hwnd) {
      *pdwEffect = m_mgr->OnOleDragUpdate(m_hwnd, POINT{pt.x, pt.y},
                                          m_cachedPaths, true);
    } else {
      *pdwEffect = DROPEFFECT_NONE;
    }
    return S_OK;
  }

  STDMETHODIMP DragOver(DWORD /*grfKeyState*/, POINTL pt,
                        DWORD *pdwEffect) override {
    if (!pdwEffect)
      return E_POINTER;
    if (!m_cachedPaths.empty() && m_mgr && m_hwnd) {
      *pdwEffect = m_mgr->OnOleDragUpdate(m_hwnd, POINT{pt.x, pt.y},
                                          m_cachedPaths, true);
    } else {
      *pdwEffect = DROPEFFECT_NONE;
    }
    return S_OK;
  }

  STDMETHODIMP DragLeave() override {
    if (m_mgr && m_hwnd) {
      m_mgr->OnOleDragUpdate(m_hwnd, POINT{0, 0}, {}, false);
    }
    m_cachedPaths.clear();
    return S_OK;
  }

  STDMETHODIMP Drop(IDataObject *pDataObj, DWORD /*grfKeyState*/, POINTL pt,
                    DWORD *pdwEffect) override {
    if (!pdwEffect)
      return E_POINTER;
    std::vector<std::wstring> paths = ExtractPathsFromDataObject(pDataObj);
    if (paths.empty())
      paths = m_cachedPaths;
    m_cachedPaths.clear();

    if (m_mgr && m_hwnd) {
      m_mgr->OnOleDragUpdate(m_hwnd, POINT{0, 0}, {}, false);
      if (!paths.empty()) {
        *pdwEffect = m_mgr->OnOleDrop(m_hwnd, POINT{pt.x, pt.y}, paths);
        return S_OK;
      }
    }
    *pdwEffect = DROPEFFECT_NONE;
    return S_OK;
  }

private:
  std::atomic<LONG> m_refCount;
  DesktopPodsManager *m_mgr = nullptr;
  HWND m_hwnd = nullptr;
  std::vector<std::wstring> m_cachedPaths;
};

DesktopPodsManager::~DesktopPodsManager() { Shutdown(); }

RECT DesktopPodsManager::GetActiveWorkArea() const {
  if (m_hasCustomWorkArea &&
      (m_targetWorkArea.right - m_targetWorkArea.left) >= 320 &&
      (m_targetWorkArea.bottom - m_targetWorkArea.top) >= 240) {
    return m_targetWorkArea;
  }
  return GetWorkArea();
}

void DesktopPodsManager::RefreshDpiScale() {
  HDC hdc = GetDC(nullptr);
  int dpi = hdc ? GetDeviceCaps(hdc, LOGPIXELSX) : 96;
  if (hdc)
    ReleaseDC(nullptr, hdc);
  float dpiScale = std::max(1.0f, static_cast<float>(dpi) / 96.0f);

  RECT work = GetActiveWorkArea();
  float workW = static_cast<float>(std::max<LONG>(320, work.right - work.left));
  float workH = static_cast<float>(std::max<LONG>(240, work.bottom - work.top));

  // Ensure Pod (272px base W) + Clock (462px combined H) never overflow ANY
  // desktop resolution (800x600, 720p, 1366x768, 1080p, 1440p, 4K, ultrawide, portrait)
  float maxSafeScale =
      std::min((workW * 0.44f) / 272.0f, (workH * 0.72f) / 462.0f);
  maxSafeScale = std::max(0.55f, maxSafeScale);

  float effScale = dpiScale;
  if (m_uiScalePercent > 0) {
    effScale = dpiScale * (static_cast<float>(m_uiScalePercent) / 100.0f);
  } else {
    // Auto mode: lift gently on high-res 100% DPI screens (1440p/4K) while
    // keeping 1080p@150% untouched and gracefully scaling down on 720p/768p.
    float resFloor = (workH / 1080.0f) * 0.92f;
    effScale = std::max(dpiScale, resFloor);
  }
  m_cachedDpiScale = std::clamp(effScale, 0.55f, maxSafeScale);
}

float DesktopPodsManager::GetDpiScale() const {
  if (m_cachedDpiScale <= 0.0f) {
    const_cast<DesktopPodsManager *>(this)->RefreshDpiScale();
  }
  return m_cachedDpiScale;
}

void DesktopPodsManager::UpdatePodNormalizedAnchor(size_t idx) {
  if (idx >= m_groups.size())
    return;
  auto &g = m_groups[idx];
  if (g.x < 0 || g.y < 0)
    return;
  int fullW = 0, fullH = 0, cellW = 0, cellH = 0, gridLeft = 0, catTop = 0,
      catH = 0, gridTop = 0;
  GetPodMetrics(fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop);
  RECT work = GetActiveWorkArea();
  int minX = static_cast<int>(work.left) + S(8);
  int maxX = std::max(minX, static_cast<int>(work.right) - fullW - S(8));
  int minY = static_cast<int>(work.top) + S(8);
  int maxY = std::max(minY, static_cast<int>(work.bottom) - fullH - S(8));
  int spanX = std::max(1, maxX - minX);
  int spanY = std::max(1, maxY - minY);
  g.normX = std::clamp(static_cast<float>(g.x - minX) / static_cast<float>(spanX),
                       0.0f, 1.0f);
  g.normY = std::clamp(static_cast<float>(g.y - minY) / static_cast<float>(spanY),
                       0.0f, 1.0f);
}

void DesktopPodsManager::ApplyNormalizedPositions() {
  int fullW = 0, fullH = 0, cellW = 0, cellH = 0, gridLeft = 0, catTop = 0,
      catH = 0, gridTop = 0;
  GetPodMetrics(fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop);
  RECT work = GetActiveWorkArea();
  int minX = static_cast<int>(work.left) + S(8);
  int maxX = std::max(minX, static_cast<int>(work.right) - fullW - S(8));
  int minY = static_cast<int>(work.top) + S(8);
  int maxY = std::max(minY, static_cast<int>(work.bottom) - fullH - S(8));
  int spanX = maxX - minX;
  int spanY = maxY - minY;
  for (auto &g : m_groups) {
    if (g.normX >= 0.0f && g.normY >= 0.0f) {
      g.x = minX + static_cast<int>(std::lround(g.normX * static_cast<float>(spanX)));
      g.y = minY + static_cast<int>(std::lround(g.normY * static_cast<float>(spanY)));
    }
  }
  if (m_widgetAnchor == WidgetAnchor::Free && m_clockNormX >= 0.0f &&
      m_clockNormY >= 0.0f) {
    int cx = 0, cy = 0, clkW = 0, clkH = 0;
    GetClockRect(cx, cy, clkW, clkH);
    RECT work = GetActiveWorkArea();
    int minCX = static_cast<int>(work.left) + S(6);
    int maxCX = std::max(minCX, static_cast<int>(work.right) - clkW - S(6));
    int minCY = static_cast<int>(work.top) + S(4);
    int maxCY = std::max(minCY, static_cast<int>(work.bottom) - clkH - S(4));
    m_clockX = minCX + static_cast<int>(std::lround(
                           m_clockNormX * static_cast<float>(maxCX - minCX)));
    m_clockY = minCY + static_cast<int>(std::lround(
                           m_clockNormY * static_cast<float>(maxCY - minCY)));
  }
}

void DesktopPodsManager::SetUiScalePercent(int percent) {
  if (percent != 0 && percent != 75 && percent != 90 && percent != 100 &&
      percent != 115 && percent != 130) {
    percent = 0;
  }
  if (m_uiScalePercent == percent)
    return;
  for (size_t i = 0; i < m_groups.size(); ++i) {
    if (m_groups[i].normX < 0.0f || m_groups[i].normY < 0.0f) {
      UpdatePodNormalizedAnchor(i);
    }
  }
  m_uiScalePercent = percent;
  RefreshDpiScale();
  ClearFonts();
  EnsureFonts();
  ApplyNormalizedPositions();
  for (size_t i = 0; i < m_groups.size(); ++i) {
    m_groups[i].pillVisualX = -1.0f;
    m_groups[i].pillVisualW = 0.0f;
    ClearPodMotionCaches(m_groups[i]);
    ReleasePodBackBuffer(m_groups[i]);
    PositionPodWindow(i);
  }
  SaveToIni();
  RenderAllPods();
  if (m_enabled && m_showClock && !m_groups.empty()) {
    ReleaseClockBackBuffer();
    PositionClockWindow();
    UpdateClock(true);
  }
  KeepDesktopIconsClearOfPods();
}

void DesktopPodsManager::SetTargetWorkArea(const RECT &workArea) {
  if ((workArea.right - workArea.left) < 320 ||
      (workArea.bottom - workArea.top) < 240) {
    return;
  }
  bool changed = !m_hasCustomWorkArea ||
                 !EqualRect(&m_targetWorkArea, &workArea);
  if (!changed)
    return;
  for (size_t i = 0; i < m_groups.size(); ++i) {
    if (m_groups[i].normX < 0.0f || m_groups[i].normY < 0.0f) {
      UpdatePodNormalizedAnchor(i);
    }
  }
  m_targetWorkArea = workArea;
  m_hasCustomWorkArea = true;
  if (m_enabled) {
    OnDisplayOrShellChanged();
  }
}

int DesktopPodsManager::S(int px) const {
  return static_cast<int>(std::round(px * GetDpiScale()));
}

std::wstring DesktopPodsManager::GetPodsIniPath() const {
  return ConfigManager::GetDataDirectory() + L"\\ZeroWall_Pods.ini";
}

std::wstring DesktopPodsManager::GetVaultDirectory() const {
  PWSTR localApp = nullptr;
  if (SUCCEEDED(
          SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &localApp)) &&
      localApp) {
    std::wstring base = std::wstring(localApp) + L"\\ZeroWall";
    CoTaskMemFree(localApp);
    CreateDirectoryW(base.c_str(), nullptr);
    std::wstring vault = base + L"\\Vault";
    CreateDirectoryW(vault.c_str(), nullptr);
    return vault;
  }
  std::wstring fallback =
      ConfigManager::GetDataDirectory() + L"\\ZeroWall_Vault";
  CreateDirectoryW(fallback.c_str(), nullptr);
  return fallback;
}

void DesktopPodsManager::GetPodMetrics(int &outW, int &outH, int &outCellW,
                                       int &outCellH, int &outGridLeft,
                                       int &outCatTop, int &outCatH,
                                       int &outGridTop) const {
  outCellW = S(80);
  outCellH = S(84);
  outGridLeft = S(16);
  outCatTop = S(19);
  outCatH = S(22);
  outGridTop = outCatTop + outCatH + S(7);
  outW = outGridLeft * 2 + kGridCols * outCellW;
  outH = outGridTop + kVisibleRows * outCellH + S(12);
}

int DesktopPodsManager::GetCollapsedThickness() const { return S(26); }

bool DesktopPodsManager::IsPodAnchoredRight(size_t idx) const {
  int fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop;
  GetPodMetrics(fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop);
  RECT work = GetActiveWorkArea();
  int cx = (idx < m_groups.size()) ? (m_groups[idx].x + fullW / 2)
                                   : static_cast<int>(work.right);
  return cx >= (work.left + work.right) / 2;
}

void DesktopPodsManager::GetCurrentPodRect(size_t idx, int &outX, int &outY,
                                           int &outW, int &outH) const {
  int fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop;
  GetPodMetrics(fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop);
  int minT = GetCollapsedThickness();
  float px = (idx < m_groups.size())
                 ? std::clamp(m_groups[idx].curtainProgressX, 0.0f, 1.0f)
                 : 1.0f;
  float py = (idx < m_groups.size())
                 ? std::clamp(m_groups[idx].curtainProgressY, 0.0f, 1.0f)
                 : 1.0f;

  outW = minT + static_cast<int>(std::round((fullW - minT) * px));
  outH = minT + static_cast<int>(std::round((fullH - minT) * py));

  RECT work = GetActiveWorkArea();
  int minX = static_cast<int>(work.left) + S(8);
  int maxX = std::max(minX, static_cast<int>(work.right) - fullW - S(8));
  int minY = static_cast<int>(work.top) + S(8);
  int maxY = std::max(minY, static_cast<int>(work.bottom) - fullH - S(8));

  int rawX = (idx < m_groups.size()) ? m_groups[idx].x : minX;
  int rawY = (idx < m_groups.size()) ? m_groups[idx].y : minY;
  // Clamp ONLY for current display bounds — NEVER mutate saved canonical
  // g.x/g.y!
  int baseX = std::clamp(rawX, minX, maxX);
  int baseY = std::clamp(rawY, minY, maxY);

  outX = IsPodAnchoredRight(idx) ? (baseX + (fullW - outW)) : baseX;
  outY = baseY + (fullH - outH);
}

bool DesktopPodsManager::HitTestPodMoveGrip(size_t idx, int x, int y) const {
  if (idx >= m_groups.size() || m_positionLocked)
    return false;
  int curX = 0, curY = 0, curW = 0, curH = 0;
  GetCurrentPodRect(idx, curX, curY, curW, curH);
  // Collapsed horizontal strip: outer left/right ends move the Pod, center pulls curtain
  if (m_groups[idx].curtainProgressY <= 0.05f) {
    int endW = std::min(S(46), curW / 4);
    return (y >= 0 && y <= curH) && (x >= curW - endW || x <= endW);
  }
  // Collapsed vertical strip: top/bottom ends move the Pod, middle pulls curtain
  if (m_groups[idx].curtainProgressX <= 0.05f) {
    int endH = std::min(S(42), curH / 4);
    return (x >= 0 && x <= curW) && (y <= endH || y >= curH - endH);
  }
  // Expanded Pod: dedicated top-right 6-dot Move Grip zone (never collides with top-center curtain pill!)
  return (x >= curW - S(34) && x <= curW && y >= 0 && y <= S(22));
}

bool DesktopPodsManager::HitTestCurtainHandleY(size_t idx, int y) const {
  if (idx >= m_groups.size())
    return false;
  if (m_groups[idx].curtainProgressX <= 0.05f)
    return false; // When rolled sideways, use horizontal handle
  if (m_groups[idx].curtainProgressY <= 0.05f) {
    return (y >= 0 && y <= GetCollapsedThickness());
  }
  return (y >= 0 && y <= S(16));
}

bool DesktopPodsManager::HitTestCurtainHandleX(size_t idx, int x, int y) const {
  if (idx >= m_groups.size())
    return false;
  if (m_groups[idx].curtainProgressY <= 0.05f)
    return false; // When rolled down, use vertical handle
  int curX = 0, curY = 0, curW = 0, curH = 0;
  GetCurrentPodRect(idx, curX, curY, curW, curH);
  if (m_groups[idx].curtainProgressX <= 0.05f) {
    return (x >= 0 && x <= curW && y >= 0 && y <= curH);
  }
  int edgeW = S(14);
  if (IsPodAnchoredRight(idx)) {
    return (x >= 0 && x <= edgeW && y > S(14) && y < curH - S(8));
  }
  return (x >= curW - edgeW && x <= curW && y > S(14) && y < curH - S(8));
}

void DesktopPodsManager::StartCurtainAnimation(size_t idx, float targetX,
                                               float targetY) {
  if (idx >= m_groups.size() || !m_groups[idx].hwnd)
    return;
  auto &g = m_groups[idx];
  g.curtainTargetX = std::clamp(targetX, 0.0f, 1.0f);
  g.curtainTargetY = std::clamp(targetY, 0.0f, 1.0f);
  if (std::fabs(g.curtainProgressX - g.curtainTargetX) < 0.008f &&
      std::fabs(g.curtainProgressY - g.curtainTargetY) < 0.008f) {
    g.curtainProgressX = g.curtainTargetX;
    g.curtainProgressY = g.curtainTargetY;
    g.curtainVelX = 0.0f;
    g.curtainVelY = 0.0f;
    g.curtainAnimating = false;
    KillTimer(g.hwnd, kTimerCurtainAnim);
    ClearPodMotionCaches(g);
    PositionPodWindow(idx);
    RenderPod(idx);
    SaveToIni();
    if (g.curtainProgressX >= 0.99f && g.curtainProgressY >= 0.99f) {
      KeepDesktopIconsClearOfPods();
    }
    return;
  }
  g.curtainAnimating = true;
  g.lastCurtainAnimTick = GetTickCount64();
  SetTimer(g.hwnd, kTimerCurtainAnim, 10, nullptr);
}

void DesktopPodsManager::StepCurtainAnimation(size_t idx) {
  if (idx >= m_groups.size() || !m_groups[idx].hwnd)
    return;
  auto &g = m_groups[idx];
  ULONGLONG now = GetTickCount64();
  float dt = (g.lastCurtainAnimTick > 0)
                 ? std::clamp(static_cast<float>(now - g.lastCurtainAnimTick) /
                                  1000.0f,
                              0.004f, 0.040f)
                 : 0.010f;
  g.lastCurtainAnimTick = now;

  // Smooth damped spring for curtain slide
  constexpr float kCurt = 335.0f;
  constexpr float cCurt = 32.0f;
  StepAppleSpring(g.curtainProgressX, g.curtainVelX, g.curtainTargetX, kCurt,
                  cCurt, dt);
  StepAppleSpring(g.curtainProgressY, g.curtainVelY, g.curtainTargetY, kCurt,
                  cCurt, dt);
  g.curtainProgressX = std::clamp(g.curtainProgressX, 0.0f, 1.0f);
  g.curtainProgressY = std::clamp(g.curtainProgressY, 0.0f, 1.0f);

  bool doneX = std::fabs(g.curtainTargetX - g.curtainProgressX) <= 0.004f &&
               std::fabs(g.curtainVelX) <= 0.05f;
  bool doneY = std::fabs(g.curtainTargetY - g.curtainProgressY) <= 0.004f &&
               std::fabs(g.curtainVelY) <= 0.05f;
  if (doneX && doneY) {
    g.curtainProgressX = g.curtainTargetX;
    g.curtainProgressY = g.curtainTargetY;
    g.curtainVelX = 0.0f;
    g.curtainVelY = 0.0f;
    g.curtainAnimating = false;
    KillTimer(g.hwnd, kTimerCurtainAnim);
    ClearPodMotionCaches(g);
    PositionPodWindow(idx);
    RenderPod(idx);
    SaveToIni();
    if (g.curtainProgressX >= 0.99f && g.curtainProgressY >= 0.99f) {
      KeepDesktopIconsClearOfPods();
    }
    return;
  }
  PositionPodWindow(idx);
  RenderPod(idx);
}

std::vector<AppCategory>
DesktopPodsManager::GetVisibleCategories(size_t idx) const {
  std::vector<AppCategory> cats;
  if (idx >= m_groups.size() || m_groups[idx].items.empty())
    return cats;

  cats.push_back(AppCategory::All);
  bool present[11]{};
  for (const auto &item : m_groups[idx].items) {
    int c = static_cast<int>(item.category);
    if (c >= 1 && c <= 10)
      present[c] = true;
  }
  for (int c = 1; c <= 10; ++c) {
    if (present[c])
      cats.push_back(static_cast<AppCategory>(c));
  }
  return cats;
}

std::vector<int> DesktopPodsManager::GetFilteredItemIndices(size_t idx) const {
  std::vector<int> out;
  if (idx >= m_groups.size())
    return out;
  const auto &g = m_groups[idx];
  for (size_t i = 0; i < g.items.size(); ++i) {
    if (g.activeCategory == AppCategory::All ||
        g.items[i].category == g.activeCategory) {
      out.push_back(static_cast<int>(i));
    }
  }
  return out;
}

int DesktopPodsManager::GetMaxCategoryScroll(size_t idx) const {
  auto cats = GetVisibleCategories(idx);
  if (cats.empty())
    return 0;
  int fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop;
  GetPodMetrics(fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop);
  float sc = GetDpiScale();
  int gap = S(4);
  int totalW = 0;
  for (size_t i = 0; i < cats.size(); ++i) {
    totalW += MeasureCategoryPillWidth(GetCategoryLabel(cats[i]), sc);
    if (i + 1 < cats.size())
      totalW += gap;
  }
  int arrowReserve = S(16);
  int viewW = fullW - gridLeft * 2 - arrowReserve * 2;
  return std::max(0, totalW - viewW);
}

void DesktopPodsManager::EnsureActiveCategoryPillVisible(size_t idx) {
  if (idx >= m_groups.size())
    return;
  auto cats = GetVisibleCategories(idx);
  if (cats.empty())
    return;

  int maxCat = GetMaxCategoryScroll(idx);
  if (maxCat <= 0) {
    m_groups[idx].catScrollX = 0;
    return;
  }

  int fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop;
  GetPodMetrics(fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop);
  int arrowW = (cats.size() > 1) ? S(16) : 0;
  int stripW = fullW - gridLeft * 2 - arrowW * 2;

  float sc = GetDpiScale();
  int gap = S(4);
  int curX = 0;
  for (size_t i = 0; i < cats.size(); ++i) {
    int pw = MeasureCategoryPillWidth(GetCategoryLabel(cats[i]), sc);
    if (cats[i] == m_groups[idx].activeCategory) {
      int desired = curX + (pw / 2) - (stripW / 2);
      m_groups[idx].catScrollX = std::clamp(desired, 0, maxCat);
      return;
    }
    curX += pw + gap;
  }
}

void DesktopPodsManager::ComputeCategoryPillTarget(size_t idx, float &outX,
                                                   float &outW) const {
  outX = 0.0f;
  outW = 0.0f;
  if (idx >= m_groups.size())
    return;
  const auto &g = m_groups[idx];
  auto cats = GetVisibleCategories(idx);
  if (cats.empty())
    return;

  int fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop;
  GetPodMetrics(fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop);
  float pageW = static_cast<float>(std::max(1, fullW - gridLeft * 2));
  float sc = GetDpiScale();
  int gap = S(4);

  std::vector<float> px(cats.size(), 0.0f);
  std::vector<float> pw(cats.size(), 0.0f);
  float cur = 0.0f;
  int activePos = 0;
  for (size_t i = 0; i < cats.size(); ++i) {
    px[i] = cur;
    pw[i] = static_cast<float>(MeasureCategoryPillWidth(GetCategoryLabel(cats[i]), sc));
    if (cats[i] == g.activeCategory) {
      activePos = static_cast<int>(i);
    }
    cur += pw[i] + static_cast<float>(gap);
  }

  outX = px[activePos];
  outW = pw[activePos];

  // Continuous 1:1 liquid-morphing pill interpolation while fingers swipe!
  if ((g.hwheelActive || g.swipingCategory || g.swipingCategoryRmb) &&
      std::fabs(g.gridSwipeOffsetX) > 0.5f && cats.size() > 1) {
    float frac = -g.gridSwipeOffsetX / pageW;
    if (frac > 0.0f && activePos + 1 < static_cast<int>(cats.size())) {
      float t = std::clamp(frac, 0.0f, 1.0f);
      float stretch = std::sin(t * 3.1415926f) * 4.5f * sc;
      outX = px[activePos] + (px[activePos + 1] - px[activePos]) * t - stretch * 0.5f;
      outW = pw[activePos] + (pw[activePos + 1] - pw[activePos]) * t + stretch;
    } else if (frac < 0.0f && activePos > 0) {
      float t = std::clamp(-frac, 0.0f, 1.0f);
      float stretch = std::sin(t * 3.1415926f) * 4.5f * sc;
      outX = px[activePos] + (px[activePos - 1] - px[activePos]) * t - stretch * 0.5f;
      outW = pw[activePos] + (pw[activePos - 1] - pw[activePos]) * t + stretch;
    }
  }
}

void DesktopPodsManager::StartGridSwipeAnimation(size_t idx) {
  if (idx >= m_groups.size() || !m_groups[idx].hwnd)
    return;
  auto &g = m_groups[idx];
  float targetPillX = 0.0f, targetPillW = 0.0f;
  ComputeCategoryPillTarget(idx, targetPillX, targetPillW);
  if (g.pillVisualX < 0.0f || g.pillVisualW <= 1.0f) {
    g.pillVisualX = targetPillX;
    g.pillVisualW = targetPillW;
  }
  bool offsetDone = !g.hwheelActive &&
                    std::fabs(g.gridSwipeOffsetX - g.gridSwipeTargetX) <= 0.45f;
  bool catDone =
      std::fabs(g.catScrollVisualX - static_cast<float>(g.catScrollX)) <= 0.45f;
  bool pillDone = !IsMinimalHudStyle(m_style) ||
                  (std::fabs(g.pillVisualX - targetPillX) <= 0.45f &&
                   std::fabs(g.pillVisualW - targetPillW) <= 0.45f);
  if (offsetDone && catDone && pillDone) {
    g.gridSwipeOffsetX = g.gridSwipeTargetX;
    g.catScrollVisualX = static_cast<float>(g.catScrollX);
    g.pillVisualX = targetPillX;
    g.pillVisualW = targetPillW;
    g.gridSwipeAnimating = false;
    KillTimer(g.hwnd, kTimerSwipeAnim);
    ClearPodMotionCaches(g);
    RenderPod(idx);
    return;
  }
  ULONGLONG now = GetTickCount64();
  if (!g.gridSwipeAnimating) {
    g.gridSwipeAnimating = true;
    g.lastSwipeAnimTick = now;
    SetTimer(g.hwnd, kTimerSwipeAnim, 10, nullptr);
  }
  if (now - g.lastSwipeRenderTick >= 10) {
    // Immediate step on touchpad arrival for zero-latency feel
    if (g.hwheelActive) {
      g.gridSwipeOffsetX += (g.gridSwipeTargetX - g.gridSwipeOffsetX) * 0.55f;
      ComputeCategoryPillTarget(idx, targetPillX, targetPillW);
      g.pillVisualX += (targetPillX - g.pillVisualX) * 0.55f;
      g.pillVisualW += (targetPillW - g.pillVisualW) * 0.55f;
    }
    g.lastSwipeRenderTick = now;
    g.lastSwipeAnimTick = now;
    RenderPod(idx);
  }
}

void DesktopPodsManager::StepGridSwipeAnimation(size_t idx) {
  if (idx >= m_groups.size() || !m_groups[idx].hwnd)
    return;
  auto &g = m_groups[idx];
  ULONGLONG now = GetTickCount64();
  float dt =
      (g.lastSwipeAnimTick > 0)
          ? std::clamp(static_cast<float>(now - g.lastSwipeAnimTick) / 1000.0f,
                       0.004f, 0.040f)
          : 0.010f;
  g.lastSwipeAnimTick = now;

  constexpr float kSwipe = 385.0f;
  constexpr float cSwipe = 33.0f;

  if (g.hwheelActive) {
    // Direct ultra-tight 1:1 follow while fingers move on touchpad
    float kFollow = 1.0f - std::exp(-dt * 48.0f);
    float prev = g.gridSwipeOffsetX;
    g.gridSwipeOffsetX += (g.gridSwipeTargetX - g.gridSwipeOffsetX) * kFollow;
    g.gridSwipeVelX =
        std::clamp((g.gridSwipeOffsetX - prev) / dt, -1800.0f, 1800.0f);
  } else {
    StepAppleSpring(g.gridSwipeOffsetX, g.gridSwipeVelX, g.gridSwipeTargetX,
                    kSwipe, cSwipe, dt);
  }

  StepAppleSpring(g.catScrollVisualX, g.catScrollVelX,
                  static_cast<float>(g.catScrollX), 273.0f, 33.0f, dt);

  float targetPillX = 0.0f, targetPillW = 0.0f;
  ComputeCategoryPillTarget(idx, targetPillX, targetPillW);
  if (g.pillVisualX < 0.0f || g.pillVisualW <= 1.0f) {
    g.pillVisualX = targetPillX;
    g.pillVisualW = targetPillW;
    g.pillVelX = 0.0f;
    g.pillVelW = 0.0f;
  } else if (g.hwheelActive) {
    float kFollow = 1.0f - std::exp(-dt * 48.0f);
    g.pillVisualX += (targetPillX - g.pillVisualX) * kFollow;
    g.pillVisualW += (targetPillW - g.pillVisualW) * kFollow;
  } else {
    StepAppleSpring(g.pillVisualX, g.pillVelX, targetPillX, kSwipe, cSwipe, dt);
    StepAppleSpring(g.pillVisualW, g.pillVelW, targetPillW, kSwipe, cSwipe, dt);
  }

  bool offsetDone =
      !g.hwheelActive &&
      std::fabs(g.gridSwipeOffsetX - g.gridSwipeTargetX) <= 0.40f &&
      std::fabs(g.gridSwipeVelX) <= 4.0f;
  bool catDone = std::fabs(g.catScrollVisualX -
                           static_cast<float>(g.catScrollX)) <= 0.40f &&
                 std::fabs(g.catScrollVelX) <= 4.0f;
  bool pillDone = !IsMinimalHudStyle(m_style) ||
                  (std::fabs(g.pillVisualX - targetPillX) <= 0.40f &&
                   std::fabs(g.pillVelX) <= 4.0f &&
                   std::fabs(g.pillVisualW - targetPillW) <= 0.40f &&
                   std::fabs(g.pillVelW) <= 4.0f);
  if (offsetDone && catDone && pillDone) {
    g.gridSwipeOffsetX = g.gridSwipeTargetX;
    g.gridSwipeVelX = 0.0f;
    g.catScrollVisualX = static_cast<float>(g.catScrollX);
    g.catScrollVelX = 0.0f;
    g.pillVisualX = targetPillX;
    g.pillVisualW = targetPillW;
    g.pillVelX = 0.0f;
    g.pillVelW = 0.0f;
    g.gridSwipeAnimating = false;
    KillTimer(g.hwnd, kTimerSwipeAnim);
    ClearPodMotionCaches(g);
  }
  g.lastSwipeRenderTick = now;
  RenderPod(idx);
}

void DesktopPodsManager::SettleHwheelSwipe(size_t idx) {
  if (idx >= m_groups.size() || !m_groups[idx].hwnd)
    return;
  auto &g = m_groups[idx];
  KillTimer(g.hwnd, kTimerHwheelSettle);
  g.hwheelActive = false;

  auto cats = GetVisibleCategories(idx);
  int fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop;
  GetPodMetrics(fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop);
  float pageW = static_cast<float>(std::max(1, fullW - gridLeft * 2));

  int pos = 0;
  for (size_t i = 0; i < cats.size(); ++i) {
    if (cats[i] == g.activeCategory) {
      pos = static_cast<int>(i);
      break;
    }
  }

  float cur = g.gridSwipeTargetX;
  float vel = g.gridSwipeVelX;
  // Velocity-assisted iOS paging: commits on normal distance OR brisk flick!
  bool flipNext =
      (cur <= -pageW * 0.16f || (cur <= -pageW * 0.07f && vel <= -220.0f));
  bool flipPrev =
      (cur >= pageW * 0.16f || (cur >= pageW * 0.07f && vel >= 220.0f));
  if (flipNext && pos + 1 < static_cast<int>(cats.size())) {
    g.activeCategory = cats[pos + 1];
    g.scrollY = 0;
    g.selectedItem = -1;
    g.hoverItem = -1;
    g.gridSwipeOffsetX += pageW; // Exact zero-jump visual continuity
    g.gridSwipeTargetX = 0.0f;
    g.hwheelSnapCooldownUntil = GetTickCount64() + 260;
    EnsureActiveCategoryPillVisible(idx);
  } else if (flipPrev && pos > 0) {
    g.activeCategory = cats[pos - 1];
    g.scrollY = 0;
    g.selectedItem = -1;
    g.hoverItem = -1;
    g.gridSwipeOffsetX -= pageW; // Exact zero-jump visual continuity
    g.gridSwipeTargetX = 0.0f;
    g.hwheelSnapCooldownUntil = GetTickCount64() + 260;
    EnsureActiveCategoryPillVisible(idx);
  } else {
    g.gridSwipeTargetX = 0.0f;
  }

  StartGridSwipeAnimation(idx);
}

bool DesktopPodsManager::SwitchCategoryByOffset(size_t idx, int delta,
                                                bool animate) {
  if (idx >= m_groups.size() || delta == 0)
    return false;
  auto &g = m_groups[idx];
  auto cats = GetVisibleCategories(idx);
  if (cats.size() <= 1)
    return false;

  int pos = 0;
  for (size_t i = 0; i < cats.size(); ++i) {
    if (cats[i] == g.activeCategory) {
      pos = static_cast<int>(i);
      break;
    }
  }

  int nextPos = std::clamp(pos + delta, 0, static_cast<int>(cats.size()) - 1);
  int fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop;
  GetPodMetrics(fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop);
  float pageW = static_cast<float>(std::max(1, fullW - gridLeft * 2));

  if (nextPos == pos) {
    if (animate) {
      g.hwheelActive = false;
      g.gridSwipeOffsetX =
          (delta > 0 ? -1.0f : 1.0f) * static_cast<float>(S(18));
      g.gridSwipeTargetX = 0.0f;
      StartGridSwipeAnimation(idx);
    }
    return false;
  }

  g.activeCategory = cats[nextPos];
  g.scrollY = 0;
  g.selectedItem = -1;
  g.hoverItem = -1;
  g.hwheelActive = false;
  EnsureActiveCategoryPillVisible(idx);

  if (animate) {
    g.gridSwipeOffsetX = (delta > 0 ? 1.0f : -1.0f) * pageW;
    g.gridSwipeTargetX = 0.0f;
    StartGridSwipeAnimation(idx);
  } else {
    g.gridSwipeOffsetX = 0.0f;
    g.gridSwipeTargetX = 0.0f;
    g.catScrollVisualX = static_cast<float>(g.catScrollX);
    RenderPod(idx);
  }
  return true;
}

void DesktopPodsManager::FinishGridCategorySwipe(size_t idx, int dx) {
  if (idx >= m_groups.size())
    return;
  auto &g = m_groups[idx];
  auto cats = GetVisibleCategories(idx);
  int fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop;
  GetPodMetrics(fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop);
  float pageW = static_cast<float>(std::max(1, fullW - gridLeft * 2));

  int pos = 0;
  for (size_t i = 0; i < cats.size(); ++i) {
    if (cats[i] == g.activeCategory) {
      pos = static_cast<int>(i);
      break;
    }
  }

  int threshold = S(34);
  g.hwheelActive = false;
  bool flipNext =
      (dx <= -threshold || (dx <= -S(14) && g.gridSwipeVelX <= -220.0f));
  bool flipPrev =
      (dx >= threshold || (dx >= S(14) && g.gridSwipeVelX >= 220.0f));
  if (flipNext && pos + 1 < static_cast<int>(cats.size())) {
    g.activeCategory = cats[pos + 1];
    g.scrollY = 0;
    g.selectedItem = -1;
    g.hoverItem = -1;
    g.gridSwipeOffsetX += pageW; // Seamless zero-jump handover from mouse drag
    g.gridSwipeTargetX = 0.0f;
    EnsureActiveCategoryPillVisible(idx);
  } else if (flipPrev && pos > 0) {
    g.activeCategory = cats[pos - 1];
    g.scrollY = 0;
    g.selectedItem = -1;
    g.hoverItem = -1;
    g.gridSwipeOffsetX -= pageW; // Seamless zero-jump handover from mouse drag
    g.gridSwipeTargetX = 0.0f;
    EnsureActiveCategoryPillVisible(idx);
  } else {
    g.gridSwipeTargetX = 0.0f;
  }
  StartGridSwipeAnimation(idx);
}

bool DesktopPodsManager::IsPointInCategoryStrip(size_t idx, int y) const {
  if (idx >= m_groups.size() || m_groups[idx].items.empty() ||
      m_groups[idx].curtainProgressY < 0.35f ||
      m_groups[idx].curtainProgressX < 0.45f) {
    return false;
  }
  int fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop;
  GetPodMetrics(fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop);
  return (y >= catTop - S(2) && y <= catTop + catH + S(2));
}

int DesktopPodsManager::HitTestCategoryTab(size_t idx, int x, int y) const {
  if (!IsPointInCategoryStrip(idx, y))
    return -1;
  auto cats = GetVisibleCategories(idx);
  if (cats.empty())
    return -1;

  int fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop;
  GetPodMetrics(fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop);
  int arrowW = (cats.size() > 1) ? S(16) : 0;

  int activePos = 0;
  for (size_t i = 0; i < cats.size(); ++i) {
    if (cats[i] == m_groups[idx].activeCategory) {
      activePos = static_cast<int>(i);
      break;
    }
  }

  if (arrowW > 0) {
    if (x >= gridLeft && x < gridLeft + arrowW &&
        (activePos > 0 || m_groups[idx].catScrollX > 0)) {
      return -2;
    }
    if (x >= fullW - gridLeft - arrowW && x <= fullW - gridLeft &&
        activePos + 1 < static_cast<int>(cats.size())) {
      return -3;
    }
  }

  int stripLeft = gridLeft + arrowW;
  int stripRight = fullW - gridLeft - arrowW;
  if (x < stripLeft || x > stripRight)
    return -1;

  float sc = GetDpiScale();
  int gap = S(4);
  int curX = stripLeft - m_groups[idx].catScrollX;
  for (size_t i = 0; i < cats.size(); ++i) {
    int pw = MeasureCategoryPillWidth(GetCategoryLabel(cats[i]), sc);
    if (x >= curX && x < curX + pw) {
      return static_cast<int>(i);
    }
    curX += pw + gap;
  }
  return -1;
}

int DesktopPodsManager::GetMaxScroll(size_t idx) const {
  if (idx >= m_groups.size())
    return 0;
  int fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop;
  GetPodMetrics(fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop);
  int count = static_cast<int>(GetFilteredItemIndices(idx).size());
  int totalRows = std::max(kVisibleRows, (count + kGridCols - 1) / kGridCols);
  return std::max(0, (totalRows - kVisibleRows) * cellH);
}

bool DesktopPodsManager::Initialize(HINSTANCE hInstance, HWND ownerNotifyHwnd) {
  m_hInstance = hInstance;
  m_notifyHwnd = ownerNotifyHwnd;

  Gdiplus::GdiplusStartupInput gsi{};
  if (Gdiplus::GdiplusStartup(&m_gdiplusToken, &gsi, nullptr) != Gdiplus::Ok) {
    return false;
  }

  EnsureFonts();

  if (!m_classesRegistered) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = PodWndProc;
    wc.hInstance = m_hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kPodClassName;
    RegisterClassExW(&wc);

    WNDCLASSEXW cwc{};
    cwc.cbSize = sizeof(cwc);
    cwc.lpfnWndProc = ClockWndProc;
    cwc.hInstance = m_hInstance;
    cwc.lpszClassName = kClockClassName;
    RegisterClassExW(&cwc);

    m_classesRegistered = true;
  }

  LoadFromIni();

  if (m_groups.empty()) {
    PodGroup g;
    g.name = L"POD 01";
    g.x = -1;
    g.y = -1;
    m_groups.push_back(std::move(g));
    SaveToIni();
  }

  if (m_enabled) {
    RebuildPodWindows();
  }

  return true;
}

void DesktopPodsManager::Shutdown() {
  m_spectrum.Shutdown();
  m_media.Shutdown();
  DestroyPodWindows();
  ClearIconCache();
  ClearFonts();
  ReleaseTextEngine();

  if (m_gdiplusToken) {
    Gdiplus::GdiplusShutdown(m_gdiplusToken);
    m_gdiplusToken = 0;
  }
}

void DesktopPodsManager::SetEnabled(bool enabled) {
  m_enabled = enabled;
  SaveToIni();
  if (!m_enabled) {
    DestroyPodWindows();
  } else {
    RebuildPodWindows();
  }
}

void DesktopPodsManager::SetStyle(PodStyle style) {
  m_style = style;
  ClearFonts();
  EnsureFonts();
  for (size_t i = 0; i < m_groups.size(); ++i) {
    m_groups[i].pillVisualX = -1.0f;
    m_groups[i].pillVisualW = 0.0f;
    ClearPodMotionCaches(m_groups[i]);
    ReleasePodBackBuffer(m_groups[i]);
    PositionPodWindow(i);
  }
  SaveToIni();
  RenderAllPods();
  if (m_enabled && m_showClock && !m_groups.empty()) {
    ReleaseClockBackBuffer();
    PositionClockWindow();
    UpdateClock(true);
  }
  KeepDesktopIconsClearOfPods();
}

void DesktopPodsManager::SetPositionLocked(bool locked) {
  m_positionLocked = locked;
  SaveToIni();
  UpdateClockInteractivity();
  RenderAllPods();
  RenderClock();
}

void DesktopPodsManager::SetMoveFromDesktopEnabled(bool enable) {
  m_moveFromDesktop = enable;
  SaveToIni();
}

void DesktopPodsManager::SetClockEnabled(bool enabled) {
  m_showClock = enabled;
  SaveToIni();
  if (!m_showClock || !m_enabled || m_groups.empty()) {
    DestroyClockWindow();
  } else {
    CreateClockWindow();
    UpdateClock(true);
    ScheduleNextClockTick();
  }
  KeepDesktopIconsClearOfPods();
}

void DesktopPodsManager::UpdateClockNormalizedAnchor() {
  if (!m_clockDetached || m_clockX < 0 || m_clockY < 0)
    return;
  int cx = 0, cy = 0, cw = 0, ch = 0;
  GetClockRect(cx, cy, cw, ch);
  RECT work = GetActiveWorkArea();
  int availW =
      std::max(1, static_cast<int>(work.right - work.left) - cw - S(12));
  int availH =
      std::max(1, static_cast<int>(work.bottom - work.top) - ch - S(8));
  m_clockNormX = std::clamp(
      static_cast<float>(m_clockX - (static_cast<int>(work.left) + S(6))) /
          static_cast<float>(availW),
      0.0f, 1.0f);
  m_clockNormY = std::clamp(
      static_cast<float>(m_clockY - (static_cast<int>(work.top) + S(4))) /
          static_cast<float>(availH),
      0.0f, 1.0f);
}

void DesktopPodsManager::UpdateClockInteractivity() {
  if (!m_clockHwnd || !IsWindow(m_clockHwnd))
    return;
  const bool passThrough =
      (!m_clockDetached && m_positionLocked && !IsMusicWidgetModel(m_widgetModel));
  LONG_PTR ex = GetWindowLongPtrW(m_clockHwnd, GWL_EXSTYLE);
  LONG_PTR want =
      passThrough ? (ex | WS_EX_TRANSPARENT) : (ex & ~WS_EX_TRANSPARENT);
  if (want != ex) {
    SetWindowLongPtrW(m_clockHwnd, GWL_EXSTYLE, want);
    SetWindowPos(m_clockHwnd, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
                     SWP_FRAMECHANGED);
  }
  if (passThrough) {
    m_clockHovered = false;
    m_draggingClock = false;
    m_musicHoverBtn = -1;
  }
}

void DesktopPodsManager::SyncAudioVisualizerState() {
  const bool wantAudio = m_enabled && m_showClock && m_desktopVisible &&
                         !m_groups.empty() && IsAudioWidgetModel(m_widgetModel);
  m_media.SetMonitoringEnabled(wantAudio);
  m_spectrum.SetActive(wantAudio);
  if (!wantAudio) {
    m_wasSpectrumActive = false;
  }
}

void DesktopPodsManager::SetWidgetModel(WidgetModel model) {
  int mv = static_cast<int>(model);
  if (mv < 0 || mv >= kWidgetModelCount)
    model = WidgetModel::HudTelemetry;
  if (m_widgetModel == model)
    return;
  m_widgetModel = model;
  m_musicHoverBtn = -1;
  SaveToIni();
  UpdateClockInteractivity();
  SyncAudioVisualizerState();
  if (m_enabled && m_showClock && !m_groups.empty()) {
    ReleaseClockBackBuffer();
    PositionClockWindow();
    UpdateClock(true);
    ScheduleNextClockTick();
    KeepDesktopIconsClearOfPods();
  }
}

void DesktopPodsManager::SetWidgetScalePercent(int percent) {
  int valid = 100;
  for (int opt : kWidgetScaleOptions) {
    if (percent == opt) {
      valid = opt;
      break;
    }
  }
  if (m_widgetScalePercent == valid)
    return;
  m_widgetScalePercent = valid;
  ClearFonts();
  EnsureFonts();
  SaveToIni();
  if (m_enabled && m_showClock && !m_groups.empty()) {
    ReleaseClockBackBuffer();
    PositionClockWindow();
    UpdateClock(true);
    KeepDesktopIconsClearOfPods();
  }
}

void DesktopPodsManager::SetWidgetAnchor(WidgetAnchor anchor) {
  int av = static_cast<int>(anchor);
  if (av < 0 || av > 7)
    anchor = WidgetAnchor::DockedPod;

  if (anchor == WidgetAnchor::DockedPod) {
    m_widgetAnchor = WidgetAnchor::DockedPod;
    m_clockDetached = false;
    m_draggingClock = false;
    m_clockHovered = false;
  } else if (anchor == WidgetAnchor::Free) {
    if (!m_clockDetached && (m_clockX < 0 || m_clockY < 0)) {
      int cx = 0, cy = 0, cw = 0, ch = 0;
      GetClockRect(cx, cy, cw, ch);
      m_clockX = cx;
      m_clockY = cy;
    }
    m_widgetAnchor = WidgetAnchor::Free;
    m_clockDetached = true;
    UpdateClockNormalizedAnchor();
  } else {
    m_widgetAnchor = anchor;
    m_clockDetached = true;
    int cx = 0, cy = 0, cw = 0, ch = 0;
    GetClockRect(cx, cy, cw, ch);
    m_clockX = cx;
    m_clockY = cy;
    UpdateClockNormalizedAnchor();
  }

  SaveToIni();
  UpdateClockInteractivity();
  PositionClockWindow();
  RenderClock();
  KeepDesktopIconsClearOfPods();
}

void DesktopPodsManager::SetClockDetached(bool detached) {
  SetWidgetAnchor(detached ? WidgetAnchor::Free : WidgetAnchor::DockedPod);
}

void DesktopPodsManager::ResetClockPosition() {
  m_clockX = -1;
  m_clockY = -1;
  m_clockNormX = -1.0f;
  m_clockNormY = -1.0f;
  if (m_widgetAnchor == WidgetAnchor::Free) {
    m_widgetAnchor = WidgetAnchor::Center;
  }
  if (m_clockDetached) {
    int cx = 0, cy = 0, cw = 0, ch = 0;
    GetClockRect(cx, cy, cw, ch);
    m_clockX = cx;
    m_clockY = cy;
    UpdateClockNormalizedAnchor();
  }
  SaveToIni();
  PositionClockWindow();
  RenderClock();
  KeepDesktopIconsClearOfPods();
}

void DesktopPodsManager::ShowClockMenu() {
  HMENU menu = CreatePopupMenu();
  if (!menu)
    return;

  HMENU modelMenu = CreatePopupMenu();
  AppendWidgetModelMenuItems(modelMenu, m_widgetModel, PC_WIDGET_MODEL_BASE);
  AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(modelMenu),
              Tr(L"Widget Model", L"Model Widget"));

  HMENU sizeMenu = CreatePopupMenu();
  for (int i = 0; i < 6; ++i) {
    wchar_t buf[32]{};
    swprintf_s(buf, L"%d%%", kWidgetScaleOptions[i]);
    AppendMenuW(
        sizeMenu,
        MF_STRING | (m_widgetScalePercent == kWidgetScaleOptions[i] ? MF_CHECKED : 0),
        PC_WIDGET_SCALE_BASE + i, buf);
  }
  AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sizeMenu),
              Tr(L"Scale", L"Ukuran Widget"));

  HMENU posMenu = CreatePopupMenu();
  AppendMenuW(
      posMenu,
      MF_STRING | (m_widgetAnchor == WidgetAnchor::DockedPod ? MF_CHECKED : 0),
      PC_WIDGET_ANCHOR_BASE + static_cast<int>(WidgetAnchor::DockedPod),
      GetWidgetAnchorLabel(WidgetAnchor::DockedPod));
  AppendMenuW(posMenu, MF_SEPARATOR, 0, nullptr);
  const WidgetAnchor presets[] = {
      WidgetAnchor::Center,     WidgetAnchor::TopCenter,
      WidgetAnchor::TopLeft,    WidgetAnchor::TopRight,
      WidgetAnchor::BottomLeft, WidgetAnchor::BottomRight,
      WidgetAnchor::Free,
  };
  for (WidgetAnchor wa : presets) {
    AppendMenuW(posMenu,
                MF_STRING | (m_widgetAnchor == wa ? MF_CHECKED : 0),
                PC_WIDGET_ANCHOR_BASE + static_cast<int>(wa),
                GetWidgetAnchorLabel(wa));
  }
  AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(posMenu),
              Tr(L"Position", L"Posisi Widget"));

  AppendMenuW(menu, MF_STRING | (m_positionLocked ? MF_CHECKED : 0),
              PC_LOCK_POS, Tr(L"Lock Position", L"Kunci Posisi"));
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, PC_TOGGLE_CLOCK,
              Tr(L"Hide Widget", L"Sembunyikan Widget"));

  POINT pt{};
  GetCursorPos(&pt);
  SetForegroundWindow(m_notifyHwnd);
  UINT cmd = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_LEFTBUTTON, pt.x, pt.y,
                              m_notifyHwnd, nullptr);
  PostMessageW(m_notifyHwnd, WM_NULL, 0, 0);
  DestroyMenu(menu);

  if (cmd >= PC_WIDGET_MODEL_BASE &&
      cmd < PC_WIDGET_MODEL_BASE + kWidgetModelCount) {
    SetWidgetModel(static_cast<WidgetModel>(cmd - PC_WIDGET_MODEL_BASE));
    return;
  }
  if (cmd >= PC_WIDGET_SCALE_BASE && cmd <= PC_WIDGET_SCALE_BASE + 5) {
    SetWidgetScalePercent(kWidgetScaleOptions[cmd - PC_WIDGET_SCALE_BASE]);
    return;
  }
  if (cmd >= PC_WIDGET_ANCHOR_BASE && cmd <= PC_WIDGET_ANCHOR_BASE + 7) {
    SetWidgetAnchor(static_cast<WidgetAnchor>(cmd - PC_WIDGET_ANCHOR_BASE));
    return;
  }

  switch (cmd) {
  case PC_LOCK_POS:
    SetPositionLocked(!m_positionLocked);
    break;
  case PC_TOGGLE_CLOCK:
    SetClockEnabled(false);
    break;
  default:
    break;
  }
}

void DesktopPodsManager::LoadFromIni() {
  m_groups.clear();
  std::wstring ini = GetPodsIniPath();
  m_enabled = GetPrivateProfileIntW(L"Meta", L"Enabled", 1, ini.c_str()) != 0;
  int styleInt = static_cast<int>(
      GetPrivateProfileIntW(L"Meta", L"Style", 6, ini.c_str()));
  if (styleInt == 0 || styleInt == 1 || styleInt == 2 || styleInt == 6) {
    m_style = static_cast<PodStyle>(styleInt);
  } else {
    m_style = PodStyle::MinimalHud;
  }
  m_positionLocked =
      GetPrivateProfileIntW(L"Meta", L"PositionLocked", 0, ini.c_str()) != 0;
  m_showClock =
      GetPrivateProfileIntW(L"Meta", L"ShowClock", 1, ini.c_str()) != 0;
  int wmInt = static_cast<int>(
      GetPrivateProfileIntW(L"Meta", L"WidgetModel", 0, ini.c_str()));
  m_widgetModel =
      (wmInt >= 0 && wmInt < kWidgetModelCount)
          ? static_cast<WidgetModel>(wmInt)
          : WidgetModel::HudTelemetry;
  int wsInt = static_cast<int>(
      GetPrivateProfileIntW(L"Meta", L"WidgetScalePercent", 100, ini.c_str()));
  m_widgetScalePercent = 100;
  for (int opt : kWidgetScaleOptions) {
    if (wsInt == opt) {
      m_widgetScalePercent = opt;
      break;
    }
  }
  int legacyDetached = static_cast<int>(
      GetPrivateProfileIntW(L"Meta", L"ClockDetached", 0, ini.c_str()));
  int waInt = static_cast<int>(GetPrivateProfileIntW(
      L"Meta", L"WidgetAnchor", legacyDetached ? 1 : 0, ini.c_str()));
  m_widgetAnchor =
      (waInt >= 0 && waInt <= 7) ? static_cast<WidgetAnchor>(waInt)
                                 : WidgetAnchor::DockedPod;
  m_clockDetached = (m_widgetAnchor != WidgetAnchor::DockedPod);
  m_clockX = static_cast<int>(
      GetPrivateProfileIntW(L"Meta", L"ClockX", -1, ini.c_str()));
  m_clockY = static_cast<int>(
      GetPrivateProfileIntW(L"Meta", L"ClockY", -1, ini.c_str()));
  int cNormX10000 = static_cast<int>(
      GetPrivateProfileIntW(L"Meta", L"ClockNormX", -1, ini.c_str()));
  int cNormY10000 = static_cast<int>(
      GetPrivateProfileIntW(L"Meta", L"ClockNormY", -1, ini.c_str()));
  if (cNormX10000 >= 0 && cNormX10000 <= 10000 && cNormY10000 >= 0 &&
      cNormY10000 <= 10000) {
    m_clockNormX = static_cast<float>(cNormX10000) / 10000.0f;
    m_clockNormY = static_cast<float>(cNormY10000) / 10000.0f;
  } else {
    m_clockNormX = -1.0f;
    m_clockNormY = -1.0f;
  }
  int uiScale = static_cast<int>(
      GetPrivateProfileIntW(L"Meta", L"UiScalePercent", 0, ini.c_str()));
  if (uiScale == 0 || uiScale == 75 || uiScale == 90 || uiScale == 100 ||
      uiScale == 115 || uiScale == 130) {
    m_uiScalePercent = uiScale;
  } else {
    m_uiScalePercent = 0;
  }
  m_savedWorkW = static_cast<int>(
      GetPrivateProfileIntW(L"Meta", L"SavedWorkW", 0, ini.c_str()));
  m_savedWorkH = static_cast<int>(
      GetPrivateProfileIntW(L"Meta", L"SavedWorkH", 0, ini.c_str()));
  RefreshDpiScale();

  int schemaVer = static_cast<int>(
      GetPrivateProfileIntW(L"Meta", L"SchemaVersion", 1, ini.c_str()));
  if (schemaVer < 2) {
    m_moveFromDesktop = true;
    return;
  }
  m_moveFromDesktop = (schemaVer < 3)
                          ? true
                          : (GetPrivateProfileIntW(L"Meta", L"MoveFromDesktop",
                                                   1, ini.c_str()) != 0);

  int count = static_cast<int>(
      GetPrivateProfileIntW(L"Meta", L"Count", 0, ini.c_str()));
  count = std::clamp(count, 0, 16);

  for (int i = 0; i < count; ++i) {
    std::wstring sec = L"Pod" + std::to_wstring(i);
    wchar_t nameBuf[128]{};
    GetPrivateProfileStringW(sec.c_str(), L"Name", L"POD", nameBuf,
                             static_cast<DWORD>(std::size(nameBuf)),
                             ini.c_str());
    PodGroup g;
    g.name = nameBuf;
    g.x = static_cast<int>(
        GetPrivateProfileIntW(sec.c_str(), L"X", -1, ini.c_str()));
    g.y = static_cast<int>(
        GetPrivateProfileIntW(sec.c_str(), L"Y", -1, ini.c_str()));
    int normX10000 = static_cast<int>(
        GetPrivateProfileIntW(sec.c_str(), L"NormX", -1, ini.c_str()));
    int normY10000 = static_cast<int>(
        GetPrivateProfileIntW(sec.c_str(), L"NormY", -1, ini.c_str()));
    if (normX10000 >= 0 && normX10000 <= 10000 && normY10000 >= 0 &&
        normY10000 <= 10000) {
      g.normX = static_cast<float>(normX10000) / 10000.0f;
      g.normY = static_cast<float>(normY10000) / 10000.0f;
    }
    int curtainMode = static_cast<int>(
        GetPrivateProfileIntW(sec.c_str(), L"CurtainMode", -1, ini.c_str()));
    if (curtainMode == 1) {
      g.curtainProgressY = 0.0f;
      g.curtainTargetY = 0.0f;
      g.curtainProgressX = 1.0f;
      g.curtainTargetX = 1.0f;
    } else if (curtainMode == 2) {
      g.curtainProgressY = 1.0f;
      g.curtainTargetY = 1.0f;
      g.curtainProgressX = 0.0f;
      g.curtainTargetX = 0.0f;
    } else if (curtainMode == 0) {
      g.curtainProgressY = 1.0f;
      g.curtainTargetY = 1.0f;
      g.curtainProgressX = 1.0f;
      g.curtainTargetX = 1.0f;
    } else {
      bool closed = GetPrivateProfileIntW(sec.c_str(), L"CurtainClosed", 0,
                                          ini.c_str()) != 0;
      g.curtainProgressY = closed ? 0.0f : 1.0f;
      g.curtainTargetY = g.curtainProgressY;
      g.curtainProgressX = 1.0f;
      g.curtainTargetX = 1.0f;
    }

    int itemCount = static_cast<int>(
        GetPrivateProfileIntW(sec.c_str(), L"ItemCount", 0, ini.c_str()));
    itemCount = std::clamp(itemCount, 0, 128);
    for (int j = 0; j < itemCount; ++j) {
      std::wstring key = L"Item" + std::to_wstring(j);
      std::wstring origKey = L"Orig" + std::to_wstring(j);
      std::wstring catKey = L"Cat" + std::to_wstring(j);
      wchar_t pathBuf[32768]{};
      wchar_t origBuf[32768]{};
      GetPrivateProfileStringW(sec.c_str(), key.c_str(), L"", pathBuf,
                               static_cast<DWORD>(std::size(pathBuf)),
                               ini.c_str());
      GetPrivateProfileStringW(sec.c_str(), origKey.c_str(), L"", origBuf,
                               static_cast<DWORD>(std::size(origBuf)),
                               ini.c_str());
      if (pathBuf[0] != L'\0' && PathExistsOrVirtual(pathBuf)) {
        PodItem item;
        item.path = pathBuf;
        item.label = ExtractDisplayLabel(item.path);
        item.originalDesktopPath = origBuf;
        int savedCat = static_cast<int>(
            GetPrivateProfileIntW(sec.c_str(), catKey.c_str(), 0, ini.c_str()));
        if (savedCat >= 1 && savedCat <= 10) {
          item.category = static_cast<AppCategory>(savedCat);
          item.customCategory = true;
        } else {
          item.category = DetectAppCategory(item.path, item.label);
          item.customCategory = false;
        }
        g.items.push_back(std::move(item));
      }
    }
    m_groups.push_back(std::move(g));
  }

  if (schemaVer < 3 && !m_groups.empty()) {
    SaveToIni();
  }

  // Adapt proportionally if desktop resolution changed since last run!
  RECT curWork = GetActiveWorkArea();
  int curW = static_cast<int>(curWork.right - curWork.left);
  int curH = static_cast<int>(curWork.bottom - curWork.top);
  bool resChanged =
      (m_savedWorkW > 0 && m_savedWorkH > 0 &&
       (std::abs(m_savedWorkW - curW) > 16 || std::abs(m_savedWorkH - curH) > 16));
  if (resChanged) {
    ApplyNormalizedPositions();
  } else {
    for (size_t i = 0; i < m_groups.size(); ++i) {
      if (m_groups[i].normX < 0.0f || m_groups[i].normY < 0.0f) {
        UpdatePodNormalizedAnchor(i);
      }
    }
    if (m_clockDetached && m_clockX >= 0 && m_clockY >= 0 &&
        (m_clockNormX < 0.0f || m_clockNormY < 0.0f)) {
      UpdateClockNormalizedAnchor();
    }
  }
}

void DesktopPodsManager::SaveToIni() const {
  std::wstring ini = GetPodsIniPath();
  DeleteFileW(ini.c_str());

  WritePrivateProfileStringW(L"Meta", L"SchemaVersion", L"3", ini.c_str());
  WritePrivateProfileStringW(L"Meta", L"Enabled", m_enabled ? L"1" : L"0",
                             ini.c_str());
  WritePrivateProfileStringW(L"Meta", L"Style",
                             std::to_wstring(static_cast<int>(m_style)).c_str(),
                             ini.c_str());
  WritePrivateProfileStringW(L"Meta", L"PositionLocked",
                             m_positionLocked ? L"1" : L"0", ini.c_str());
  WritePrivateProfileStringW(L"Meta", L"MoveFromDesktop",
                             m_moveFromDesktop ? L"1" : L"0", ini.c_str());
  WritePrivateProfileStringW(L"Meta", L"ShowClock", m_showClock ? L"1" : L"0",
                             ini.c_str());
  WritePrivateProfileStringW(
      L"Meta", L"WidgetModel",
      std::to_wstring(static_cast<int>(m_widgetModel)).c_str(), ini.c_str());
  WritePrivateProfileStringW(
      L"Meta", L"WidgetScalePercent",
      std::to_wstring(m_widgetScalePercent).c_str(), ini.c_str());
  WritePrivateProfileStringW(
      L"Meta", L"WidgetAnchor",
      std::to_wstring(static_cast<int>(m_widgetAnchor)).c_str(), ini.c_str());
  WritePrivateProfileStringW(L"Meta", L"ClockDetached",
                             m_clockDetached ? L"1" : L"0", ini.c_str());
  if (m_clockX >= 0 && m_clockY >= 0) {
    WritePrivateProfileStringW(L"Meta", L"ClockX",
                               std::to_wstring(m_clockX).c_str(), ini.c_str());
    WritePrivateProfileStringW(L"Meta", L"ClockY",
                               std::to_wstring(m_clockY).c_str(), ini.c_str());
  }
  if (m_clockNormX >= 0.0f && m_clockNormY >= 0.0f) {
    int cnx = std::clamp(static_cast<int>(std::lround(m_clockNormX * 10000.0f)),
                         0, 10000);
    int cny = std::clamp(static_cast<int>(std::lround(m_clockNormY * 10000.0f)),
                         0, 10000);
    WritePrivateProfileStringW(L"Meta", L"ClockNormX",
                               std::to_wstring(cnx).c_str(), ini.c_str());
    WritePrivateProfileStringW(L"Meta", L"ClockNormY",
                               std::to_wstring(cny).c_str(), ini.c_str());
  }
  WritePrivateProfileStringW(L"Meta", L"UiScalePercent",
                             std::to_wstring(m_uiScalePercent).c_str(),
                             ini.c_str());
  RECT saveWork = GetActiveWorkArea();
  WritePrivateProfileStringW(
      L"Meta", L"SavedWorkW",
      std::to_wstring(static_cast<int>(saveWork.right - saveWork.left)).c_str(),
      ini.c_str());
  WritePrivateProfileStringW(
      L"Meta", L"SavedWorkH",
      std::to_wstring(static_cast<int>(saveWork.bottom - saveWork.top)).c_str(),
      ini.c_str());
  WritePrivateProfileStringW(
      L"Meta", L"Count", std::to_wstring(m_groups.size()).c_str(), ini.c_str());

  for (size_t i = 0; i < m_groups.size(); ++i) {
    const auto &g = m_groups[i];
    std::wstring sec = L"Pod" + std::to_wstring(i);
    WritePrivateProfileStringW(sec.c_str(), L"Name", g.name.c_str(),
                               ini.c_str());
    WritePrivateProfileStringW(sec.c_str(), L"X", std::to_wstring(g.x).c_str(),
                               ini.c_str());
    WritePrivateProfileStringW(sec.c_str(), L"Y", std::to_wstring(g.y).c_str(),
                               ini.c_str());
    if (g.normX >= 0.0f && g.normY >= 0.0f) {
      int nx = std::clamp(static_cast<int>(std::lround(g.normX * 10000.0f)), 0,
                          10000);
      int ny = std::clamp(static_cast<int>(std::lround(g.normY * 10000.0f)), 0,
                          10000);
      WritePrivateProfileStringW(sec.c_str(), L"NormX",
                                 std::to_wstring(nx).c_str(), ini.c_str());
      WritePrivateProfileStringW(sec.c_str(), L"NormY",
                                 std::to_wstring(ny).c_str(), ini.c_str());
    }
    int curtainMode =
        (g.curtainTargetY < 0.5f) ? 1 : ((g.curtainTargetX < 0.5f) ? 2 : 0);
    WritePrivateProfileStringW(sec.c_str(), L"CurtainMode",
                               std::to_wstring(curtainMode).c_str(),
                               ini.c_str());
    WritePrivateProfileStringW(sec.c_str(), L"ItemCount",
                               std::to_wstring(g.items.size()).c_str(),
                               ini.c_str());

    for (size_t j = 0; j < g.items.size(); ++j) {
      std::wstring key = L"Item" + std::to_wstring(j);
      WritePrivateProfileStringW(sec.c_str(), key.c_str(),
                                 g.items[j].path.c_str(), ini.c_str());
      if (!g.items[j].originalDesktopPath.empty()) {
        std::wstring origKey = L"Orig" + std::to_wstring(j);
        WritePrivateProfileStringW(sec.c_str(), origKey.c_str(),
                                   g.items[j].originalDesktopPath.c_str(),
                                   ini.c_str());
      }
      if (g.items[j].customCategory) {
        std::wstring catKey = L"Cat" + std::to_wstring(j);
        WritePrivateProfileStringW(
            sec.c_str(), catKey.c_str(),
            std::to_wstring(static_cast<int>(g.items[j].category)).c_str(),
            ini.c_str());
      }
    }
  }
}

void DesktopPodsManager::DestroyPodWindows() {
  DestroyClockWindow();
  for (auto &g : m_groups) {
    if (g.hwnd) {
      KillTimer(g.hwnd, kTimerCurtainAnim);
      KillTimer(g.hwnd, kTimerSwipeAnim);
      KillTimer(g.hwnd, kTimerHwheelSettle);
      RevokeDragDrop(g.hwnd);
    }
    if (g.dropTarget) {
      g.dropTarget->Detach();
      g.dropTarget->Release();
      g.dropTarget = nullptr;
    }
    if (g.hwnd) {
      DestroyWindow(g.hwnd);
      g.hwnd = nullptr;
    }
    ClearPodMotionCaches(g);
    ReleasePodBackBuffer(g);
  }
}

void DesktopPodsManager::RebuildPodWindows() {
  DestroyPodWindows();
  if (!m_enabled)
    return;

  m_defViewParent = FindDesktopDefView();
  for (size_t i = 0; i < m_groups.size(); ++i) {
    CreatePodWindow(i);
    RenderPod(i);
  }
  if (m_showClock && !m_groups.empty()) {
    CreateClockWindow();
    UpdateClock(true);
    ScheduleNextClockTick();
  }
  KeepDesktopIconsClearOfPods();
}

void DesktopPodsManager::PositionPodWindow(size_t idx) {
  if (idx >= m_groups.size() || !m_groups[idx].hwnd)
    return;
  auto &g = m_groups[idx];
  int fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop;
  GetPodMetrics(fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop);

  RECT work = GetActiveWorkArea();
  if (g.x < 0 || g.y < 0) {
    int offset = static_cast<int>(idx) * (fullW + S(12));
    g.x = static_cast<int>(work.right) - fullW - S(16) - offset;
    g.y = static_cast<int>(work.bottom) - fullH - S(12);
    UpdatePodNormalizedAnchor(idx);
  }

  int curX = 0, curY = 0, curW = 0, curH = 0;
  GetCurrentPodRect(idx, curX, curY, curW, curH);

  POINT pt{curX, curY};
  if (m_defViewParent && IsWindow(m_defViewParent) &&
      GetParent(g.hwnd) == m_defViewParent) {
    MapWindowPoints(nullptr, m_defViewParent, &pt, 1);
    SetWindowPos(g.hwnd, HWND_TOP, pt.x, pt.y, curW, curH,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOREDRAW);
  } else {
    SetWindowPos(g.hwnd, HWND_BOTTOM, pt.x, pt.y, curW, curH,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOREDRAW);
  }
  if (idx == 0 && m_showClock && m_clockHwnd && IsWindow(m_clockHwnd)) {
    PositionClockWindow();
  }
}

void DesktopPodsManager::EnsurePodsAboveListView() {
  if (!m_enabled || m_groups.empty())
    return;
  m_defViewParent = FindDesktopDefView();
  if (!m_defViewParent || !IsWindow(m_defViewParent))
    return;

  HWND topChild = GetWindow(m_defViewParent, GW_CHILD);
  bool needsLift = false;
  if (topChild) {
    wchar_t cls[64]{};
    if (GetClassNameW(topChild, cls, static_cast<int>(std::size(cls))) > 0 &&
        wcscmp(cls, kPodClassName) != 0 && wcscmp(cls, kClockClassName) != 0) {
      needsLift = true;
    }
  }

  for (size_t i = 0; i < m_groups.size(); ++i) {
    HWND hwnd = m_groups[i].hwnd;
    if (!hwnd || !IsWindow(hwnd))
      continue;
    if (GetParent(hwnd) != m_defViewParent) {
      AttachPodToDesktop(i);
      RenderPod(i);
    } else {
      int expX = 0, expY = 0, expW = 0, expH = 0;
      GetCurrentPodRect(i, expX, expY, expW, expH);
      RECT actual{};
      bool drifted = GetWindowRect(hwnd, &actual) &&
                     (std::abs(actual.left - expX) > 2 ||
                      std::abs(actual.top - expY) > 2 ||
                      std::abs((actual.right - actual.left) - expW) > 2 ||
                      std::abs((actual.bottom - actual.top) - expH) > 2);
      if (drifted) {
        PositionPodWindow(i);
        RenderPod(i);
      } else if (needsLift || !IsWindowVisible(hwnd)) {
        SetWindowPos(hwnd, HWND_TOP, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW |
                         SWP_NOREDRAW);
        RenderPod(i);
      }
    }
  }

  if (m_showClock && !m_groups.empty()) {
    if (!m_clockHwnd || !IsWindow(m_clockHwnd)) {
      CreateClockWindow();
      UpdateClock(true);
    } else if (GetParent(m_clockHwnd) != m_defViewParent) {
      AttachClockToDesktop();
      UpdateClock(true);
    } else {
      int expX = 0, expY = 0, expW = 0, expH = 0;
      GetClockRect(expX, expY, expW, expH);
      RECT actual{};
      bool drifted = GetWindowRect(m_clockHwnd, &actual) &&
                     (std::abs(actual.left - expX) > 2 ||
                      std::abs(actual.top - expY) > 2 ||
                      std::abs((actual.right - actual.left) - expW) > 2 ||
                      std::abs((actual.bottom - actual.top) - expH) > 2);
      if (drifted) {
        PositionClockWindow();
        UpdateClock(true);
      } else if (needsLift || !IsWindowVisible(m_clockHwnd)) {
        SetWindowPos(m_clockHwnd, HWND_TOP, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW |
                         SWP_NOREDRAW);
        UpdateClock(true);
      }
    }
  }
}

void DesktopPodsManager::AttachPodToDesktop(size_t idx) {
  if (idx >= m_groups.size() || !m_groups[idx].hwnd)
    return;
  HWND hwnd = m_groups[idx].hwnd;

  m_defViewParent = FindDesktopDefView();
  if (m_defViewParent && IsWindow(m_defViewParent)) {
    LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    style = (style & ~WS_POPUP) | WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS;
    SetWindowLongPtrW(hwnd, GWL_STYLE, style);
    SetParent(hwnd, m_defViewParent);
    SetWindowPos(hwnd, HWND_TOP, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED |
                     SWP_SHOWWINDOW);
  }
  PositionPodWindow(idx);
}

void DesktopPodsManager::CreatePodWindow(size_t idx) {
  auto &g = m_groups[idx];
  int fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop;
  GetPodMetrics(fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop);

  g.hwnd = CreateWindowExW(
      WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_ACCEPTFILES,
      kPodClassName, g.name.c_str(), WS_POPUP | WS_CLIPSIBLINGS, 0, 0, fullW,
      fullH, nullptr, nullptr, m_hInstance, this);

  if (g.hwnd) {
    AttachPodToDesktop(idx);
    g.dropTarget = new PodDropTarget(this, g.hwnd);
    RegisterDragDrop(g.hwnd, g.dropTarget);
  }
}

void DesktopPodsManager::RenderAllPods() {
  for (size_t i = 0; i < m_groups.size(); ++i) {
    if (m_groups[i].hwnd) {
      RenderPod(i);
    }
  }
}

void DesktopPodsManager::OnDisplayOrShellChanged() {
  for (size_t i = 0; i < m_groups.size(); ++i) {
    if (m_groups[i].normX < 0.0f || m_groups[i].normY < 0.0f) {
      UpdatePodNormalizedAnchor(i);
    }
  }
  RefreshDpiScale();
  ClearFonts();
  EnsureFonts();
  ApplyNormalizedPositions();
  if (!m_enabled)
    return;
  m_defViewParent = FindDesktopDefView();
  for (size_t i = 0; i < m_groups.size(); ++i) {
    if (m_groups[i].hwnd) {
      ClearPodMotionCaches(m_groups[i]);
      ReleasePodBackBuffer(m_groups[i]);
      EnsureActiveCategoryPillVisible(i);
      AttachPodToDesktop(i);
      RenderPod(i);
    }
  }
  if (m_showClock && !m_groups.empty()) {
    ReleaseClockBackBuffer();
    if (!m_clockHwnd || !IsWindow(m_clockHwnd)) {
      CreateClockWindow();
    } else {
      AttachClockToDesktop();
    }
    UpdateClock(true);
    if (m_desktopVisible) {
      ScheduleNextClockTick();
    }
  }
  KeepDesktopIconsClearOfPods();
}

bool DesktopPodsManager::IsAnyPodAnimating() const {
  for (const auto &g : m_groups) {
    if (g.curtainAnimating || g.gridSwipeAnimating || g.hwheelActive ||
        g.swipingCategory || g.swipingCategoryRmb || g.draggingCurtainX ||
        g.draggingCurtainY || g.draggingPod || g.draggingCatStrip) {
      return true;
    }
  }
  return false;
}

void DesktopPodsManager::OnDesktopGuardTick(bool desktopVisible) {
  const bool wasVisible = m_desktopVisible;
  m_desktopVisible = desktopVisible;
  SyncAudioVisualizerState();

  if (!m_pendingPlacements.empty()) {
    ProcessPendingIconPlacement();
  }
  if (!m_enabled || m_groups.empty()) {
    return;
  }
  if (IsAnyPodAnimating()) {
    return; // Never interrupt active 60+ FPS Pod animations with Explorer COM
            // calls
  }
  EnsurePodsAboveListView();

  if (!desktopVisible) {
    // Pause clock tick timer & free Pod/Clock DIB back-buffers while desktop is
    // hidden (DWM retains the rendered layered surfaces!)
    if (m_clockHwnd && IsWindow(m_clockHwnd)) {
      KillTimer(m_clockHwnd, kTimerClockTick);
    }
    bool freedAny = false;
    if (m_clockBackDib) {
      ReleaseClockBackBuffer();
      freedAny = true;
    }
    for (auto &g : m_groups) {
      if (g.backDib || g.bgCache || g.pageCache[0].valid ||
          g.pageCache[1].valid) {
        ClearPodMotionCaches(g);
        ReleasePodBackBuffer(g);
        freedAny = true;
      }
    }
    if (freedAny) {
      m_dwAlphaScratch.clear();
      m_dwAlphaScratch.shrink_to_fit();
      TrimProcessMemoryOptimized(true);
    }
    return;
  }

  if (m_showClock && m_clockHwnd && IsWindow(m_clockHwnd)) {
    if (!wasVisible) {
      UpdateClock(false);
      ScheduleNextClockTick();
    } else {
      // Safety net in case timer was cleared by shell hiccup
      UpdateClock(false);
    }
  }

  if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0)
    return;
  if (m_internalDragPod >= 0)
    return;

  // Lightweight 12s check: inspect SysListView32 item count via 1 Win32
  // message (0 COM / 0 ieframe.dll!) and only invoke ShellWindows if desktop
  // icons are visible AND their count actually changed.
  m_guardTickCounter++;
  if (m_guardTickCounter >= 16) {
    m_guardTickCounter = 0;
    if (AreNativeDesktopIconsVisible()) {
      HWND defView = m_defViewParent ? m_defViewParent : FindDesktopDefView();
      HWND lv = defView ? FindWindowExW(defView, nullptr, L"SysListView32", nullptr)
                        : nullptr;
      constexpr UINT kLvmGetItemCount = 0x1004;
      int curCount =
          lv ? static_cast<int>(SendMessageW(lv, kLvmGetItemCount, 0, 0)) : 0;
      if (curCount > 0 && curCount != m_lastDesktopIconCount) {
        m_lastDesktopIconCount = curCount;
        KeepDesktopIconsClearOfPods();
      } else if (curCount == 0) {
        m_lastDesktopIconCount = 0;
      }
    }
  }
}

bool DesktopPodsManager::IsPointInsideAnyPod(POINT screenPt) const {
  if (!m_enabled)
    return false;
  for (size_t i = 0; i < m_groups.size(); ++i) {
    if (!m_groups[i].hwnd || !IsWindowVisible(m_groups[i].hwnd))
      continue;
    int rx = 0, ry = 0, rw = 0, rh = 0;
    GetCurrentPodRect(i, rx, ry, rw, rh);
    RECT r{rx, ry, rx + rw, ry + rh};
    if (PtInRect(&r, screenPt))
      return true;
  }
  return false;
}

bool DesktopPodsManager::IsPointOverDesktopSurface(POINT screenPt) const {
  if (IsPointInsideAnyPod(screenPt))
    return false;
  HWND hit = WindowFromPoint(screenPt);
  if (!hit)
    return true;
  wchar_t cls[128]{};
  if (GetClassNameW(hit, cls, static_cast<int>(std::size(cls))) <= 0)
    return false;
  return (wcscmp(cls, L"SysListView32") == 0 ||
          wcscmp(cls, L"SHELLDLL_DefView") == 0 ||
          wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0 ||
          wcscmp(cls, L"ZeroWall_WallpaperHost") == 0);
}

void DesktopPodsManager::KeepDesktopIconsClearOfPods() {
  if (!m_enabled || m_groups.empty())
    return;
  // Never load CLSID_ShellWindows / ieframe.dll if native desktop icons are
  // hidden or desktop has 0 icons!
  if (!AreNativeDesktopIconsVisible())
    return;
  HWND defView = m_defViewParent ? m_defViewParent : FindDesktopDefView();
  HWND lv = defView ? FindWindowExW(defView, nullptr, L"SysListView32", nullptr)
                    : nullptr;
  constexpr UINT kLvmGetItemCount = 0x1004;
  int lvCount =
      lv ? static_cast<int>(SendMessageW(lv, kLvmGetItemCount, 0, 0)) : 0;
  m_lastDesktopIconCount = lvCount;
  if (lvCount <= 0)
    return;

  std::vector<RECT> podRects;
  const int margin = S(6);
  for (size_t i = 0; i < m_groups.size(); ++i) {
    if (m_groups[i].hwnd && IsWindowVisible(m_groups[i].hwnd)) {
      int rx = 0, ry = 0, rw = 0, rh = 0;
      GetCurrentPodRect(i, rx, ry, rw, rh);
      podRects.push_back(
          RECT{rx - margin, ry - margin, rx + rw + margin, ry + rh + margin});
    }
  }
  if (m_showClock && m_clockHwnd && IsWindowVisible(m_clockHwnd)) {
    int cx = 0, cy = 0, cw = 0, ch = 0;
    GetClockRect(cx, cy, cw, ch);
    if (cw > 0 && ch > 0) {
      podRects.push_back(
          RECT{cx - margin, cy - margin, cx + cw + margin, cy + ch + margin});
    }
  }
  if (podRects.empty())
    return;

  IFolderView *pfv = nullptr;
  if (!GetDesktopFolderView(&pfv, nullptr) || !pfv)
    return;

  int count = 0;
  if (FAILED(pfv->ItemCount(SVGIO_ALLVIEW, &count)) || count <= 0) {
    pfv->Release();
    return;
  }

  POINT sp{};
  if (FAILED(pfv->GetSpacing(&sp)) || sp.x < 40 || sp.y < 40) {
    sp.x = S(90);
    sp.y = S(92);
  }

  struct DeskIcon {
    PITEMID_CHILD pidl = nullptr;
    POINT pt{};
    bool overlapsPod = false;
  };
  std::vector<DeskIcon> icons;
  icons.reserve(static_cast<size_t>(count));

  const int iconBoxW = std::max(32, static_cast<int>(sp.x) - S(10));
  const int iconBoxH = std::max(32, static_cast<int>(sp.y) - S(10));
  bool anyOverlap = false;

  for (int i = 0; i < count; ++i) {
    PITEMID_CHILD pidl = nullptr;
    if (SUCCEEDED(pfv->Item(i, &pidl)) && pidl) {
      POINT pt{};
      if (SUCCEEDED(pfv->GetItemPosition(pidl, &pt))) {
        RECT iconRc{pt.x, pt.y, pt.x + iconBoxW, pt.y + iconBoxH};
        bool hit = false;
        for (const auto &pr : podRects) {
          if (RectsOverlap(iconRc, pr)) {
            hit = true;
            break;
          }
        }
        if (hit)
          anyOverlap = true;
        icons.push_back({pidl, pt, hit});
      } else {
        CoTaskMemFree(pidl);
      }
    }
  }

  if (!anyOverlap) {
    for (auto &ic : icons)
      CoTaskMemFree(ic.pidl);
    pfv->Release();
    return;
  }

  int originX = 32;
  int originY = 2;
  for (const auto &ic : icons) {
    if (ic.pt.x >= 0 && ic.pt.y >= 0) {
      originX = ic.pt.x % sp.x;
      originY = ic.pt.y % sp.y;
      break;
    }
  }

  RECT work = GetWorkArea();
  std::vector<POINT> freeSlots;
  for (int gx = static_cast<int>(work.left) + originX;
       gx + iconBoxW <= work.right; gx += sp.x) {
    for (int gy = static_cast<int>(work.top) + originY;
         gy + iconBoxH <= work.bottom; gy += sp.y) {
      RECT cellRc{gx, gy, gx + iconBoxW, gy + iconBoxH};
      bool blocked = false;
      for (const auto &pr : podRects) {
        if (RectsOverlap(cellRc, pr)) {
          blocked = true;
          break;
        }
      }
      if (blocked)
        continue;

      bool occupied = false;
      for (const auto &ic : icons) {
        if (ic.overlapsPod)
          continue;
        if (std::abs(ic.pt.x - gx) < sp.x / 2 &&
            std::abs(ic.pt.y - gy) < sp.y / 2) {
          occupied = true;
          break;
        }
      }
      if (!occupied) {
        freeSlots.push_back(POINT{gx, gy});
      }
    }
  }

  std::vector<PCITEMID_CHILD> movePidls;
  std::vector<POINT> movePts;
  for (auto &ic : icons) {
    if (!ic.overlapsPod || freeSlots.empty())
      continue;
    size_t bestIdx = 0;
    long long bestDist = (1LL << 60);
    for (size_t s = 0; s < freeSlots.size(); ++s) {
      long long dx = static_cast<long long>(freeSlots[s].x - ic.pt.x);
      long long dy = static_cast<long long>(freeSlots[s].y - ic.pt.y);
      long long d2 = dx * dx + dy * dy;
      if (d2 < bestDist) {
        bestDist = d2;
        bestIdx = s;
      }
    }
    movePidls.push_back(ic.pidl);
    movePts.push_back(freeSlots[bestIdx]);
    freeSlots.erase(freeSlots.begin() + static_cast<ptrdiff_t>(bestIdx));
  }

  if (!movePidls.empty()) {
    pfv->SelectAndPositionItems(static_cast<UINT>(movePidls.size()),
                                movePidls.data(), movePts.data(),
                                SVSI_POSITIONITEM);
  }

  for (auto &ic : icons)
    CoTaskMemFree(ic.pidl);
  pfv->Release();
}

bool DesktopPodsManager::TryPositionDesktopIcon(const std::wstring &filePath,
                                                POINT desiredScreenPt) {
  IFolderView *pfv = nullptr;
  IShellFolder *psf = nullptr;
  if (!GetDesktopFolderView(&pfv, &psf) || !pfv || !psf) {
    if (psf)
      psf->Release();
    if (pfv)
      pfv->Release();
    return false;
  }

  int count = 0;
  bool placed = false;
  if (SUCCEEDED(pfv->ItemCount(SVGIO_ALLVIEW, &count)) && count > 0) {
    POINT sp{};
    if (FAILED(pfv->GetSpacing(&sp)) || sp.x < 40 || sp.y < 40) {
      sp.x = S(90);
      sp.y = S(92);
    }

    std::wstring targetLow = ToLowerStr(filePath);
    std::wstring targetNameLow = ToLowerStr(GetFileNameOnly(filePath));

    for (int i = 0; i < count; ++i) {
      PITEMID_CHILD pidl = nullptr;
      if (SUCCEEDED(pfv->Item(i, &pidl)) && pidl) {
        STRRET sr{};
        wchar_t buf[MAX_PATH * 4]{};
        if (SUCCEEDED(psf->GetDisplayNameOf(pidl, SHGDN_FORPARSING, &sr)) &&
            SUCCEEDED(StrRetToBufW(&sr, pidl, buf,
                                   static_cast<UINT>(std::size(buf))))) {
          std::wstring curLow = ToLowerStr(buf);
          std::wstring curNameLow = ToLowerStr(GetFileNameOnly(buf));
          if (curLow == targetLow || curNameLow == targetNameLow) {
            RECT work = GetWorkArea();
            POINT pt{std::clamp(static_cast<int>(desiredScreenPt.x - sp.x / 2),
                                static_cast<int>(work.left),
                                static_cast<int>(work.right - sp.x)),
                     std::clamp(static_cast<int>(desiredScreenPt.y - sp.y / 2),
                                static_cast<int>(work.top),
                                static_cast<int>(work.bottom - sp.y))};
            PCITEMID_CHILD cpidl = pidl;
            if (SUCCEEDED(pfv->SelectAndPositionItems(1, &cpidl, &pt,
                                                      SVSI_POSITIONITEM))) {
              placed = true;
            }
          }
        }
        CoTaskMemFree(pidl);
        if (placed)
          break;
      }
    }
  }

  psf->Release();
  pfv->Release();
  return placed;
}

void DesktopPodsManager::ScheduleDesktopIconPlacement(
    const std::wstring &filePath, POINT desiredScreenPt) {
  if (filePath.empty())
    return;
  if (TryPositionDesktopIcon(filePath, desiredScreenPt)) {
    KeepDesktopIconsClearOfPods();
    return;
  }
  m_pendingPlacements.push_back({filePath, desiredScreenPt, 8});
}

void DesktopPodsManager::ProcessPendingIconPlacement() {
  for (auto it = m_pendingPlacements.begin();
       it != m_pendingPlacements.end();) {
    if (TryPositionDesktopIcon(it->filePath, it->desiredPt)) {
      it = m_pendingPlacements.erase(it);
      KeepDesktopIconsClearOfPods();
    } else {
      it->retriesLeft--;
      if (it->retriesLeft <= 0) {
        it = m_pendingPlacements.erase(it);
      } else {
        ++it;
      }
    }
  }
}

DropActionKind DesktopPodsManager::EvaluateDropAction(
    size_t podIdx, int targetRealItem,
    const std::vector<std::wstring> &paths) const {
  if (podIdx >= m_groups.size() || paths.empty())
    return DropActionKind::None;
  const auto &g = m_groups[podIdx];

  if (m_internalDragPod == static_cast<int>(podIdx) &&
      m_internalDragItem >= 0) {
    if (targetRealItem < 0 || targetRealItem == m_internalDragItem) {
      return DropActionKind::None;
    }
    if (IsRecycleBinPath(g.items[targetRealItem].path) &&
        !IsVirtualShellPath(paths[0])) {
      return DropActionKind::SendToRecycleBin;
    }
    ResolvedTarget rt = ResolveItemTarget(g.items[targetRealItem].path);
    if (rt.isApp && !AreAllAppShortcutsOrExes(paths))
      return DropActionKind::OpenWithApp;
    if (rt.isFolder && !AreAllAppShortcutsOrExes(paths))
      return DropActionKind::MoveToFolder;
    return DropActionKind::Reorder;
  }

  if (targetRealItem >= 0 &&
      targetRealItem < static_cast<int>(g.items.size())) {
    if (IsRecycleBinPath(g.items[targetRealItem].path) &&
        !IsVirtualShellPath(paths[0])) {
      return DropActionKind::SendToRecycleBin;
    }
    ResolvedTarget rt = ResolveItemTarget(g.items[targetRealItem].path);
    bool altHeld = (GetKeyState(VK_MENU) & 0x8000) != 0;
    if (rt.isApp && (!AreAllAppShortcutsOrExes(paths) || altHeld))
      return DropActionKind::OpenWithApp;
    if (rt.isFolder && !AreAllAppShortcutsOrExes(paths))
      return DropActionKind::MoveToFolder;
  }

  return DropActionKind::AddToPod;
}

DWORD DesktopPodsManager::OnOleDragUpdate(
    HWND hwnd, POINT screenPt, const std::vector<std::wstring> &draggedPaths,
    bool active) {
  int idx = FindPodIndexByHwnd(hwnd);
  if (idx < 0)
    return DROPEFFECT_NONE;
  auto &g = m_groups[idx];

  if (!active || draggedPaths.empty()) {
    if (g.dragOverActive || g.dragTargetItem != -1 ||
        g.dragAction != DropActionKind::None) {
      g.dragOverActive = false;
      g.dragTargetItem = -1;
      g.dragAction = DropActionKind::None;
      RenderPod(static_cast<size_t>(idx));
    }
    return DROPEFFECT_NONE;
  }

  POINT clientPt = screenPt;
  ScreenToClient(hwnd, &clientPt);
  int targetRealItem =
      HitTestItem(static_cast<size_t>(idx), clientPt.x, clientPt.y);
  DropActionKind action = EvaluateDropAction(static_cast<size_t>(idx),
                                             targetRealItem, draggedPaths);

  bool newActive = (action != DropActionKind::None);
  int newTarget = (action == DropActionKind::OpenWithApp ||
                   action == DropActionKind::MoveToFolder ||
                   action == DropActionKind::SendToRecycleBin ||
                   action == DropActionKind::Reorder)
                      ? targetRealItem
                      : -1;

  if (g.dragOverActive != newActive || g.dragTargetItem != newTarget ||
      g.dragAction != action) {
    g.dragOverActive = newActive;
    g.dragTargetItem = newTarget;
    g.dragAction = action;
    RenderPod(static_cast<size_t>(idx));
  }

  switch (action) {
  case DropActionKind::AddToPod:
  case DropActionKind::Reorder:
  case DropActionKind::MoveToFolder:
  case DropActionKind::SendToRecycleBin:
    return DROPEFFECT_MOVE;
  case DropActionKind::OpenWithApp:
    return DROPEFFECT_COPY;
  default:
    return DROPEFFECT_NONE;
  }
}

DWORD DesktopPodsManager::OnOleDrop(
    HWND hwnd, POINT screenPt, const std::vector<std::wstring> &droppedPaths) {
  int idx = FindPodIndexByHwnd(hwnd);
  if (idx < 0 || droppedPaths.empty())
    return DROPEFFECT_NONE;
  auto &g = m_groups[idx];

  POINT clientPt = screenPt;
  ScreenToClient(hwnd, &clientPt);
  int targetRealItem =
      HitTestItem(static_cast<size_t>(idx), clientPt.x, clientPt.y);
  DropActionKind action = EvaluateDropAction(static_cast<size_t>(idx),
                                             targetRealItem, droppedPaths);

  if (action == DropActionKind::Reorder && m_internalDragPod == idx &&
      m_internalDragItem >= 0 &&
      m_internalDragItem < static_cast<int>(g.items.size()) &&
      targetRealItem >= 0 &&
      targetRealItem < static_cast<int>(g.items.size())) {
    PodItem moved = std::move(g.items[m_internalDragItem]);
    g.items.erase(g.items.begin() + m_internalDragItem);
    g.items.insert(g.items.begin() + targetRealItem, std::move(moved));
    g.selectedItem = targetRealItem;
    m_internalDragHandled = true;
    SaveToIni();
    RenderPod(static_cast<size_t>(idx));
    return DROPEFFECT_MOVE;
  }

  if (action == DropActionKind::SendToRecycleBin) {
    SendFilesToRecycleBin(droppedPaths);
    if (m_internalDragPod >= 0 &&
        m_internalDragPod < static_cast<int>(m_groups.size()) &&
        m_internalDragItem >= 0 &&
        m_internalDragItem <
            static_cast<int>(m_groups[m_internalDragPod].items.size())) {
      if (GetFileAttributesW(m_groups[m_internalDragPod]
                                 .items[m_internalDragItem]
                                 .path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        RemoveItemFromGroup(static_cast<size_t>(m_internalDragPod),
                            m_internalDragItem, false);
      }
      m_internalDragHandled = true;
    }
    ClearIconCache();
    RenderAllPods();
    return DROPEFFECT_MOVE;
  }

  if (action == DropActionKind::OpenWithApp && targetRealItem >= 0 &&
      targetRealItem < static_cast<int>(g.items.size())) {
    std::wstring appPath = g.items[targetRealItem].path;
    if (m_internalDragPod >= 0)
      m_internalDragHandled = true;
    LaunchOpenWith(appPath, droppedPaths);
    return DROPEFFECT_COPY;
  }

  if (action == DropActionKind::MoveToFolder && targetRealItem >= 0 &&
      targetRealItem < static_cast<int>(g.items.size())) {
    ResolvedTarget rt = ResolveItemTarget(g.items[targetRealItem].path);
    if (rt.isFolder) {
      MoveFilesIntoFolder(rt.targetPath, droppedPaths);
      if (m_internalDragPod >= 0 &&
          m_internalDragPod < static_cast<int>(m_groups.size()) &&
          m_internalDragItem >= 0 &&
          m_internalDragItem <
              static_cast<int>(m_groups[m_internalDragPod].items.size())) {
        if (GetFileAttributesW(m_groups[m_internalDragPod]
                                   .items[m_internalDragItem]
                                   .path.c_str()) == INVALID_FILE_ATTRIBUTES) {
          RemoveItemFromGroup(static_cast<size_t>(m_internalDragPod),
                              m_internalDragItem, false);
        }
        m_internalDragHandled = true;
      }
      return DROPEFFECT_MOVE;
    }
  }

  if (action == DropActionKind::AddToPod) {
    if (m_internalDragPod >= 0 && m_internalDragPod != idx &&
        m_internalDragPod < static_cast<int>(m_groups.size()) &&
        m_internalDragItem >= 0 &&
        m_internalDragItem <
            static_cast<int>(m_groups[m_internalDragPod].items.size())) {
      PodItem moved =
          std::move(m_groups[m_internalDragPod].items[m_internalDragItem]);
      m_groups[m_internalDragPod].items.erase(
          m_groups[m_internalDragPod].items.begin() + m_internalDragItem);
      m_groups[m_internalDragPod].selectedItem = -1;
      g.items.push_back(std::move(moved));
      m_internalDragHandled = true;
      SaveToIni();
      RenderPod(static_cast<size_t>(m_internalDragPod));
      RenderPod(static_cast<size_t>(idx));
      return DROPEFFECT_MOVE;
    }

    AddItemsToGroup(static_cast<size_t>(idx), droppedPaths);
    return m_moveFromDesktop ? DROPEFFECT_MOVE : DROPEFFECT_COPY;
  }

  return DROPEFFECT_NONE;
}

void DesktopPodsManager::BeginItemOleDrag(size_t podIdx, int realItemIdx) {
  if (podIdx >= m_groups.size())
    return;
  auto &g = m_groups[podIdx];
  if (realItemIdx < 0 || realItemIdx >= static_cast<int>(g.items.size()))
    return;

  std::wstring itemPath = g.items[realItemIdx].path;
  if (!PathExistsOrVirtual(itemPath))
    return;

  PIDLIST_ABSOLUTE fullPidl = nullptr;
  if (FAILED(SHParseDisplayName(itemPath.c_str(), nullptr, &fullPidl, 0,
                                nullptr)) ||
      !fullPidl)
    return;

  IShellFolder *parentFolder = nullptr;
  PCUITEMID_CHILD childPidl = nullptr;
  IDataObject *dataObj = nullptr;
  if (SUCCEEDED(
          SHBindToParent(fullPidl, IID_PPV_ARGS(&parentFolder), &childPidl)) &&
      parentFolder && childPidl) {
    parentFolder->GetUIObjectOf(g.hwnd, 1, &childPidl, IID_IDataObject, nullptr,
                                reinterpret_cast<void **>(&dataObj));
    parentFolder->Release();
  }
  CoTaskMemFree(fullPidl);
  if (!dataObj)
    return;

  m_internalDragPod = static_cast<int>(podIdx);
  m_internalDragItem = realItemIdx;
  m_internalDragHandled = false;

  DWORD effect = DROPEFFECT_NONE;
  HRESULT hr = SHDoDragDrop(g.hwnd, dataObj, nullptr,
                            DROPEFFECT_MOVE | DROPEFFECT_COPY | DROPEFFECT_LINK,
                            &effect);
  dataObj->Release();

  POINT dropPt{};
  GetCursorPos(&dropPt);

  bool handled = m_internalDragHandled;
  m_internalDragPod = -1;
  m_internalDragItem = -1;
  m_internalDragHandled = false;
  if (handled)
    return;

  bool droppedOnDesktop = IsPointOverDesktopSurface(dropPt);
  if (droppedOnDesktop && IsVirtualShellPath(itemPath)) {
    std::wstring guid = ExtractShellGuid(itemPath);
    if (!guid.empty()) {
      SetDesktopSystemIconHidden(guid, false);
    }
    if (podIdx < m_groups.size() &&
        realItemIdx < static_cast<int>(m_groups[podIdx].items.size()) &&
        m_groups[podIdx].items[realItemIdx].path == itemPath) {
      RemoveItemFromGroup(podIdx, realItemIdx, false);
    }
    Sleep(120);
    ScheduleDesktopIconPlacement(itemPath, dropPt);
    return;
  }

  bool fileMovedAway =
      (GetFileAttributesW(itemPath.c_str()) == INVALID_FILE_ATTRIBUTES);

  if (droppedOnDesktop) {
    std::wstring fileName = GetFileNameOnly(itemPath);
    std::wstring desktopDir = GetUserDesktopDirectory();
    std::wstring desktopPath;

    if (fileMovedAway) {
      if (podIdx < m_groups.size() &&
          realItemIdx < static_cast<int>(m_groups[podIdx].items.size()) &&
          !m_groups[podIdx].items[realItemIdx].originalDesktopPath.empty() &&
          GetFileAttributesW(m_groups[podIdx]
                                 .items[realItemIdx]
                                 .originalDesktopPath.c_str()) !=
              INVALID_FILE_ATTRIBUTES) {
        desktopPath = m_groups[podIdx].items[realItemIdx].originalDesktopPath;
      } else if (!desktopDir.empty()) {
        desktopPath = desktopDir + L"\\" + fileName;
      }
    } else if (IsDirectDesktopEntry(itemPath)) {
      desktopPath = itemPath;
    } else if (!desktopDir.empty()) {
      std::wstring origPath =
          (podIdx < m_groups.size() &&
           realItemIdx < static_cast<int>(m_groups[podIdx].items.size()))
              ? m_groups[podIdx].items[realItemIdx].originalDesktopPath
              : L"";
      std::wstring dest =
          (!origPath.empty() &&
           GetFileAttributesW(origPath.c_str()) == INVALID_FILE_ATTRIBUTES)
              ? origPath
              : BuildUniqueDestPath(desktopDir, fileName);
      if (MovePathToDest(itemPath, dest)) {
        SHChangeNotify(SHCNE_CREATE, SHCNF_PATHW, dest.c_str(), nullptr);
        desktopPath = dest;
      }
    }

    if (!desktopPath.empty()) {
      if (podIdx < m_groups.size() &&
          realItemIdx < static_cast<int>(m_groups[podIdx].items.size()) &&
          m_groups[podIdx].items[realItemIdx].path == itemPath) {
        RemoveItemFromGroup(podIdx, realItemIdx, false);
      }
      Sleep(90);
      ScheduleDesktopIconPlacement(desktopPath, dropPt);
      return;
    }
  }

  if (hr == DRAGDROP_S_DROP && (effect == DROPEFFECT_MOVE || fileMovedAway)) {
    if (podIdx < m_groups.size() &&
        realItemIdx < static_cast<int>(m_groups[podIdx].items.size()) &&
        m_groups[podIdx].items[realItemIdx].path == itemPath) {
      RemoveItemFromGroup(podIdx, realItemIdx, false);
    }
  }
}

Gdiplus::Bitmap *DesktopPodsManager::GetCachedIcon(const std::wstring &path) {
  std::wstring key = ToLowerStr(path);
  for (auto &e : m_iconCache) {
    if (e.key == key)
      return e.bmp;
  }

  SHFILEINFOW sfi{};
  std::unique_ptr<Gdiplus::Bitmap> bmp;
  if (IsVirtualShellPath(path)) {
    PIDLIST_ABSOLUTE pidl = nullptr;
    if (SUCCEEDED(
            SHParseDisplayName(path.c_str(), nullptr, &pidl, 0, nullptr)) &&
        pidl) {
      if (SHGetFileInfoW(reinterpret_cast<LPCWSTR>(pidl), 0, &sfi, sizeof(sfi),
                         SHGFI_PIDL | SHGFI_ICON | SHGFI_LARGEICON) &&
          sfi.hIcon) {
        bmp = CreateArgbBitmapFromHIcon(sfi.hIcon);
        DestroyIcon(sfi.hIcon);
      }
      CoTaskMemFree(pidl);
    }
  } else if (SHGetFileInfoW(path.c_str(), 0, &sfi, sizeof(sfi),
                            SHGFI_ICON | SHGFI_LARGEICON) &&
             sfi.hIcon) {
    bmp = CreateArgbBitmapFromHIcon(sfi.hIcon);
    DestroyIcon(sfi.hIcon);
  }

  if (!bmp) {
    DWORD attrs = GetFileAttributesW(path.c_str());
    DWORD pseudoAttr =
        (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY))
            ? FILE_ATTRIBUTE_DIRECTORY
            : FILE_ATTRIBUTE_NORMAL;
    if (SHGetFileInfoW(L"dummy", pseudoAttr, &sfi, sizeof(sfi),
                       SHGFI_ICON | SHGFI_LARGEICON |
                           SHGFI_USEFILEATTRIBUTES) &&
        sfi.hIcon) {
      bmp = CreateArgbBitmapFromHIcon(sfi.hIcon);
      DestroyIcon(sfi.hIcon);
    }
  }

  Gdiplus::Bitmap *raw = bmp.release();
  m_iconCache.push_back({std::move(key), raw});
  return raw;
}

void DesktopPodsManager::ClearIconCache() {
  for (auto &e : m_iconCache)
    delete e.bmp;
  m_iconCache.clear();
}

bool DesktopPodsManager::EnsureTextEngine() {
  if (!m_dwFactory) {
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
                                   __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown **>(&m_dwFactory))) ||
        !m_dwFactory) {
      return false;
    }
  }
  if (!m_dwAppleParams && m_dwFactory) {
    // Apple CoreText optical rendering: gamma 1.8 + subtle stem darkening + grayscale natural symmetric AA
    m_dwFactory->CreateCustomRenderingParams(
        1.8f, 0.16f, 0.0f, DWRITE_PIXEL_GEOMETRY_FLAT,
        DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC, &m_dwAppleParams);
  }
  if (m_appleFontFamily.empty() && m_dwFactory) {
    IDWriteFontCollection *fc = nullptr;
    m_appleFontFamily = L"Segoe UI";
    if (SUCCEEDED(m_dwFactory->GetSystemFontCollection(&fc, FALSE)) && fc) {
      static const wchar_t *kApplePrefs[] = {
          L"SF Pro Text",
          L"SF Pro Display",
          L"Inter",
          L"Segoe UI Variable Text",
          L"Segoe UI",
      };
      for (const wchar_t *fam : kApplePrefs) {
        UINT32 idx = 0;
        BOOL exists = FALSE;
        if (SUCCEEDED(fc->FindFamilyName(fam, &idx, &exists)) && exists) {
          m_appleFontFamily = fam;
          break;
        }
      }
      m_clockDisplayFontFamily = m_appleFontFamily;
      static const wchar_t *kDisplayPrefs[] = {
          L"Bahnschrift",
          L"SF Pro Display",
          L"Segoe UI Variable Display",
          L"Inter",
          L"Segoe UI",
      };
      for (const wchar_t *fam : kDisplayPrefs) {
        UINT32 idx = 0;
        BOOL exists = FALSE;
        if (SUCCEEDED(fc->FindFamilyName(fam, &idx, &exists)) && exists) {
          m_clockDisplayFontFamily = fam;
          break;
        }
      }
      m_jpFontFamily = m_appleFontFamily;
      static const wchar_t *kJpPrefs[] = {
          L"Meiryo",
          L"Yu Gothic UI",
          L"Yu Gothic",
          L"MS Gothic",
      };
      for (const wchar_t *fam : kJpPrefs) {
        UINT32 idx = 0;
        BOOL exists = FALSE;
        if (SUCCEEDED(fc->FindFamilyName(fam, &idx, &exists)) && exists) {
          m_jpFontFamily = fam;
          break;
        }
      }
      m_mondFontFamily = m_clockDisplayFontFamily;
      static const wchar_t *kMondPrefs[] = {
          L"Segoe UI Variable Display",
          L"Century Gothic",
          L"Bahnschrift",
          L"Segoe UI",
      };
      for (const wchar_t *fam : kMondPrefs) {
        UINT32 idx = 0;
        BOOL exists = FALSE;
        if (SUCCEEDED(fc->FindFamilyName(fam, &idx, &exists)) && exists) {
          m_mondFontFamily = fam;
          break;
        }
      }
      fc->Release();
    }
  }
  return (m_dwFactory != nullptr);
}

void DesktopPodsManager::ReleaseTextEngine() {
  if (m_dwEllipsis) {
    m_dwEllipsis->Release();
    m_dwEllipsis = nullptr;
  }
  if (m_dwItemFmt) {
    m_dwItemFmt->Release();
    m_dwItemFmt = nullptr;
  }
  if (m_dwCatFmt) {
    m_dwCatFmt->Release();
    m_dwCatFmt = nullptr;
  }
  if (m_dwCatActiveFmt) {
    m_dwCatActiveFmt->Release();
    m_dwCatActiveFmt = nullptr;
  }
  if (m_dwArrowFmt) {
    m_dwArrowFmt->Release();
    m_dwArrowFmt = nullptr;
  }
  if (m_dwClockTimeFmt) {
    m_dwClockTimeFmt->Release();
    m_dwClockTimeFmt = nullptr;
  }
  if (m_dwClockSecFmt) {
    m_dwClockSecFmt->Release();
    m_dwClockSecFmt = nullptr;
  }
  if (m_dwClockMetaFmt) {
    m_dwClockMetaFmt->Release();
    m_dwClockMetaFmt = nullptr;
  }
  if (m_dwClockStatLblFmt) {
    m_dwClockStatLblFmt->Release();
    m_dwClockStatLblFmt = nullptr;
  }
  if (m_dwClockStatValFmt) {
    m_dwClockStatValFmt->Release();
    m_dwClockStatValFmt = nullptr;
  }
  if (m_dwAppleParams) {
    m_dwAppleParams->Release();
    m_dwAppleParams = nullptr;
  }
  if (m_dwFactory) {
    m_dwFactory->Release();
    m_dwFactory = nullptr;
  }
  m_dwAlphaScratch.clear();
  m_dwAlphaScratch.shrink_to_fit();
  m_appleFontFamily.clear();
  m_clockDisplayFontFamily.clear();
}

int DesktopPodsManager::MeasureCategoryPillWidth(const wchar_t *text,
                                                 float sc) const {
  if (!text || text[0] == L'\0') {
    return static_cast<int>(std::round(42.0f * sc));
  }
  if (m_dwFactory && m_dwCatActiveFmt) {
    IDWriteTextLayout *layout = nullptr;
    UINT32 len = static_cast<UINT32>(wcslen(text));
    if (SUCCEEDED(m_dwFactory->CreateTextLayout(
            text, len, m_dwCatActiveFmt, 400.0f * sc, 40.0f * sc, &layout)) &&
        layout) {
      DWRITE_TEXT_METRICS tm{};
      if (SUCCEEDED(layout->GetMetrics(&tm))) {
        layout->Release();
        float pad = 15.0f * sc;
        return static_cast<int>(std::ceil(
            std::max(40.0f * sc, tm.widthIncludingTrailingWhitespace + pad)));
      }
      layout->Release();
    }
  }
  int chars = static_cast<int>(wcslen(text));
  return static_cast<int>(std::round((chars * 6.8f + 20.0f) * sc));
}

void DesktopPodsManager::EnsureFonts() {
  float sc = GetDpiScale();
  float wsc = GetWidgetScale();
  if (m_fontItem && m_dwItemFmt && std::fabs(sc - m_cachedFontDpi) < 0.01f &&
      std::fabs(wsc - m_cachedWidgetFontScale) < 0.01f) {
    return;
  }
  ClearFonts();
  m_cachedFontDpi = sc;
  m_cachedWidgetFontScale = wsc;
  m_fontItem = CreateCrispFontRaw(11.3f * sc, false);
  m_fontCat = CreateCrispFontRaw(10.8f * sc, false);
  m_fontCatActive = CreateCrispFontRaw(10.8f * sc, true);
  m_fontArrow = CreateCrispFontRaw(13.0f * sc, true);

  if (EnsureTextEngine() && m_dwFactory) {
    const wchar_t *fam =
        m_appleFontFamily.empty() ? L"Segoe UI" : m_appleFontFamily.c_str();

    // App Icon Labels: SF Pro Text / Segoe UI Variable Text Medium (500), tight Apple 1.17x rhythm + Unicode ellipsis
    if (SUCCEEDED(m_dwFactory->CreateTextFormat(
            fam, nullptr, DWRITE_FONT_WEIGHT_MEDIUM, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, 11.2f * sc, L"", &m_dwItemFmt)) &&
        m_dwItemFmt) {
      m_dwItemFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
      m_dwItemFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
      m_dwItemFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
      m_dwItemFmt->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM,
                                  13.2f * sc, 10.4f * sc);
      if (SUCCEEDED(m_dwFactory->CreateEllipsisTrimmingSign(m_dwItemFmt,
                                                            &m_dwEllipsis)) &&
          m_dwEllipsis) {
        DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        m_dwItemFmt->SetTrimming(&trim, m_dwEllipsis);
      }
    }

    // Category Tab Inactive: Medium (500) — balanced, never wispy or thin
    if (SUCCEEDED(m_dwFactory->CreateTextFormat(
            fam, nullptr, DWRITE_FONT_WEIGHT_MEDIUM, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, 10.8f * sc, L"", &m_dwCatFmt)) &&
        m_dwCatFmt) {
      m_dwCatFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
      m_dwCatFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
      m_dwCatFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    // Category Tab Active: Semibold (600) — refined Cupertino emphasis
    if (SUCCEEDED(m_dwFactory->CreateTextFormat(
            fam, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 10.8f * sc,
            L"", &m_dwCatActiveFmt)) &&
        m_dwCatActiveFmt) {
      m_dwCatActiveFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
      m_dwCatActiveFmt->SetParagraphAlignment(
          DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
      m_dwCatActiveFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    // Navigation Chevrons: Semibold (600)
    if (SUCCEEDED(m_dwFactory->CreateTextFormat(
            fam, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 13.5f * sc,
            L"", &m_dwArrowFmt)) &&
        m_dwArrowFmt) {
      m_dwArrowFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
      m_dwArrowFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
      m_dwArrowFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    // Floating Widget Typography (scaled independently by wsc = GetWidgetScale()!)
    const bool softClock = (m_style == PodStyle::FrostedGhost);
    const wchar_t *dispFam =
        (!softClock && !m_clockDisplayFontFamily.empty())
            ? m_clockDisplayFontFamily.c_str()
            : fam;
    const wchar_t *jpFam =
        m_jpFontFamily.empty() ? fam : m_jpFontFamily.c_str();
    const wchar_t *mondFam =
        m_mondFontFamily.empty() ? dispFam : m_mondFontFamily.c_str();

    if (SUCCEEDED(m_dwFactory->CreateTextFormat(
            dispFam, nullptr,
            softClock ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_BOLD,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 58.0f * wsc,
            L"", &m_dwClockTimeFmt)) &&
        m_dwClockTimeFmt) {
      m_dwClockTimeFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
      m_dwClockTimeFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
      m_dwClockTimeFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    if (SUCCEEDED(m_dwFactory->CreateTextFormat(
            dispFam, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 21.0f * wsc,
            L"", &m_dwClockSecFmt)) &&
        m_dwClockSecFmt) {
      m_dwClockSecFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
      m_dwClockSecFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
      m_dwClockSecFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    if (SUCCEEDED(m_dwFactory->CreateTextFormat(
            fam, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 10.5f * wsc,
            L"", &m_dwClockMetaFmt)) &&
        m_dwClockMetaFmt) {
      m_dwClockMetaFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
      m_dwClockMetaFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
      m_dwClockMetaFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    if (SUCCEEDED(m_dwFactory->CreateTextFormat(
            fam, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 9.2f * wsc,
            L"", &m_dwClockStatLblFmt)) &&
        m_dwClockStatLblFmt) {
      m_dwClockStatLblFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
      m_dwClockStatLblFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
      m_dwClockStatLblFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    if (SUCCEEDED(m_dwFactory->CreateTextFormat(
            dispFam, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 11.2f * wsc,
            L"", &m_dwClockStatValFmt)) &&
        m_dwClockStatValFmt) {
      m_dwClockStatValFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
      m_dwClockStatValFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
      m_dwClockStatValFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    // Mond Editorial Hero Time (airy light/semilight modern aesthetic)
    if (SUCCEEDED(m_dwFactory->CreateTextFormat(
            mondFam, nullptr, DWRITE_FONT_WEIGHT_SEMI_LIGHT,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 76.0f * wsc,
            L"", &m_dwHeroTimeFmt)) &&
        m_dwHeroTimeFmt) {
      m_dwHeroTimeFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
      m_dwHeroTimeFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
      m_dwHeroTimeFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    if (SUCCEEDED(m_dwFactory->CreateTextFormat(
            mondFam, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 14.5f * wsc,
            L"", &m_dwMondDayFmt)) &&
        m_dwMondDayFmt) {
      m_dwMondDayFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
      m_dwMondDayFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
      m_dwMondDayFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    if (SUCCEEDED(m_dwFactory->CreateTextFormat(
            fam, nullptr, DWRITE_FONT_WEIGHT_MEDIUM,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 11.5f * wsc,
            L"", &m_dwHeroDateFmt)) &&
        m_dwHeroDateFmt) {
      m_dwHeroDateFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
      m_dwHeroDateFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
      m_dwHeroDateFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    if (SUCCEEDED(m_dwFactory->CreateTextFormat(
            dispFam, nullptr, DWRITE_FONT_WEIGHT_BOLD,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 27.0f * wsc,
            L"", &m_dwCompactTimeFmt)) &&
        m_dwCompactTimeFmt) {
      m_dwCompactTimeFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
      m_dwCompactTimeFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
      m_dwCompactTimeFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    // Japanese Editorial & Vertical Kanji Formats (BOLD weight so Kanji reads crisp & architectural!)
    if (SUCCEEDED(m_dwFactory->CreateTextFormat(
            jpFam, nullptr, DWRITE_FONT_WEIGHT_BOLD,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 13.0f * wsc,
            L"ja-jp", &m_dwJpMetaFmt)) &&
        m_dwJpMetaFmt) {
      m_dwJpMetaFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
      m_dwJpMetaFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
      m_dwJpMetaFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    if (SUCCEEDED(m_dwFactory->CreateTextFormat(
            dispFam, nullptr, DWRITE_FONT_WEIGHT_BOLD,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 64.0f * wsc,
            L"", &m_dwJpTimeFmt)) &&
        m_dwJpTimeFmt) {
      m_dwJpTimeFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
      m_dwJpTimeFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
      m_dwJpTimeFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    if (SUCCEEDED(m_dwFactory->CreateTextFormat(
            jpFam, nullptr, DWRITE_FONT_WEIGHT_BOLD,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 21.5f * wsc,
            L"ja-jp", &m_dwJpVertFmt)) &&
        m_dwJpVertFmt) {
      m_dwJpVertFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
      m_dwJpVertFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
      m_dwJpVertFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    // Flip Clock Bold Mechanical Digits + Weekly Calendar Formats
    if (SUCCEEDED(m_dwFactory->CreateTextFormat(
            dispFam, nullptr, DWRITE_FONT_WEIGHT_BOLD,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 64.0f * wsc,
            L"", &m_dwFlipDigitFmt)) &&
        m_dwFlipDigitFmt) {
      m_dwFlipDigitFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
      m_dwFlipDigitFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
      m_dwFlipDigitFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    if (SUCCEEDED(m_dwFactory->CreateTextFormat(
            fam, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 9.6f * wsc,
            L"", &m_dwCalDayFmt)) &&
        m_dwCalDayFmt) {
      m_dwCalDayFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
      m_dwCalDayFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
      m_dwCalDayFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    if (SUCCEEDED(m_dwFactory->CreateTextFormat(
            dispFam, nullptr, DWRITE_FONT_WEIGHT_BOLD,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 15.5f * wsc,
            L"", &m_dwCalNumFmt)) &&
        m_dwCalNumFmt) {
      m_dwCalNumFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
      m_dwCalNumFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
      m_dwCalNumFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    // Music Player Formats (Cleartext / Mond Now Playing)
    if (SUCCEEDED(m_dwFactory->CreateTextFormat(
            fam, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 15.5f * wsc,
            L"", &m_dwMusicTitleFmt)) &&
        m_dwMusicTitleFmt) {
      m_dwMusicTitleFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
      m_dwMusicTitleFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
      m_dwMusicTitleFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
      if (SUCCEEDED(m_dwFactory->CreateEllipsisTrimmingSign(
              m_dwMusicTitleFmt, &m_dwMusicEllipsis)) &&
          m_dwMusicEllipsis) {
        DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        m_dwMusicTitleFmt->SetTrimming(&trim, m_dwMusicEllipsis);
      }
    }

    if (SUCCEEDED(m_dwFactory->CreateTextFormat(
            fam, nullptr, DWRITE_FONT_WEIGHT_REGULAR,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 11.4f * wsc,
            L"", &m_dwMusicArtistFmt)) &&
        m_dwMusicArtistFmt) {
      m_dwMusicArtistFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
      m_dwMusicArtistFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
      m_dwMusicArtistFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
      if (m_dwMusicEllipsis) {
        DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        m_dwMusicArtistFmt->SetTrimming(&trim, m_dwMusicEllipsis);
      }
    }
  }
}

void DesktopPodsManager::ClearFonts() {
  delete m_fontItem;
  m_fontItem = nullptr;
  delete m_fontCat;
  m_fontCat = nullptr;
  delete m_fontCatActive;
  m_fontCatActive = nullptr;
  delete m_fontArrow;
  m_fontArrow = nullptr;

  auto safeRel = [](auto *&p) {
    if (p) {
      p->Release();
      p = nullptr;
    }
  };
  safeRel(m_dwEllipsis);
  safeRel(m_dwMusicEllipsis);
  safeRel(m_dwItemFmt);
  safeRel(m_dwCatFmt);
  safeRel(m_dwCatActiveFmt);
  safeRel(m_dwArrowFmt);
  safeRel(m_dwClockTimeFmt);
  safeRel(m_dwClockSecFmt);
  safeRel(m_dwClockMetaFmt);
  safeRel(m_dwClockStatLblFmt);
  safeRel(m_dwClockStatValFmt);
  safeRel(m_dwHeroTimeFmt);
  safeRel(m_dwHeroDateFmt);
  safeRel(m_dwCompactTimeFmt);
  safeRel(m_dwMondDayFmt);
  safeRel(m_dwJpMetaFmt);
  safeRel(m_dwJpTimeFmt);
  safeRel(m_dwJpVertFmt);
  safeRel(m_dwMusicTitleFmt);
  safeRel(m_dwMusicArtistFmt);
  safeRel(m_dwFlipDigitFmt);
  safeRel(m_dwCalDayFmt);
  safeRel(m_dwCalNumFmt);
  m_cachedFontDpi = 0.0f;
  m_cachedWidgetFontScale = 0.0f;
}

bool DesktopPodsManager::EnsurePodBackBuffer(PodGroup &g, int w, int h) {
  if (w <= 0 || h <= 0)
    return false;
  if (g.backDc && g.backDib && g.backBits && g.backW == w && g.backH == h) {
    return true;
  }
  ReleasePodBackBuffer(g);

  HDC screenDc = GetDC(nullptr);
  g.backDc = CreateCompatibleDC(screenDc);
  if (!g.backDc) {
    ReleaseDC(nullptr, screenDc);
    return false;
  }

  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bi.bmiHeader.biWidth = w;
  bi.bmiHeader.biHeight = -h;
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;

  g.backDib =
      CreateDIBSection(screenDc, &bi, DIB_RGB_COLORS, &g.backBits, nullptr, 0);
  ReleaseDC(nullptr, screenDc);
  if (!g.backDib || !g.backBits) {
    ReleasePodBackBuffer(g);
    return false;
  }
  g.backOldBmp = SelectObject(g.backDc, g.backDib);
  g.backW = w;
  g.backH = h;
  return true;
}

void DesktopPodsManager::ReleasePodBackBuffer(PodGroup &g) {
  if (g.backDc) {
    if (g.backOldBmp) {
      SelectObject(g.backDc, g.backOldBmp);
      g.backOldBmp = nullptr;
    }
    DeleteDC(g.backDc);
    g.backDc = nullptr;
  }
  if (g.backDib) {
    DeleteObject(g.backDib);
    g.backDib = nullptr;
  }
  g.backBits = nullptr;
  g.backW = 0;
  g.backH = 0;
}

void DesktopPodsManager::ClearPodMotionCaches(PodGroup &g) {
  for (int i = 0; i < 2; ++i) {
    delete g.pageCache[i].bmp;
    g.pageCache[i].bmp = nullptr;
    if (g.pageCache[i].hdc) {
      if (g.pageCache[i].oldBmp) {
        SelectObject(g.pageCache[i].hdc, g.pageCache[i].oldBmp);
        g.pageCache[i].oldBmp = nullptr;
      }
      DeleteDC(g.pageCache[i].hdc);
      g.pageCache[i].hdc = nullptr;
    }
    if (g.pageCache[i].dib) {
      DeleteObject(g.pageCache[i].dib);
      g.pageCache[i].dib = nullptr;
    }
    g.pageCache[i].bits = nullptr;
    g.pageCache[i].valid = false;
  }
  g.pageCacheNextSlot = 0;
  delete g.bgCache;
  g.bgCache = nullptr;
  g.bgCacheW = 0;
  g.bgCacheH = 0;
}

bool DesktopPodsManager::EnsureStaticShellCache(size_t idx, int w, int h) {
  if (idx >= m_groups.size() || w <= 0 || h <= 0)
    return false;
  auto &g = m_groups[idx];
  if (g.bgCache && g.bgCacheW == w && g.bgCacheH == h &&
      g.bgCacheStyle == m_style) {
    return true;
  }
  delete g.bgCache;
  g.bgCache = new Gdiplus::Bitmap(w, h, PixelFormat32bppPARGB);
  g.bgCacheW = w;
  g.bgCacheH = h;
  g.bgCacheStyle = m_style;

  Gdiplus::Graphics gfx(g.bgCache);
  gfx.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
  gfx.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
  gfx.Clear(Gdiplus::Color(0, 0, 0, 0));
  DrawPodShellSurface(gfx, m_style, w, h, GetDpiScale(), false);
  return true;
}

Gdiplus::Bitmap *
DesktopPodsManager::GetOrBuildPageBitmap(size_t idx, AppCategory cat,
                                         int scrollY, int pageW, int gridH) {
  if (idx >= m_groups.size() || pageW <= 0 || gridH <= 0)
    return nullptr;
  auto &g = m_groups[idx];
  for (int i = 0; i < 2; ++i) {
    if (g.pageCache[i].valid && g.pageCache[i].bmp &&
        g.pageCache[i].category == cat && g.pageCache[i].scrollY == scrollY &&
        g.pageCache[i].width == pageW && g.pageCache[i].height == gridH) {
      return g.pageCache[i].bmp;
    }
  }

  int slot = g.pageCacheNextSlot & 1;
  g.pageCacheNextSlot ^= 1;
  auto &ce = g.pageCache[slot];
  delete ce.bmp;
  ce.bmp = nullptr;
  if (ce.hdc) {
    if (ce.oldBmp) {
      SelectObject(ce.hdc, ce.oldBmp);
      ce.oldBmp = nullptr;
    }
    DeleteDC(ce.hdc);
    ce.hdc = nullptr;
  }
  if (ce.dib) {
    DeleteObject(ce.dib);
    ce.dib = nullptr;
  }
  ce.bits = nullptr;
  ce.valid = false;

  HDC screenDc = GetDC(nullptr);
  ce.hdc = CreateCompatibleDC(screenDc);
  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bi.bmiHeader.biWidth = pageW;
  bi.bmiHeader.biHeight = -gridH;
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  ce.dib =
      CreateDIBSection(screenDc, &bi, DIB_RGB_COLORS, &ce.bits, nullptr, 0);
  ReleaseDC(nullptr, screenDc);
  if (!ce.hdc || !ce.dib || !ce.bits) {
    if (ce.hdc) {
      DeleteDC(ce.hdc);
      ce.hdc = nullptr;
    }
    if (ce.dib) {
      DeleteObject(ce.dib);
      ce.dib = nullptr;
    }
    return nullptr;
  }
  ce.oldBmp = SelectObject(ce.hdc, ce.dib);
  std::memset(ce.bits, 0,
              static_cast<size_t>(pageW) * static_cast<size_t>(gridH) * 4);
  auto *bmp = new Gdiplus::Bitmap(pageW, gridH, pageW * 4,
                                  PixelFormat32bppPARGB,
                                  static_cast<BYTE *>(ce.bits));
  ce.valid = true;
  ce.category = cat;
  ce.scrollY = scrollY;
  ce.width = pageW;
  ce.height = gridH;
  ce.bmp = bmp;

  int fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop;
  GetPodMetrics(fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop);
  const float sc = GetDpiScale();
  EnsureFonts();

  std::vector<PendingTextDraw> pageTexts;
  {
    Gdiplus::Graphics gfx(bmp);
    gfx.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
    gfx.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
    gfx.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);

    int fi = 0;
    for (size_t k = 0; k < g.items.size(); ++k) {
      if (cat != AppCategory::All && g.items[k].category != cat)
        continue;
      int col = fi % kGridCols;
      int row = fi / kGridCols;
      ++fi;

      int x = col * cellW;
      int y = row * cellH - scrollY;
      if (y + cellH < 0 || y > gridH)
        continue;

      Gdiplus::Bitmap *iconBmp = GetCachedIcon(g.items[k].path);
      if (iconBmp) {
        float isz = 35.0f * sc;
        float ix = x + (cellW - isz) * 0.5f;
        float iy = y + 8.0f * sc;
        gfx.DrawImage(iconBmp, ix, iy, isz, isz);
      }

      PendingTextDraw td;
      td.text = g.items[k].label;
      td.fmt = m_dwItemFmt;
      td.x = x + 2.0f * sc;
      td.y = y + 46.5f * sc;
      td.w = cellW - 4.0f * sc;
      td.h = 28.0f * sc;
      td.alpha = 248;
      td.softHalo = true;
      td.strongHalo = IsMinimalHudStyle(m_style);
      pageTexts.push_back(std::move(td));
    }
  }

  if (!pageTexts.empty() && EnsureTextEngine() && m_dwFactory && ce.bits) {
    GdiFlush();
    DibTextRenderer renderer(m_dwFactory, ce.bits, pageW, gridH,
                             m_dwAlphaScratch);
    for (const auto &td : pageTexts) {
      DrawAppleTextItem(m_dwFactory, renderer, td, sc);
    }
  }
  return bmp;
}

int DesktopPodsManager::FindPodIndexByHwnd(HWND hwnd) const {
  for (size_t i = 0; i < m_groups.size(); ++i) {
    if (m_groups[i].hwnd == hwnd)
      return static_cast<int>(i);
  }
  return -1;
}

// Returns REAL index into g.items[] (mapping through active category filter
// cleanly!)
int DesktopPodsManager::HitTestItem(size_t idx, int x, int y) const {
  if (idx >= m_groups.size())
    return -1;
  if (m_groups[idx].curtainProgressY < 0.25f ||
      m_groups[idx].curtainProgressX < 0.35f)
    return -1;

  int fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop;
  GetPodMetrics(fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop);
  int curX, curY, curW, curH;
  GetCurrentPodRect(idx, curX, curY, curW, curH);
  int gridBottom = curH - S(8);
  int gridRight = std::min(curW - gridLeft, gridLeft + kGridCols * cellW);

  if (y < gridTop || y >= gridBottom || x < gridLeft || x >= gridRight) {
    return -1;
  }

  int col = (x - gridLeft) / cellW;
  int row = (y - gridTop + m_groups[idx].scrollY) / cellH;
  int filteredPos = row * kGridCols + col;
  auto filtered = GetFilteredItemIndices(idx);
  if (filteredPos >= 0 && filteredPos < static_cast<int>(filtered.size())) {
    return filtered[filteredPos];
  }
  return -1;
}

void DesktopPodsManager::RenderPod(size_t idx) {
  if (idx >= m_groups.size() || !m_groups[idx].hwnd)
    return;
  auto &g = m_groups[idx];

  auto cats = GetVisibleCategories(idx);
  // If active category became empty after removing items, reset cleanly to
  // Semua
  if (g.activeCategory != AppCategory::All &&
      std::find(cats.begin(), cats.end(), g.activeCategory) == cats.end()) {
    g.activeCategory = AppCategory::All;
    g.scrollY = 0;
  }

  int fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop;
  GetPodMetrics(fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop);
  int curX = 0, curY = 0, W = 0, H = 0;
  GetCurrentPodRect(idx, curX, curY, W, H);

  int maxScroll = GetMaxScroll(idx);
  g.scrollY = std::clamp(g.scrollY, 0, maxScroll);
  int maxCatScroll = GetMaxCategoryScroll(idx);
  g.catScrollX = std::clamp(g.catScrollX, 0, maxCatScroll);
  if (!g.gridSwipeAnimating) {
    g.catScrollVisualX = static_cast<float>(g.catScrollX);
  }

  const float sc = GetDpiScale();
  const float m = 2.0f * sc;
  const float bw = W - m * 2.0f;
  const float bh = H - m * 2.0f;

  if (!EnsurePodBackBuffer(g, W, H))
    return;
  EnsureFonts();

  const bool isMinimalHud = IsMinimalHudStyle(m_style);

  bool podBorderGlow = g.dragOverActive && (g.dragTargetItem < 0);
  bool isSwiping =
      (std::fabs(g.gridSwipeOffsetX) > 0.4f || g.gridSwipeAnimating ||
       g.hwheelActive || g.swipingCategory || g.swipingCategoryRmb);
  bool isCurtainMoving =
      (g.curtainAnimating || g.draggingCurtainX || g.draggingCurtainY);
  bool useMotionCache = (isSwiping || isCurtainMoving) && !podBorderGlow;
  bool useShellCache = useMotionCache;
  // Release temporary page caches cleanly when motion stops
  if (!useShellCache && !useMotionCache &&
      (g.bgCache || g.pageCache[0].valid || g.pageCache[1].valid)) {
    ClearPodMotionCaches(g);
  }

  std::vector<PendingTextDraw> pendingTexts;
  {
  // Wrap persistent DIB directly (zero allocation, zero LockBits, zero extra
  // memcpy!)
  Gdiplus::Bitmap canvas(W, H, W * 4, PixelFormat32bppPARGB,
                         static_cast<BYTE *>(g.backBits));
  Gdiplus::Graphics gfx(&canvas);
  gfx.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
  gfx.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
  gfx.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);
  gfx.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);

  bool drewFromBgCache = false;
  if (useShellCache && W == fullW && H == fullH &&
      EnsureStaticShellCache(idx, W, H)) {
    Gdiplus::Rect r(0, 0, W, H);
    Gdiplus::BitmapData bd{};
    if (g.bgCache->LockBits(&r, Gdiplus::ImageLockModeRead,
                            PixelFormat32bppPARGB, &bd) == Gdiplus::Ok) {
      if (bd.Stride == W * 4) {
        std::memcpy(g.backBits, bd.Scan0,
                    static_cast<size_t>(W) * static_cast<size_t>(H) * 4);
      } else {
        for (int y = 0; y < H; ++y) {
          std::memcpy(static_cast<BYTE *>(g.backBits) + y * W * 4,
                      static_cast<const BYTE *>(bd.Scan0) + y * bd.Stride,
                      static_cast<size_t>(W) * 4);
        }
      }
      g.bgCache->UnlockBits(&bd);
      drewFromBgCache = true;
    }
  }

  if (!drewFromBgCache) {
    std::memset(g.backBits, 0,
                static_cast<size_t>(W) * static_cast<size_t>(H) * 4);
    DrawPodShellSurface(gfx, m_style, W, H, sc, podBorderGlow);
  }

  // Subtle corner frame highlight while actively repositioning Pod
  if (g.draggingPod) {
    const float fx = 2.0f * sc;
    const float fy = 2.0f * sc;
    const float fw = std::max(4.0f, static_cast<float>(W) - 4.0f * sc);
    const float fh = std::max(4.0f, static_cast<float>(H) - 4.0f * sc);
    const float cLen = std::min(14.0f * sc, std::min(fw, fh) * 0.35f);
    Gdiplus::Pen shPen(Gdiplus::Color(140, 0, 0, 0), 2.4f * sc);
    Gdiplus::Pen hiPen(Gdiplus::Color(225, 255, 255, 255), 1.5f * sc);
    auto drawMoveCorners = [&](Gdiplus::Pen &pen, float dy) {
      gfx.DrawLine(&pen, fx, fy + cLen + dy, fx, fy + dy);
      gfx.DrawLine(&pen, fx, fy + dy, fx + cLen, fy + dy);
      gfx.DrawLine(&pen, fx + fw - cLen, fy + dy, fx + fw, fy + dy);
      gfx.DrawLine(&pen, fx + fw, fy + dy, fx + fw, fy + cLen + dy);
      gfx.DrawLine(&pen, fx, fy + fh - cLen + dy, fx, fy + fh + dy);
      gfx.DrawLine(&pen, fx, fy + fh + dy, fx + cLen, fy + fh + dy);
      gfx.DrawLine(&pen, fx + fw - cLen, fy + fh + dy, fx + fw, fy + fh + dy);
      gfx.DrawLine(&pen, fx + fw, fy + fh - cLen + dy, fx + fw, fy + fh + dy);
    };
    drawMoveCorners(shPen, 1.0f * sc);
    drawMoveCorners(hiPen, 0.0f);
  }

  // Minimal vertical curtain pull-handle pill
  if (g.curtainProgressX > 0.25f) {
    bool activeGrabY = g.handleYHovered || g.draggingCurtainY || podBorderGlow ||
                       (g.curtainProgressY <= 0.05f);
    if (isMinimalHud) {
      const float cy = (g.curtainProgressY <= 0.05f)
                           ? (static_cast<float>(H) * 0.5f)
                           : (9.5f * sc);
      const float cx = static_cast<float>(W) * 0.5f;
      const float segW = std::min(bw * 0.42f, activeGrabY ? (44.0f * sc) : (26.0f * sc));
      const BYTE a = activeGrabY ? 255 : 215;
      Gdiplus::Pen shSeg(Gdiplus::Color(125, 0, 0, 0), 2.8f * sc);
      Gdiplus::Pen fgSeg(Gdiplus::Color(a, 255, 255, 255), 2.0f * sc);
      gfx.DrawLine(&shSeg, cx - segW * 0.5f, cy + 1.0f * sc, cx + segW * 0.5f,
                   cy + 1.0f * sc);
      gfx.DrawLine(&fgSeg, cx - segW * 0.5f, cy, cx + segW * 0.5f, cy);

      // Signature floating diamond centered on the top rail (echoes Clock HUD!)
      const float dr = (activeGrabY ? 3.2f : 2.6f) * sc;
      Gdiplus::PointF shD[4] = {
          {cx, cy - dr + 1.1f * sc},
          {cx + dr, cy + 1.1f * sc},
          {cx, cy + dr + 1.1f * sc},
          {cx - dr, cy + 1.1f * sc},
      };
      Gdiplus::PointF fgD[4] = {
          {cx, cy - dr},
          {cx + dr, cy},
          {cx, cy + dr},
          {cx - dr, cy},
      };
      Gdiplus::SolidBrush dSh(Gdiplus::Color(135, 0, 0, 0));
      Gdiplus::SolidBrush dFg(Gdiplus::Color(255, 255, 255, 255));
      gfx.FillPolygon(&dSh, shD, 4);
      gfx.FillPolygon(&dFg, fgD, 4);
    } else {
      float pillW = std::min(bw * 0.55f, (g.handleYHovered || g.draggingCurtainY)
                                             ? (52.0f * sc)
                                             : (38.0f * sc));
      float pillH = 3.0f * sc;
      float pillX = (W - pillW) * 0.5f;
      float pillY = (g.curtainProgressY <= 0.05f) ? ((H - pillH) * 0.5f)
                                                  : (m + 6.0f * sc);
      Gdiplus::GraphicsPath pp;
      AddRoundedRectPath(pp, pillX, pillY, pillW, pillH, pillH * 0.5f);
      BYTE pAlpha = activeGrabY
                        ? ((g.curtainProgressY <= 0.05f && !g.handleYHovered) ? 145 : 235)
                        : 115;
      Gdiplus::SolidBrush pb(Gdiplus::Color(pAlpha, 255, 255, 255));
      gfx.FillPath(&pb, &pp);
    }
  }

  // Minimal horizontal side-curtain pull-handle pill
  if (g.curtainProgressY > 0.25f) {
    bool activeGrabX = g.handleXHovered || g.draggingCurtainX || podBorderGlow ||
                       (g.curtainProgressX <= 0.05f);
    if (isMinimalHud) {
      const float pillW = 2.0f * sc;
      const float pillH = std::min(bh * 0.40f, activeGrabX ? (42.0f * sc) : (26.0f * sc));
      const float pillX =
          (g.curtainProgressX <= 0.05f)
              ? ((W - pillW) * 0.5f)
              : (IsPodAnchoredRight(idx) ? (4.0f * sc) : (W - 4.0f * sc - pillW));
      const float pillY = (H - pillH) * 0.5f;
      const BYTE pAlpha = activeGrabX ? 245 : 120;
      Gdiplus::SolidBrush sh(Gdiplus::Color(115, 0, 0, 0));
      Gdiplus::SolidBrush pb(Gdiplus::Color(pAlpha, 255, 255, 255));
      gfx.FillRectangle(&sh, pillX + 0.9f * sc, pillY + 0.9f * sc, pillW, pillH);
      gfx.FillRectangle(&pb, pillX, pillY, pillW, pillH);
    } else {
      float pillW = 3.0f * sc;
      float pillH = std::min(bh * 0.45f, (g.handleXHovered || g.draggingCurtainX)
                                             ? (52.0f * sc)
                                             : (38.0f * sc));
      float pillX =
          (g.curtainProgressX <= 0.05f)
              ? ((W - pillW) * 0.5f)
              : (IsPodAnchoredRight(idx) ? (m + 5.0f * sc)
                                         : (W - m - 5.0f * sc - pillW));
      float pillY = (H - pillH) * 0.5f;
      Gdiplus::GraphicsPath pp;
      AddRoundedRectPath(pp, pillX, pillY, pillW, pillH, pillW * 0.5f);
      BYTE pAlpha = activeGrabX
                        ? ((g.curtainProgressX <= 0.05f && !g.handleXHovered) ? 145 : 235)
                        : 115;
      Gdiplus::SolidBrush pb(Gdiplus::Color(pAlpha, 255, 255, 255));
      gfx.FillPath(&pb, &pp);
    }
  }

  // Visible 6-dot Move Grip (⋮⋮) whenever Position is unlocked or actively moving Pod
  if (!m_positionLocked || g.draggingPod) {
    const bool gripHot = g.moveGripHovered || g.draggingPod;
    auto drawGripDots = [&](float gx, float gy, int cols, int rows) {
      const float spacing = 4.6f * sc;
      const float dotD = (gripHot ? 2.5f : 2.15f) * sc;
      const float gridW = (cols - 1) * spacing + dotD;
      const float gridH = (rows - 1) * spacing + dotD;
      const float startX = gx - gridW * 0.5f;
      const float startY = gy - gridH * 0.5f;

      if (gripHot) {
        Gdiplus::GraphicsPath gp;
        AddRoundedRectPath(gp, startX - 5.0f * sc, startY - 3.5f * sc,
                           gridW + 10.0f * sc, gridH + 7.0f * sc, 5.0f * sc);
        Gdiplus::SolidBrush gbg(
            Gdiplus::Color(g.draggingPod ? 76 : 44, 255, 255, 255));
        gfx.FillPath(&gbg, &gp);
      }

      Gdiplus::SolidBrush shDot(Gdiplus::Color(150, 0, 0, 0));
      Gdiplus::SolidBrush fgDot(
          Gdiplus::Color(gripHot ? 255 : 178, 255, 255, 255));
      for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
          float dx = startX + c * spacing;
          float dy = startY + r * spacing;
          gfx.FillEllipse(&shDot, dx, dy + 1.0f * sc, dotD, dotD);
          gfx.FillEllipse(&fgDot, dx, dy, dotD, dotD);
        }
      }
    };

    if (g.curtainProgressY <= 0.05f) {
      // Collapsed horizontal bar: right-end grip for moving
      drawGripDots(static_cast<float>(W) - 18.0f * sc,
                   static_cast<float>(H) * 0.5f, 3, 2);
    } else if (g.curtainProgressX <= 0.05f) {
      // Collapsed vertical bar: top-end grip for moving
      drawGripDots(static_cast<float>(W) * 0.5f, 14.0f * sc, 2, 3);
    } else {
      // Expanded Pod: crisp top-right 3x2 Move Grip
      drawGripDots(static_cast<float>(W) - 18.0f * sc, 9.5f * sc, 3, 2);
    }
  }

  // Monochrome Category Pill Bar
  bool showCatStrip = !cats.empty() && H > catTop + catH + S(10) &&
                      W > gridLeft * 2 + S(32);
  if (showCatStrip) {
    int arrowW = (cats.size() > 1) ? S(16) : 0;
    int stripLeft = gridLeft + arrowW;
    int stripW = W - gridLeft * 2 - arrowW * 2;

    int activePos = 0;
    for (size_t i = 0; i < cats.size(); ++i) {
      if (cats[i] == g.activeCategory) {
        activePos = static_cast<int>(i);
        break;
      }
    }

    if (arrowW > 0) {
      if (activePos > 0 || g.catScrollX > 0) {
        PendingTextDraw td;
        td.text = L"‹";
        td.fmt = m_dwArrowFmt;
        td.x = static_cast<float>(gridLeft);
        td.y = static_cast<float>(catTop) - 0.5f * sc;
        td.w = static_cast<float>(arrowW);
        td.h = static_cast<float>(catH);
        td.alpha = (g.hoverCatIdx == -2) ? 255 : (isMinimalHud ? 215 : 165);
        td.strongHalo = isMinimalHud;
        pendingTexts.push_back(std::move(td));
      }
      if (activePos + 1 < static_cast<int>(cats.size())) {
        PendingTextDraw td;
        td.text = L"›";
        td.fmt = m_dwArrowFmt;
        td.x = static_cast<float>(W - gridLeft - arrowW);
        td.y = static_cast<float>(catTop) - 0.5f * sc;
        td.w = static_cast<float>(arrowW);
        td.h = static_cast<float>(catH);
        td.alpha = (g.hoverCatIdx == -3) ? 255 : (isMinimalHud ? 215 : 165);
        td.strongHalo = isMinimalHud;
        pendingTexts.push_back(std::move(td));
      }
    }

    TextClipRect stripClip{
        static_cast<float>(stripLeft - 1), static_cast<float>(catTop),
        static_cast<float>(stripLeft - 1 + std::max(1, stripW + 2)),
        static_cast<float>(catTop + catH)};
    Gdiplus::GraphicsState gs = gfx.Save();
    gfx.SetClip(
        Gdiplus::Rect(stripLeft - 1, catTop, std::max(1, stripW + 2), catH));

    int gap = S(4);
    int visCatScroll = g.gridSwipeAnimating
                           ? static_cast<int>(std::round(g.catScrollVisualX))
                           : g.catScrollX;
    visCatScroll = std::clamp(visCatScroll, 0, maxCatScroll);
    int curCatX = stripLeft + 1 - visCatScroll;
    float pillRad =
        (m_style == PodStyle::FrostedGhost) ? (catH * 0.5f) : (4.0f * sc);

    // Precompute sliding underline coordinates for Minimal HUD
    float slidePillX = 0.0f, slidePillW = 0.0f;
    if (isMinimalHud) {
      ComputeCategoryPillTarget(idx, slidePillX, slidePillW);
      if (g.gridSwipeAnimating && g.pillVisualX >= 0.0f && g.pillVisualW > 1.0f) {
        slidePillX = g.pillVisualX;
        slidePillW = g.pillVisualW;
      } else {
        g.pillVisualX = slidePillX;
        g.pillVisualW = slidePillW;
      }

      float drawPX = static_cast<float>(stripLeft + 1 - visCatScroll) + slidePillX;
      const float lineInset = 4.0f * sc;
      const float lineW = std::max(6.0f * sc, slidePillW - lineInset * 2.0f);
      const float lineX = drawPX + (slidePillW - lineW) * 0.5f;
      const float lineY = static_cast<float>(catTop + catH) - 2.4f * sc;

      Gdiplus::SolidBrush sh(Gdiplus::Color(128, 0, 0, 0));
      gfx.FillRectangle(&sh, lineX, lineY + 1.0f * sc, lineW, 2.2f * sc);
      Gdiplus::LinearGradientBrush bar(
          Gdiplus::PointF(lineX, lineY), Gdiplus::PointF(lineX + lineW, lineY),
          Gdiplus::Color(200, 232, 240, 255),
          Gdiplus::Color(255, 255, 255, 255));
      gfx.FillRectangle(&bar, lineX, lineY, lineW, 1.9f * sc);
    }

    float pillDrawL = static_cast<float>(stripLeft + 1 - visCatScroll) + slidePillX;
    float pillDrawR = pillDrawL + slidePillW;

    for (size_t i = 0; i < cats.size(); ++i) {
      const wchar_t *lbl = GetCategoryLabel(cats[i]);
      int pw = MeasureCategoryPillWidth(lbl, sc);
      bool active = (cats[i] == g.activeCategory);
      bool hov = (g.hoverCatIdx == static_cast<int>(i));

      if (isMinimalHud) {
        if (hov && !active) {
          const float lineInset = 6.0f * sc;
          const float lw = std::max(4.0f * sc, static_cast<float>(pw) - lineInset * 2.0f);
          const float lx = static_cast<float>(curCatX) + (static_cast<float>(pw) - lw) * 0.5f;
          const float ly = static_cast<float>(catTop + catH) - 2.2f * sc;
          Gdiplus::SolidBrush hbar(Gdiplus::Color(115, 255, 255, 255));
          gfx.FillRectangle(&hbar, lx, ly, lw, 1.4f * sc);
        }
      } else {
        Gdiplus::GraphicsPath tabPath;
        AddRoundedRectPath(tabPath, static_cast<float>(curCatX),
                           static_cast<float>(catTop + 1),
                           static_cast<float>(pw),
                           static_cast<float>(catH - 2), pillRad);
        if (active) {
          Gdiplus::SolidBrush abg(Gdiplus::Color(52, 255, 255, 255));
          gfx.FillPath(&abg, &tabPath);
          Gdiplus::Pen apen(Gdiplus::Color(150, 255, 255, 255), 1.0f * sc);
          gfx.DrawPath(&apen, &tabPath);
        } else if (hov) {
          Gdiplus::SolidBrush hbg(Gdiplus::Color(24, 255, 255, 255));
          gfx.FillPath(&hbg, &tabPath);
        }
      }

      BYTE textAlpha = active ? 252 : (hov ? 232 : (isMinimalHud ? 204 : 158));
      if (isMinimalHud) {
        float tabL = static_cast<float>(curCatX);
        float tabR = tabL + static_cast<float>(pw);
        float overlap = std::max(0.0f, std::min(tabR, pillDrawR) - std::max(tabL, pillDrawL));
        float ratio = std::clamp(overlap / std::max(1.0f, static_cast<float>(pw)), 0.0f, 1.0f);
        float baseA = hov ? 230.0f : 204.0f;
        textAlpha = static_cast<BYTE>(std::round(baseA + (254.0f - baseA) * ratio));
      }

      PendingTextDraw td;
      td.text = lbl;
      td.fmt = active ? m_dwCatActiveFmt : m_dwCatFmt;
      td.x = static_cast<float>(curCatX);
      td.y = static_cast<float>(catTop);
      td.w = static_cast<float>(pw);
      td.h = static_cast<float>(catH);
      td.alpha = textAlpha;
      td.softHalo = false;
      td.strongHalo = isMinimalHud;
      td.hasClip = true;
      td.clip = stripClip;
      pendingTexts.push_back(std::move(td));

      curCatX += pw + gap;
    }
    gfx.Restore(gs);

    // Whisper-thin divider below Minimal HUD category strip
    if (isMinimalHud) {
      const float padX = std::min(8.0f * sc, static_cast<float>(W) * 0.25f);
      const float sepY = static_cast<float>(catTop + catH) + 2.5f * sc;
      Gdiplus::Pen sepSh(Gdiplus::Color(70, 0, 0, 0), 1.4f * sc);
      Gdiplus::Pen sepFg(Gdiplus::Color(58, 255, 255, 255), 1.0f * sc);
      gfx.DrawLine(&sepSh, padX, sepY + 0.8f * sc,
                   static_cast<float>(W) - padX, sepY + 0.8f * sc);
      gfx.DrawLine(&sepFg, padX, sepY, static_cast<float>(W) - padX, sepY);
    }
  }

  // Filtered Icon Grid (2-page side-by-side carousel + clipped smoothly as
  // curtain slides!)
  const int gridBottom = H - S(8);
  if (gridBottom > gridTop + S(12) && W > gridLeft * 2 + S(24)) {
    auto filtered = GetFilteredItemIndices(idx);
    if (filtered.empty() && std::fabs(g.gridSwipeOffsetX) < 0.5f) {
      float cx = W * 0.5f;
      float cy = (gridTop + gridBottom) * 0.5f;
      float arm = 10.0f * sc;
      Gdiplus::Pen plusPen(
          Gdiplus::Color(podBorderGlow ? 220 : 62, 255, 255, 255), 1.4f * sc);
      plusPen.SetStartCap(Gdiplus::LineCapRound);
      plusPen.SetEndCap(Gdiplus::LineCapRound);
      gfx.DrawLine(&plusPen, cx - arm, cy, cx + arm, cy);
      gfx.DrawLine(&plusPen, cx, cy - arm, cx, cy + arm);
    } else {
      const int pageW = std::max(1, fullW - gridLeft * 2);
      const int fullGridH = std::max(1, fullH - S(8) - gridTop);
      Gdiplus::GraphicsState gs = gfx.Save();
      gfx.SetClip(Gdiplus::Rect(gridLeft, gridTop, W - gridLeft * 2,
                                gridBottom - gridTop));

      int swipeDx = static_cast<int>(std::round(g.gridSwipeOffsetX));
      if (useMotionCache) {
        // Ultra-fast integer-aligned 1:1 blit of cached pre-rendered pages (<
        // 0.4ms!)
        gfx.SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
        gfx.SetPixelOffsetMode(Gdiplus::PixelOffsetModeNone);
        gfx.SetSmoothingMode(Gdiplus::SmoothingModeNone);

        Gdiplus::Bitmap *curBmp = GetOrBuildPageBitmap(
            idx, g.activeCategory, g.scrollY, pageW, fullGridH);
        if (curBmp) {
          gfx.DrawImage(curBmp, gridLeft + swipeDx, gridTop, pageW, fullGridH);
        }

        if (swipeDx != 0 && cats.size() > 1) {
          int activePos = 0;
          for (size_t i = 0; i < cats.size(); ++i) {
            if (cats[i] == g.activeCategory) {
              activePos = static_cast<int>(i);
              break;
            }
          }
          if (swipeDx < 0 && activePos + 1 < static_cast<int>(cats.size())) {
            Gdiplus::Bitmap *nextBmp = GetOrBuildPageBitmap(
                idx, cats[activePos + 1], 0, pageW, fullGridH);
            if (nextBmp) {
              gfx.DrawImage(nextBmp, gridLeft + swipeDx + pageW, gridTop, pageW,
                            fullGridH);
            }
          } else if (swipeDx > 0 && activePos > 0) {
            Gdiplus::Bitmap *prevBmp = GetOrBuildPageBitmap(
                idx, cats[activePos - 1], 0, pageW, fullGridH);
            if (prevBmp) {
              gfx.DrawImage(prevBmp, gridLeft + swipeDx - pageW, gridTop, pageW,
                            fullGridH);
            }
          }
        }
      } else {
        TextClipRect gridClip{
            static_cast<float>(gridLeft), static_cast<float>(gridTop),
            static_cast<float>(W - gridLeft), static_cast<float>(gridBottom)};

        for (size_t fi = 0; fi < filtered.size(); ++fi) {
          int realIdx = filtered[fi];
          int col = static_cast<int>(fi % kGridCols);
          int row = static_cast<int>(fi / kGridCols);
          int x = gridLeft + col * cellW;
          int y = gridTop + row * cellH - g.scrollY;
          if (y + cellH < gridTop || y > gridBottom)
            continue;

          bool hov = (g.hoverItem == realIdx);
          bool sel = (g.selectedItem == realIdx);
          bool dropTarget = (g.dragTargetItem == realIdx);

          if (dropTarget || hov || sel) {
            if (isMinimalHud) {
              // Sleek borderless Tactical Corner-Bracket Focus Frame
              const float fx = x + 3.5f * sc;
              const float fy = y + 3.0f * sc;
              const float fw = cellW - 7.0f * sc;
              const float fh = cellH - 6.0f * sc;
              const float cLen = 8.5f * sc;
              Gdiplus::SolidBrush hbg(Gdiplus::Color(
                  dropTarget ? 60 : (sel ? 34 : 22), 12, 16, 24));
              gfx.FillRectangle(&hbg, fx, fy, fw, fh);

              Gdiplus::Pen shPen(Gdiplus::Color(120, 0, 0, 0), 2.0f * sc);
              Gdiplus::Pen cPen(
                  Gdiplus::Color(dropTarget ? 255 : (sel ? 235 : 195), 255, 255,
                                 255),
                  (dropTarget ? 1.6f : 1.25f) * sc);
              auto drawCorners = [&](Gdiplus::Pen &pen, float dy) {
                gfx.DrawLine(&pen, fx, fy + cLen + dy, fx, fy + dy);
                gfx.DrawLine(&pen, fx, fy + dy, fx + cLen, fy + dy);
                gfx.DrawLine(&pen, fx + fw - cLen, fy + dy, fx + fw, fy + dy);
                gfx.DrawLine(&pen, fx + fw, fy + dy, fx + fw, fy + cLen + dy);
                gfx.DrawLine(&pen, fx, fy + fh - cLen + dy, fx, fy + fh + dy);
                gfx.DrawLine(&pen, fx, fy + fh + dy, fx + cLen, fy + fh + dy);
                gfx.DrawLine(&pen, fx + fw - cLen, fy + fh + dy, fx + fw,
                             fy + fh + dy);
                gfx.DrawLine(&pen, fx + fw, fy + fh - cLen + dy, fx + fw,
                             fy + fh + dy);
              };
              drawCorners(shPen, 1.0f * sc);
              drawCorners(cPen, 0.0f);
            } else {
              Gdiplus::GraphicsPath card;
              float r =
                  (m_style == PodStyle::FrostedGhost) ? 10.0f * sc : 4.0f * sc;
              AddRoundedRectPath(card, x + 3.0f * sc, y + 3.0f * sc,
                                 cellW - 6.0f * sc, cellH - 6.0f * sc, r);
              Gdiplus::SolidBrush hbg(Gdiplus::Color(
                  dropTarget ? 68 : (sel ? 42 : 24), 255, 255, 255));
              gfx.FillPath(&hbg, &card);
              Gdiplus::Pen hpen(
                  Gdiplus::Color(dropTarget ? 245 : (sel ? 140 : 75), 255, 255,
                                 255),
                  (dropTarget ? 1.6f : 1.0f) * sc);
              gfx.DrawPath(&hpen, &card);
            }
          }

          Gdiplus::Bitmap *iconBmp = GetCachedIcon(g.items[realIdx].path);
          if (iconBmp) {
            float isz = (dropTarget ? 39.0f : (hov ? 37.5f : 35.0f)) * sc;
            float ix = x + (cellW - isz) * 0.5f;
            float iy = y + (dropTarget ? 5.5f : (hov ? 6.5f : 8.0f)) * sc;
            gfx.DrawImage(iconBmp, ix, iy, isz, isz);
          }

          PendingTextDraw td;
          td.text = g.items[realIdx].label;
          td.fmt = m_dwItemFmt;
          td.x = x + 2.0f * sc;
          td.y = y + 46.5f * sc;
          td.w = cellW - 4.0f * sc;
          td.h = 28.0f * sc;
          td.alpha = (hov || sel || dropTarget) ? 255 : 246;
          td.softHalo = true;
          td.strongHalo = isMinimalHud;
          td.hasClip = true;
          td.clip = gridClip;
          pendingTexts.push_back(std::move(td));
        }
      }

      gfx.Restore(gs);

      if (maxScroll > 0 && g.curtainProgressY > 0.7f &&
          g.curtainProgressX > 0.7f) {
        float trackTop = static_cast<float>(gridTop + S(4));
        float trackH = static_cast<float>(gridBottom - gridTop - S(8));
        float totalH = trackH + static_cast<float>(maxScroll);
        float thumbH = std::max(22.0f * sc, trackH * (trackH / totalH));
        float thumbY =
            trackTop + (trackH - thumbH) * (static_cast<float>(g.scrollY) /
                                            static_cast<float>(maxScroll));
        Gdiplus::GraphicsPath sbPath;
        AddRoundedRectPath(sbPath, W - 5.0f * sc, thumbY, 2.5f * sc, thumbH,
                           1.25f * sc);
        Gdiplus::SolidBrush sbBrush(Gdiplus::Color(110, 255, 255, 255));
        gfx.FillPath(&sbBrush, &sbPath);
      }
    }
  }
  }  // End GDI+ Graphics scope before DirectWrite binds g.backBits

  // Single ultra-fast pure DirectWrite-to-DIB pass across all 4 Pod styles
  // (zero d2d1.dll / zero D3D10Warp.dll overhead!)
  if (!pendingTexts.empty() && EnsureTextEngine() && m_dwFactory && g.backBits) {
    GdiFlush();
    DibTextRenderer renderer(m_dwFactory, g.backBits, W, H, m_dwAlphaScratch);
    for (const auto &td : pendingTexts) {
      DrawAppleTextItem(m_dwFactory, renderer, td, sc);
    }
  }

  PresentPodBackBuffer(g.hwnd, g.backDc, W, H);
}

void DesktopPodsManager::AddItemsToGroup(
    size_t groupIdx, const std::vector<std::wstring> &paths) {
  if (groupIdx >= m_groups.size() || paths.empty())
    return;
  auto &g = m_groups[groupIdx];

  bool changed = false;
  for (const auto &origPath : paths) {
    if (origPath.empty())
      continue;

    std::wstring finalPath = origPath;
    std::wstring movedFromDesktop;

    if (IsVirtualShellPath(origPath)) {
      if (m_moveFromDesktop) {
        std::wstring guid = ExtractShellGuid(origPath);
        if (!guid.empty() && SetDesktopSystemIconHidden(guid, true)) {
          movedFromDesktop = guid;
        }
      }
    } else if (m_moveFromDesktop && IsDirectDesktopEntry(origPath)) {
      std::wstring vault = GetVaultDirectory();
      std::wstring dest = BuildUniqueDestPath(vault, GetFileNameOnly(origPath));
      if (MovePathToDest(origPath, dest)) {
        finalPath = dest;
        movedFromDesktop = origPath;
      }
    }

    std::wstring lowOrig = ToLowerStr(origPath);
    std::wstring lowFinal = ToLowerStr(finalPath);
    bool updatedExisting = false;
    for (auto &existing : g.items) {
      std::wstring lowEx = ToLowerStr(existing.path);
      if (lowEx == lowFinal || lowEx == lowOrig) {
        if (existing.path != finalPath) {
          existing.path = finalPath;
          existing.label = ExtractDisplayLabel(finalPath);
          existing.originalDesktopPath = movedFromDesktop;
          if (!existing.customCategory) {
            existing.category = DetectAppCategory(finalPath, existing.label);
          }
          changed = true;
        }
        updatedExisting = true;
        break;
      }
    }
    if (!updatedExisting) {
      std::wstring lbl = ExtractDisplayLabel(finalPath);
      AppCategory cat = DetectAppCategory(finalPath, lbl);
      bool custom = false;
      // If user dropped while viewing a specific category tab, keep
      // auto-detected unless Other
      if (g.activeCategory != AppCategory::All && cat == AppCategory::Other) {
        cat = g.activeCategory;
        custom = true;
      }
      g.items.push_back({finalPath, lbl, movedFromDesktop, cat, custom});
      changed = true;
    }
  }

  if (changed) {
    ClearPodMotionCaches(g);
    SaveToIni();
    RenderPod(groupIdx);
  }
}

void DesktopPodsManager::RemoveItemFromGroup(size_t groupIdx, int realItemIdx,
                                             bool restoreToDesktop) {
  if (groupIdx >= m_groups.size())
    return;
  auto &g = m_groups[groupIdx];
  if (realItemIdx < 0 || realItemIdx >= static_cast<int>(g.items.size()))
    return;

  const auto &item = g.items[realItemIdx];
  if (restoreToDesktop) {
    if (IsVirtualShellPath(item.path)) {
      std::wstring guid = ExtractShellGuid(item.path);
      if (!guid.empty())
        SetDesktopSystemIconHidden(guid, false);
    } else if (!item.originalDesktopPath.empty() &&
               GetFileAttributesW(item.path.c_str()) !=
                   INVALID_FILE_ATTRIBUTES) {
      MovePathToDest(item.path, item.originalDesktopPath);
    }
  }

  g.items.erase(g.items.begin() + realItemIdx);
  g.hoverItem = -1;
  g.selectedItem = -1;
  ClearPodMotionCaches(g);
  SaveToIni();
  RenderPod(groupIdx);
}

int DesktopPodsManager::RestoreAllItemsToDesktop() {
  int restored = 0;
  std::wstring desktopDir = GetUserDesktopDirectory();
  std::wstring vaultDir = GetVaultDirectory();
  std::wstring vaultPrefix = vaultDir;
  if (!vaultPrefix.empty() && vaultPrefix.back() != L'\\') {
    vaultPrefix.push_back(L'\\');
  }

  for (auto &g : m_groups) {
    for (const auto &item : g.items) {
      if (IsVirtualShellPath(item.path)) {
        std::wstring guid = ExtractShellGuid(item.path);
        if (!guid.empty() && SetDesktopSystemIconHidden(guid, false)) {
          ++restored;
        }
        continue;
      }

      if (GetFileAttributesW(item.path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        continue;
      }

      bool inVault =
          item.path.size() >= vaultPrefix.size() &&
          _wcsnicmp(item.path.c_str(), vaultPrefix.c_str(),
                    vaultPrefix.size()) == 0;
      if (!inVault && item.originalDesktopPath.empty()) {
        continue;
      }

      std::wstring dest = item.originalDesktopPath;
      if (dest.empty() ||
          GetFileAttributesW(dest.c_str()) != INVALID_FILE_ATTRIBUTES) {
        if (!desktopDir.empty()) {
          dest = BuildUniqueDestPath(desktopDir, GetFileNameOnly(item.path));
        }
      }
      if (!dest.empty() && MovePathToDest(item.path, dest)) {
        ++restored;
      }
    }
    g.items.clear();
    g.hoverItem = -1;
    g.selectedItem = -1;
    g.scrollY = 0;
    g.activeCategory = AppCategory::All;
    ClearPodMotionCaches(g);
  }

  // Sweep any remaining orphan files in Vault back to the user's Desktop
  if (!vaultDir.empty() && !desktopDir.empty()) {
    WIN32_FIND_DATAW fd{};
    HANDLE hFind = FindFirstFileW((vaultDir + L"\\*").c_str(), &fd);
    if (hFind != INVALID_HANDLE_VALUE) {
      do {
        if (wcscmp(fd.cFileName, L".") == 0 ||
            wcscmp(fd.cFileName, L"..") == 0) {
          continue;
        }
        std::wstring src = vaultDir + L"\\" + fd.cFileName;
        std::wstring dst = BuildUniqueDestPath(desktopDir, fd.cFileName);
        if (MovePathToDest(src, dst)) {
          ++restored;
        }
      } while (FindNextFileW(hFind, &fd));
      FindClose(hFind);
    }
  }

  SaveToIni();
  if (m_enabled) {
    RenderAllPods();
  }
  return restored;
}

int DesktopPodsManager::RestoreAllVaultItemsHeadless() {
  DesktopPodsManager mgr;
  mgr.LoadFromIni();
  return mgr.RestoreAllItemsToDesktop();
}

void DesktopPodsManager::OnLanguageChanged() {
  for (auto &g : m_groups) {
    g.pillVisualX = -1.0f;
    ClearPodMotionCaches(g);
  }
  if (m_enabled) {
    RenderAllPods();
    if (m_showClock && m_clockHwnd && IsWindow(m_clockHwnd)) {
      UpdateClock(true);
    }
  }
}

void DesktopPodsManager::CreateNewPodInteractive() {
  PodGroup g;
  g.name = L"POD 0" + std::to_wstring(m_groups.size() + 1);
  g.x = -1;
  g.y = -1;
  m_groups.push_back(std::move(g));

  m_enabled = true;
  size_t newIdx = m_groups.size() - 1;
  CreatePodWindow(newIdx);
  RenderPod(newIdx);
  if (m_showClock && (!m_clockHwnd || !IsWindow(m_clockHwnd))) {
    CreateClockWindow();
    UpdateClock(true);
    ScheduleNextClockTick();
  }
  SaveToIni();
  KeepDesktopIconsClearOfPods();
}

void DesktopPodsManager::DeleteGroup(size_t groupIdx) {
  if (groupIdx >= m_groups.size())
    return;
  for (const auto &item : m_groups[groupIdx].items) {
    if (IsVirtualShellPath(item.path)) {
      std::wstring guid = ExtractShellGuid(item.path);
      if (!guid.empty())
        SetDesktopSystemIconHidden(guid, false);
    } else if (!item.originalDesktopPath.empty() &&
               GetFileAttributesW(item.path.c_str()) !=
                   INVALID_FILE_ATTRIBUTES) {
      MovePathToDest(item.path, item.originalDesktopPath);
    }
  }
  if (m_groups[groupIdx].hwnd) {
    KillTimer(m_groups[groupIdx].hwnd, kTimerCurtainAnim);
    KillTimer(m_groups[groupIdx].hwnd, kTimerSwipeAnim);
    KillTimer(m_groups[groupIdx].hwnd, kTimerHwheelSettle);
    RevokeDragDrop(m_groups[groupIdx].hwnd);
  }
  if (m_groups[groupIdx].dropTarget) {
    m_groups[groupIdx].dropTarget->Detach();
    m_groups[groupIdx].dropTarget->Release();
    m_groups[groupIdx].dropTarget = nullptr;
  }
  if (m_groups[groupIdx].hwnd) {
    DestroyWindow(m_groups[groupIdx].hwnd);
  }
  ClearPodMotionCaches(m_groups[groupIdx]);
  ReleasePodBackBuffer(m_groups[groupIdx]);
  m_groups.erase(m_groups.begin() + static_cast<ptrdiff_t>(groupIdx));
  if (m_groups.empty()) {
    DestroyClockWindow();
  } else if (groupIdx == 0 && m_showClock && m_clockHwnd &&
             IsWindow(m_clockHwnd)) {
    PositionClockWindow();
  }
  SaveToIni();
}

void DesktopPodsManager::ResetPositions() {
  for (size_t i = 0; i < m_groups.size(); ++i) {
    m_groups[i].x = -1;
    m_groups[i].y = -1;
    m_groups[i].normX = -1.0f;
    m_groups[i].normY = -1.0f;
    PositionPodWindow(i);
  }
  if (m_clockDetached) {
    m_clockX = -1;
    m_clockY = -1;
    m_clockNormX = -1.0f;
    m_clockNormY = -1.0f;
    int cx = 0, cy = 0, cw = 0, ch = 0;
    GetClockRect(cx, cy, cw, ch);
    m_clockX = cx;
    m_clockY = cy;
    UpdateClockNormalizedAnchor();
    PositionClockWindow();
  }
  SaveToIni();
  KeepDesktopIconsClearOfPods();
}

void DesktopPodsManager::LaunchItem(const std::wstring &path) {
  if (path.empty())
    return;
  if (IsVirtualShellPath(path)) {
    PIDLIST_ABSOLUTE pidl = nullptr;
    if (SUCCEEDED(
            SHParseDisplayName(path.c_str(), nullptr, &pidl, 0, nullptr)) &&
        pidl) {
      SHELLEXECUTEINFOW sei{};
      sei.cbSize = sizeof(sei);
      sei.fMask = SEE_MASK_IDLIST;
      sei.lpVerb = L"open";
      sei.lpIDList = pidl;
      sei.nShow = SW_SHOWNORMAL;
      ShellExecuteExW(&sei);
      CoTaskMemFree(pidl);
      return;
    }
  }
  ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr,
                SW_SHOWNORMAL);
}

void DesktopPodsManager::SendFilesToRecycleBin(
    const std::vector<std::wstring> &files) {
  if (files.empty())
    return;
  std::wstring fromBuf;
  for (const auto &f : files) {
    if (IsVirtualShellPath(f))
      continue;
    fromBuf += f;
    fromBuf.push_back(L'\0');
  }
  if (fromBuf.empty())
    return;
  fromBuf.push_back(L'\0');

  SHFILEOPSTRUCTW op{};
  op.wFunc = FO_DELETE;
  op.pFrom = fromBuf.c_str();
  op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION;
  SHFileOperationW(&op);
}

void DesktopPodsManager::LaunchOpenWith(
    const std::wstring &appPath, const std::vector<std::wstring> &files) {
  if (appPath.empty() || files.empty())
    return;
  ResolvedTarget rt = ResolveItemTarget(appPath);
  if (rt.targetPath.empty())
    return;

  std::wstring args = rt.arguments;
  for (const auto &f : files) {
    if (!args.empty())
      args += L" ";
    args += L"\"" + f + L"\"";
  }
  ShellExecuteW(nullptr, L"open", rt.targetPath.c_str(), args.c_str(),
                rt.workDir.empty() ? nullptr : rt.workDir.c_str(),
                SW_SHOWNORMAL);
}

void DesktopPodsManager::MoveFilesIntoFolder(
    const std::wstring &folderPath, const std::vector<std::wstring> &files) {
  if (folderPath.empty() || files.empty())
    return;

  std::wstring fromBuf;
  for (const auto &f : files) {
    fromBuf += f;
    fromBuf.push_back(L'\0');
  }
  fromBuf.push_back(L'\0');

  std::wstring toBuf = folderPath;
  toBuf.push_back(L'\0');
  toBuf.push_back(L'\0');

  SHFILEOPSTRUCTW op{};
  op.wFunc = FO_MOVE;
  op.pFrom = fromBuf.c_str();
  op.pTo = toBuf.c_str();
  op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMMKDIR;
  SHFileOperationW(&op);
}

void DesktopPodsManager::RevealItemInExplorer(const std::wstring &path) {
  if (path.empty())
    return;
  std::wstring args = L"/select,\"" + path + L"\"";
  ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr,
                SW_SHOWNORMAL);
}

void DesktopPodsManager::ShowPodMenu(size_t groupIdx, int realItemIdx) {
  if (groupIdx >= m_groups.size())
    return;
  HMENU menu = CreatePopupMenu();
  if (!menu)
    return;

  if (realItemIdx >= 0 &&
      realItemIdx < static_cast<int>(m_groups[groupIdx].items.size())) {
    const auto &it = m_groups[groupIdx].items[realItemIdx];
    AppendMenuW(menu, MF_STRING, PC_ITEM_OPEN, Tr(L"Open", L"Buka"));
    AppendMenuW(menu, MF_STRING, PC_ITEM_REVEAL, Tr(L"Open File Location", L"Lokasi File"));

    HMENU catMenu = CreatePopupMenu();
    AppendMenuW(catMenu, MF_STRING | (!it.customCategory ? MF_CHECKED : 0),
                PC_CAT_AUTO, Tr(L"Auto", L"Otomatis"));
    AppendMenuW(catMenu, MF_SEPARATOR, 0, nullptr);
    for (int c = 1; c <= 10; ++c) {
      AppCategory ac = static_cast<AppCategory>(c);
      AppendMenuW(catMenu,
                  MF_STRING |
                      (it.customCategory && it.category == ac ? MF_CHECKED : 0),
                  PC_CAT_BASE + (c - 1), GetCategoryLabel(ac));
    }
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(catMenu),
                Tr(L"Category", L"Kategori"));
    AppendMenuW(menu, MF_STRING, PC_ITEM_REMOVE, Tr(L"Remove from Pod", L"Keluarkan"));
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  }

  bool isOpen = (m_groups[groupIdx].curtainTargetY > 0.5f &&
                 m_groups[groupIdx].curtainTargetX > 0.5f);
  AppendMenuW(menu, MF_STRING, PC_TOGGLE_CURTAIN,
              isOpen ? Tr(L"Roll Up Pod", L"Tutup Tirai") : Tr(L"Expand Pod", L"Buka Tirai"));

  HMENU styleMenu = CreatePopupMenu();
  AppendMenuW(styleMenu,
              MF_STRING | (m_style == PodStyle::MinimalHud ? MF_CHECKED : 0),
              PC_STYLE_MINIMAL_HUD, L"Minimal HUD");
  AppendMenuW(styleMenu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(styleMenu,
              MF_STRING | (m_style == PodStyle::ObsidianHud ? MF_CHECKED : 0),
              PC_STYLE_HUD, L"Obsidian HUD");
  AppendMenuW(styleMenu,
              MF_STRING |
                  (m_style == PodStyle::ChamferStealth ? MF_CHECKED : 0),
              PC_STYLE_CHAMFER, L"Chamfer Stealth");
  AppendMenuW(styleMenu,
              MF_STRING | (m_style == PodStyle::FrostedGhost ? MF_CHECKED : 0),
              PC_STYLE_GHOST, L"Frosted Ghost");
  AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(styleMenu), Tr(L"Style", L"Gaya"));

  HMENU scaleMenu = CreatePopupMenu();
  AppendMenuW(scaleMenu,
              MF_STRING | (m_uiScalePercent == 0 ? MF_CHECKED : 0),
              PC_SCALE_AUTO, Tr(L"Auto", L"Otomatis"));
  AppendMenuW(scaleMenu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(scaleMenu, MF_STRING | (m_uiScalePercent == 75 ? MF_CHECKED : 0),
              PC_SCALE_75, L"75%");
  AppendMenuW(scaleMenu, MF_STRING | (m_uiScalePercent == 90 ? MF_CHECKED : 0),
              PC_SCALE_90, L"90%");
  AppendMenuW(scaleMenu, MF_STRING | (m_uiScalePercent == 100 ? MF_CHECKED : 0),
              PC_SCALE_100, L"100%");
  AppendMenuW(scaleMenu, MF_STRING | (m_uiScalePercent == 115 ? MF_CHECKED : 0),
              PC_SCALE_115, L"115%");
  AppendMenuW(scaleMenu, MF_STRING | (m_uiScalePercent == 130 ? MF_CHECKED : 0),
              PC_SCALE_130, L"130%");
  AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(scaleMenu),
              Tr(L"Scale", L"Skala UI"));

  AppendMenuW(menu, MF_STRING, PC_NEW_POD, Tr(L"New Pod", L"Buat Pod"));

  HMENU widgetMenu = CreatePopupMenu();
  AppendMenuW(widgetMenu, MF_STRING | (m_showClock ? MF_CHECKED : 0),
              PC_TOGGLE_CLOCK, Tr(L"Show Widget", L"Tampilkan Widget"));
  HMENU wModelMenu = CreatePopupMenu();
  AppendWidgetModelMenuItems(wModelMenu, m_widgetModel, PC_WIDGET_MODEL_BASE);
  AppendMenuW(widgetMenu, MF_POPUP | (m_showClock ? 0 : MF_GRAYED),
              reinterpret_cast<UINT_PTR>(wModelMenu), L"Model");

  HMENU wSizeMenu = CreatePopupMenu();
  for (int i = 0; i < 6; ++i) {
    wchar_t buf[32]{};
    swprintf_s(buf, L"%d%%", kWidgetScaleOptions[i]);
    AppendMenuW(
        wSizeMenu,
        MF_STRING | (m_widgetScalePercent == kWidgetScaleOptions[i] ? MF_CHECKED : 0),
        PC_WIDGET_SCALE_BASE + i, buf);
  }
  AppendMenuW(widgetMenu, MF_POPUP | (m_showClock ? 0 : MF_GRAYED),
              reinterpret_cast<UINT_PTR>(wSizeMenu), Tr(L"Scale", L"Ukuran"));

  HMENU wPosMenu = CreatePopupMenu();
  AppendMenuW(
      wPosMenu,
      MF_STRING | (m_widgetAnchor == WidgetAnchor::DockedPod ? MF_CHECKED : 0),
      PC_WIDGET_ANCHOR_BASE + static_cast<int>(WidgetAnchor::DockedPod),
      GetWidgetAnchorLabel(WidgetAnchor::DockedPod));
  AppendMenuW(wPosMenu, MF_SEPARATOR, 0, nullptr);
  const WidgetAnchor wPresets[] = {
      WidgetAnchor::Center,     WidgetAnchor::TopCenter,
      WidgetAnchor::TopLeft,    WidgetAnchor::TopRight,
      WidgetAnchor::BottomLeft, WidgetAnchor::BottomRight,
      WidgetAnchor::Free,
  };
  for (WidgetAnchor wa : wPresets) {
    AppendMenuW(wPosMenu,
                MF_STRING | (m_widgetAnchor == wa ? MF_CHECKED : 0),
                PC_WIDGET_ANCHOR_BASE + static_cast<int>(wa),
                GetWidgetAnchorLabel(wa));
  }
  AppendMenuW(widgetMenu, MF_POPUP | (m_showClock ? 0 : MF_GRAYED),
              reinterpret_cast<UINT_PTR>(wPosMenu), Tr(L"Position", L"Posisi"));
  AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(widgetMenu),
              L"Widget");

  AppendMenuW(menu, MF_STRING | (m_positionLocked ? MF_CHECKED : 0),
              PC_LOCK_POS, Tr(L"Lock Position", L"Kunci Posisi"));
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, PC_DELETE_POD, Tr(L"Delete Pod", L"Hapus Pod"));

  POINT pt{};
  GetCursorPos(&pt);
  SetForegroundWindow(m_notifyHwnd);
  UINT cmd = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_LEFTBUTTON, pt.x, pt.y,
                              m_notifyHwnd, nullptr);
  PostMessageW(m_notifyHwnd, WM_NULL, 0, 0);
  DestroyMenu(menu);

  if (cmd == PC_CAT_AUTO && realItemIdx >= 0 &&
      realItemIdx < static_cast<int>(m_groups[groupIdx].items.size())) {
    auto &it = m_groups[groupIdx].items[realItemIdx];
    it.customCategory = false;
    it.category = DetectAppCategory(it.path, it.label);
    SaveToIni();
    RenderPod(groupIdx);
    return;
  }
  if (cmd >= PC_CAT_BASE && cmd < PC_CAT_BASE + 10 && realItemIdx >= 0 &&
      realItemIdx < static_cast<int>(m_groups[groupIdx].items.size())) {
    auto &it = m_groups[groupIdx].items[realItemIdx];
    it.customCategory = true;
    it.category = static_cast<AppCategory>(1 + (cmd - PC_CAT_BASE));
    SaveToIni();
    RenderPod(groupIdx);
    return;
  }

  if (cmd >= PC_WIDGET_MODEL_BASE &&
      cmd < PC_WIDGET_MODEL_BASE + kWidgetModelCount) {
    SetWidgetModel(static_cast<WidgetModel>(cmd - PC_WIDGET_MODEL_BASE));
    return;
  }
  if (cmd >= PC_WIDGET_SCALE_BASE && cmd <= PC_WIDGET_SCALE_BASE + 5) {
    SetWidgetScalePercent(kWidgetScaleOptions[cmd - PC_WIDGET_SCALE_BASE]);
    return;
  }
  if (cmd >= PC_WIDGET_ANCHOR_BASE && cmd <= PC_WIDGET_ANCHOR_BASE + 7) {
    SetWidgetAnchor(static_cast<WidgetAnchor>(cmd - PC_WIDGET_ANCHOR_BASE));
    return;
  }

  switch (cmd) {
  case PC_ITEM_OPEN:
    LaunchItem(m_groups[groupIdx].items[realItemIdx].path);
    break;
  case PC_ITEM_REVEAL:
    RevealItemInExplorer(m_groups[groupIdx].items[realItemIdx].path);
    break;
  case PC_ITEM_REMOVE:
    RemoveItemFromGroup(groupIdx, realItemIdx, true);
    break;
  case PC_TOGGLE_CURTAIN: {
    bool isOpen = (m_groups[groupIdx].curtainTargetY > 0.5f &&
                   m_groups[groupIdx].curtainTargetX > 0.5f);
    StartCurtainAnimation(groupIdx, 1.0f, isOpen ? 0.0f : 1.0f);
    break;
  }
  case PC_STYLE_HUD:
    SetStyle(PodStyle::ObsidianHud);
    break;
  case PC_STYLE_CHAMFER:
    SetStyle(PodStyle::ChamferStealth);
    break;
  case PC_STYLE_GHOST:
    SetStyle(PodStyle::FrostedGhost);
    break;
  case PC_STYLE_MINIMAL_HUD:
    SetStyle(PodStyle::MinimalHud);
    break;
  case PC_SCALE_AUTO:
    SetUiScalePercent(0);
    break;
  case PC_SCALE_75:
    SetUiScalePercent(75);
    break;
  case PC_SCALE_90:
    SetUiScalePercent(90);
    break;
  case PC_SCALE_100:
    SetUiScalePercent(100);
    break;
  case PC_SCALE_115:
    SetUiScalePercent(115);
    break;
  case PC_SCALE_130:
    SetUiScalePercent(130);
    break;
  case PC_NEW_POD:
    CreateNewPodInteractive();
    break;
  case PC_TOGGLE_CLOCK:
    SetClockEnabled(!m_showClock);
    break;
  case PC_DETACH_CLOCK:
    SetClockDetached(!m_clockDetached);
    break;
  case PC_LOCK_POS:
    SetPositionLocked(!m_positionLocked);
    break;
  case PC_DELETE_POD:
    DeleteGroup(groupIdx);
    break;
  default:
    break;
  }
}

LRESULT CALLBACK DesktopPodsManager::PodWndProc(HWND hwnd, UINT msg,
                                                WPARAM wParam, LPARAM lParam) {
  auto *self = reinterpret_cast<DesktopPodsManager *>(
      GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (msg == WM_CREATE) {
    auto *cs = reinterpret_cast<CREATESTRUCTW *>(lParam);
    self = reinterpret_cast<DesktopPodsManager *>(cs->lpCreateParams);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    return 0;
  }
  if (!self)
    return DefWindowProcW(hwnd, msg, wParam, lParam);

  int idx = self->FindPodIndexByHwnd(hwnd);
  if (idx < 0)
    return DefWindowProcW(hwnd, msg, wParam, lParam);
  auto &g = self->m_groups[idx];

  switch (msg) {
  case WM_MOUSEACTIVATE:
    return MA_NOACTIVATE;

  case WM_TIMER:
    if (wParam == kTimerCurtainAnim) {
      self->StepCurtainAnimation(static_cast<size_t>(idx));
    } else if (wParam == kTimerSwipeAnim) {
      self->StepGridSwipeAnimation(static_cast<size_t>(idx));
    } else if (wParam == kTimerHwheelSettle) {
      self->SettleHwheelSwipe(static_cast<size_t>(idx));
    }
    return 0;

  case WM_CAPTURECHANGED: {
    bool wasDraggingPod = g.draggingPod;
    g.draggingCatStrip = false;
    g.draggingCurtainY = false;
    g.draggingCurtainX = false;
    g.draggingPod = false;
    g.pendingGridGesture = false;
    g.swipingCategory = false;
    g.swipingCategoryRmb = false;
    g.pendingItemDrag = -1;
    if (wasDraggingPod) {
      self->RenderPod(static_cast<size_t>(idx));
    }
    if (!g.hwheelActive && std::fabs(g.gridSwipeOffsetX) > 0.5f) {
      g.gridSwipeTargetX = 0.0f;
      self->StartGridSwipeAnimation(static_cast<size_t>(idx));
    }
    return 0;
  }

  case WM_MOUSEMOVE: {
    int x = static_cast<short>(LOWORD(lParam));
    int y = static_cast<short>(HIWORD(lParam));

    if (g.draggingCatStrip) {
      POINT cur{};
      GetCursorPos(&cur);
      int dx = cur.x - g.dragStartScreen.x;
      if (std::abs(dx) > 4)
        g.movedCatStrip = true;
      int maxCat = self->GetMaxCategoryScroll(static_cast<size_t>(idx));
      int next = std::clamp(g.catDragStartScrollX - dx, 0, maxCat);
      if (next != g.catScrollX) {
        g.catScrollX = next;
        g.catScrollVisualX = static_cast<float>(next);
        self->RenderPod(static_cast<size_t>(idx));
      }
      return 0;
    }

    if (g.pendingGridGesture) {
      POINT cur{};
      GetCursorPos(&cur);
      int dx = cur.x - g.dragStartScreen.x;
      int dy = cur.y - g.dragStartScreen.y;
      if (std::abs(dx) >= 6 || std::abs(dy) >= 6) {
        g.pendingGridGesture = false;
        if (std::abs(dx) >= std::abs(dy)) {
          g.swipingCategory = true;
          g.movedCategorySwipe = true;
        } else if (!self->m_positionLocked) {
          g.draggingPod = true;
          g.movedPodDuringDrag = true;
        } else {
          ReleaseCapture();
          return 0;
        }
      } else {
        return 0;
      }
    }

    if (g.swipingCategory || g.swipingCategoryRmb) {
      POINT cur{};
      GetCursorPos(&cur);
      int dx = cur.x - g.dragStartScreen.x;
      if (std::abs(dx) > 8)
        g.movedCategorySwipe = true;

      auto cats = self->GetVisibleCategories(static_cast<size_t>(idx));
      int pos = 0;
      for (size_t i = 0; i < cats.size(); ++i) {
        if (cats[i] == g.activeCategory) {
          pos = static_cast<int>(i);
          break;
        }
      }
      bool atEdge = (dx > 0 && pos == 0) ||
                    (dx < 0 && pos + 1 >= static_cast<int>(cats.size()));
      int fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop;
      self->GetPodMetrics(fullW, fullH, cellW, cellH, gridLeft, catTop, catH,
                          gridTop);
      float pageW = static_cast<float>(std::max(1, fullW - gridLeft * 2));
      float raw = atEdge
                      ? AppleRubberBand(static_cast<float>(dx), pageW * 0.45f)
                      : std::clamp(static_cast<float>(dx), -pageW * 0.94f,
                                   pageW * 0.94f);
      ULONGLONG now = GetTickCount64();
      if (g.dragLastMoveTick > 0 && now > g.dragLastMoveTick) {
        float dtMove = std::max(
            0.006f, static_cast<float>(now - g.dragLastMoveTick) / 1000.0f);
        float instVel = (raw - g.dragLastOffsetX) / dtMove;
        g.gridSwipeVelX = std::clamp(g.gridSwipeVelX * 0.5f + instVel * 0.5f,
                                     -1800.0f, 1800.0f);
      }
      g.dragLastOffsetX = raw;
      g.dragLastMoveTick = now;
      g.gridSwipeOffsetX = raw;
      g.gridSwipeTargetX = raw;
      if (IsMinimalHudStyle(self->m_style)) {
        self->ComputeCategoryPillTarget(static_cast<size_t>(idx), g.pillVisualX,
                                        g.pillVisualW);
      }
      self->RenderPod(static_cast<size_t>(idx));
      return 0;
    }

    if (g.draggingCurtainY) {
      POINT cur{};
      GetCursorPos(&cur);
      int dy = cur.y - g.dragStartScreen.y;
      if (std::abs(dy) > 4)
        g.movedCurtainDuringDrag = true;
      int fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop;
      self->GetPodMetrics(fullW, fullH, cellW, cellH, gridLeft, catTop, catH,
                          gridTop);
      float span = static_cast<float>(
          std::max(1, fullH - self->GetCollapsedThickness()));
      g.curtainProgressY = std::clamp(g.curtainDragStartProgress -
                                          (static_cast<float>(dy) / span),
                                      0.0f, 1.0f);
      self->PositionPodWindow(static_cast<size_t>(idx));
      self->RenderPod(static_cast<size_t>(idx));
      return 0;
    }

    if (g.draggingCurtainX) {
      POINT cur{};
      GetCursorPos(&cur);
      int dx = cur.x - g.dragStartScreen.x;
      if (std::abs(dx) > 4)
        g.movedCurtainDuringDrag = true;
      int fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop;
      self->GetPodMetrics(fullW, fullH, cellW, cellH, gridLeft, catTop, catH,
                          gridTop);
      float span = static_cast<float>(
          std::max(1, fullW - self->GetCollapsedThickness()));
      float signedDelta = self->IsPodAnchoredRight(static_cast<size_t>(idx))
                              ? (-static_cast<float>(dx) / span)
                              : (static_cast<float>(dx) / span);
      g.curtainProgressX =
          std::clamp(g.curtainDragStartProgress + signedDelta, 0.0f, 1.0f);
      self->PositionPodWindow(static_cast<size_t>(idx));
      self->RenderPod(static_cast<size_t>(idx));
      return 0;
    }

    if (g.pendingItemDrag >= 0 && (wParam & MK_LBUTTON)) {
      POINT cur{};
      GetCursorPos(&cur);
      int threshX = std::max(4, GetSystemMetrics(SM_CXDRAG));
      int threshY = std::max(4, GetSystemMetrics(SM_CYDRAG));
      if (std::abs(cur.x - g.dragStartScreen.x) >= threshX ||
          std::abs(cur.y - g.dragStartScreen.y) >= threshY) {
        int dragItem = g.pendingItemDrag;
        g.pendingItemDrag = -1;
        ReleaseCapture();
        self->BeginItemOleDrag(static_cast<size_t>(idx), dragItem);
        return 0;
      }
    }

    if (g.draggingPod) {
      POINT cur{};
      GetCursorPos(&cur);
      int dx = cur.x - g.dragStartScreen.x;
      int dy = cur.y - g.dragStartScreen.y;
      if (std::abs(dx) > 4 || std::abs(dy) > 4)
        g.movedPodDuringDrag = true;
      if (g.movedPodDuringDrag) {
        g.x = g.dragOriginPos.x + dx;
        g.y = g.dragOriginPos.y + dy;
        self->UpdatePodNormalizedAnchor(static_cast<size_t>(idx));
        self->PositionPodWindow(static_cast<size_t>(idx));
      }
      return 0;
    }

    bool onMoveGrip = self->HitTestPodMoveGrip(static_cast<size_t>(idx), x, y);
    bool onHandleY =
        onMoveGrip ? false
                   : self->HitTestCurtainHandleY(static_cast<size_t>(idx), y);
    bool onHandleX =
        (onMoveGrip || onHandleY)
            ? false
            : self->HitTestCurtainHandleX(static_cast<size_t>(idx), x, y);
    int catTab = (onMoveGrip || onHandleY || onHandleX)
                     ? -1
                     : self->HitTestCategoryTab(static_cast<size_t>(idx), x, y);
    int item = (onMoveGrip || onHandleY || onHandleX || catTab != -1)
                   ? -1
                   : self->HitTestItem(static_cast<size_t>(idx), x, y);

    bool stateChanged =
        (onMoveGrip != g.moveGripHovered || onHandleY != g.handleYHovered ||
         onHandleX != g.handleXHovered || catTab != g.hoverCatIdx ||
         item != g.hoverItem);
    if (stateChanged) {
      g.moveGripHovered = onMoveGrip;
      g.handleYHovered = onHandleY;
      g.handleXHovered = onHandleX;
      g.hoverCatIdx = catTab;
      g.hoverItem = item;
      self->RenderPod(static_cast<size_t>(idx));
    }
    bool altHeld = (GetKeyState(VK_MENU) & 0x8000) != 0;
    LPCWSTR curId = (altHeld || onMoveGrip) ? IDC_SIZEALL
                    : onHandleY             ? IDC_SIZENS
                    : onHandleX             ? IDC_SIZEWE
                    : (catTab != -1)        ? IDC_HAND
                    : (item >= 0)           ? IDC_ARROW
                    : (self->m_positionLocked ? IDC_ARROW : IDC_SIZEALL);
    SetCursor(LoadCursorW(nullptr, curId));
    TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
    TrackMouseEvent(&tme);
    return 0;
  }

  case WM_MOUSELEAVE:
    if (g.hoverItem != -1 || g.handleYHovered || g.handleXHovered ||
        g.moveGripHovered || g.hoverCatIdx != -1) {
      g.hoverItem = -1;
      g.handleYHovered = false;
      g.handleXHovered = false;
      g.moveGripHovered = false;
      g.hoverCatIdx = -1;
      self->RenderPod(static_cast<size_t>(idx));
    }
    return 0;

  case WM_MOUSEHWHEEL: {
    int delta = GET_WHEEL_DELTA_WPARAM(wParam);
    if (delta == 0 || g.curtainProgressX < 0.5f || g.curtainProgressY < 0.5f)
      return 0;
    auto cats = self->GetVisibleCategories(static_cast<size_t>(idx));
    if (cats.size() <= 1)
      return 0;

    ULONGLONG now = GetTickCount64();
    int dir = (delta > 0) ? 1 : -1;
    // Suppress decaying precision-touchpad tail inertia right after a page snap
    if (now < g.hwheelSnapCooldownUntil && dir == g.hwheelLastDir &&
        std::abs(delta) < 28) {
      return 0;
    }
    if (dir != g.hwheelLastDir) {
      g.hwheelSnapCooldownUntil = 0;
    }
    g.hwheelLastDir = dir;
    g.lastHwheelMsgTick = now;
    g.hwheelActive = true;

    int fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop;
    self->GetPodMetrics(fullW, fullH, cellW, cellH, gridLeft, catTop, catH,
                        gridTop);
    float pageW = static_cast<float>(std::max(1, fullW - gridLeft * 2));

    int pos = 0;
    for (size_t i = 0; i < cats.size(); ++i) {
      if (cats[i] == g.activeCategory) {
        pos = static_cast<int>(i);
        break;
      }
    }

    float pxDelta = -static_cast<float>(delta) * (pageW / 190.0f);
    bool pastStart = (pos == 0 && (g.gridSwipeTargetX + pxDelta) > 0.0f);
    bool pastEnd = (pos + 1 >= static_cast<int>(cats.size()) &&
                    (g.gridSwipeTargetX + pxDelta) < 0.0f);
    if (pastStart || pastEnd) {
      pxDelta *= 0.22f;
    }
    g.gridSwipeTargetX += pxDelta;

    if (pos == 0 && g.gridSwipeTargetX > pageW * 0.22f) {
      g.gridSwipeTargetX = pageW * 0.22f;
    }
    if (pos + 1 >= static_cast<int>(cats.size()) &&
        g.gridSwipeTargetX < -pageW * 0.22f) {
      g.gridSwipeTargetX = -pageW * 0.22f;
    }

    // Seamlessly cross page boundary mid-swipe with zero pixel jump
    if (g.gridSwipeTargetX <= -pageW * 0.88f &&
        pos + 1 < static_cast<int>(cats.size())) {
      g.activeCategory = cats[pos + 1];
      g.scrollY = 0;
      g.selectedItem = -1;
      g.hoverItem = -1;
      g.gridSwipeTargetX += pageW;
      g.gridSwipeOffsetX += pageW;
      self->EnsureActiveCategoryPillVisible(static_cast<size_t>(idx));
    } else if (g.gridSwipeTargetX >= pageW * 0.88f && pos > 0) {
      g.activeCategory = cats[pos - 1];
      g.scrollY = 0;
      g.selectedItem = -1;
      g.hoverItem = -1;
      g.gridSwipeTargetX -= pageW;
      g.gridSwipeOffsetX -= pageW;
      self->EnsureActiveCategoryPillVisible(static_cast<size_t>(idx));
    }

    SetTimer(hwnd, kTimerHwheelSettle, 85, nullptr);
    self->StartGridSwipeAnimation(static_cast<size_t>(idx));
    return 0;
  }

  case WM_MOUSEWHEEL: {
    int delta = GET_WHEEL_DELTA_WPARAM(wParam);
    if (delta == 0 || g.curtainProgressX < 0.5f || g.curtainProgressY < 0.5f)
      return 0;
    POINT pt{static_cast<short>(LOWORD(lParam)),
             static_cast<short>(HIWORD(lParam))};
    ScreenToClient(hwnd, &pt);

    // Shift+Wheel anywhere or Wheel over category strip switches active
    // category directly
    bool shiftHeld = (GET_KEYSTATE_WPARAM(wParam) & MK_SHIFT) != 0;
    if (shiftHeld ||
        self->IsPointInCategoryStrip(static_cast<size_t>(idx), pt.y)) {
      int step = (delta < 0) ? 1 : -1;
      self->SwitchCategoryByOffset(static_cast<size_t>(idx), step, true);
      return 0;
    }

    int maxScroll = self->GetMaxScroll(static_cast<size_t>(idx));
    if (maxScroll > 0) {
      int next = std::clamp(g.scrollY - (delta / 3), 0, maxScroll);
      if (next != g.scrollY) {
        g.scrollY = next;
        self->RenderPod(static_cast<size_t>(idx));
      }
    }
    return 0;
  }

  case WM_LBUTTONDOWN: {
    int x = static_cast<short>(LOWORD(lParam));
    int y = static_cast<short>(HIWORD(lParam));
    GetCursorPos(&g.dragStartScreen);

    // Alt + Drag anywhere (even over icons or while locked!) OR dedicated Move Grip moves Pod immediately
    const bool altHeld = (GetKeyState(VK_MENU) & 0x8000) != 0;
    if (altHeld || self->HitTestPodMoveGrip(static_cast<size_t>(idx), x, y)) {
      g.pendingItemDrag = -1;
      g.dragOriginPos = POINT{g.x, g.y};
      g.draggingPod = true;
      g.movedPodDuringDrag = false;
      SetCapture(hwnd);
      self->RenderPod(static_cast<size_t>(idx));
      return 0;
    }

    if (self->HitTestCurtainHandleY(static_cast<size_t>(idx), y)) {
      KillTimer(hwnd, kTimerCurtainAnim);
      g.curtainAnimating = false;
      g.draggingCurtainY = true;
      g.movedCurtainDuringDrag = false;
      g.curtainDragStartProgress = g.curtainProgressY;
      g.pendingItemDrag = -1;
      g.draggingPod = false;
      SetCapture(hwnd);
      return 0;
    }

    if (self->HitTestCurtainHandleX(static_cast<size_t>(idx), x, y)) {
      KillTimer(hwnd, kTimerCurtainAnim);
      g.curtainAnimating = false;
      g.draggingCurtainX = true;
      g.movedCurtainDuringDrag = false;
      g.curtainDragStartProgress = g.curtainProgressX;
      g.pendingItemDrag = -1;
      g.draggingPod = false;
      SetCapture(hwnd);
      return 0;
    }

    if (self->IsPointInCategoryStrip(static_cast<size_t>(idx), y)) {
      int catTab = self->HitTestCategoryTab(static_cast<size_t>(idx), x, y);
      if (catTab == -2) {
        if (!self->SwitchCategoryByOffset(static_cast<size_t>(idx), -1, true)) {
          g.catScrollX = 0;
          g.catScrollVisualX = 0.0f;
          self->RenderPod(static_cast<size_t>(idx));
        }
        return 0;
      }
      if (catTab == -3) {
        self->SwitchCategoryByOffset(static_cast<size_t>(idx), 1, true);
        return 0;
      }
      g.draggingCatStrip = true;
      g.movedCatStrip = false;
      g.catDragStartScrollX = g.catScrollX;
      g.pendingCatClickIdx = catTab;
      SetCapture(hwnd);
      return 0;
    }

    int item = self->HitTestItem(static_cast<size_t>(idx), x, y);
    if (item != g.selectedItem) {
      g.selectedItem = item;
      self->RenderPod(static_cast<size_t>(idx));
    }

    if (item >= 0) {
      g.pendingItemDrag = item;
      g.draggingPod = false;
      SetCapture(hwnd);
    } else {
      g.pendingItemDrag = -1;
      g.dragOriginPos = POINT{g.x, g.y};
      // When unlocked, dragging ANY empty area moves Pod freely in X & Y (zero swipe conflict!)
      if (!self->m_positionLocked) {
        g.draggingPod = true;
        g.movedPodDuringDrag = false;
        SetCapture(hwnd);
        self->RenderPod(static_cast<size_t>(idx));
      } else {
        int fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop;
        self->GetPodMetrics(fullW, fullH, cellW, cellH, gridLeft, catTop, catH,
                            gridTop);
        bool inGrid = (y >= gridTop && x >= gridLeft && x <= fullW - gridLeft);
        auto cats = self->GetVisibleCategories(static_cast<size_t>(idx));
        if (inGrid && cats.size() > 1) {
          KillTimer(hwnd, kTimerSwipeAnim);
          KillTimer(hwnd, kTimerHwheelSettle);
          g.hwheelActive = false;
          g.gridSwipeAnimating = false;
          g.gridSwipeVelX = 0.0f;
          g.dragLastOffsetX = 0.0f;
          g.dragLastMoveTick = GetTickCount64();
          g.pendingGridGesture = true;
          g.movedCategorySwipe = false;
          g.draggingPod = false;
          SetCapture(hwnd);
        }
      }
    }
    return 0;
  }

  case WM_LBUTTONUP: {
    if (g.draggingCatStrip) {
      ReleaseCapture();
      g.draggingCatStrip = false;
      if (!g.movedCatStrip && g.pendingCatClickIdx >= 0) {
        auto cats = self->GetVisibleCategories(static_cast<size_t>(idx));
        if (g.pendingCatClickIdx < static_cast<int>(cats.size()) &&
            g.activeCategory != cats[g.pendingCatClickIdx]) {
          int oldPos = 0;
          for (size_t i = 0; i < cats.size(); ++i) {
            if (cats[i] == g.activeCategory) {
              oldPos = static_cast<int>(i);
              break;
            }
          }
          int dir = (g.pendingCatClickIdx > oldPos) ? 1 : -1;
          g.activeCategory = cats[g.pendingCatClickIdx];
          g.scrollY = 0;
          g.selectedItem = -1;
          g.hoverItem = -1;
          self->EnsureActiveCategoryPillVisible(static_cast<size_t>(idx));
          int fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop;
          self->GetPodMetrics(fullW, fullH, cellW, cellH, gridLeft, catTop,
                              catH, gridTop);
          float pageW = static_cast<float>(std::max(1, fullW - gridLeft * 2));
          g.hwheelActive = false;
          g.gridSwipeOffsetX = static_cast<float>(dir) * pageW;
          g.gridSwipeTargetX = 0.0f;
          self->StartGridSwipeAnimation(static_cast<size_t>(idx));
        }
      }
      g.pendingCatClickIdx = -1;
      return 0;
    }
    if (g.pendingGridGesture) {
      ReleaseCapture();
      g.pendingGridGesture = false;
      return 0;
    }
    if (g.swipingCategory) {
      ReleaseCapture();
      g.swipingCategory = false;
      POINT cur{};
      GetCursorPos(&cur);
      int dx = cur.x - g.dragStartScreen.x;
      self->FinishGridCategorySwipe(static_cast<size_t>(idx), dx);
      return 0;
    }
    if (g.draggingCurtainY) {
      ReleaseCapture();
      g.draggingCurtainY = false;
      float targetY = 1.0f;
      if (!g.movedCurtainDuringDrag) {
        targetY = 1.0f;
      } else if (g.curtainDragStartProgress >= 0.5f) {
        targetY = (g.curtainProgressY < 0.65f) ? 0.0f : 1.0f;
      } else {
        targetY = (g.curtainProgressY > 0.25f) ? 1.0f : 0.0f;
      }
      self->StartCurtainAnimation(static_cast<size_t>(idx), 1.0f, targetY);
      return 0;
    }
    if (g.draggingCurtainX) {
      ReleaseCapture();
      g.draggingCurtainX = false;
      float targetX = 1.0f;
      if (!g.movedCurtainDuringDrag) {
        targetX = 1.0f;
      } else if (g.curtainDragStartProgress >= 0.5f) {
        targetX = (g.curtainProgressX < 0.65f) ? 0.0f : 1.0f;
      } else {
        targetX = (g.curtainProgressX > 0.25f) ? 1.0f : 0.0f;
      }
      self->StartCurtainAnimation(static_cast<size_t>(idx), targetX, 1.0f);
      return 0;
    }
    if (g.pendingItemDrag >= 0) {
      ReleaseCapture();
      g.pendingItemDrag = -1;
    }
    if (g.draggingPod) {
      ReleaseCapture();
      g.draggingPod = false;
      if (g.movedPodDuringDrag) {
        int fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop;
        self->GetPodMetrics(fullW, fullH, cellW, cellH, gridLeft, catTop, catH,
                            gridTop);
        RECT work = self->GetActiveWorkArea();
        int minX = static_cast<int>(work.left) + self->S(8);
        int maxX =
            std::max(minX, static_cast<int>(work.right) - fullW - self->S(8));
        int minY = static_cast<int>(work.top) + self->S(8);
        int maxY =
            std::max(minY, static_cast<int>(work.bottom) - fullH - self->S(8));
        g.x = std::clamp(g.x, minX, maxX);
        g.y = std::clamp(g.y, minY, maxY);
        self->UpdatePodNormalizedAnchor(static_cast<size_t>(idx));
        self->PositionPodWindow(static_cast<size_t>(idx));
        self->SaveToIni();
        self->KeepDesktopIconsClearOfPods();
      }
      self->RenderPod(static_cast<size_t>(idx));
    }
    return 0;
  }

  case WM_LBUTTONDBLCLK: {
    g.pendingItemDrag = -1;
    int x = static_cast<short>(LOWORD(lParam));
    int y = static_cast<short>(HIWORD(lParam));
    if (self->HitTestCurtainHandleY(static_cast<size_t>(idx), y)) {
      self->StartCurtainAnimation(static_cast<size_t>(idx), 1.0f,
                                  (g.curtainTargetY > 0.5f) ? 0.0f : 1.0f);
      return 0;
    }
    if (self->HitTestCurtainHandleX(static_cast<size_t>(idx), x, y)) {
      self->StartCurtainAnimation(static_cast<size_t>(idx),
                                  (g.curtainTargetX > 0.5f) ? 0.0f : 1.0f,
                                  1.0f);
      return 0;
    }
    int itemIdx = self->HitTestItem(static_cast<size_t>(idx), x, y);
    if (itemIdx >= 0 && itemIdx < static_cast<int>(g.items.size())) {
      self->LaunchItem(g.items[itemIdx].path);
    }
    return 0;
  }

  case WM_RBUTTONDOWN: {
    int x = static_cast<short>(LOWORD(lParam));
    int y = static_cast<short>(HIWORD(lParam));
    GetCursorPos(&g.dragStartScreen);
    int fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop;
    self->GetPodMetrics(fullW, fullH, cellW, cellH, gridLeft, catTop, catH,
                        gridTop);
    if (g.curtainProgressX > 0.5f && g.curtainProgressY > 0.5f &&
        y >= gridTop && x >= gridLeft && x <= fullW - gridLeft &&
        self->GetVisibleCategories(static_cast<size_t>(idx)).size() > 1) {
      KillTimer(hwnd, kTimerSwipeAnim);
      KillTimer(hwnd, kTimerHwheelSettle);
      g.hwheelActive = false;
      g.gridSwipeAnimating = false;
      g.gridSwipeVelX = 0.0f;
      g.dragLastOffsetX = 0.0f;
      g.dragLastMoveTick = GetTickCount64();
      g.swipingCategoryRmb = true;
      g.movedCategorySwipe = false;
      SetCapture(hwnd);
    }
    return 0;
  }

  case WM_RBUTTONUP: {
    if (g.swipingCategoryRmb) {
      ReleaseCapture();
      g.swipingCategoryRmb = false;
      if (g.movedCategorySwipe) {
        POINT cur{};
        GetCursorPos(&cur);
        int dx = cur.x - g.dragStartScreen.x;
        self->FinishGridCategorySwipe(static_cast<size_t>(idx), dx);
        return 0;
      }
    }
    int x = static_cast<short>(LOWORD(lParam));
    int y = static_cast<short>(HIWORD(lParam));
    int itemIdx = self->HitTestItem(static_cast<size_t>(idx), x, y);
    if (itemIdx != g.selectedItem) {
      g.selectedItem = itemIdx;
      self->RenderPod(static_cast<size_t>(idx));
    }
    self->ShowPodMenu(static_cast<size_t>(idx), itemIdx);
    return 0;
  }

  case WM_DROPFILES: {
    HDROP hDrop = reinterpret_cast<HDROP>(wParam);
    UINT count = DragQueryFileW(hDrop, 0xFFFFFFFF, nullptr, 0);
    std::vector<std::wstring> dropped;
    for (UINT i = 0; i < count; ++i) {
      UINT len = DragQueryFileW(hDrop, i, nullptr, 0);
      if (len > 0) {
        std::wstring p(len, L'\0');
        DragQueryFileW(hDrop, i, p.data(), len + 1);
        dropped.push_back(std::move(p));
      }
    }
    POINT pt{};
    DragQueryPoint(hDrop, &pt);
    DragFinish(hDrop);
    ClientToScreen(hwnd, &pt);
    self->OnOleDrop(hwnd, pt, dropped);
    return 0;
  }

  default:
    return DefWindowProcW(hwnd, msg, wParam, lParam);
  }
}

bool DesktopPodsManager::AreNativeDesktopIconsVisible() {
  HWND defView = FindDesktopDefView();
  if (!defView)
    return true;
  HWND lv = FindWindowExW(defView, nullptr, L"SysListView32", nullptr);
  return lv ? (IsWindowVisible(lv) != FALSE) : true;
}

void DesktopPodsManager::ToggleNativeDesktopIcons() {
  HWND defView = FindDesktopDefView();
  if (defView) {
    SendMessageW(defView, WM_COMMAND, 0x7402, 0);
  }
}

namespace {

inline uint64_t FileTimeToU64(const FILETIME &ft) {
  return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) |
         static_cast<uint64_t>(ft.dwLowDateTime);
}

const wchar_t *GetIndoDayName(WORD dayOfWeek) {
  static const wchar_t *kDaysEn[7] = {L"SUNDAY",   L"MONDAY", L"TUESDAY",
                                      L"WEDNESDAY", L"THURSDAY", L"FRIDAY",
                                      L"SATURDAY"};
  static const wchar_t *kDaysId[7] = {L"MINGGU", L"SENIN", L"SELASA", L"RABU",
                                      L"KAMIS",  L"JUMAT", L"SABTU"};
  return IsIndonesian() ? kDaysId[dayOfWeek % 7] : kDaysEn[dayOfWeek % 7];
}

const wchar_t *GetIndoMonthShort(WORD month) {
  static const wchar_t *kMonthsEn[12] = {L"JAN", L"FEB", L"MAR", L"APR",
                                         L"MAY", L"JUN", L"JUL", L"AUG",
                                         L"SEP", L"OCT", L"NOV", L"DEC"};
  static const wchar_t *kMonthsId[12] = {L"JAN", L"FEB", L"MAR", L"APR",
                                         L"MEI", L"JUN", L"JUL", L"AGU",
                                         L"SEP", L"OKT", L"NOV", L"DES"};
  if (month < 1 || month > 12)
    return L"JAN";
  return IsIndonesian() ? kMonthsId[month - 1] : kMonthsEn[month - 1];
}

const wchar_t *GetIndoMonthFull(WORD month) {
  static const wchar_t *kMonthsEn[12] = {
      L"JANUARY", L"FEBRUARY", L"MARCH",     L"APRIL",
      L"MAY",     L"JUNE",     L"JULY",      L"AUGUST",
      L"SEPTEMBER", L"OCTOBER", L"NOVEMBER", L"DECEMBER"};
  static const wchar_t *kMonthsId[12] = {
      L"JANUARI", L"FEBRUARI", L"MARET",     L"APRIL",
      L"MEI",     L"JUNI",     L"JULI",      L"AGUSTUS",
      L"SEPTEMBER", L"OKTOBER", L"NOVEMBER", L"DESEMBER"};
  if (month < 1 || month > 12)
    return IsIndonesian() ? L"JANUARI" : L"JANUARY";
  return IsIndonesian() ? kMonthsId[month - 1] : kMonthsEn[month - 1];
}

const wchar_t *GetJpDayKanji(WORD dayOfWeek) {
  static const wchar_t *kDays[7] = {L"日曜日", L"月曜日", L"火曜日", L"水曜日",
                                    L"木曜日", L"金曜日", L"土曜日"};
  return kDays[dayOfWeek % 7];
}

const wchar_t *GetJpDayPeriod(WORD hour) {
  if (hour < 5)
    return L"深夜";
  if (hour < 11)
    return L"朝";
  if (hour < 15)
    return L"昼";
  if (hour < 18)
    return L"夕方";
  return L"夜";
}

std::wstring MakeWideTracked(const std::wstring &s) {
  std::wstring out;
  out.reserve(s.size() * 2);
  for (size_t i = 0; i < s.size(); ++i) {
    if (i > 0)
      out.push_back(L' ');
    out.push_back(s[i]);
  }
  return out;
}

std::wstring FormatSecMmSs(int64_t sec) {
  if (sec < 0)
    sec = 0;
  int64_t m = sec / 60;
  int64_t s = sec % 60;
  wchar_t buf[24]{};
  swprintf_s(buf, L"%02lld:%02lld", static_cast<long long>(m),
             static_cast<long long>(s));
  return buf;
}

void FillAaTriangle(uint32_t *bits, int bufW, int bufH, float ax, float ay,
                    float bx, float by, float cx, float cy, RgbaColor col) {
  if (!bits || col.a == 0)
    return;
  const int x0 = std::max(0, static_cast<int>(std::floor(std::min({ax, bx, cx}) - 1.5f)));
  const int y0 = std::max(0, static_cast<int>(std::floor(std::min({ay, by, cy}) - 1.5f)));
  const int x1 = std::min(bufW, static_cast<int>(std::ceil(std::max({ax, bx, cx}) + 1.5f)));
  const int y1 = std::min(bufH, static_cast<int>(std::ceil(std::max({ay, by, cy}) + 1.5f)));

  auto edgeDist = [](float px, float py, float vx0, float vy0, float vx1, float vy1) -> float {
    float ex = vx1 - vx0, ey = vy1 - vy0;
    float len = std::sqrt(ex * ex + ey * ey);
    if (len < 1e-4f)
      return 1e6f;
    return ((px - vx0) * ey - (py - vy0) * ex) / len;
  };
  const float area = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
  const float sign = (area >= 0.0f) ? 1.0f : -1.0f;

  for (int y = y0; y < y1; ++y) {
    const float py = static_cast<float>(y) + 0.5f;
    for (int x = x0; x < x1; ++x) {
      const float px = static_cast<float>(x) + 0.5f;
      const float d0 = edgeDist(px, py, ax, ay, bx, by) * sign;
      const float d1 = edgeDist(px, py, bx, by, cx, cy) * sign;
      const float d2 = edgeDist(px, py, cx, cy, ax, ay) * sign;
      const float d = std::max({d0, d1, d2});
      const float cov = std::clamp(0.5f - d, 0.0f, 1.0f);
      if (cov > 0.0f) {
        const BYTE a = static_cast<BYTE>(std::lround(cov * col.a));
        BlendPixelPremul(bits, bufW, bufH, x, y, col.r, col.g, col.b, a);
      }
    }
  }
}

const wchar_t *GetIndoDayPeriod(WORD hour) {
  if (hour >= 5 && hour < 11)
    return L"PAGI";
  if (hour >= 11 && hour < 15)
    return L"SIANG";
  if (hour >= 15 && hour < 18)
    return L"SORE";
  return L"MALAM";
}

void FillAaCircle(uint32_t *bits, int bufW, int bufH, float cx, float cy,
                  float rad, RgbaColor col) {
  if (!bits || col.a == 0 || rad <= 0.0f)
    return;
  const int x0 = std::max(0, static_cast<int>(std::floor(cx - rad - 1.0f)));
  const int y0 = std::max(0, static_cast<int>(std::floor(cy - rad - 1.0f)));
  const int x1 = std::min(bufW, static_cast<int>(std::ceil(cx + rad + 1.0f)));
  const int y1 = std::min(bufH, static_cast<int>(std::ceil(cy + rad + 1.0f)));
  for (int y = y0; y < y1; ++y) {
    const float dy = (static_cast<float>(y) + 0.5f) - cy;
    for (int x = x0; x < x1; ++x) {
      const float dx = (static_cast<float>(x) + 0.5f) - cx;
      const float d = std::sqrt(dx * dx + dy * dy) - rad;
      const float cov = std::clamp(0.5f - d, 0.0f, 1.0f);
      if (cov > 0.0f) {
        const BYTE a = static_cast<BYTE>(std::lround(cov * col.a));
        BlendPixelPremul(bits, bufW, bufH, x, y, col.r, col.g, col.b, a);
      }
    }
  }
}

void FillAaRoundedRect(uint32_t *bits, int bufW, int bufH, float rx, float ry,
                       float rw, float rh, float rad, RgbaColor col) {
  if (!bits || col.a == 0 || rw <= 0.0f || rh <= 0.0f)
    return;
  const float r = std::clamp(rad, 0.0f, std::min(rw, rh) * 0.5f);
  const float cx = rx + rw * 0.5f;
  const float cy = ry + rh * 0.5f;
  const float hx = rw * 0.5f - r;
  const float hy = rh * 0.5f - r;

  const int x0 = std::max(0, static_cast<int>(std::floor(rx - 1.0f)));
  const int y0 = std::max(0, static_cast<int>(std::floor(ry - 1.0f)));
  const int x1 = std::min(bufW, static_cast<int>(std::ceil(rx + rw + 1.0f)));
  const int y1 = std::min(bufH, static_cast<int>(std::ceil(ry + rh + 1.0f)));
  for (int y = y0; y < y1; ++y) {
    const float py = std::fabs((static_cast<float>(y) + 0.5f) - cy) - hy;
    const float qy = std::max(py, 0.0f);
    for (int x = x0; x < x1; ++x) {
      const float px = std::fabs((static_cast<float>(x) + 0.5f) - cx) - hx;
      const float qx = std::max(px, 0.0f);
      const float d =
          std::sqrt(qx * qx + qy * qy) + std::min(std::max(px, py), 0.0f) - r;
      const float cov = std::clamp(0.5f - d, 0.0f, 1.0f);
      if (cov > 0.0f) {
        const BYTE a = static_cast<BYTE>(std::lround(cov * col.a));
        BlendPixelPremul(bits, bufW, bufH, x, y, col.r, col.g, col.b, a);
      }
    }
  }
}

void FillAaHGradientRect(uint32_t *bits, int bufW, int bufH, float rx, float ry,
                         float rw, float rh, RgbaColor c0, RgbaColor c1) {
  if (!bits || rw <= 0.0f || rh <= 0.0f)
    return;
  const float cx = rx + rw * 0.5f;
  const float cy = ry + rh * 0.5f;
  const float hx = rw * 0.5f;
  const float hy = rh * 0.5f;
  const int x0 = std::max(0, static_cast<int>(std::floor(rx - 1.0f)));
  const int y0 = std::max(0, static_cast<int>(std::floor(ry - 1.0f)));
  const int x1 = std::min(bufW, static_cast<int>(std::ceil(rx + rw + 1.0f)));
  const int y1 = std::min(bufH, static_cast<int>(std::ceil(ry + rh + 1.0f)));
  for (int y = y0; y < y1; ++y) {
    const float py = std::fabs((static_cast<float>(y) + 0.5f) - cy) - hy;
    const float qy = std::max(py, 0.0f);
    for (int x = x0; x < x1; ++x) {
      const float fx = static_cast<float>(x) + 0.5f;
      const float px = std::fabs(fx - cx) - hx;
      const float qx = std::max(px, 0.0f);
      const float d =
          std::sqrt(qx * qx + qy * qy) + std::min(std::max(px, py), 0.0f);
      const float cov = std::clamp(0.5f - d, 0.0f, 1.0f);
      if (cov > 0.0f) {
        const float t = std::clamp((fx - rx) / rw, 0.0f, 1.0f);
        const BYTE r =
            static_cast<BYTE>(std::lround(c0.r + (c1.r - c0.r) * t));
        const BYTE g =
            static_cast<BYTE>(std::lround(c0.g + (c1.g - c0.g) * t));
        const BYTE b =
            static_cast<BYTE>(std::lround(c0.b + (c1.b - c0.b) * t));
        const BYTE a =
            static_cast<BYTE>(std::lround((c0.a + (c1.a - c0.a) * t) * cov));
        BlendPixelPremul(bits, bufW, bufH, x, y, r, g, b, a);
      }
    }
  }
}

void FillAaRing(uint32_t *bits, int bufW, int bufH, float cx, float cy,
                float radius, float halfThick, RgbaColor col) {
  if (!bits || col.a == 0 || radius <= 0.0f || halfThick <= 0.0f)
    return;
  const float outer = radius + halfThick;
  const int x0 = std::max(0, static_cast<int>(std::floor(cx - outer - 1.5f)));
  const int y0 = std::max(0, static_cast<int>(std::floor(cy - outer - 1.5f)));
  const int x1 = std::min(bufW, static_cast<int>(std::ceil(cx + outer + 1.5f)));
  const int y1 = std::min(bufH, static_cast<int>(std::ceil(cy + outer + 1.5f)));
  for (int y = y0; y < y1; ++y) {
    const float dy = (static_cast<float>(y) + 0.5f) - cy;
    for (int x = x0; x < x1; ++x) {
      const float dx = (static_cast<float>(x) + 0.5f) - cx;
      const float d = std::fabs(std::sqrt(dx * dx + dy * dy) - radius) - halfThick;
      const float cov = std::clamp(0.5f - d, 0.0f, 1.0f);
      if (cov > 0.0f) {
        const BYTE a = static_cast<BYTE>(std::lround(cov * col.a));
        BlendPixelPremul(bits, bufW, bufH, x, y, col.r, col.g, col.b, a);
      }
    }
  }
}

void FillAaSegment(uint32_t *bits, int bufW, int bufH, float x0f, float y0f,
                   float x1f, float y1f, float rad, RgbaColor col) {
  if (!bits || col.a == 0 || rad <= 0.0f)
    return;
  const float minX = std::min(x0f, x1f) - rad - 1.5f;
  const float maxX = std::max(x0f, x1f) + rad + 1.5f;
  const float minY = std::min(y0f, y1f) - rad - 1.5f;
  const float maxY = std::max(y0f, y1f) + rad + 1.5f;
  const int ix0 = std::max(0, static_cast<int>(std::floor(minX)));
  const int iy0 = std::max(0, static_cast<int>(std::floor(minY)));
  const int ix1 = std::min(bufW, static_cast<int>(std::ceil(maxX)));
  const int iy1 = std::min(bufH, static_cast<int>(std::ceil(maxY)));
  const float vx = x1f - x0f;
  const float vy = y1f - y0f;
  const float len2 = vx * vx + vy * vy;
  for (int y = iy0; y < iy1; ++y) {
    const float py = (static_cast<float>(y) + 0.5f) - y0f;
    for (int x = ix0; x < ix1; ++x) {
      const float px = (static_cast<float>(x) + 0.5f) - x0f;
      const float t = (len2 > 1e-4f) ? std::clamp((px * vx + py * vy) / len2, 0.0f, 1.0f) : 0.0f;
      const float dx = px - vx * t;
      const float dy = py - vy * t;
      const float d = std::sqrt(dx * dx + dy * dy) - rad;
      const float cov = std::clamp(0.5f - d, 0.0f, 1.0f);
      if (cov > 0.0f) {
        const BYTE a = static_cast<BYTE>(std::lround(cov * col.a));
        BlendPixelPremul(bits, bufW, bufH, x, y, col.r, col.g, col.b, a);
      }
    }
  }
}

void DrawFloatingHudText(IDWriteFactory *factory, DibTextRenderer &renderer,
                         IDWriteTextFormat *fmt, const std::wstring &text,
                         float x, float y, float w, float h, float sc,
                         RgbaColor fgColor, bool heroShadow) {
  if (!factory || !fmt || text.empty() || w <= 0.0f || h <= 0.0f)
    return;

  IDWriteTextLayout *layout = nullptr;
  if (FAILED(factory->CreateTextLayout(
          text.c_str(), static_cast<UINT32>(text.size()), fmt, w, h,
          &layout)) ||
      !layout) {
    return;
  }

  auto drawAt = [&](float ox, float oy, RgbaColor col) {
    renderer.SetPass(col, static_cast<int>(std::floor(ox)),
                     static_cast<int>(std::floor(oy)),
                     static_cast<int>(std::ceil(ox + w)),
                     static_cast<int>(std::ceil(oy + h)));
    layout->Draw(nullptr, &renderer, ox, oy);
  };

  // Multi-tap soft optical shadow keeps borderless white text crisp over BOTH
  // bright silver/white wallpapers and dark scenes without any background box.
  const float aNorm = static_cast<float>(fgColor.a) / 255.0f;
  const float sx = (heroShadow ? 1.05f : 0.75f) * sc;
  const float syUp = (heroShadow ? -0.45f : -0.30f) * sc;
  const float syMid = (heroShadow ? 1.10f : 0.75f) * sc;
  const float syDrop = (heroShadow ? 2.15f : 1.35f) * sc;

  const BYTE aHalo =
      static_cast<BYTE>(std::lround((heroShadow ? 0.22f : 0.20f) * aNorm * 255.0f));
  const BYTE aDrop =
      static_cast<BYTE>(std::lround((heroShadow ? 0.48f : 0.44f) * aNorm * 255.0f));

  const RgbaColor haloCol{5, 8, 13, aHalo};
  drawAt(x - sx, y + syMid, haloCol);
  drawAt(x + sx, y + syMid, haloCol);
  drawAt(x, y + syUp, haloCol);
  drawAt(x, y + syDrop, RgbaColor{3, 5, 10, aDrop});

  if (heroShadow) {
    const float syFar = 3.2f * sc;
    const BYTE aFar = static_cast<BYTE>(std::lround(0.20f * aNorm * 255.0f));
    drawAt(x, y + syFar, RgbaColor{0, 0, 0, aFar});
  }

  drawAt(x, y, fgColor);
  layout->Release();
}

} // namespace

float DesktopPodsManager::GetWidgetScale() const {
  return GetDpiScale() * (static_cast<float>(m_widgetScalePercent) / 100.0f);
}

int DesktopPodsManager::WS(int px) const {
  return std::max(1, static_cast<int>(std::lround(static_cast<float>(px) *
                                                  GetWidgetScale())));
}

int DesktopPodsManager::HitTestMusicButton(int x, int y) const {
  if (!IsMusicWidgetModel(m_widgetModel))
    return -1;
  int cx = 0, cy = 0, W = 0, H = 0;
  GetClockRect(cx, cy, W, H);
  const float wsc = GetWidgetScale();
  const float midX = static_cast<float>(W) * 0.5f;
  const float btnY = static_cast<float>(H) - 24.0f * wsc;
  const float spacing = 48.0f * wsc;
  const float hitR = 19.0f * wsc;
  const float xs[3] = {midX - spacing, midX, midX + spacing};
  for (int i = 0; i < 3; ++i) {
    float dx = static_cast<float>(x) - xs[i];
    float dy = static_cast<float>(y) - btnY;
    if (dx * dx + dy * dy <= hitR * hitR) {
      return i;
    }
  }
  return -1;
}

void DesktopPodsManager::GetClockRect(int &outX, int &outY, int &outW,
                                      int &outH) const {
  int fullW = 0, fullH = 0, cellW = 0, cellH = 0, gridLeft = 0, catTop = 0,
      catH = 0, gridTop = 0;
  GetPodMetrics(fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop);

  switch (m_widgetModel) {
  case WidgetModel::HeroClock:
    outW = (m_widgetAnchor == WidgetAnchor::DockedPod && m_widgetScalePercent == 100)
               ? std::max(fullW, WS(280))
               : WS(364);
    outH = WS(148);
    break;
  case WidgetModel::AnalogClock:
    outW = WS(272);
    outH = WS(136);
    break;
  case WidgetModel::SystemMonitor:
    outW = WS(272);
    outH = WS(146);
    break;
  case WidgetModel::CompactStrip:
    outW = WS(272);
    outH = WS(64);
    break;
  case WidgetModel::JapaneseModern:
    outW = WS(336);
    outH = WS(144);
    break;
  case WidgetModel::JapaneseVertical:
    outW = WS(124);
    outH = WS(296);
    break;
  case WidgetModel::MusicPlayer:
    outW = WS(336);
    outH = WS(150);
    break;
  case WidgetModel::ClockMusic:
    outW = WS(340);
    outH = WS(204);
    break;
  case WidgetModel::FlipClock:
    outW = WS(296);
    outH = WS(146);
    break;
  case WidgetModel::AudioVisualizer:
    outW = WS(396);
    outH = WS(114);
    break;
  case WidgetModel::WeeklyCalendar:
    outW = WS(336);
    outH = WS(122);
    break;
  case WidgetModel::HudTelemetry:
  default:
    outW = WS(272);
    outH = WS(136);
    break;
  }

  RECT work = GetActiveWorkArea();
  const int workW = std::max(1, static_cast<int>(work.right - work.left));
  const int workH = std::max(1, static_cast<int>(work.bottom - work.top));
  outW = std::min(outW, std::max(80, workW - S(16)));
  outH = std::min(outH, std::max(48, workH - S(16)));
  const int minClkX = static_cast<int>(work.left) + S(6);
  const int maxClkX = std::max(minClkX, static_cast<int>(work.right) - outW - S(6));
  const int minClkY = static_cast<int>(work.top) + S(4);
  const int maxClkY = std::max(minClkY, static_cast<int>(work.bottom) - outH - S(4));

  switch (m_widgetAnchor) {
  case WidgetAnchor::Center:
    outX = std::clamp(static_cast<int>(work.left) + (workW - outW) / 2, minClkX, maxClkX);
    outY = std::clamp(static_cast<int>(work.top) + (workH - outH) / 2, minClkY, maxClkY);
    return;
  case WidgetAnchor::TopCenter:
    outX = std::clamp(static_cast<int>(work.left) + (workW - outW) / 2, minClkX, maxClkX);
    outY = std::clamp(static_cast<int>(work.top) + S(26), minClkY, maxClkY);
    return;
  case WidgetAnchor::TopLeft:
    outX = std::clamp(static_cast<int>(work.left) + S(24), minClkX, maxClkX);
    outY = std::clamp(static_cast<int>(work.top) + S(22), minClkY, maxClkY);
    return;
  case WidgetAnchor::TopRight:
    outX = std::clamp(static_cast<int>(work.right) - outW - S(24), minClkX, maxClkX);
    outY = std::clamp(static_cast<int>(work.top) + S(22), minClkY, maxClkY);
    return;
  case WidgetAnchor::BottomLeft:
    outX = std::clamp(static_cast<int>(work.left) + S(24), minClkX, maxClkX);
    outY = std::clamp(static_cast<int>(work.bottom) - outH - S(20), minClkY, maxClkY);
    return;
  case WidgetAnchor::BottomRight:
    outX = std::clamp(static_cast<int>(work.right) - outW - S(24), minClkX, maxClkX);
    outY = std::clamp(static_cast<int>(work.bottom) - outH - S(20), minClkY, maxClkY);
    return;
  case WidgetAnchor::Free:
    if (m_clockX < 0 || m_clockY < 0) {
      outX = std::clamp(static_cast<int>(work.left) + (workW - outW) / 2, minClkX, maxClkX);
      outY = std::clamp(static_cast<int>(work.top) + S(28), minClkY, maxClkY);
    } else {
      outX = std::clamp(m_clockX, minClkX, maxClkX);
      outY = std::clamp(m_clockY, minClkY, maxClkY);
    }
    return;
  case WidgetAnchor::DockedPod:
  default:
    break;
  }

  if (m_groups.empty()) {
    outX = std::clamp(static_cast<int>(work.right) - outW - S(16), minClkX, maxClkX);
    outY = std::clamp(static_cast<int>(work.top) + S(24), minClkY, maxClkY);
    return;
  }

  int podX = 0, podY = 0, podW = 0, podH = 0;
  GetCurrentPodRect(0, podX, podY, podW, podH);

  int minPodX = static_cast<int>(work.left) + S(8);
  int maxPodX = std::max(minPodX, static_cast<int>(work.right) - fullW - S(8));
  int baseX = std::clamp(m_groups[0].x < 0 ? podX : m_groups[0].x, minPodX, maxPodX);
  int alignedX = baseX + (fullW - outW) / 2;

  const int gap = S(10);
  int desiredY = podY - outH - gap;
  if (desiredY < static_cast<int>(work.top) + S(6)) {
    desiredY = podY + podH + gap;
  }

  outX = std::clamp(alignedX, minClkX, maxClkX);
  outY = std::clamp(desiredY, minClkY, maxClkY);
}

void DesktopPodsManager::CreateClockWindow() {
  if (!m_enabled || !m_showClock || m_groups.empty())
    return;
  if (m_clockHwnd && IsWindow(m_clockHwnd)) {
    UpdateClockInteractivity();
    PositionClockWindow();
    return;
  }

  int cx = 0, cy = 0, cw = 0, ch = 0;
  GetClockRect(cx, cy, cw, ch);

  const DWORD exStyle =
      WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE |
      ((!m_clockDetached && m_positionLocked) ? WS_EX_TRANSPARENT : 0);
  m_clockHwnd = CreateWindowExW(exStyle, kClockClassName, L"ZeroWall_Clock",
                                WS_POPUP | WS_CLIPSIBLINGS, cx, cy, cw, ch,
                                nullptr, nullptr, m_hInstance, this);

  if (m_clockHwnd) {
    AttachClockToDesktop();
    UpdateClockInteractivity();
    SyncAudioVisualizerState();
    SampleSystemStats(true);
  }
}

void DesktopPodsManager::DestroyClockWindow() {
  m_spectrum.SetActive(false);
  m_media.SetMonitoringEnabled(false);
  m_wasSpectrumActive = false;
  if (m_clockHwnd) {
    if (IsWindow(m_clockHwnd)) {
      KillTimer(m_clockHwnd, kTimerClockTick);
      DestroyWindow(m_clockHwnd);
    }
    m_clockHwnd = nullptr;
  }
  ReleaseClockBackBuffer();
  m_clockLastYear = -1;
  m_clockLastMonth = -1;
  m_clockLastDay = -1;
  m_clockLastHour = -1;
  m_clockLastMinute = -1;
  m_clockLastSecond = -1;
}

void DesktopPodsManager::AttachClockToDesktop() {
  if (!m_clockHwnd || !IsWindow(m_clockHwnd))
    return;

  m_defViewParent = FindDesktopDefView();
  if (m_defViewParent && IsWindow(m_defViewParent)) {
    LONG_PTR style = GetWindowLongPtrW(m_clockHwnd, GWL_STYLE);
    style = (style & ~WS_POPUP) | WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS;
    SetWindowLongPtrW(m_clockHwnd, GWL_STYLE, style);
    SetParent(m_clockHwnd, m_defViewParent);
    SetWindowPos(m_clockHwnd, HWND_TOP, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED |
                     SWP_SHOWWINDOW);
  }
  PositionClockWindow();
}

void DesktopPodsManager::PositionClockWindow() {
  if (!m_clockHwnd || !IsWindow(m_clockHwnd) || m_groups.empty())
    return;

  int cx = 0, cy = 0, cw = 0, ch = 0;
  GetClockRect(cx, cy, cw, ch);

  POINT pt{cx, cy};
  if (m_defViewParent && IsWindow(m_defViewParent) &&
      GetParent(m_clockHwnd) == m_defViewParent) {
    MapWindowPoints(nullptr, m_defViewParent, &pt, 1);
    SetWindowPos(m_clockHwnd, HWND_TOP, pt.x, pt.y, cw, ch,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOREDRAW);
  } else {
    SetWindowPos(m_clockHwnd, HWND_BOTTOM, pt.x, pt.y, cw, ch,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOREDRAW);
  }
}

bool DesktopPodsManager::EnsureClockBackBuffer(int w, int h) {
  if (w <= 0 || h <= 0)
    return false;
  if (m_clockBackDc && m_clockBackDib && m_clockBackBits &&
      m_clockBackW == w && m_clockBackH == h) {
    return true;
  }
  ReleaseClockBackBuffer();

  HDC screenDc = GetDC(nullptr);
  m_clockBackDc = CreateCompatibleDC(screenDc);
  if (!m_clockBackDc) {
    ReleaseDC(nullptr, screenDc);
    return false;
  }

  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bi.bmiHeader.biWidth = w;
  bi.bmiHeader.biHeight = -h;
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;

  m_clockBackDib = CreateDIBSection(screenDc, &bi, DIB_RGB_COLORS,
                                    &m_clockBackBits, nullptr, 0);
  ReleaseDC(nullptr, screenDc);
  if (!m_clockBackDib || !m_clockBackBits) {
    ReleaseClockBackBuffer();
    return false;
  }
  m_clockBackOldBmp = SelectObject(m_clockBackDc, m_clockBackDib);
  m_clockBackW = w;
  m_clockBackH = h;
  return true;
}

void DesktopPodsManager::ReleaseClockBackBuffer() {
  if (m_clockBackDc) {
    if (m_clockBackOldBmp) {
      SelectObject(m_clockBackDc, m_clockBackOldBmp);
      m_clockBackOldBmp = nullptr;
    }
    DeleteDC(m_clockBackDc);
    m_clockBackDc = nullptr;
  }
  if (m_clockBackDib) {
    DeleteObject(m_clockBackDib);
    m_clockBackDib = nullptr;
  }
  m_clockBackBits = nullptr;
  m_clockBackW = 0;
  m_clockBackH = 0;
}

void DesktopPodsManager::SampleSystemStats(bool force) {
  const ULONGLONG now = GetTickCount64();
  if (!force && m_lastStatsSampleTick != 0 &&
      (now - m_lastStatsSampleTick) < 2000ULL) {
    return;
  }
  m_lastStatsSampleTick = now;

  // 1. CPU % via ultra-lightweight kernel GetSystemTimes delta (~2 us, zero PDH)
  FILETIME idleFt{}, kernelFt{}, userFt{};
  if (GetSystemTimes(&idleFt, &kernelFt, &userFt)) {
    const uint64_t idle = FileTimeToU64(idleFt);
    const uint64_t kernel = FileTimeToU64(kernelFt);
    const uint64_t user = FileTimeToU64(userFt);
    if (m_hasCpuPrev) {
      const uint64_t dIdle = idle - m_prevIdleTime;
      const uint64_t dKernel = kernel - m_prevKernelTime;
      const uint64_t dUser = user - m_prevUserTime;
      const uint64_t total = dKernel + dUser;
      if (total > 0) {
        const uint64_t busy = (total > dIdle) ? (total - dIdle) : 0ULL;
        const int pct = static_cast<int>((busy * 100ULL + total / 2ULL) / total);
        m_cpuPercent = std::clamp(pct, 0, 100);
      }
    }
    m_prevIdleTime = idle;
    m_prevKernelTime = kernel;
    m_prevUserTime = user;
    m_hasCpuPrev = true;
  }

  // 2. RAM % & GB via single kernel call GlobalMemoryStatusEx (~1 us)
  MEMORYSTATUSEX ms{};
  ms.dwLength = sizeof(ms);
  if (GlobalMemoryStatusEx(&ms)) {
    m_ramPercent = std::clamp(static_cast<int>(ms.dwMemoryLoad), 0, 100);
    constexpr double kGb = 1024.0 * 1024.0 * 1024.0;
    m_ramTotalGb = static_cast<float>(static_cast<double>(ms.ullTotalPhys) / kGb);
    m_ramUsedGb = static_cast<float>(
        static_cast<double>(ms.ullTotalPhys - ms.ullAvailPhys) / kGb);
  }

  // 3. Battery % (laptop) or -1 (desktop -> shows uptime instead)
  SYSTEM_POWER_STATUS sps{};
  if (GetSystemPowerStatus(&sps) && (sps.BatteryFlag & 128) == 0 &&
      sps.BatteryLifePercent <= 100) {
    m_batteryPercent = static_cast<int>(sps.BatteryLifePercent);
    m_batteryCharging = (sps.ACLineStatus == 1);
  } else {
    m_batteryPercent = -1;
    m_batteryCharging = false;
  }
}

void DesktopPodsManager::ScheduleNextClockTick() {
  if (!m_clockHwnd || !IsWindow(m_clockHwnd) || !m_enabled || !m_showClock ||
      !m_desktopVisible || m_groups.empty()) {
    return;
  }
  if (IsAudioWidgetModel(m_widgetModel) &&
      (m_spectrum.HasVisualActivity() || m_wasSpectrumActive ||
       m_mediaSnap.isPlaying)) {
    // Silky ~30 FPS live instrument spectrum bars while music is audible!
    SetTimer(m_clockHwnd, kTimerClockTick, 33, nullptr);
    return;
  }
  SYSTEMTIME st{};
  GetLocalTime(&st);
  // Align one-shot timer tightly to the next wall-clock second boundary
  // -> exactly 1 wakeup/sec when desktop is visible, 0 wakeups when hidden!
  UINT delayMs = static_cast<UINT>(
      std::clamp(1025 - static_cast<int>(st.wMilliseconds), 80, 1050));
  SetTimer(m_clockHwnd, kTimerClockTick, delayMs, nullptr);
}

void DesktopPodsManager::UpdateClock(bool forceRender) {
  if (!m_enabled || !m_showClock || m_groups.empty() || !m_clockHwnd ||
      !IsWindow(m_clockHwnd)) {
    return;
  }
  if (!forceRender && !m_desktopVisible)
    return;

  SYSTEMTIME st{};
  GetLocalTime(&st);

  const bool timeChanged =
      (st.wSecond != m_clockLastSecond || st.wMinute != m_clockLastMinute ||
       st.wHour != m_clockLastHour || st.wDay != m_clockLastDay ||
       st.wMonth != m_clockLastMonth || st.wYear != m_clockLastYear);

  bool mediaChanged = false;
  bool spectrumNeedsFrame = false;
  if (IsAudioWidgetModel(m_widgetModel)) {
    MediaSnapshot prevSnap = m_mediaSnap;
    m_media.Refresh(m_mediaSnap, forceRender);
    mediaChanged = (m_mediaSnap.hasSession != prevSnap.hasSession ||
                    m_mediaSnap.isPlaying != prevSnap.isPlaying ||
                    m_mediaSnap.title != prevSnap.title ||
                    m_mediaSnap.artist != prevSnap.artist ||
                    m_mediaSnap.positionSec != prevSnap.positionSec);
    const bool specActive = m_spectrum.HasVisualActivity();
    if (specActive || m_wasSpectrumActive) {
      spectrumNeedsFrame = true;
    }
    m_wasSpectrumActive = specActive;
  }

  if (!forceRender && !timeChanged && !mediaChanged && !spectrumNeedsFrame)
    return;

  if (timeChanged || forceRender) {
    m_clockLastYear = st.wYear;
    m_clockLastMonth = st.wMonth;
    m_clockLastDay = st.wDay;
    m_clockLastHour = st.wHour;
    m_clockLastMinute = st.wMinute;
    m_clockLastSecond = st.wSecond;
    SampleSystemStats(forceRender);
  }

  RenderClock();
}

void DesktopPodsManager::RenderClock() {
  if (!m_clockHwnd || !IsWindow(m_clockHwnd) || !m_enabled || !m_showClock ||
      m_groups.empty()) {
    return;
  }

  EnsureFonts();
  const float sc = GetWidgetScale();
  int cx = 0, cy = 0, W = 0, H = 0;
  GetClockRect(cx, cy, W, H);
  if (W <= 0 || H <= 0)
    return;
  if (!EnsureClockBackBuffer(W, H))
    return;

  // 100% transparent canvas — NO background box!
  std::memset(m_clockBackBits, 0,
              static_cast<size_t>(W) * static_cast<size_t>(H) * 4);

  SYSTEMTIME st{};
  GetLocalTime(&st);

  const bool softClock = (m_style == PodStyle::FrostedGhost);
  const float padX = 8.0f * sc;
  const float secFrac =
      std::clamp(static_cast<float>(st.wSecond) / 59.0f, 0.0f, 1.0f);
  const bool hasBattery = (m_batteryPercent >= 0);
  const float thirdFrac = [&]() -> float {
    if (hasBattery) {
      return std::clamp(static_cast<float>(m_batteryPercent) / 100.0f, 0.0f,
                        1.0f);
    }
    const ULONGLONG upMin = GetTickCount64() / 60000ULL;
    return std::clamp(static_cast<float>(upMin % 720ULL) / 720.0f, 0.06f, 1.0f);
  }();

  auto *pxBits = static_cast<uint32_t *>(m_clockBackBits);

  // Shared Move Grip (⋮⋮) + hover/drag corner brackets across ALL Widget models
  const bool showClockGrip =
      (!m_positionLocked && (m_clockDetached || m_clockHovered || m_draggingClock)) ||
      m_draggingClock;
  if (showClockGrip) {
    const bool hot = m_clockHovered || m_draggingClock;
    const bool rightGrip = (m_widgetModel == WidgetModel::HeroClock ||
                            m_widgetModel == WidgetModel::JapaneseVertical);
    const float cxMid = rightGrip ? (static_cast<float>(W) - 18.0f * sc)
                                  : (static_cast<float>(W) * 0.5f);
    const float gy =
        (m_widgetModel == WidgetModel::CompactStrip) ? (8.0f * sc) : (10.0f * sc);
    const float sp = 4.5f * sc;
    const float dotR = (hot ? 1.25f : 1.05f) * sc;
    const BYTE dotA = hot ? 250 : 140;
    for (int r = 0; r < 2; ++r) {
      for (int c = 0; c < 3; ++c) {
        float dx = cxMid + (static_cast<float>(c) - 1.0f) * sp;
        float dy = gy + (static_cast<float>(r) - 0.5f) * sp;
        FillAaCircle(pxBits, W, H, dx, dy + 1.0f * sc, dotR,
                     RgbaColor{0, 0, 0, 135});
        FillAaCircle(pxBits, W, H, dx, dy, dotR,
                     RgbaColor{255, 255, 255, dotA});
      }
    }
    if (hot) {
      const float bM = 2.0f * sc;
      const float bL = std::min(11.0f * sc, static_cast<float>(H) * 0.25f);
      const float bT = 1.4f * sc;
      const BYTE bA = m_draggingClock ? 235 : 135;
      const RgbaColor bSh{0, 0, 0, 120};
      const RgbaColor bFg{255, 255, 255, bA};
      auto drawCorner = [&](float x0, float y0, float w0, float h0) {
        FillAaRoundedRect(pxBits, W, H, x0, y0 + 0.9f * sc, w0, h0, 0.4f * sc, bSh);
        FillAaRoundedRect(pxBits, W, H, x0, y0, w0, h0, 0.4f * sc, bFg);
      };
      const float wf = static_cast<float>(W);
      const float hf = static_cast<float>(H);
      drawCorner(bM, bM, bL, bT);
      drawCorner(bM, bM, bT, bL);
      drawCorner(wf - bM - bL, bM, bL, bT);
      drawCorner(wf - bM - bT, bM, bT, bL);
      drawCorner(bM, hf - bM - bT, bL, bT);
      drawCorner(bM, hf - bM - bL, bT, bL);
      drawCorner(wf - bM - bL, hf - bM - bT, bL, bT);
      drawCorner(wf - bM - bT, hf - bM - bL, bT, bL);
    }
  }

  // Common formatted time / date / telemetry strings (zero middot clutter!)
  wchar_t hhBuf[8]{}, mmBuf[8]{}, hmBuf[16]{}, secBuf[8]{}, hmsBuf[20]{};
  swprintf_s(hhBuf, L"%02u", static_cast<unsigned>(st.wHour));
  swprintf_s(mmBuf, L"%02u", static_cast<unsigned>(st.wMinute));
  swprintf_s(hmBuf, L"%02u:%02u", static_cast<unsigned>(st.wHour),
             static_cast<unsigned>(st.wMinute));
  swprintf_s(secBuf, L"%02u", static_cast<unsigned>(st.wSecond));
  swprintf_s(hmsBuf, L"%02u:%02u:%02u", static_cast<unsigned>(st.wHour),
             static_cast<unsigned>(st.wMinute),
             static_cast<unsigned>(st.wSecond));

  wchar_t dateBuf[32]{}, fullDateBuf[40]{}, jpDateBuf[40]{};
  swprintf_s(dateBuf, L"%u %s %u", static_cast<unsigned>(st.wDay),
             GetIndoMonthShort(st.wMonth), static_cast<unsigned>(st.wYear));
  swprintf_s(fullDateBuf, L"%u %s %u", static_cast<unsigned>(st.wDay),
             GetIndoMonthFull(st.wMonth), static_cast<unsigned>(st.wYear));
  swprintf_s(jpDateBuf, L"%u年 %u月 %u日", static_cast<unsigned>(st.wYear),
             static_cast<unsigned>(st.wMonth), static_cast<unsigned>(st.wDay));

  wchar_t cpuBuf[16]{}, ramBuf[16]{};
  swprintf_s(cpuBuf, L"%d%%", m_cpuPercent);
  swprintf_s(ramBuf, L"%d%%", m_ramPercent);
  wchar_t thirdLbl[12]{}, thirdVal[24]{};
  if (hasBattery) {
    wcscpy_s(thirdLbl, L"BAT");
    if (m_batteryCharging) {
      swprintf_s(thirdVal, L"+%d%%", m_batteryPercent);
    } else {
      swprintf_s(thirdVal, L"%d%%", m_batteryPercent);
    }
  } else {
    wcscpy_s(thirdLbl, L"UP");
    const ULONGLONG totalMin = GetTickCount64() / 60000ULL;
    const ULONGLONG hrs = totalMin / 60ULL;
    const ULONGLONG mins = totalMin % 60ULL;
    if (hrs > 0) {
      swprintf_s(thirdVal, L"%lluj %02llum",
                 static_cast<unsigned long long>(hrs),
                 static_cast<unsigned long long>(mins));
    } else {
      swprintf_s(thirdVal, L"%llum", static_cast<unsigned long long>(mins));
    }
  }

  const std::wstring dayStr = GetIndoDayName(st.wDayOfWeek);
  const std::wstring dateStr = dateBuf;
  const std::wstring fullDateStr = fullDateBuf;
  const std::wstring jpDayStr = GetJpDayKanji(st.wDayOfWeek);
  const std::wstring jpDateStr = jpDateBuf;
  const std::wstring jpPeriodStr = GetJpDayPeriod(st.wHour);
  const std::wstring hmStr = hmBuf;
  const std::wstring secStr = secBuf;
  const std::wstring hmsStr = hmsBuf;
  const std::wstring periodStr = GetIndoDayPeriod(st.wHour);

  const RgbaColor whiteFull{255, 255, 255, 252};
  const RgbaColor whiteSoft{242, 247, 255, 224};
  const RgbaColor whiteDim{230, 240, 252, 200};
  const RgbaColor jpCrimson{218, 62, 72, 235};
  const RgbaColor barFills[3] = {
      (m_cpuPercent >= 85) ? RgbaColor{255, 190, 96, 250}
                           : RgbaColor{255, 255, 255, 246},
      (m_ramPercent >= 85) ? RgbaColor{255, 190, 96, 250}
                           : RgbaColor{255, 255, 255, 246},
      (hasBattery && !m_batteryCharging && m_batteryPercent <= 20)
          ? RgbaColor{255, 128, 118, 252}
          : (hasBattery && m_batteryCharging ? RgbaColor{178, 255, 210, 250}
                                             : RgbaColor{255, 255, 255, 246}),
  };
  const RgbaColor valColors[3] = {
      (m_cpuPercent >= 85) ? RgbaColor{255, 199, 107, 252} : whiteFull,
      (m_ramPercent >= 85) ? RgbaColor{255, 199, 107, 252} : whiteFull,
      (hasBattery && !m_batteryCharging && m_batteryPercent <= 20)
          ? RgbaColor{255, 140, 128, 252}
          : (hasBattery && m_batteryCharging ? RgbaColor{191, 255, 217, 252}
                                             : whiteFull),
  };

  auto drawMusicTransport = [&](float centerY) {
    const float midX = static_cast<float>(W) * 0.5f;
    const float spacing = 48.0f * sc;
    const float xs[3] = {midX - spacing, midX, midX + spacing};

    for (int i = 0; i < 3; ++i) {
      const bool hov = (m_musicHoverBtn == i);
      const float bx = xs[i];
      const float ringR = (i == 1 ? 15.5f : 12.5f) * sc;
      if (hov) {
        FillAaCircle(pxBits, W, H, bx, centerY, ringR,
                     RgbaColor{255, 255, 255, 42});
      }
      if (i == 1) {
        FillAaRing(pxBits, W, H, bx, centerY + 0.9f * sc, ringR, 1.0f * sc,
                   RgbaColor{0, 0, 0, 125});
        FillAaRing(pxBits, W, H, bx, centerY, ringR, 0.95f * sc,
                   RgbaColor{255, 255, 255, hov ? static_cast<BYTE>(255) : static_cast<BYTE>(195)});
      }
      const RgbaColor sh{0, 0, 0, 135};
      const RgbaColor fg{255, 255, 255, hov ? static_cast<BYTE>(255) : static_cast<BYTE>(232)};

      if (i == 0) {
        const float bw = 2.0f * sc, bh = 10.5f * sc;
        FillAaRoundedRect(pxBits, W, H, bx - 6.0f * sc, centerY - bh * 0.5f + 0.9f * sc, bw, bh, 0.6f * sc, sh);
        FillAaRoundedRect(pxBits, W, H, bx - 6.0f * sc, centerY - bh * 0.5f, bw, bh, 0.6f * sc, fg);
        FillAaTriangle(pxBits, W, H, bx - 3.2f * sc, centerY + 0.9f * sc,
                       bx + 5.8f * sc, centerY - 5.4f * sc + 0.9f * sc,
                       bx + 5.8f * sc, centerY + 5.4f * sc + 0.9f * sc, sh);
        FillAaTriangle(pxBits, W, H, bx - 3.2f * sc, centerY,
                       bx + 5.8f * sc, centerY - 5.4f * sc,
                       bx + 5.8f * sc, centerY + 5.4f * sc, fg);
      } else if (i == 1) {
        if (m_mediaSnap.isPlaying) {
          const float bw = 3.0f * sc, bh = 12.0f * sc, gap = 2.6f * sc;
          FillAaRoundedRect(pxBits, W, H, bx - gap - bw, centerY - bh * 0.5f + 0.9f * sc, bw, bh, 0.8f * sc, sh);
          FillAaRoundedRect(pxBits, W, H, bx + gap, centerY - bh * 0.5f + 0.9f * sc, bw, bh, 0.8f * sc, sh);
          FillAaRoundedRect(pxBits, W, H, bx - gap - bw, centerY - bh * 0.5f, bw, bh, 0.8f * sc, fg);
          FillAaRoundedRect(pxBits, W, H, bx + gap, centerY - bh * 0.5f, bw, bh, 0.8f * sc, fg);
        } else {
          FillAaTriangle(pxBits, W, H, bx - 4.2f * sc, centerY - 6.6f * sc + 0.9f * sc,
                         bx - 4.2f * sc, centerY + 6.6f * sc + 0.9f * sc,
                         bx + 6.8f * sc, centerY + 0.9f * sc, sh);
          FillAaTriangle(pxBits, W, H, bx - 4.2f * sc, centerY - 6.6f * sc,
                         bx - 4.2f * sc, centerY + 6.6f * sc,
                         bx + 6.8f * sc, centerY, fg);
        }
      } else {
        const float bw = 2.0f * sc, bh = 10.5f * sc;
        FillAaTriangle(pxBits, W, H, bx - 5.8f * sc, centerY - 5.4f * sc + 0.9f * sc,
                       bx - 5.8f * sc, centerY + 5.4f * sc + 0.9f * sc,
                       bx + 3.2f * sc, centerY + 0.9f * sc, sh);
        FillAaTriangle(pxBits, W, H, bx - 5.8f * sc, centerY - 5.4f * sc,
                       bx - 5.8f * sc, centerY + 5.4f * sc,
                       bx + 3.2f * sc, centerY, fg);
        FillAaRoundedRect(pxBits, W, H, bx + 4.0f * sc, centerY - bh * 0.5f + 0.9f * sc, bw, bh, 0.6f * sc, sh);
        FillAaRoundedRect(pxBits, W, H, bx + 4.0f * sc, centerY - bh * 0.5f, bw, bh, 0.6f * sc, fg);
      }
    }
  };

  // Live WASAPI FFT spectrum bar drawer (mirrored or rising rounded micro-bars!)
  auto drawAudioWaveform = [&](float x0, float yCenter, float width,
                               float maxHalfH, int barCount, bool mirrored) {
    std::array<float, AudioSpectrum::kBandCount> bands{};
    m_spectrum.CopyBands(bands);

    const float step = width / static_cast<float>(barCount);
    const float barW = std::max(1.8f * sc, step * 0.56f);
    const float rad = barW * 0.5f;

    for (int i = 0; i < barCount; ++i) {
      // Sample symmetrically or across full 36-band spectrum
      const int srcIdx = std::clamp(
          (i * AudioSpectrum::kBandCount) / std::max(1, barCount), 0,
          AudioSpectrum::kBandCount - 1);
      // Light 3-tap spatial smoothing so adjacent instrument bars flow like a living wave
      float v = bands[srcIdx];
      if (srcIdx > 0 && srcIdx + 1 < AudioSpectrum::kBandCount) {
        v = bands[srcIdx - 1] * 0.22f + v * 0.56f + bands[srcIdx + 1] * 0.22f;
      }
      const float bx = x0 + static_cast<float>(i) * step + (step - barW) * 0.5f;
      const float minH = 2.0f * sc;
      const float amp = std::max(minH, v * maxHalfH);
      const BYTE a = static_cast<BYTE>(
          std::clamp(static_cast<int>(std::lround(115.0f + 140.0f * v)), 115, 255));
      const RgbaColor sh{0, 0, 0, static_cast<BYTE>(a / 2)};
      const RgbaColor fg{255, 255, 255, a};

      if (mirrored) {
        const float totalH = amp * 2.0f;
        const float by = yCenter - amp;
        FillAaRoundedRect(pxBits, W, H, bx, by + 0.9f * sc, barW, totalH, rad, sh);
        FillAaRoundedRect(pxBits, W, H, bx, by, barW, totalH, rad, fg);
      } else {
        const float by = yCenter - amp;
        FillAaRoundedRect(pxBits, W, H, bx, by + 0.9f * sc, barW, amp, rad, sh);
        FillAaRoundedRect(pxBits, W, H, bx, by, barW, amp, rad, fg);
      }
    }
  };

  const bool textReady = EnsureTextEngine() && m_dwFactory && m_dwClockTimeFmt &&
                         m_dwClockSecFmt && m_dwClockMetaFmt &&
                         m_dwClockStatLblFmt && m_dwClockStatValFmt &&
                         m_dwHeroTimeFmt && m_dwHeroDateFmt &&
                         m_dwCompactTimeFmt && m_dwMondDayFmt &&
                         m_dwJpMetaFmt && m_dwJpTimeFmt && m_dwJpVertFmt &&
                         m_dwMusicTitleFmt && m_dwMusicArtistFmt &&
                         m_dwFlipDigitFmt && m_dwCalDayFmt && m_dwCalNumFmt;

  if (m_widgetModel == WidgetModel::HeroClock) {
    // ── MODEL 1: MOND EDITORIAL (Airy Wide-Tracked Typography, Zero Dots!) ──
    const float lineW = std::min(static_cast<float>(W) - 64.0f * sc, 150.0f * sc);
    const float lineX = (static_cast<float>(W) - lineW) * 0.5f;
    const float lineY = 114.0f * sc;
    FillAaRoundedRect(pxBits, W, H, lineX, lineY + 1.0f * sc, lineW, 1.8f * sc,
                      0.5f * sc, RgbaColor{0, 0, 0, 110});
    FillAaRoundedRect(pxBits, W, H, lineX, lineY, lineW, 1.15f * sc, 0.4f * sc,
                      RgbaColor{255, 255, 255, 92});
    const float fillW = std::max(2.0f * sc, lineW * secFrac);
    FillAaHGradientRect(pxBits, W, H, lineX, lineY - 0.2f * sc, fillW, 1.6f * sc,
                        RgbaColor{230, 240, 255, 175},
                        RgbaColor{255, 255, 255, 255});

    if (textReady) {
      DibTextRenderer renderer(m_dwFactory, m_clockBackBits, W, H,
                               m_dwAlphaScratch);
      std::wstring wideDay = MakeWideTracked(dayStr);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwMondDayFmt, wideDay,
                          padX, 6.0f * sc, static_cast<float>(W) - padX * 2.0f,
                          24.0f * sc, sc, whiteSoft, false);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwHeroTimeFmt, hmStr,
                          padX, 24.0f * sc, static_cast<float>(W) - padX * 2.0f,
                          86.0f * sc, sc, whiteFull, true);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwHeroDateFmt, fullDateStr,
                          padX, 121.0f * sc,
                          static_cast<float>(W) - padX * 2.0f, 18.0f * sc, sc,
                          whiteDim, false);
    }
  } else if (m_widgetModel == WidgetModel::JapaneseModern) {
    // ── MODEL 5: JAM JEPANG MODERN (Tokyo Editorial + Yu Gothic + Crimson Hanko) ──
    const float railW = std::max(40.0f * sc, static_cast<float>(W) - padX * 2.0f);
    const float stampSz = 18.0f * sc;
    const float stampY = 6.0f * sc;
    FillAaRoundedRect(pxBits, W, H, padX, stampY + 1.0f * sc, stampSz, stampSz,
                      3.2f * sc, RgbaColor{0, 0, 0, 120});
    FillAaRoundedRect(pxBits, W, H, padX, stampY, stampSz, stampSz,
                      3.2f * sc, jpCrimson);

    const float railY = 124.0f * sc;
    FillAaRoundedRect(pxBits, W, H, padX, railY + 1.0f * sc, railW, 1.8f * sc,
                      0.5f * sc, RgbaColor{0, 0, 0, 110});
    FillAaRoundedRect(pxBits, W, H, padX, railY, railW, 1.15f * sc, 0.4f * sc,
                      RgbaColor{255, 255, 255, 78});
    const float fillW = std::max(2.0f * sc, railW * secFrac);
    FillAaHGradientRect(pxBits, W, H, padX, railY - 0.25f * sc, fillW, 1.7f * sc,
                        jpCrimson, whiteFull);

    if (textReady) {
      DibTextRenderer renderer(m_dwFactory, m_clockBackBits, W, H,
                               m_dwAlphaScratch);
      m_dwJpMetaFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwJpMetaFmt, L"時",
                          padX, stampY - 0.5f * sc, stampSz, stampSz, sc,
                          whiteFull, false);

      m_dwJpMetaFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwJpMetaFmt, jpDayStr,
                          padX + stampSz + 8.0f * sc, stampY, 100.0f * sc,
                          stampSz, sc, whiteFull, false);

      m_dwJpMetaFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwJpMetaFmt, jpDateStr,
                          static_cast<float>(W) * 0.42f, stampY,
                          static_cast<float>(W) * 0.58f - padX, stampSz, sc,
                          whiteSoft, false);
      m_dwJpMetaFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);

      float hmW = 156.0f * sc;
      IDWriteTextLayout *hmLayout = nullptr;
      if (SUCCEEDED(m_dwFactory->CreateTextLayout(
              hmStr.c_str(), static_cast<UINT32>(hmStr.size()), m_dwClockTimeFmt,
              static_cast<float>(W), 76.0f * sc, &hmLayout)) &&
          hmLayout) {
        DWRITE_TEXT_METRICS tm{};
        if (SUCCEEDED(hmLayout->GetMetrics(&tm)))
          hmW = tm.width;
        hmLayout->Release();
      }
      const float sideW = 46.0f * sc;
      const float totalW = hmW + 8.0f * sc + sideW;
      const float startX = std::max(padX, (static_cast<float>(W) - totalW) * 0.5f);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwClockTimeFmt, hmStr,
                          startX, 34.0f * sc, hmW + 10.0f * sc, 72.0f * sc, sc,
                          whiteFull, true);
      const float sideX = startX + hmW + 8.0f * sc;
      DrawFloatingHudText(m_dwFactory, renderer, m_dwClockSecFmt, secStr,
                          sideX, 45.0f * sc, sideW, 24.0f * sc, sc, whiteSoft,
                          false);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwJpMetaFmt, jpPeriodStr,
                          sideX, 74.0f * sc, sideW, 18.0f * sc, sc, whiteDim,
                          false);
    }
  } else if (m_widgetModel == WidgetModel::JapaneseVertical) {
    // ── MODEL 6: JAM JEPANG VERTIKAL (Tategaki Anime Pillar, Zero Colons!) ──
    const float midX = static_cast<float>(W) * 0.5f;
    const float barW = 30.0f * sc;
    const float barY = 148.0f * sc;
    FillAaRoundedRect(pxBits, W, H, midX - barW * 0.5f, barY + 1.0f * sc,
                      barW, 2.2f * sc, 0.8f * sc, RgbaColor{0, 0, 0, 120});
    FillAaRoundedRect(pxBits, W, H, midX - barW * 0.5f, barY, barW, 2.0f * sc,
                      0.8f * sc, jpCrimson);

    const float vLineX = midX + 20.0f * sc;
    FillAaRoundedRect(pxBits, W, H, vLineX, 166.0f * sc, 1.1f * sc, 72.0f * sc,
                      0.4f * sc, RgbaColor{255, 255, 255, 72});

    if (textReady) {
      DibTextRenderer renderer(m_dwFactory, m_clockBackBits, W, H,
                               m_dwAlphaScratch);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwJpTimeFmt, hhBuf,
                          padX, 14.0f * sc, static_cast<float>(W) - padX * 2.0f,
                          64.0f * sc, sc, whiteFull, true);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwJpTimeFmt, mmBuf,
                          padX, 74.0f * sc, static_cast<float>(W) - padX * 2.0f,
                          64.0f * sc, sc, whiteSoft, true);

      for (size_t i = 0; i < jpDayStr.size() && i < 3; ++i) {
        std::wstring ch(1, jpDayStr[i]);
        DrawFloatingHudText(m_dwFactory, renderer, m_dwJpVertFmt, ch,
                            midX - 24.0f * sc,
                            164.0f * sc + static_cast<float>(i) * 24.0f * sc,
                            36.0f * sc, 24.0f * sc, sc, whiteFull, false);
      }

      for (size_t i = 0; i < jpPeriodStr.size() && i < 2; ++i) {
        std::wstring ch(1, jpPeriodStr[i]);
        m_dwJpMetaFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        DrawFloatingHudText(m_dwFactory, renderer, m_dwJpMetaFmt, ch,
                            vLineX + 4.0f * sc,
                            174.0f * sc + static_cast<float>(i) * 18.0f * sc,
                            22.0f * sc, 18.0f * sc, sc, whiteDim, false);
      }
      m_dwJpMetaFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);

      wchar_t mdBuf[20]{};
      swprintf_s(mdBuf, L"%02u / %02u", static_cast<unsigned>(st.wMonth),
                 static_cast<unsigned>(st.wDay));
      DrawFloatingHudText(m_dwFactory, renderer, m_dwHeroDateFmt, mdBuf,
                          padX, 256.0f * sc, static_cast<float>(W) - padX * 2.0f,
                          20.0f * sc, sc, whiteDim, false);
    }
  } else if (m_widgetModel == WidgetModel::MusicPlayer) {
    // ── MODEL 7: PEMUTAR MUSIK (Live Instrument Waveform + Clean NO MUSIC + Controls) ──
    const float railW = std::max(40.0f * sc, static_cast<float>(W) - padX * 2.0f);
    FillAaRoundedRect(pxBits, W, H, padX, 7.0f * sc, 2.2f * sc, 11.0f * sc,
                      0.8f * sc, m_mediaSnap.isPlaying ? RgbaColor{178, 255, 210, 245} : whiteSoft);

    // Live real-time WASAPI audio waveform (26 smooth mirrored bars!)
    drawAudioWaveform(padX, 86.0f * sc, railW, 13.0f * sc, 26, true);

    // Track progress hairline
    const float progY = 106.0f * sc;
    const float progFrac = (m_mediaSnap.hasSession && m_mediaSnap.durationSec > 0)
                               ? std::clamp(static_cast<float>(m_mediaSnap.positionSec) /
                                                static_cast<float>(m_mediaSnap.durationSec),
                                            0.0f, 1.0f)
                               : 0.0f;
    FillAaRoundedRect(pxBits, W, H, padX, progY + 1.0f * sc, railW, 1.8f * sc,
                      0.5f * sc, RgbaColor{0, 0, 0, 115});
    FillAaRoundedRect(pxBits, W, H, padX, progY, railW, 1.3f * sc, 0.5f * sc,
                      RgbaColor{255, 255, 255, 76});
    if (progFrac > 0.002f) {
      FillAaHGradientRect(pxBits, W, H, padX, progY - 0.25f * sc,
                          std::max(2.0f * sc, railW * progFrac), 1.8f * sc,
                          RgbaColor{225, 238, 255, 190}, whiteFull);
    }

    drawMusicTransport(static_cast<float>(H) - 22.0f * sc);

    if (textReady) {
      DibTextRenderer renderer(m_dwFactory, m_clockBackBits, W, H,
                               m_dwAlphaScratch);
      std::wstring srcLabel =
          (m_mediaSnap.hasSession && !m_mediaSnap.sourceApp.empty())
              ? m_mediaSnap.sourceApp
              : L"MUSIC";
      for (wchar_t &c : srcLabel)
        c = static_cast<wchar_t>(towupper(c));

      m_dwClockMetaFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwClockMetaFmt, srcLabel,
                          padX + 8.0f * sc, 4.0f * sc, 130.0f * sc, 17.0f * sc,
                          sc, whiteSoft, false);

      std::wstring timeInfo;
      if (m_mediaSnap.hasSession && m_mediaSnap.durationSec > 0) {
        timeInfo = FormatSecMmSs(m_mediaSnap.positionSec) + L" / " +
                   FormatSecMmSs(m_mediaSnap.durationSec);
      } else {
        timeInfo = hmStr;
      }
      m_dwClockMetaFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwClockMetaFmt, timeInfo,
                          static_cast<float>(W) * 0.45f, 4.0f * sc,
                          static_cast<float>(W) * 0.55f - padX, 17.0f * sc, sc,
                          whiteDim, false);
      m_dwClockMetaFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);

      const bool hasTrack = m_mediaSnap.hasSession && !m_mediaSnap.title.empty();
      std::wstring titleStr = hasTrack ? m_mediaSnap.title : L"NO MUSIC";
      DrawFloatingHudText(m_dwFactory, renderer, m_dwMusicTitleFmt, titleStr,
                          padX, hasTrack ? 25.0f * sc : 33.0f * sc, railW,
                          24.0f * sc, sc, whiteFull, true);
      if (hasTrack && !m_mediaSnap.artist.empty()) {
        DrawFloatingHudText(m_dwFactory, renderer, m_dwMusicArtistFmt,
                            m_mediaSnap.artist, padX, 47.0f * sc, railW,
                            19.0f * sc, sc, whiteDim, false);
      }
    }
  } else if (m_widgetModel == WidgetModel::ClockMusic) {
    // ── MODEL 8: JAM + MUSIK (Clock + Live Instrument Waveform + Controls) ──
    const float railW = std::max(40.0f * sc, static_cast<float>(W) - padX * 2.0f);
    const float divY = 62.0f * sc;
    FillAaRoundedRect(pxBits, W, H, padX, divY + 0.9f * sc, railW, 1.6f * sc,
                      0.4f * sc, RgbaColor{0, 0, 0, 110});
    FillAaRoundedRect(pxBits, W, H, padX, divY, railW, 1.1f * sc, 0.4f * sc,
                      RgbaColor{255, 255, 255, 86});

    // Live audio spectrum wave between title and controls
    drawAudioWaveform(padX, 137.0f * sc, railW, 12.0f * sc, 28, true);

    const float progY = 156.0f * sc;
    const float progFrac = (m_mediaSnap.hasSession && m_mediaSnap.durationSec > 0)
                               ? std::clamp(static_cast<float>(m_mediaSnap.positionSec) /
                                                static_cast<float>(m_mediaSnap.durationSec),
                                            0.0f, 1.0f)
                               : secFrac;
    FillAaRoundedRect(pxBits, W, H, padX, progY + 1.0f * sc, railW, 1.8f * sc,
                      0.5f * sc, RgbaColor{0, 0, 0, 110});
    FillAaRoundedRect(pxBits, W, H, padX, progY, railW, 1.25f * sc, 0.4f * sc,
                      RgbaColor{255, 255, 255, 74});
    FillAaHGradientRect(pxBits, W, H, padX, progY - 0.25f * sc,
                        std::max(2.0f * sc, railW * progFrac), 1.75f * sc,
                        RgbaColor{225, 238, 255, 190}, whiteFull);

    drawMusicTransport(static_cast<float>(H) - 22.0f * sc);

    if (textReady) {
      DibTextRenderer renderer(m_dwFactory, m_clockBackBits, W, H,
                               m_dwAlphaScratch);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwCompactTimeFmt, hmStr,
                          padX, 15.0f * sc, 108.0f * sc, 36.0f * sc, sc,
                          whiteFull, true);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwClockMetaFmt, secStr,
                          padX + 86.0f * sc, 26.0f * sc, 30.0f * sc, 18.0f * sc,
                          sc, whiteSoft, false);

      m_dwClockMetaFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwClockMetaFmt, dayStr,
                          static_cast<float>(W) * 0.42f, 16.0f * sc,
                          static_cast<float>(W) * 0.58f - padX, 17.0f * sc, sc,
                          whiteFull, false);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwClockMetaFmt, dateStr,
                          static_cast<float>(W) * 0.42f, 34.0f * sc,
                          static_cast<float>(W) * 0.58f - padX, 17.0f * sc, sc,
                          whiteDim, false);
      m_dwClockMetaFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);

      const bool hasTrack = m_mediaSnap.hasSession && !m_mediaSnap.title.empty();
      std::wstring titleStr = hasTrack ? m_mediaSnap.title : L"NO MUSIC";
      DrawFloatingHudText(m_dwFactory, renderer, m_dwMusicTitleFmt, titleStr,
                          padX, hasTrack ? 72.0f * sc : 82.0f * sc, railW,
                          24.0f * sc, sc, whiteFull, true);
      if (hasTrack && !m_mediaSnap.artist.empty()) {
        DrawFloatingHudText(m_dwFactory, renderer, m_dwMusicArtistFmt,
                            m_mediaSnap.artist, padX, 95.0f * sc, railW,
                            19.0f * sc, sc, whiteDim, false);
      }
    }
  } else if (m_widgetModel == WidgetModel::FlipClock) {
    // ── MODEL 9: JAM FLIP (Minimalist Mechanical Split-Flap Cards) ──
    const float cardGap = 12.0f * sc;
    const float cardW = (static_cast<float>(W) - padX * 2.0f - cardGap) * 0.5f;
    const float cardH = 104.0f * sc;
    const float cardY = 10.0f * sc;
    const float cardR = 12.0f * sc;
    const float xs[2] = {padX, padX + cardW + cardGap};
    const wchar_t *parts[2] = {hhBuf, mmBuf};

    for (int i = 0; i < 2; ++i) {
      // Soft dark-translucent card + subtle upper bevel + mechanical split crease
      FillAaRoundedRect(pxBits, W, H, xs[i], cardY + 2.0f * sc, cardW, cardH,
                        cardR, RgbaColor{0, 0, 0, 110});
      FillAaRoundedRect(pxBits, W, H, xs[i], cardY, cardW, cardH, cardR,
                        RgbaColor{14, 17, 24, 185});
      // Subtle top half highlight
      FillAaRoundedRect(pxBits, W, H, xs[i] + 1.0f * sc, cardY + 1.0f * sc,
                        cardW - 2.0f * sc, cardH * 0.5f - 1.5f * sc,
                        cardR - 1.0f * sc, RgbaColor{255, 255, 255, 16});
      // Subtle top gloss accent confined cleanly inside the rounded corners
      FillAaRoundedRect(pxBits, W, H, xs[i] + cardR, cardY + 0.6f * sc,
                        cardW - cardR * 2.0f, 1.0f * sc, 0.5f * sc,
                        RgbaColor{255, 255, 255, 58});
      // Side hinge pins
      const float midY = cardY + cardH * 0.5f;
      FillAaRoundedRect(pxBits, W, H, xs[i] + 2.5f * sc, midY - 4.0f * sc,
                        2.5f * sc, 8.0f * sc, 0.8f * sc, RgbaColor{255, 255, 255, 72});
      FillAaRoundedRect(pxBits, W, H, xs[i] + cardW - 5.0f * sc, midY - 4.0f * sc,
                        2.5f * sc, 8.0f * sc, 0.8f * sc, RgbaColor{255, 255, 255, 72});
    }

    if (textReady) {
      DibTextRenderer renderer(m_dwFactory, m_clockBackBits, W, H,
                               m_dwAlphaScratch);
      for (int i = 0; i < 2; ++i) {
        DrawFloatingHudText(m_dwFactory, renderer, m_dwFlipDigitFmt, parts[i],
                            xs[i], cardY - 2.0f * sc, cardW, cardH,
                            sc, whiteFull, true);
      }
      // Mechanical center split line drawn OVER digits for authentic split-flap look!
      for (int i = 0; i < 2; ++i) {
        const float midY = cardY + cardH * 0.5f;
        FillAaRoundedRect(pxBits, W, H, xs[i], midY - 1.1f * sc, cardW,
                          2.2f * sc, 0.2f * sc, RgbaColor{6, 8, 12, 235});
        FillAaRoundedRect(pxBits, W, H, xs[i] + 4.0f * sc, midY + 1.1f * sc,
                          cardW - 8.0f * sc, 0.8f * sc, 0.2f * sc,
                          RgbaColor{255, 255, 255, 28});
      }

      std::wstring footStr = dayStr + L"   " + dateStr;
      DrawFloatingHudText(m_dwFactory, renderer, m_dwHeroDateFmt, footStr,
                          padX, cardY + cardH + 9.0f * sc,
                          static_cast<float>(W) - padX * 2.0f, 18.0f * sc, sc,
                          whiteSoft, false);
    }
  } else if (m_widgetModel == WidgetModel::AudioVisualizer) {
    // ── MODEL 10: VISUALIZER AUDIO (Full-Width 36-Band Live Mirrored Spectrum) ──
    const float railW = std::max(40.0f * sc, static_cast<float>(W) - padX * 2.0f);
    const float waveY = 48.0f * sc;
    // Whisper-thin horizon guide line
    FillAaRoundedRect(pxBits, W, H, padX, waveY - 0.5f * sc, railW, 1.0f * sc,
                      0.3f * sc, RgbaColor{255, 255, 255, 42});
    // 36-band live mirrored studio spectrum!
    drawAudioWaveform(padX, waveY, railW, 33.0f * sc, 36, true);

    if (textReady) {
      DibTextRenderer renderer(m_dwFactory, m_clockBackBits, W, H,
                               m_dwAlphaScratch);
      std::wstring line;
      if (m_mediaSnap.hasSession && !m_mediaSnap.title.empty()) {
        line = m_mediaSnap.title;
        if (!m_mediaSnap.artist.empty()) {
          line += L"  —  " + m_mediaSnap.artist;
        }
      } else {
        line = L"NO MUSIC";
      }
      DrawFloatingHudText(m_dwFactory, renderer, m_dwHeroDateFmt, line,
                          padX, 88.0f * sc, railW, 20.0f * sc, sc, whiteSoft,
                          false);
    }
  } else if (m_widgetModel == WidgetModel::WeeklyCalendar) {
    // ── MODEL 11: KALENDER MINGGUAN (Modern 7-Day Minimal Strip + Clock) ──
    const float railW = std::max(40.0f * sc, static_cast<float>(W) - padX * 2.0f);
    FillAaRoundedRect(pxBits, W, H, padX, 49.0f * sc, railW, 1.1f * sc,
                      0.4f * sc, RgbaColor{255, 255, 255, 84});

    // Compute exact Monday..Sunday dates for current week using FILETIME arithmetic
    FILETIME ftNow{};
    SystemTimeToFileTime(&st, &ftNow);
    ULARGE_INTEGER uiNow{};
    uiNow.LowPart = ftNow.dwLowDateTime;
    uiNow.HighPart = ftNow.dwHighDateTime;
    const int monBasedToday = (st.wDayOfWeek == 0) ? 6 : (static_cast<int>(st.wDayOfWeek) - 1);
    constexpr ULONGLONG kTicksPerDay = 864000000000ULL;
    const ULONGLONG monTicks = uiNow.QuadPart - static_cast<ULONGLONG>(monBasedToday) * kTicksPerDay;

    const float colW = railW / 7.0f;
    static const wchar_t *kDayShort[7] = {L"SEN", L"SEL", L"RAB", L"KAM",
                                          L"JUM", L"SAB", L"MIN"};

    // Highlight today's pill cleanly
    const float todayX = padX + static_cast<float>(monBasedToday) * colW + 4.0f * sc;
    const float todayW = colW - 8.0f * sc;
    FillAaRoundedRect(pxBits, W, H, todayX, 57.0f * sc + 1.0f * sc, todayW,
                      54.0f * sc, 9.0f * sc, RgbaColor{0, 0, 0, 110});
    FillAaRoundedRect(pxBits, W, H, todayX, 57.0f * sc, todayW, 54.0f * sc,
                      9.0f * sc, RgbaColor{255, 255, 255, 42});
    FillAaRoundedRect(pxBits, W, H, todayX + 6.0f * sc, 106.5f * sc,
                      todayW - 12.0f * sc, 2.0f * sc, 0.8f * sc, whiteFull);

    if (textReady) {
      DibTextRenderer renderer(m_dwFactory, m_clockBackBits, W, H,
                               m_dwAlphaScratch);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwCompactTimeFmt, hmStr,
                          padX, 10.0f * sc, 110.0f * sc, 34.0f * sc, sc,
                          whiteFull, true);

      wchar_t monthYear[32]{};
      swprintf_s(monthYear, L"%s %u", GetIndoMonthFull(st.wMonth),
                 static_cast<unsigned>(st.wYear));
      m_dwClockMetaFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwClockMetaFmt, monthYear,
                          static_cast<float>(W) * 0.40f, 18.0f * sc,
                          static_cast<float>(W) * 0.60f - padX, 18.0f * sc, sc,
                          whiteSoft, false);
      m_dwClockMetaFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);

      for (int d = 0; d < 7; ++d) {
        ULARGE_INTEGER uiDay{};
        uiDay.QuadPart = monTicks + static_cast<ULONGLONG>(d) * kTicksPerDay;
        FILETIME ftDay{uiDay.LowPart, uiDay.HighPart};
        SYSTEMTIME stDay{};
        FileTimeToSystemTime(&ftDay, &stDay);

        wchar_t numBuf[8]{};
        swprintf_s(numBuf, L"%u", static_cast<unsigned>(stDay.wDay));
        const bool isToday = (d == monBasedToday);
        const float cxCol = padX + static_cast<float>(d) * colW;
        DrawFloatingHudText(m_dwFactory, renderer, m_dwCalDayFmt, kDayShort[d],
                            cxCol, 61.0f * sc, colW, 15.0f * sc, sc,
                            isToday ? whiteFull : whiteDim, false);
        DrawFloatingHudText(m_dwFactory, renderer, m_dwCalNumFmt, numBuf,
                            cxCol, 78.0f * sc, colW, 24.0f * sc, sc,
                            isToday ? whiteFull : whiteSoft, isToday);
      }
    }
  } else if (m_widgetModel == WidgetModel::AnalogClock) {
    // ── MODEL 2: JAM ANALOG PRESISI (Pure SDF Dial + Clean Side Readout) ──
    constexpr float kPi = 3.14159265f;
    const float dialCx = 66.0f * sc;
    const float dialCy = 70.0f * sc;
    const float dialR = 50.0f * sc;

    FillAaRing(pxBits, W, H, dialCx, dialCy + 1.2f * sc, dialR, 1.4f * sc,
               RgbaColor{0, 0, 0, 125});
    FillAaRing(pxBits, W, H, dialCx, dialCy, dialR, 1.05f * sc,
               RgbaColor{255, 255, 255, 195});
    FillAaRing(pxBits, W, H, dialCx, dialCy, dialR - 3.6f * sc, 0.45f * sc,
               RgbaColor{255, 255, 255, 58});

    for (int i = 0; i < 12; ++i) {
      const float ang = (static_cast<float>(i) * 30.0f - 90.0f) * (kPi / 180.0f);
      const float ca = std::cos(ang);
      const float sa = std::sin(ang);
      const bool cardinal = (i % 3 == 0);
      const float rOut = dialR - 3.8f * sc;
      const float rIn = dialR - (cardinal ? 10.5f : 7.4f) * sc;
      const float rad = (cardinal ? 1.15f : 0.72f) * sc;
      FillAaSegment(pxBits, W, H, dialCx + ca * rIn, dialCy + sa * rIn + 0.9f * sc,
                    dialCx + ca * rOut, dialCy + sa * rOut + 0.9f * sc, rad,
                    RgbaColor{0, 0, 0, 120});
      FillAaSegment(pxBits, W, H, dialCx + ca * rIn, dialCy + sa * rIn,
                    dialCx + ca * rOut, dialCy + sa * rOut, rad,
                    RgbaColor{255, 255, 255, cardinal ? static_cast<BYTE>(248) : static_cast<BYTE>(175)});
    }

    const float hrFrac = static_cast<float>(st.wHour % 12) +
                         static_cast<float>(st.wMinute) / 60.0f;
    const float minFrac = static_cast<float>(st.wMinute) +
                          static_cast<float>(st.wSecond) / 60.0f;
    const float hrAng = (hrFrac * 30.0f - 90.0f) * (kPi / 180.0f);
    const float minAng = (minFrac * 6.0f - 90.0f) * (kPi / 180.0f);
    const float secAng = (static_cast<float>(st.wSecond) * 6.0f - 90.0f) * (kPi / 180.0f);

    const float hrLen = dialR * 0.50f;
    const float minLen = dialR * 0.74f;
    const float secLen = dialR * 0.80f;
    const float secTail = dialR * 0.20f;

    FillAaSegment(pxBits, W, H, dialCx, dialCy + 1.3f * sc,
                  dialCx + std::cos(hrAng) * hrLen,
                  dialCy + std::sin(hrAng) * hrLen + 1.3f * sc, 1.9f * sc,
                  RgbaColor{0, 0, 0, 130});
    FillAaSegment(pxBits, W, H, dialCx, dialCy + 1.2f * sc,
                  dialCx + std::cos(minAng) * minLen,
                  dialCy + std::sin(minAng) * minLen + 1.2f * sc, 1.35f * sc,
                  RgbaColor{0, 0, 0, 125});
    FillAaSegment(pxBits, W, H, dialCx, dialCy,
                  dialCx + std::cos(hrAng) * hrLen,
                  dialCy + std::sin(hrAng) * hrLen, 1.75f * sc, whiteFull);
    FillAaSegment(pxBits, W, H, dialCx, dialCy,
                  dialCx + std::cos(minAng) * minLen,
                  dialCy + std::sin(minAng) * minLen, 1.20f * sc, whiteFull);
    FillAaSegment(pxBits, W, H,
                  dialCx - std::cos(secAng) * secTail,
                  dialCy - std::sin(secAng) * secTail,
                  dialCx + std::cos(secAng) * secLen,
                  dialCy + std::sin(secAng) * secLen, 0.72f * sc,
                  RgbaColor{210, 232, 255, 245});
    FillAaCircle(pxBits, W, H, dialCx, dialCy + 0.8f * sc, 3.2f * sc,
                 RgbaColor{0, 0, 0, 130});
    FillAaCircle(pxBits, W, H, dialCx, dialCy, 2.8f * sc, whiteFull);

    const float rx = 132.0f * sc;
    const float rw = std::max(40.0f * sc, static_cast<float>(W) - rx - padX);
    FillAaRoundedRect(pxBits, W, H, rx, 86.0f * sc, rw, 1.2f * sc, 0.4f * sc,
                      RgbaColor{255, 255, 255, 95});

    if (textReady) {
      DibTextRenderer renderer(m_dwFactory, m_clockBackBits, W, H,
                               m_dwAlphaScratch);
      m_dwClockMetaFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwClockMetaFmt, dayStr,
                          rx, 20.0f * sc, rw, 16.0f * sc, sc, whiteFull, false);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwClockStatLblFmt, dateStr,
                          rx, 35.0f * sc, rw, 15.0f * sc, sc, whiteDim, false);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwCompactTimeFmt, hmStr,
                          rx, 50.0f * sc, rw * 0.76f, 32.0f * sc, sc, whiteFull,
                          true);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwClockMetaFmt, secStr,
                          rx + rw * 0.74f, 59.0f * sc, rw * 0.26f, 16.0f * sc,
                          sc, whiteSoft, false);

      DrawFloatingHudText(m_dwFactory, renderer, m_dwClockStatLblFmt, L"CPU",
                          rx, 92.0f * sc, rw * 0.45f, 15.0f * sc, sc, whiteDim,
                          false);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwClockStatValFmt, cpuBuf,
                          rx + rw * 0.40f, 92.0f * sc, rw * 0.60f, 15.0f * sc,
                          sc, valColors[0], false);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwClockStatLblFmt, L"RAM",
                          rx, 108.0f * sc, rw * 0.45f, 15.0f * sc, sc, whiteDim,
                          false);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwClockStatValFmt, ramBuf,
                          rx + rw * 0.40f, 108.0f * sc, rw * 0.60f, 15.0f * sc,
                          sc, valColors[1], false);
    }
  } else if (m_widgetModel == WidgetModel::SystemMonitor) {
    // ── MODEL 3: MONITOR SISTEM (Clean Vertical Accent Bar, Zero Dot Bullets!) ──
    const float railW = std::max(40.0f * sc, static_cast<float>(W) - padX * 2.0f);
    FillAaRoundedRect(pxBits, W, H, padX, 7.5f * sc, 2.0f * sc, 11.0f * sc,
                      0.6f * sc, whiteFull);
    FillAaRoundedRect(pxBits, W, H, padX, 27.0f * sc, railW, 1.2f * sc,
                      0.4f * sc, RgbaColor{255, 255, 255, 90});

    const float fracs[3] = {
        std::clamp(static_cast<float>(m_cpuPercent) / 100.0f, 0.0f, 1.0f),
        std::clamp(static_cast<float>(m_ramPercent) / 100.0f, 0.0f, 1.0f),
        thirdFrac,
    };
    const float rowYs[3] = {35.0f * sc, 72.0f * sc, 109.0f * sc};
    const float barH = 4.2f * sc;
    const float br = softClock ? (barH * 0.5f) : (1.1f * sc);

    for (int i = 0; i < 3; ++i) {
      const float by = rowYs[i] + 19.0f * sc;
      FillAaRoundedRect(pxBits, W, H, padX, by + 1.1f * sc, railW, barH, br,
                        RgbaColor{0, 0, 0, 125});
      FillAaRoundedRect(pxBits, W, H, padX, by, railW, barH, br,
                        RgbaColor{255, 255, 255, 72});
      const float fw = std::max(barH, railW * fracs[i]);
      FillAaRoundedRect(pxBits, W, H, padX, by, fw, barH, br, barFills[i]);
    }

    if (textReady) {
      DibTextRenderer renderer(m_dwFactory, m_clockBackBits, W, H,
                               m_dwAlphaScratch);
      m_dwClockMetaFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwClockMetaFmt, L"SISTEM",
                          padX + 8.0f * sc, 4.0f * sc, 100.0f * sc, 18.0f * sc,
                          sc, whiteFull, false);
      m_dwClockMetaFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwClockMetaFmt, hmsStr,
                          static_cast<float>(W) * 0.45f, 4.0f * sc,
                          static_cast<float>(W) * 0.55f - padX, 18.0f * sc, sc,
                          whiteSoft, false);
      m_dwClockMetaFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);

      wchar_t ramDetail[40]{};
      if (m_ramTotalGb > 0.1f) {
        swprintf_s(ramDetail, L"%.1f / %.0f GB  (%d%%)", m_ramUsedGb,
                   m_ramTotalGb, m_ramPercent);
      } else {
        wcscpy_s(ramDetail, ramBuf);
      }

      const wchar_t *mLabels[3] = {L"CPU", L"MEMORI",
                                   hasBattery ? L"BATERAI" : L"UPTIME"};
      const wchar_t *mVals[3] = {cpuBuf, ramDetail, thirdVal};
      for (int i = 0; i < 3; ++i) {
        DrawFloatingHudText(m_dwFactory, renderer, m_dwClockMetaFmt, mLabels[i],
                            padX, rowYs[i], 90.0f * sc, 17.0f * sc, sc,
                            whiteDim, false);
        DrawFloatingHudText(m_dwFactory, renderer, m_dwClockStatValFmt,
                            mVals[i], padX + 64.0f * sc, rowYs[i],
                            railW - 64.0f * sc, 17.0f * sc, sc, valColors[i],
                            false);
      }
    }
  } else if (m_widgetModel == WidgetModel::CompactStrip) {
    // ── MODEL 4: RINGKAS (Ultra-Slim Floating Strip, Zero Middots!) ──
    const float railW = std::max(40.0f * sc, static_cast<float>(W) - padX * 2.0f);
    const float railY = 53.0f * sc;
    FillAaRoundedRect(pxBits, W, H, padX, railY + 1.0f * sc, railW, 2.0f * sc,
                      0.6f * sc, RgbaColor{0, 0, 0, 110});
    FillAaRoundedRect(pxBits, W, H, padX, railY, railW, 1.3f * sc, 0.5f * sc,
                      RgbaColor{255, 255, 255, 88});
    const float fillW = std::max(2.0f * sc, railW * secFrac);
    FillAaHGradientRect(pxBits, W, H, padX, railY - 0.3f * sc, fillW, 1.9f * sc,
                        RgbaColor{228, 238, 252, 185},
                        RgbaColor{255, 255, 255, 255});

    if (textReady) {
      DibTextRenderer renderer(m_dwFactory, m_clockBackBits, W, H,
                               m_dwAlphaScratch);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwCompactTimeFmt, hmStr,
                          padX, 14.0f * sc, 96.0f * sc, 34.0f * sc, sc,
                          whiteFull, true);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwClockMetaFmt, secStr,
                          padX + 83.0f * sc, 24.0f * sc, 28.0f * sc, 18.0f * sc,
                          sc, whiteSoft, false);

      wchar_t shortDate[36]{};
      swprintf_s(shortDate, L"%s  %u %s", GetIndoDayName(st.wDayOfWeek),
                 static_cast<unsigned>(st.wDay), GetIndoMonthShort(st.wMonth));
      wchar_t inlineStats[48]{};
      swprintf_s(inlineStats, L"CPU %d%%   RAM %d%%", m_cpuPercent,
                 m_ramPercent);

      m_dwClockMetaFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwClockMetaFmt, shortDate,
                          static_cast<float>(W) * 0.40f, 15.0f * sc,
                          static_cast<float>(W) * 0.60f - padX, 16.0f * sc, sc,
                          whiteFull, false);
      m_dwClockMetaFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);

      DrawFloatingHudText(m_dwFactory, renderer, m_dwClockStatValFmt,
                          inlineStats, static_cast<float>(W) * 0.40f,
                          32.0f * sc, static_cast<float>(W) * 0.60f - padX,
                          16.0f * sc, sc, whiteDim, false);
    }
  } else {
    // ── MODEL 0: HUD TELEMETRI (Clean Architectural Bar, Zero Dot Bullets!) ──
    const float railW = std::max(40.0f * sc, static_cast<float>(W) - padX * 2.0f);
    const float railY = 86.0f * sc;
    const float colGap = 14.0f * sc;
    const float colW = (railW - colGap * 2.0f) / 3.0f;
    const float barY = 117.0f * sc;
    const float barH = 2.6f * sc;

    FillAaRoundedRect(pxBits, W, H, padX, 6.5f * sc, 2.0f * sc, 11.0f * sc,
                      0.6f * sc, whiteFull);

    {
      FillAaRoundedRect(pxBits, W, H, padX, railY + 1.0f * sc, railW, 2.2f * sc,
                        0.6f * sc, RgbaColor{0, 0, 0, 108});
      FillAaRoundedRect(pxBits, W, H, padX, railY, railW, 1.35f * sc, 0.5f * sc,
                        RgbaColor{255, 255, 255, 92});

      const float fillW = std::max(2.0f * sc, railW * secFrac);
      FillAaHGradientRect(pxBits, W, H, padX, railY - 0.35f * sc, fillW,
                          2.0f * sc, RgbaColor{228, 238, 252, 180},
                          RgbaColor{255, 255, 255, 255});

      if (!softClock) {
        const float th = 3.2f * sc;
        const float tw = 1.25f * sc;
        FillAaRoundedRect(pxBits, W, H, padX - tw * 0.5f,
                          railY - th + 1.0f * sc, tw, th * 2.0f, 0.3f * sc,
                          RgbaColor{0, 0, 0, 115});
        FillAaRoundedRect(pxBits, W, H, padX + railW - tw * 0.5f,
                          railY - th + 1.0f * sc, tw, th * 2.0f, 0.3f * sc,
                          RgbaColor{0, 0, 0, 115});
        FillAaRoundedRect(pxBits, W, H, padX - tw * 0.5f, railY - th, tw,
                          th * 2.0f, 0.3f * sc, RgbaColor{255, 255, 255, 215});
        FillAaRoundedRect(pxBits, W, H, padX + railW - tw * 0.5f, railY - th,
                          tw, th * 2.0f, 0.3f * sc,
                          RgbaColor{255, 255, 255, 215});
      }
    }

    const float fracs[3] = {
        std::clamp(static_cast<float>(m_cpuPercent) / 100.0f, 0.0f, 1.0f),
        std::clamp(static_cast<float>(m_ramPercent) / 100.0f, 0.0f, 1.0f),
        thirdFrac,
    };
    for (int i = 0; i < 3; ++i) {
      const float bx = padX + static_cast<float>(i) * (colW + colGap);
      const float br = softClock ? (barH * 0.5f) : (0.8f * sc);
      FillAaRoundedRect(pxBits, W, H, bx, barY + 1.1f * sc, colW, barH, br,
                        RgbaColor{0, 0, 0, 120});
      FillAaRoundedRect(pxBits, W, H, bx, barY, colW, barH, br,
                        RgbaColor{255, 255, 255, 78});
      const float fw = std::max(barH, colW * fracs[i]);
      FillAaRoundedRect(pxBits, W, H, bx, barY, fw, barH, br, barFills[i]);
    }

    if (textReady) {
      float hmW = 148.0f * sc;
      IDWriteTextLayout *hmLayout = nullptr;
      if (SUCCEEDED(m_dwFactory->CreateTextLayout(
              hmStr.c_str(), static_cast<UINT32>(hmStr.size()), m_dwClockTimeFmt,
              static_cast<float>(W), 76.0f * sc, &hmLayout)) &&
          hmLayout) {
        DWRITE_TEXT_METRICS tm{};
        if (SUCCEEDED(hmLayout->GetMetrics(&tm))) {
          hmW = tm.width;
        }
        hmLayout->Release();
      }
      const float sideColW = 42.0f * sc;
      const float sideGap = 6.0f * sc;
      const float totalClockW = hmW + sideGap + sideColW;
      const float clockStartX =
          std::max(padX, (static_cast<float>(W) - totalClockW) * 0.5f);

      DibTextRenderer renderer(m_dwFactory, m_clockBackBits, W, H,
                               m_dwAlphaScratch);

      m_dwClockMetaFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwClockMetaFmt, dayStr,
                          padX + 8.0f * sc, 3.0f * sc, 110.0f * sc, 18.0f * sc,
                          sc, whiteFull, false);

      m_dwClockMetaFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
      DrawFloatingHudText(m_dwFactory, renderer, m_dwClockMetaFmt, dateStr,
                          static_cast<float>(W) * 0.42f, 3.0f * sc,
                          static_cast<float>(W) * 0.58f - padX, 18.0f * sc, sc,
                          whiteSoft, false);
      m_dwClockMetaFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);

      DrawFloatingHudText(m_dwFactory, renderer, m_dwClockTimeFmt, hmStr,
                          clockStartX, 17.0f * sc, hmW + 10.0f * sc, 66.0f * sc,
                          sc, whiteFull, true);

      const float sideX = clockStartX + hmW + sideGap;
      DrawFloatingHudText(m_dwFactory, renderer, m_dwClockSecFmt, secStr, sideX,
                          27.0f * sc, sideColW, 26.0f * sc, sc, whiteSoft, false);

      DrawFloatingHudText(m_dwFactory, renderer, m_dwClockStatLblFmt, periodStr,
                          sideX + 1.0f * sc, 53.0f * sc, sideColW, 15.0f * sc, sc,
                          whiteDim, false);

      const wchar_t *labels[3] = {L"CPU", L"RAM", thirdLbl};
      const wchar_t *values[3] = {cpuBuf, ramBuf, thirdVal};
      for (int i = 0; i < 3; ++i) {
        const float bx = padX + static_cast<float>(i) * (colW + colGap);
        DrawFloatingHudText(m_dwFactory, renderer, m_dwClockStatLblFmt, labels[i],
                            bx, 96.0f * sc, colW * 0.55f, 17.0f * sc, sc,
                            whiteDim, false);
        DrawFloatingHudText(m_dwFactory, renderer, m_dwClockStatValFmt, values[i],
                            bx + colW * 0.30f, 95.0f * sc, colW * 0.70f,
                            18.0f * sc, sc, valColors[i], false);
      }
    }
  }

  PresentPodBackBuffer(m_clockHwnd, m_clockBackDc, W, H);
}

LRESULT CALLBACK DesktopPodsManager::ClockWndProc(HWND hwnd, UINT msg,
                                                  WPARAM wParam,
                                                  LPARAM lParam) {
  auto *self = reinterpret_cast<DesktopPodsManager *>(
      GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (msg == WM_CREATE) {
    auto *cs = reinterpret_cast<CREATESTRUCTW *>(lParam);
    self = reinterpret_cast<DesktopPodsManager *>(cs->lpCreateParams);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    return 0;
  }

  switch (msg) {
  case WM_NCHITTEST: {
    if (!self)
      return HTTRANSPARENT;
    if (IsMusicWidgetModel(self->m_widgetModel)) {
      POINT pt{static_cast<short>(LOWORD(lParam)),
               static_cast<short>(HIWORD(lParam))};
      ScreenToClient(hwnd, &pt);
      if (self->HitTestMusicButton(pt.x, pt.y) >= 0) {
        return HTCLIENT;
      }
    }
    if (!self->m_clockDetached && self->m_positionLocked)
      return HTTRANSPARENT;
    return HTCLIENT;
  }

  case WM_SETCURSOR:
    if (self && LOWORD(lParam) == HTCLIENT) {
      if (self->m_musicHoverBtn >= 0) {
        SetCursor(LoadCursorW(nullptr, IDC_HAND));
        return TRUE;
      }
      const bool canDrag =
          (!self->m_positionLocked || (GetKeyState(VK_MENU) & 0x8000) != 0);
      SetCursor(LoadCursorW(nullptr, canDrag ? IDC_SIZEALL : IDC_ARROW));
      return TRUE;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);

  case WM_MOUSEACTIVATE:
    return MA_NOACTIVATE;

  case WM_ERASEBKGND:
    return 1;

  case WM_MOUSEWHEEL:
    if (self && (GET_KEYSTATE_WPARAM(wParam) & MK_CONTROL)) {
      int delta = GET_WHEEL_DELTA_WPARAM(wParam);
      int curIdx = 1;
      for (int i = 0; i < 6; ++i) {
        if (kWidgetScaleOptions[i] == self->m_widgetScalePercent) {
          curIdx = i;
          break;
        }
      }
      int nextIdx = std::clamp(curIdx + (delta > 0 ? 1 : -1), 0, 5);
      self->SetWidgetScalePercent(kWidgetScaleOptions[nextIdx]);
      return 0;
    }
    return 0;

  case WM_CAPTURECHANGED:
    if (self && self->m_draggingClock) {
      self->m_draggingClock = false;
      self->RenderClock();
    }
    return 0;

  case WM_LBUTTONDOWN:
    if (self) {
      const int lx = static_cast<short>(LOWORD(lParam));
      const int ly = static_cast<short>(HIWORD(lParam));
      const bool altHeld = (GetKeyState(VK_MENU) & 0x8000) != 0;
      if (!altHeld) {
        int btn = self->HitTestMusicButton(lx, ly);
        if (btn == 0) {
          self->m_media.PreviousTrack();
          self->m_media.Refresh(self->m_mediaSnap, true);
          self->RenderClock();
          return 0;
        }
        if (btn == 1) {
          self->m_media.TogglePlayPause();
          self->m_mediaSnap.isPlaying = !self->m_mediaSnap.isPlaying;
          self->RenderClock();
          return 0;
        }
        if (btn == 2) {
          self->m_media.NextTrack();
          self->m_media.Refresh(self->m_mediaSnap, true);
          self->RenderClock();
          return 0;
        }
      }
      if (!self->m_positionLocked || altHeld) {
        GetCursorPos(&self->m_clockDragStartScreen);
        if (self->m_clockDetached) {
          int cx = 0, cy = 0, cw = 0, ch = 0;
          self->GetClockRect(cx, cy, cw, ch);
          self->m_clockX = cx;
          self->m_clockY = cy;
          self->m_clockDragOrigin = POINT{cx, cy};
        } else if (!self->m_groups.empty()) {
          self->m_clockDragOrigin =
              POINT{self->m_groups[0].x, self->m_groups[0].y};
        }
        self->m_draggingClock = true;
        self->m_movedClockDuringDrag = false;
        SetCapture(hwnd);
        self->RenderClock();
      }
    }
    return 0;

  case WM_MOUSEMOVE:
    if (self) {
      if (self->m_draggingClock) {
        POINT cur{};
        GetCursorPos(&cur);
        int dx = cur.x - self->m_clockDragStartScreen.x;
        int dy = cur.y - self->m_clockDragStartScreen.y;
        if (std::abs(dx) > 4 || std::abs(dy) > 4)
          self->m_movedClockDuringDrag = true;
        if (self->m_movedClockDuringDrag) {
          if (self->m_clockDetached) {
            self->m_widgetAnchor = WidgetAnchor::Free;
            int rawX = self->m_clockDragOrigin.x + dx;
            int rawY = self->m_clockDragOrigin.y + dy;
            int cx = 0, cy = 0, cw = 0, ch = 0;
            self->GetClockRect(cx, cy, cw, ch);
            RECT work = self->GetActiveWorkArea();
            const int snapT = self->S(14);
            const int centerX =
                static_cast<int>(work.left) +
                (static_cast<int>(work.right - work.left) - cw) / 2;
            const int centerY =
                static_cast<int>(work.top) +
                (static_cast<int>(work.bottom - work.top) - ch) / 2;
            const int leftX = static_cast<int>(work.left) + self->S(24);
            const int rightX = static_cast<int>(work.right) - cw - self->S(24);
            const int topY = static_cast<int>(work.top) + self->S(22);
            const int botY = static_cast<int>(work.bottom) - ch - self->S(20);
            if (std::abs(rawX - centerX) <= snapT)
              rawX = centerX;
            else if (std::abs(rawX - leftX) <= snapT)
              rawX = leftX;
            else if (std::abs(rawX - rightX) <= snapT)
              rawX = rightX;
            if (std::abs(rawY - centerY) <= snapT)
              rawY = centerY;
            else if (std::abs(rawY - topY) <= snapT)
              rawY = topY;
            else if (std::abs(rawY - botY) <= snapT)
              rawY = botY;

            self->m_clockX = rawX;
            self->m_clockY = rawY;
            self->UpdateClockNormalizedAnchor();
            self->PositionClockWindow();
          } else if (!self->m_groups.empty()) {
            self->m_groups[0].x = self->m_clockDragOrigin.x + dx;
            self->m_groups[0].y = self->m_clockDragOrigin.y + dy;
            self->UpdatePodNormalizedAnchor(0);
            self->PositionPodWindow(0);
          }
        }
        return 0;
      }
      const int lx = static_cast<short>(LOWORD(lParam));
      const int ly = static_cast<short>(HIWORD(lParam));
      const int btn = self->HitTestMusicButton(lx, ly);
      bool changed = (!self->m_clockHovered || btn != self->m_musicHoverBtn);
      self->m_clockHovered = true;
      self->m_musicHoverBtn = btn;
      if (changed) {
        self->RenderClock();
      }
      TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
      TrackMouseEvent(&tme);
    }
    return 0;

  case WM_MOUSELEAVE:
    if (self && (self->m_clockHovered || self->m_musicHoverBtn != -1)) {
      self->m_clockHovered = false;
      self->m_musicHoverBtn = -1;
      self->RenderClock();
    }
    return 0;

  case WM_LBUTTONUP:
    if (self && self->m_draggingClock) {
      ReleaseCapture();
      self->m_draggingClock = false;
      if (self->m_movedClockDuringDrag) {
        RECT work = self->GetActiveWorkArea();
        if (self->m_clockDetached) {
          int cx = 0, cy = 0, cw = 0, ch = 0;
          self->GetClockRect(cx, cy, cw, ch);
          int minX = static_cast<int>(work.left) + self->S(6);
          int maxX =
              std::max(minX, static_cast<int>(work.right) - cw - self->S(6));
          int minY = static_cast<int>(work.top) + self->S(4);
          int maxY =
              std::max(minY, static_cast<int>(work.bottom) - ch - self->S(4));
          self->m_clockX = std::clamp(self->m_clockX, minX, maxX);
          self->m_clockY = std::clamp(self->m_clockY, minY, maxY);
          self->UpdateClockNormalizedAnchor();
          self->PositionClockWindow();
        } else if (!self->m_groups.empty()) {
          int fullW, fullH, cellW, cellH, gridLeft, catTop, catH, gridTop;
          self->GetPodMetrics(fullW, fullH, cellW, cellH, gridLeft, catTop,
                              catH, gridTop);
          int minX = static_cast<int>(work.left) + self->S(8);
          int maxX =
              std::max(minX, static_cast<int>(work.right) - fullW - self->S(8));
          int minY = static_cast<int>(work.top) + self->S(8);
          int maxY = std::max(
              minY, static_cast<int>(work.bottom) - fullH - self->S(8));
          self->m_groups[0].x = std::clamp(self->m_groups[0].x, minX, maxX);
          self->m_groups[0].y = std::clamp(self->m_groups[0].y, minY, maxY);
          self->UpdatePodNormalizedAnchor(0);
          self->PositionPodWindow(0);
        }
        self->SaveToIni();
        self->KeepDesktopIconsClearOfPods();
      }
      self->RenderClock();
    }
    return 0;

  case WM_RBUTTONUP:
    if (self) {
      self->ShowClockMenu();
    }
    return 0;

  case WM_TIMER:
    if (wParam == kTimerClockTick && self) {
      KillTimer(hwnd, kTimerClockTick);
      if (!self->m_desktopVisible || !self->m_enabled || !self->m_showClock ||
          self->m_groups.empty()) {
        return 0;
      }
      if (self->IsAnyPodAnimating()) {
        SetTimer(hwnd, kTimerClockTick, 150, nullptr);
        return 0;
      }
      self->UpdateClock(false);
      self->ScheduleNextClockTick();
      return 0;
    }
    return 0;

  default:
    return DefWindowProcW(hwnd, msg, wParam, lParam);
  }
}
