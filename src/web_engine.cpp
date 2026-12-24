#include "web_engine.h"

#include <shlobj.h>
#include <shlwapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cwctype>
#include <unordered_set>
#include <vector>

#include "webview2_min.h"

namespace {

constexpr wchar_t kWebHostClassName[] = L"ZeroWall_WebHost";
constexpr wchar_t kWebInputClassName[] = L"ZeroWall_WebInput";

LRESULT CALLBACK WebHostWndProc(HWND hwnd, UINT msg, WPARAM wParam,
                                LPARAM lParam) {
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

LRESULT CALLBACK WebInputWndProc(HWND hwnd, UINT msg, WPARAM wParam,
                                 LPARAM lParam) {
  auto *self = reinterpret_cast<WebEngine *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (msg == WM_NCCREATE) {
    auto *cs = reinterpret_cast<CREATESTRUCTW *>(lParam);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                      reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    return TRUE;
  }
  if (msg == WM_INPUT && self) {
    self->OnRawMouseInput(reinterpret_cast<HRAWINPUT>(lParam));
    return 0;
  }
  return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool IsDesktopSurfaceClass(const wchar_t *cls) {
  return wcscmp(cls, L"SysListView32") == 0 ||
         wcscmp(cls, L"SHELLDLL_DefView") == 0 ||
         wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0 ||
         wcscmp(cls, L"ZeroWall_WallpaperHost") == 0 ||
         wcscmp(cls, L"ZeroWall_WebHost") == 0 ||
         wcscmp(cls, L"Chrome_RenderWidgetHostHWND") == 0 ||
         wcsncmp(cls, L"Chrome_WidgetWin_", 17) == 0;
}

constexpr ULONGLONG kHibernateDelayMs = 10000ULL;
constexpr ULONGLONG kPeriodicTrimIntervalMs = 12000ULL;
constexpr wchar_t kVirtualHostName[] = L"app.zerowall.local";

void FetchYouTubeThumbnailAsync(std::wstring ytId, std::wstring dstPath,
                                std::function<void()> onDone) {
  if (ytId.empty() || dstPath.empty())
    return;
  struct Job {
    std::wstring ytId;
    std::wstring dstPath;
    std::function<void()> onDone;
  };
  auto *job = new Job{std::move(ytId), std::move(dstPath), std::move(onDone)};
  HANDLE h = CreateThread(
      nullptr, 0,
      [](LPVOID param) -> DWORD {
        auto *j = static_cast<Job *>(param);
        HMODULE urlmon = LoadLibraryW(L"urlmon.dll");
        if (urlmon) {
          using UrlDownFn = HRESULT(WINAPI *)(IUnknown *, LPCWSTR, LPCWSTR,
                                              DWORD, IUnknown *);
          auto fn = reinterpret_cast<UrlDownFn>(
              GetProcAddress(urlmon, "URLDownloadToFileW"));
          if (fn) {
            std::wstring url =
                L"https://i.ytimg.com/vi/" + j->ytId + L"/hqdefault.jpg";
            if (SUCCEEDED(fn(nullptr, url.c_str(), j->dstPath.c_str(), 0,
                             nullptr)) &&
                j->onDone) {
              j->onDone();
            }
          }
          FreeLibrary(urlmon);
        }
        delete j;
        return 0;
      },
      job, 0, nullptr);
  if (h) {
    CloseHandle(h);
  } else {
    delete job;
  }
}

void ApplyProcessEcoAndTrim(DWORD pid, bool enableEcoQos) {
  HANDLE hProc = OpenProcess(PROCESS_SET_QUOTA | PROCESS_SET_INFORMATION |
                                 PROCESS_QUERY_LIMITED_INFORMATION,
                             FALSE, pid);
  if (!hProc)
    return;

  // Trim working set pages so Chromium sheds idle/warmed-up memory immediately
  SetProcessWorkingSetSize(hProc, static_cast<SIZE_T>(-1),
                           static_cast<SIZE_T>(-1));

  // Apply Windows EcoQoS (efficiency mode) cleanly when paused or backgrounded
  HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
  if (k32) {
    struct ProcessPowerThrottlingState {
      ULONG Version;
      ULONG ControlMask;
      ULONG StateMask;
    };
    using SetProcInfoFn = BOOL(WINAPI *)(HANDLE, int, LPVOID, DWORD);
    auto fn = reinterpret_cast<SetProcInfoFn>(
        GetProcAddress(k32, "SetProcessInformation"));
    if (fn) {
      ProcessPowerThrottlingState pts{1u, 1u, enableEcoQos ? 1u : 0u};
      fn(hProc, 4, &pts, sizeof(pts));
    }
  }

  CloseHandle(hProc);
}

using CreateWebViewEnvInternalFn = HRESULT(STDAPICALLTYPE *)(
    bool checkRunning, int runtimeType, PCWSTR userDataFolder,
    IUnknown *environmentOptions,
    ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler *handler);

uint64_t Fnv1a64W(const std::wstring &s) {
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

LPWSTR AllocCoTaskStr(const std::wstring &s) {
  size_t bytes = (s.size() + 1) * sizeof(wchar_t);
  auto *out = static_cast<LPWSTR>(CoTaskMemAlloc(bytes));
  if (out) {
    memcpy(out, s.c_str(), bytes);
  }
  return out;
}

std::wstring ReadRegString(HKEY root, const wchar_t *subKey,
                           const wchar_t *valueName) {
  HKEY hKey = nullptr;
  if (RegOpenKeyExW(root, subKey, 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
    return L"";
  }
  wchar_t buf[1024]{};
  DWORD cb = sizeof(buf);
  DWORD type = 0;
  std::wstring res;
  if (RegQueryValueExW(hKey, valueName, nullptr, &type,
                       reinterpret_cast<BYTE *>(buf), &cb) == ERROR_SUCCESS &&
      (type == REG_SZ || type == REG_EXPAND_SZ)) {
    res = buf;
  }
  RegCloseKey(hKey);
  return res;
}

std::wstring ProbeWebViewDllFromReg(HKEY root, const wchar_t *clientSubKey) {
  std::wstring pv = ReadRegString(root, clientSubKey, L"pv");
  std::wstring loc = ReadRegString(root, clientSubKey, L"location");
  if (!pv.empty() && pv != L"0.0.0.0" && !loc.empty()) {
    std::wstring cand =
        loc + L"\\" + pv + L"\\EBWebView\\x64\\EmbeddedBrowserWebView.dll";
    if (GetFileAttributesW(cand.c_str()) != INVALID_FILE_ATTRIBUTES) {
      return cand;
    }
  }
  return L"";
}

std::wstring ScanFolderForWebViewDll(const std::wstring &baseAppDir) {
  WIN32_FIND_DATAW fd{};
  HANDLE hFind = FindFirstFileW((baseAppDir + L"\\*").c_str(), &fd);
  if (hFind == INVALID_HANDLE_VALUE)
    return L"";

  std::wstring best;
  do {
    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
        fd.cFileName[0] >= L'0' && fd.cFileName[0] <= L'9') {
      std::wstring cand = baseAppDir + L"\\" + fd.cFileName +
                          L"\\EBWebView\\x64\\EmbeddedBrowserWebView.dll";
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

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
    if (!ppv)
      return E_POINTER;
    if (IsEqualIID(riid, IID_IUnknown) ||
        IsEqualIID(riid, IID_ICoreWebView2EnvironmentOptions)) {
      *ppv = static_cast<ICoreWebView2EnvironmentOptions *>(this);
      AddRef();
      return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++m_ref; }
  ULONG STDMETHODCALLTYPE Release() override {
    ULONG r = --m_ref;
    if (r == 0)
      delete this;
    return r;
  }

  HRESULT STDMETHODCALLTYPE
  get_AdditionalBrowserArguments(LPWSTR *value) override {
    if (!value)
      return E_POINTER;
    *value = AllocCoTaskStr(m_args);
    return *value ? S_OK : E_OUTOFMEMORY;
  }
  HRESULT STDMETHODCALLTYPE
  put_AdditionalBrowserArguments(LPCWSTR value) override {
    m_args = value ? value : L"";
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE get_Language(LPWSTR *value) override {
    if (!value)
      return E_POINTER;
    *value = AllocCoTaskStr(m_lang);
    return *value ? S_OK : E_OUTOFMEMORY;
  }
  HRESULT STDMETHODCALLTYPE put_Language(LPCWSTR value) override {
    m_lang = value ? value : L"";
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE
  get_TargetCompatibleBrowserVersion(LPWSTR *value) override {
    if (!value)
      return E_POINTER;
    *value = AllocCoTaskStr(m_ver);
    return *value ? S_OK : E_OUTOFMEMORY;
  }
  HRESULT STDMETHODCALLTYPE
  put_TargetCompatibleBrowserVersion(LPCWSTR value) override {
    m_ver = value ? value : L"";
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE
  get_AllowSingleSignOnUsingOSPrimaryAccount(BOOL *allow) override {
    if (!allow)
      return E_POINTER;
    *allow = FALSE;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE
  put_AllowSingleSignOnUsingOSPrimaryAccount(BOOL) override {
    return S_OK;
  }

private:
  std::atomic<ULONG> m_ref{1};
  std::wstring m_args;
  std::wstring m_lang;
  std::wstring m_ver = L"100.0.0.0";
};

class EnvCompletedHandler final
    : public ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler {
public:
  EnvCompletedHandler(WebEngine *owner, int gen) : m_owner(owner), m_gen(gen) {}
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
    if (!ppv)
      return E_POINTER;
    if (IsEqualIID(riid, IID_IUnknown) ||
        IsEqualIID(
            riid,
            IID_ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler)) {
      *ppv = static_cast<
          ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler *>(this);
      AddRef();
      return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++m_ref; }
  ULONG STDMETHODCALLTYPE Release() override {
    ULONG r = --m_ref;
    if (r == 0)
      delete this;
    return r;
  }
  HRESULT STDMETHODCALLTYPE Invoke(HRESULT hr,
                                   ICoreWebView2Environment *env) override {
    if (m_owner) {
      m_owner->OnEnvironmentCreated(m_gen, hr, env);
    }
    return S_OK;
  }

private:
  std::atomic<ULONG> m_ref{1};
  WebEngine *m_owner = nullptr;
  int m_gen = 0;
};

class CtrlCompletedHandler final
    : public ICoreWebView2CreateCoreWebView2ControllerCompletedHandler {
public:
  CtrlCompletedHandler(WebEngine *owner, int gen)
      : m_owner(owner), m_gen(gen) {}
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
    if (!ppv)
      return E_POINTER;
    if (IsEqualIID(riid, IID_IUnknown) ||
        IsEqualIID(
            riid,
            IID_ICoreWebView2CreateCoreWebView2ControllerCompletedHandler)) {
      *ppv = static_cast<
          ICoreWebView2CreateCoreWebView2ControllerCompletedHandler *>(this);
      AddRef();
      return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++m_ref; }
  ULONG STDMETHODCALLTYPE Release() override {
    ULONG r = --m_ref;
    if (r == 0)
      delete this;
    return r;
  }
  HRESULT STDMETHODCALLTYPE Invoke(HRESULT hr,
                                   ICoreWebView2Controller *ctrl) override {
    if (m_owner) {
      m_owner->OnControllerCreated(m_gen, hr, ctrl);
    }
    return S_OK;
  }

private:
  std::atomic<ULONG> m_ref{1};
  WebEngine *m_owner = nullptr;
  int m_gen = 0;
};

class NavCompletedHandler final
    : public ICoreWebView2NavigationCompletedEventHandler {
public:
  explicit NavCompletedHandler(WebEngine *owner) : m_owner(owner) {}
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
    if (!ppv)
      return E_POINTER;
    if (IsEqualIID(riid, IID_IUnknown) ||
        IsEqualIID(riid, IID_ICoreWebView2NavigationCompletedEventHandler)) {
      *ppv = static_cast<ICoreWebView2NavigationCompletedEventHandler *>(this);
      AddRef();
      return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++m_ref; }
  ULONG STDMETHODCALLTYPE Release() override {
    ULONG r = --m_ref;
    if (r == 0)
      delete this;
    return r;
  }
  HRESULT STDMETHODCALLTYPE Invoke(
      ICoreWebView2 *, ICoreWebView2NavigationCompletedEventArgs *) override {
    if (m_owner) {
      m_owner->OnNavigationCompleted();
    }
    return S_OK;
  }

private:
  std::atomic<ULONG> m_ref{1};
  WebEngine *m_owner = nullptr;
};

class NoopSuspendHandler final
    : public ICoreWebView2TrySuspendCompletedHandler {
public:
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
    if (!ppv)
      return E_POINTER;
    if (IsEqualIID(riid, IID_IUnknown) ||
        IsEqualIID(riid, IID_ICoreWebView2TrySuspendCompletedHandler)) {
      *ppv = static_cast<ICoreWebView2TrySuspendCompletedHandler *>(this);
      AddRef();
      return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++m_ref; }
  ULONG STDMETHODCALLTYPE Release() override {
    ULONG r = --m_ref;
    if (r == 0)
      delete this;
    return r;
  }
  HRESULT STDMETHODCALLTYPE Invoke(HRESULT, BOOL) override { return S_OK; }

private:
  std::atomic<ULONG> m_ref{1};
};

class PreviewDoneHandler final
    : public ICoreWebView2CapturePreviewCompletedHandler {
public:
  PreviewDoneHandler(IStream *stream, std::wstring filePath,
                     std::function<void(bool)> cb)
      : m_stream(stream), m_filePath(std::move(filePath)), m_cb(std::move(cb)) {}
  ~PreviewDoneHandler() {
    if (m_stream) {
      m_stream->Release();
      m_stream = nullptr;
    }
  }
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
    if (!ppv)
      return E_POINTER;
    if (IsEqualIID(riid, IID_IUnknown) ||
        IsEqualIID(riid, IID_ICoreWebView2CapturePreviewCompletedHandler)) {
      *ppv = static_cast<ICoreWebView2CapturePreviewCompletedHandler *>(this);
      AddRef();
      return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++m_ref; }
  ULONG STDMETHODCALLTYPE Release() override {
    ULONG r = --m_ref;
    if (r == 0)
      delete this;
    return r;
  }
  HRESULT STDMETHODCALLTYPE Invoke(HRESULT hr) override {
    if (m_stream) {
      m_stream->Commit(STGC_DEFAULT);
      m_stream->Release();
      m_stream = nullptr;
    }
    bool ok = false;
    if (SUCCEEDED(hr) && !m_filePath.empty()) {
      WIN32_FILE_ATTRIBUTE_DATA fad{};
      if (GetFileAttributesExW(m_filePath.c_str(), GetFileExInfoStandard, &fad)) {
        ULONGLONG sz = (static_cast<ULONGLONG>(fad.nFileSizeHigh) << 32) |
                       static_cast<ULONGLONG>(fad.nFileSizeLow);
        // Reject near-empty solid black loading frames (< 20 KB for full-screen PNG)
        if (sz >= 20480ULL) {
          ok = true;
        } else {
          DeleteFileW(m_filePath.c_str());
        }
      }
    }
    if (m_cb) {
      m_cb(ok);
    }
    return S_OK;
  }

private:
  std::atomic<ULONG> m_ref{1};
  IStream *m_stream = nullptr;
  std::wstring m_filePath;
  std::function<void(bool)> m_cb;
};

} // namespace

WebEngine::~WebEngine() { Unload(); }

bool WebEngine::IsWebSource(const std::wstring &pathOrUrl) {
  if (pathOrUrl.empty())
    return false;
  if (_wcsnicmp(pathOrUrl.c_str(), L"http://", 7) == 0 ||
      _wcsnicmp(pathOrUrl.c_str(), L"https://", 8) == 0 ||
      _wcsnicmp(pathOrUrl.c_str(), L"file://", 7) == 0) {
    return true;
  }
  size_t dot = pathOrUrl.find_last_of(L'.');
  if (dot != std::wstring::npos) {
    std::wstring ext = pathOrUrl.substr(dot);
    for (auto &c : ext)
      c = static_cast<wchar_t>(towlower(c));
    if (ext == L".html" || ext == L".htm")
      return true;
  }
  return false;
}

std::wstring WebEngine::GetWebDataDirectory() {
  PWSTR localApp = nullptr;
  if (SUCCEEDED(
          SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &localApp)) &&
      localApp) {
    std::wstring base = std::wstring(localApp) + L"\\ZeroWall";
    CoTaskMemFree(localApp);
    CreateDirectoryW(base.c_str(), nullptr);
    std::wstring dir = base + L"\\WebCache";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
  }
  return L"";
}

std::wstring WebEngine::GetWebHostDirectory() {
  PWSTR localApp = nullptr;
  if (SUCCEEDED(
          SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &localApp)) &&
      localApp) {
    std::wstring base = std::wstring(localApp) + L"\\ZeroWall";
    CoTaskMemFree(localApp);
    CreateDirectoryW(base.c_str(), nullptr);
    std::wstring dir = base + L"\\WebHost";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
  }
  return L"";
}

std::wstring WebEngine::GetWebThumbsDirectory() {
  PWSTR localApp = nullptr;
  if (SUCCEEDED(
          SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &localApp)) &&
      localApp) {
    std::wstring base = std::wstring(localApp) + L"\\ZeroWall";
    CoTaskMemFree(localApp);
    CreateDirectoryW(base.c_str(), nullptr);
    std::wstring dir = base + L"\\WebThumbs";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
  }
  return L"";
}

std::wstring WebEngine::GetCachedThumbnailPath(const std::wstring &sourceUrl) {
  std::wstring dir = GetWebThumbsDirectory();
  if (dir.empty() || sourceUrl.empty())
    return L"";
  bool isYt = !ExtractYouTubeVideoId(sourceUrl).empty();
  wchar_t buf[64]{};
  swprintf(buf, std::size(buf), isYt ? L"wt_%016llx.jpg" : L"wt_%016llx.png",
           static_cast<unsigned long long>(Fnv1a64W(sourceUrl)));
  return dir + L"\\" + buf;
}

std::wstring WebEngine::FormatDisplayTitle(const std::wstring &sourceUrl) {
  if (sourceUrl.empty())
    return L"Web";
  std::wstring s = sourceUrl;
  if (_wcsnicmp(s.c_str(), L"https://", 8) == 0)
    s = s.substr(8);
  else if (_wcsnicmp(s.c_str(), L"http://", 7) == 0)
    s = s.substr(7);
  else if (_wcsnicmp(s.c_str(), L"file:///", 8) == 0) {
    s = s.substr(8);
    size_t sl = s.find_last_of(L"\\/");
    if (sl != std::wstring::npos)
      s = s.substr(sl + 1);
    return s;
  }
  if (_wcsnicmp(s.c_str(), L"www.", 4) == 0)
    s = s.substr(4);
  while (!s.empty() && s.back() == L'/')
    s.pop_back();
  size_t q = s.find(L'?');
  if (q != std::wstring::npos && q > 4)
    s = s.substr(0, q);
  if (s.find(L'\\') != std::wstring::npos) {
    size_t sl = s.find_last_of(L"\\/");
    if (sl != std::wstring::npos)
      s = s.substr(sl + 1);
  }
  return s.empty() ? L"Web" : s;
}

std::wstring WebEngine::ExtractYouTubeVideoId(const std::wstring &url) {
  if (url.empty())
    return L"";
  std::wstring low = url;
  for (auto &c : low)
    c = static_cast<wchar_t>(towlower(c));

  std::wstring ytId;
  size_t pos = std::wstring::npos;
  if ((pos = low.find(L"youtube.com/watch")) != std::wstring::npos) {
    size_t vpos = low.find(L"v=", pos);
    if (vpos != std::wstring::npos)
      ytId = url.substr(vpos + 2);
  } else if ((pos = low.find(L"youtu.be/")) != std::wstring::npos) {
    ytId = url.substr(pos + 9);
  } else if ((pos = low.find(L"youtube.com/shorts/")) != std::wstring::npos) {
    ytId = url.substr(pos + 19);
  } else if ((pos = low.find(L"youtube.com/live/")) != std::wstring::npos) {
    ytId = url.substr(pos + 17);
  } else if ((pos = low.find(L"youtube.com/embed/")) != std::wstring::npos) {
    ytId = url.substr(pos + 18);
  } else if ((pos = low.find(L"youtube-nocookie.com/embed/")) !=
             std::wstring::npos) {
    ytId = url.substr(pos + 27);
  }

  if (ytId.empty())
    return L"";
  size_t cut = ytId.find_first_of(L"&?#/");
  if (cut != std::wstring::npos)
    ytId = ytId.substr(0, cut);
  if (ytId.size() < 8 || ytId.size() > 16)
    return L"";
  for (wchar_t c : ytId) {
    if (!iswalnum(c) && c != L'-' && c != L'_')
      return L"";
  }
  return ytId;
}

bool WebEngine::EnsureYouTubeHostPage() {
  std::wstring hostDir = GetWebHostDirectory();
  if (hostDir.empty())
    return false;
  std::wstring htmlPath = hostDir + L"\\yt.html";

  // Hosted on https://app.zerowall.local/yt.html so YouTube receives a valid
  // HTTPS Referer header (fixes Error 153!). Also falls back cleanly to
  // fullscreen youtube.com/watch if an uploader disabled embedding (101/150/153).
  static const char kYtHtml[] =
      "<!doctype html><html><head><meta charset=\"utf-8\">"
      "<meta name=\"referrer\" content=\"strict-origin-when-cross-origin\">"
      "<style>html,body{margin:0;padding:0;width:100%;height:100%;overflow:hidden;background:#000}"
      "#p{position:fixed;inset:0;width:100vw;height:100vh;border:0;pointer-events:none}</style>"
      "</head><body><div id=\"p\"></div><script>"
      "const id=new URLSearchParams(location.search).get('v')||'';"
      "let fell=false;"
      "const watchFallback=()=>{if(fell||!id)return;fell=true;"
      "location.replace('https://www.youtube.com/watch?v='+encodeURIComponent(id)+'&zw_wall=1');};"
      "if(id){"
      "  const f=document.createElement('iframe');"
      "  f.id='p';f.allow='autoplay; encrypted-media; picture-in-picture';"
      "  f.referrerPolicy='strict-origin-when-cross-origin';"
      "  f.src='https://www.youtube.com/embed/'+encodeURIComponent(id)"
      "    +'?autoplay=1&mute=1&loop=1&playlist='+encodeURIComponent(id)"
      "    +'&controls=0&rel=0&modestbranding=1&iv_load_policy=3&fs=0&disablekb=1&playsinline=1&enablejsapi=1'"
      "    +'&origin='+encodeURIComponent(location.origin);"
      "  document.getElementById('p').replaceWith(f);"
      "  window.addEventListener('message',e=>{"
      "    if(e.data==='zw_yt_err'){watchFallback();return;}"
      "    try{const d=typeof e.data==='string'?JSON.parse(e.data):e.data;"
      "      if(d&&d.event==='onError'&&(d.info===101||d.info===150||d.info===153))watchFallback();"
      "      if(d&&d.event==='onStateChange'&&d.info===0&&f.contentWindow){"
      "        f.contentWindow.postMessage(JSON.stringify({event:'command',func:'playVideo',args:[]}),'*');"
      "      }"
      "    }catch(_){}"
      "  });"
      "  f.addEventListener('load',()=>{"
      "    try{f.contentWindow.postMessage(JSON.stringify({event:'listening',id:1}),'*');}catch(_){}"
      "  });"
      "}"
      "</script></body></html>";

  HANDLE h = CreateFileW(htmlPath.c_str(), GENERIC_WRITE, 0, nullptr,
                         CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE)
    return false;
  DWORD written = 0;
  WriteFile(h, kYtHtml, static_cast<DWORD>(sizeof(kYtHtml) - 1), &written,
            nullptr);
  CloseHandle(h);
  return true;
}

std::wstring WebEngine::NormalizeNavigationUri(const std::wstring &sourceUrl) {
  std::wstring s = sourceUrl;
  while (!s.empty() && iswspace(s.front()))
    s.erase(s.begin());
  while (!s.empty() && iswspace(s.back()))
    s.pop_back();
  if (s.empty())
    return L"";

  // Route YouTube URLs through https://app.zerowall.local/yt.html (fixes Error
  // 153 Referer requirement!)
  std::wstring ytId = ExtractYouTubeVideoId(s);
  if (!ytId.empty() && EnsureYouTubeHostPage()) {
    return std::wstring(L"https://") + kVirtualHostName + L"/yt.html?v=" + ytId;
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
    for (wchar_t c : s)
      fileUri.push_back(c == L'\\' ? L'/' : c);
    return fileUri;
  }

  return L"https://" + s;
}

std::wstring WebEngine::FindEmbeddedWebViewDll() {
  static constexpr wchar_t kWebView2GuidKey[] =
      L"SOFTWARE\\WOW6432Node\\Microsoft\\EdgeUpdate\\Clients\\{F3017226-FE2A-"
      L"4295-8BDF-00C3A9A7E4C5}";
  static constexpr wchar_t kWebView2GuidKeyNative[] =
      L"SOFTWARE\\Microsoft\\EdgeUpdate\\Clients\\{F3017226-FE2A-4295-8BDF-"
      L"00C3A9A7E4C5}";

  std::wstring dll =
      ProbeWebViewDllFromReg(HKEY_LOCAL_MACHINE, kWebView2GuidKey);
  if (!dll.empty())
    return dll;
  dll = ProbeWebViewDllFromReg(HKEY_CURRENT_USER, kWebView2GuidKeyNative);
  if (!dll.empty())
    return dll;
  dll = ProbeWebViewDllFromReg(HKEY_LOCAL_MACHINE, kWebView2GuidKeyNative);
  if (!dll.empty())
    return dll;

  // Fallback filesystem scan
  dll = ScanFolderForWebViewDll(
      L"C:\\Program Files (x86)\\Microsoft\\EdgeWebView\\Application");
  if (!dll.empty())
    return dll;
  dll = ScanFolderForWebViewDll(
      L"C:\\Program Files\\Microsoft\\EdgeWebView\\Application");
  if (!dll.empty())
    return dll;
  dll = ScanFolderForWebViewDll(
      L"C:\\Program Files (x86)\\Microsoft\\Edge\\Application");
  return dll;
}

void WebEngine::SetHostHwnd(HWND hostHwnd) { m_hostHwnd = hostHwnd; }

void WebEngine::SetMaxFps(int maxFps) {
  if (maxFps != 0 && maxFps != 15 && maxFps != 24 && maxFps != 30) {
    maxFps = 24;
  }
  m_maxFps = maxFps;
  ApplyFpsLimitScript();
}

void WebEngine::SetInteractive(bool interactive) {
  m_interactive = interactive;
  SyncRawInputState();
}

double WebEngine::GetHostDpiScale() const {
  UINT dpi = 96;
  HWND h = m_webHwnd ? m_webHwnd : m_hostHwnd;
  if (h && IsWindow(h)) {
    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    if (u32) {
      using GetDpiForWindowFn = UINT(WINAPI *)(HWND);
      auto fn = reinterpret_cast<GetDpiForWindowFn>(
          GetProcAddress(u32, "GetDpiForWindow"));
      if (fn) {
        UINT d = fn(h);
        if (d >= 96)
          dpi = d;
      }
    }
  }
  return static_cast<double>(dpi) / 96.0;
}

void WebEngine::DispatchWebMouseEvent(const wchar_t *type, double cssX,
                                      double cssY, const wchar_t *button,
                                      int buttons, int clickCount,
                                      double wheelDeltaY) {
  if (!m_webview || !type)
    return;
  wchar_t json[320]{};
  if (wcscmp(type, L"mouseWheel") == 0) {
    swprintf_s(
        json,
        L"{\"type\":\"mouseWheel\",\"x\":%.1f,\"y\":%.1f,\"deltaX\":0,\"deltaY\":%.1f}",
        cssX, cssY, wheelDeltaY);
  } else if (button && button[0] != L'\0') {
    swprintf_s(
        json,
        L"{\"type\":\"%s\",\"x\":%.1f,\"y\":%.1f,\"button\":\"%s\",\"buttons\":%d,\"clickCount\":%d}",
        type, cssX, cssY, button, buttons, clickCount);
  } else {
    swprintf_s(
        json,
        L"{\"type\":\"%s\",\"x\":%.1f,\"y\":%.1f,\"buttons\":%d}",
        type, cssX, cssY, buttons);
  }
  m_webview->CallDevToolsProtocolMethod(L"Input.dispatchMouseEvent", json,
                                        nullptr);
}

void WebEngine::SyncRawInputState() {
  bool wantInput = m_active && m_interactive && !m_paused && !m_hibernated &&
                   m_webview != nullptr && m_webHwnd != nullptr;
  if (!wantInput) {
    DestroyRawInputWindow();
    return;
  }
  if (m_rawInputRegistered && m_inputHwnd && IsWindow(m_inputHwnd)) {
    return;
  }
  if (!m_hostHwnd || !IsWindow(m_hostHwnd))
    return;

  HINSTANCE hInst = reinterpret_cast<HINSTANCE>(
      GetWindowLongPtrW(m_hostHwnd, GWLP_HINSTANCE));
  if (!m_inputClassRegistered) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WebInputWndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = kWebInputClassName;
    RegisterClassExW(&wc);
    m_inputClassRegistered = true;
  }
  if (!m_inputHwnd || !IsWindow(m_inputHwnd)) {
    m_inputHwnd = CreateWindowExW(0, kWebInputClassName, L"", 0, 0, 0, 0, 0,
                                  HWND_MESSAGE, nullptr, hInst, this);
  }
  if (!m_inputHwnd)
    return;

  RAWINPUTDEVICE rid{};
  rid.usUsagePage = 0x01; // Generic Desktop Controls
  rid.usUsage = 0x02;     // Mouse
  rid.dwFlags = RIDEV_INPUTSINK;
  rid.hwndTarget = m_inputHwnd;
  if (RegisterRawInputDevices(&rid, 1, sizeof(rid))) {
    m_rawInputRegistered = true;
  }
}

void WebEngine::DestroyRawInputWindow() {
  if (m_leftBtnDown && m_webview) {
    double sc = GetHostDpiScale();
    DispatchWebMouseEvent(L"mouseReleased",
                          std::max(0, m_lastMouseX) / sc,
                          std::max(0, m_lastMouseY) / sc, L"left", 0, 1);
  }
  m_leftBtnDown = false;
  m_lastMouseX = -1;
  m_lastMouseY = -1;

  if (m_rawInputRegistered) {
    RAWINPUTDEVICE rid{};
    rid.usUsagePage = 0x01;
    rid.usUsage = 0x02;
    rid.dwFlags = RIDEV_REMOVE;
    rid.hwndTarget = nullptr;
    RegisterRawInputDevices(&rid, 1, sizeof(rid));
    m_rawInputRegistered = false;
  }
  if (m_inputHwnd) {
    if (IsWindow(m_inputHwnd)) {
      DestroyWindow(m_inputHwnd);
    }
    m_inputHwnd = nullptr;
  }
}

void WebEngine::OnRawMouseInput(HRAWINPUT hRawInput) {
  if (!m_active || !m_interactive || m_paused || m_hibernated || !m_webview ||
      !m_webHwnd) {
    return;
  }

  RAWINPUT ri{};
  UINT sz = sizeof(ri);
  if (GetRawInputData(hRawInput, RID_INPUT, &ri, &sz,
                      sizeof(RAWINPUTHEADER)) == static_cast<UINT>(-1) ||
      ri.header.dwType != RIM_TYPEMOUSE) {
    return;
  }

  const USHORT flags = ri.data.mouse.usButtonFlags;
  bool btnDown = (flags & RI_MOUSE_LEFT_BUTTON_DOWN) != 0;
  bool btnUp = (flags & RI_MOUSE_LEFT_BUTTON_UP) != 0;
  bool wheel = (flags & RI_MOUSE_WHEEL) != 0;
  bool moved = (ri.data.mouse.lLastX != 0 || ri.data.mouse.lLastY != 0);

  if (!btnDown && !btnUp && !wheel && !moved)
    return;

  POINT pt{};
  if (!GetCursorPos(&pt))
    return;

  RECT hostRc{};
  if (!GetWindowRect(m_webHwnd, &hostRc)) {
    return;
  }

  double sc = GetHostDpiScale();
  int lx = pt.x - hostRc.left;
  int ly = pt.y - hostRc.top;

  // Release any active drag cleanly if left button goes up anywhere
  if (btnUp && m_leftBtnDown) {
    m_leftBtnDown = false;
    DispatchWebMouseEvent(L"mouseReleased", lx / sc, ly / sc, L"left", 0, 1);
    return;
  }

  if (!PtInRect(&hostRc, pt)) {
    return;
  }

  // Forward ONLY when cursor is directly over the empty Desktop surface
  // (never interferes with Pods, Widgets, Taskbar, or application windows!)
  HWND hit = WindowFromPoint(pt);
  if (!hit)
    return;
  wchar_t cls[128]{};
  if (GetClassNameW(hit, cls, static_cast<int>(std::size(cls))) <= 0 ||
      !IsDesktopSurfaceClass(cls)) {
    return;
  }

  if (btnDown) {
    m_leftBtnDown = true;
    m_lastMouseX = lx;
    m_lastMouseY = ly;
    DispatchWebMouseEvent(L"mouseMoved", lx / sc, ly / sc, nullptr, 0, 0);
    DispatchWebMouseEvent(L"mousePressed", lx / sc, ly / sc, L"left", 1, 1);
    return;
  }

  if (wheel) {
    SHORT delta = static_cast<SHORT>(ri.data.mouse.usButtonData);
    DispatchWebMouseEvent(L"mouseWheel", lx / sc, ly / sc, nullptr, 0, 0,
                          -static_cast<double>(delta));
  }

  if (moved && (lx != m_lastMouseX || ly != m_lastMouseY)) {
    ULONGLONG now = GetTickCount64();
    if (now - m_lastMoveForwardTick >= 16ULL) {
      m_lastMoveForwardTick = now;
      m_lastMouseX = lx;
      m_lastMouseY = ly;
      DispatchWebMouseEvent(L"mouseMoved", lx / sc, ly / sc,
                            m_leftBtnDown ? L"left" : nullptr,
                            m_leftBtnDown ? 1 : 0, 0);
    }
  }
}

void WebEngine::SetThumbnailReadyCallback(std::function<void()> cb) {
  m_onThumbReady = std::move(cb);
}

void WebEngine::ApplyLowMemoryTarget() {
  if (!m_webview)
    return;
  ICoreWebView2_19 *wv19 = nullptr;
  if (SUCCEEDED(m_webview->QueryInterface(IID_ICoreWebView2_19,
                                          reinterpret_cast<void **>(&wv19))) &&
      wv19) {
    wv19->put_MemoryUsageTargetLevel(COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL_LOW);
    wv19->Release();
  }
}

void WebEngine::ApplyFpsLimitScript() {
  if (!m_webview)
    return;
  wchar_t js[96]{};
  swprintf_s(js, L"window.__zwFps=%d;", m_maxFps);
  m_webview->ExecuteScript(js, nullptr);
}

bool WebEngine::EnsureWebChildWindow() {
  if (!m_hostHwnd || !IsWindow(m_hostHwnd))
    return false;
  if (m_webHwnd && IsWindow(m_webHwnd))
    return true;

  HINSTANCE hInst = reinterpret_cast<HINSTANCE>(
      GetWindowLongPtrW(m_hostHwnd, GWLP_HINSTANCE));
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
      WS_EX_NOACTIVATE | WS_EX_TRANSPARENT, kWebHostClassName, L"ZeroWall Web",
      WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN, 0, 0, w, h,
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

bool WebEngine::StartWebViewRuntime() {
  if (!EnsureWebChildWindow()) {
    return false;
  }
  if (m_initializing) {
    return true;
  }

  if (!m_ebDll) {
    std::wstring dllPath = FindEmbeddedWebViewDll();
    if (dllPath.empty()) {
      m_lastError = L"Microsoft Edge WebView2 Runtime not found.";
      return false;
    }
    m_ebDll =
        LoadLibraryExW(dllPath.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!m_ebDll) {
      m_lastError = L"Failed to load EmbeddedBrowserWebView.dll.";
      return false;
    }
  }

  auto createEnvFn = reinterpret_cast<CreateWebViewEnvInternalFn>(
      GetProcAddress(m_ebDll, "CreateWebViewEnvironmentWithOptionsInternal"));
  if (!createEnvFn) {
    m_lastError = L"WebView2 entry point missing.";
    return false;
  }

  m_initializing = true;
  int gen = ++m_generation;

  std::wstring userDataDir = GetWebDataDirectory();
  auto *opts = new EnvOptionsImpl(
      L"--autoplay-policy=no-user-gesture-required "
      L"--disable-backgrounding-occluded-windows "
      L"--disable-site-isolation-trials "
      L"--disable-background-timer-throttling "
      L"--disable-renderer-backgrounding "
      L"--renderer-process-limit=1 "
      L"--disable-extensions "
      L"--disable-sync "
      L"--disable-component-update "
      L"--disable-background-networking "
      L"--disable-default-apps "
      L"--disable-domain-reliability "
      L"--disable-client-side-phishing-detection "
      L"--disable-speech-api "
      L"--disable-breakpad "
      L"--disable-gpu-shader-disk-cache "
      L"--disable-features=CalculateNativeWinOcclusion,msWebOOUI,msPdfOOUI,"
      L"Translate,BackForwardCache,MediaRouter,OptimizationHints,"
      L"AutofillServerCommunication,HeavyAdIntervention "
      L"--disk-cache-size=1048576 "
      L"--media-cache-size=1048576 "
      L"--js-flags=--optimize-for-size --max-old-space-size=48");
  auto *handler = new EnvCompletedHandler(this, gen);

  HRESULT hr = createEnvFn(true, 0, userDataDir.c_str(), opts, handler);
  opts->Release();
  handler->Release();

  if (FAILED(hr)) {
    m_initializing = false;
    m_lastError = L"Failed to initialize WebView2 environment.";
    return false;
  }
  return true;
}

bool WebEngine::LoadUrl(const std::wstring &sourceUrl) {
  if (!m_hostHwnd || !IsWindow(m_hostHwnd) || sourceUrl.empty()) {
    return false;
  }

  m_sourceUrl = sourceUrl;
  m_navUri = NormalizeNavigationUri(sourceUrl);
  m_lastError.clear();
  m_active = true;
  m_paused = false;
  m_hibernated = false;
  m_pausedSinceTick = 0;

  std::wstring thumbPath = GetCachedThumbnailPath(m_sourceUrl);
  std::wstring ytId = ExtractYouTubeVideoId(m_sourceUrl);
  bool needThumb =
      (!thumbPath.empty() &&
       GetFileAttributesW(thumbPath.c_str()) == INVALID_FILE_ATTRIBUTES);
  if (!ytId.empty()) {
    m_thumbCountdown = 0;
    if (needThumb) {
      FetchYouTubeThumbnailAsync(ytId, thumbPath, m_onThumbReady);
    }
  } else {
    m_thumbCountdown = needThumb ? 3 : 0;
  }
  m_thumbRetries = 2;
  m_warmupTrimCountdown = 3;
  m_secondTrimCountdown = 9;

  ShowWindow(m_hostHwnd, SW_SHOWNOACTIVATE);

  // If WebView2 controller is already alive, navigate instantly!
  if (m_webview && m_controller) {
    ApplyVisibilityAndSuspendState();
    UpdateBounds();
    m_webview->Navigate(m_navUri.c_str());
    return true;
  }

  if (!StartWebViewRuntime()) {
    m_active = false;
    return false;
  }
  return true;
}

void WebEngine::OnEnvironmentCreated(int gen, HRESULT hr,
                                     ICoreWebView2Environment *env) {
  if (gen != m_generation || !m_active || m_hibernated || FAILED(hr) || !env ||
      !m_webHwnd || !IsWindow(m_webHwnd)) {
    if (gen == m_generation)
      m_initializing = false;
    return;
  }
  if (m_env)
    m_env->Release();
  m_env = env;
  m_env->AddRef();

  auto *ctrlHandler = new CtrlCompletedHandler(this, gen);
  HRESULT hr2 = m_env->CreateCoreWebView2Controller(m_webHwnd, ctrlHandler);
  ctrlHandler->Release();
  if (FAILED(hr2)) {
    m_initializing = false;
  }
}

void WebEngine::OnControllerCreated(int gen, HRESULT hr,
                                    ICoreWebView2Controller *ctrl) {
  if (gen != m_generation || !m_active || m_hibernated || FAILED(hr) || !ctrl) {
    if (gen == m_generation)
      m_initializing = false;
    if (ctrl)
      ctrl->Close();
    return;
  }
  m_initializing = false;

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
    UINT32 bpid = 0;
    if (SUCCEEDED(m_webview->get_BrowserProcessId(&bpid)) && bpid != 0) {
      m_browserPid = static_cast<DWORD>(bpid);
    }

    ICoreWebView2Settings *settings = nullptr;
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

    // Map virtual HTTPS origin https://app.zerowall.local/ ->
    // %LOCALAPPDATA%\ZeroWall\WebHost (provides valid HTTPS Referer for YouTube
    // embeds so Error 153 never occurs)
    ICoreWebView2_3 *wv3 = nullptr;
    if (SUCCEEDED(m_webview->QueryInterface(IID_ICoreWebView2_3,
                                            reinterpret_cast<void **>(&wv3))) &&
        wv3) {
      std::wstring hostDir = GetWebHostDirectory();
      if (!hostDir.empty()) {
        wv3->SetVirtualHostNameToFolderMapping(
            kVirtualHostName, hostDir.c_str(),
            COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);
      }
      wv3->Release();
    }

    // Request official Chromium LOW memory pressure mode via ICoreWebView2_19
    ApplyLowMemoryTarget();

    // Inject scrollbar hiding, rAF FPS limiter (follows ZeroWall FPS Limit),
    // YouTube embed error watcher, and clean fullscreen youtube.com/watch mode
    wchar_t initScript[2600]{};
    swprintf_s(
        initScript,
        L"window.__zwFps=%d;"
        L"(function(){"
        L"  try{"
        L"    const s=document.createElement('style');"
        L"    s.textContent='html,body{overflow:hidden!important;scrollbar-width:none!important;}::-webkit-scrollbar{display:none!important;}';"
        L"    (document.head||document.documentElement).appendChild(s);"
        L"  }catch(e){}"
        L"  const origRaf=window.requestAnimationFrame,origCaf=window.cancelAnimationFrame;"
        L"  if(origRaf){"
        L"    let lastTs=0,nextId=1,sched=false,q=new Map();"
        L"    function tick(ts){"
        L"      const fps=window.__zwFps|0;"
        L"      const minDt=(fps>0&&fps<60)?(1000/fps):0;"
        L"      if(minDt<=0||!lastTs||ts-lastTs>=minDt-1.5){"
        L"        lastTs=ts;sched=false;"
        L"        const batch=Array.from(q.values());q.clear();"
        L"        for(let i=0;i<batch.length;i++){try{batch[i](ts);}catch(_){}}"
        L"      }else{origRaf.call(window,tick);}"
        L"    }"
        L"    window.requestAnimationFrame=function(cb){"
        L"      const fps=window.__zwFps|0;"
        L"      if(fps<=0||fps>=60)return origRaf.call(window,cb);"
        L"      const id=nextId++;q.set(id,cb);"
        L"      if(!sched){sched=true;origRaf.call(window,tick);}"
        L"      return id;"
        L"    };"
        L"    if(origCaf){window.cancelAnimationFrame=function(id){q.delete(id);origCaf.call(window,id);};}"
        L"  }"
        L"  if(location.hostname.indexOf('youtube.com')!==-1&&location.pathname.indexOf('/embed/')===0){"
        L"    const chk=()=>{try{"
        L"      const err=document.querySelector('.ytp-error,.ytp-error-content');"
        L"      if(err&&err.offsetHeight>0&&window.parent!==window){window.parent.postMessage('zw_yt_err','*');}"
        L"      const v=document.querySelector('video');"
        L"      if(v){v.muted=true;v.loop=true;if(v.paused)v.play().catch(()=>{});}"
        L"    }catch(e){}};"
        L"    setInterval(chk,1200);"
        L"  }"
        L"  if(location.hostname.indexOf('youtube.com')!==-1&&location.pathname==='/watch'){"
        L"    const applyYt=()=>{try{"
        L"      if(!document.getElementById('zw-yt-css')){"
        L"        const st=document.createElement('style');st.id='zw-yt-css';"
        L"        st.textContent='#masthead-container,#secondary,#below,#comments,.ytp-chrome-top,.ytp-chrome-bottom,.ytp-gradient-top,.ytp-gradient-bottom,.ytp-watermark,.ytp-pause-overlay,.ytp-ce-element{display:none!important;opacity:0!important;}"
        L"        #movie_player,video.html5-main-video{position:fixed!important;inset:0!important;width:100vw!important;height:100vh!important;left:0!important;top:0!important;object-fit:cover!important;z-index:2147483647!important;background:#000!important;}';"
        L"        (document.head||document.documentElement).appendChild(st);"
        L"      }"
        L"      const v=document.querySelector('video');"
        L"      if(v){v.muted=true;v.loop=true;if(v.paused)v.play().catch(()=>{});}"
        L"      document.querySelectorAll('#secondary,#comments').forEach(n=>n.remove());"
        L"    }catch(e){}};"
        L"    document.addEventListener('DOMContentLoaded',applyYt);"
        L"    setInterval(applyYt,1500);"
        L"  }"
        L"})();",
        m_maxFps);
    m_webview->AddScriptToExecuteOnDocumentCreated(initScript, nullptr);

    EventRegistrationToken tok{};
    auto *navHandler = new NavCompletedHandler(this);
    m_webview->add_NavigationCompleted(navHandler, &tok);
    navHandler->Release();

    UpdateBounds();
    ApplyVisibilityAndSuspendState();
    SyncRawInputState();
    if (!m_navUri.empty()) {
      m_webview->Navigate(m_navUri.c_str());
    }
  }
}

void WebEngine::OnNavigationCompleted() {
  if (!m_active || !m_webview)
    return;
  std::wstring thumbPath = GetCachedThumbnailPath(m_sourceUrl);
  std::wstring ytId = ExtractYouTubeVideoId(m_sourceUrl);
  if (ytId.empty() &&
      (thumbPath.empty() ||
       GetFileAttributesW(thumbPath.c_str()) == INVALID_FILE_ATTRIBUTES)) {
    m_thumbCountdown = 3;
  }
  // Dual-stage post-warmup RAM trim (~2.5s and ~7.5s after page loads)
  m_warmupTrimCountdown = 3;
  m_secondTrimCountdown = 9;
}

void WebEngine::TrimProcessTree(bool enableEcoQos) {
  if (m_browserPid == 0)
    return;

  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap == INVALID_HANDLE_VALUE) {
    ApplyProcessEcoAndTrim(m_browserPid, enableEcoQos);
    return;
  }

  struct ProcPair {
    DWORD pid;
    DWORD ppid;
  };
  std::vector<ProcPair> all;
  PROCESSENTRY32W pe{};
  pe.dwSize = sizeof(pe);
  if (Process32FirstW(snap, &pe)) {
    do {
      all.push_back({pe.th32ProcessID, pe.th32ParentProcessID});
    } while (Process32NextW(snap, &pe));
  }
  CloseHandle(snap);

  std::unordered_set<DWORD> tree;
  tree.insert(m_browserPid);
  bool added = true;
  while (added) {
    added = false;
    for (const auto &p : all) {
      if (tree.count(p.ppid) && !tree.count(p.pid)) {
        tree.insert(p.pid);
        added = true;
      }
    }
  }

  for (DWORD pid : tree) {
    // Keep browser host permanently on EcoQoS; put full tree on EcoQoS on pause
    bool eco = enableEcoQos || (pid == m_browserPid);
    ApplyProcessEcoAndTrim(pid, eco);
  }
  m_lastTrimTick = GetTickCount64();
}

void WebEngine::Hibernate() {
  if (!m_active || m_hibernated)
    return;
  ++m_generation;
  m_hibernated = true;
  m_initializing = false;
  m_thumbCountdown = 0;
  m_warmupTrimCountdown = 0;
  m_secondTrimCountdown = 0;
  DestroyRawInputWindow();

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
  m_browserPid = 0;
  DestroyWebChildWindow();
  if (m_ebDll) {
    FreeLibrary(m_ebDll);
    m_ebDll = nullptr;
  }
  if (m_hostHwnd && IsWindow(m_hostHwnd)) {
    ShowWindow(m_hostHwnd, SW_HIDE);
  }
  // Trim ZeroWall.exe Working Set right back under 1 MB
  SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1),
                           static_cast<SIZE_T>(-1));
}

void WebEngine::OnMaintenanceTick() {
  if (!m_active)
    return;

  // 1. Auto-hibernate (0 MB WebView2!) if desktop stayed covered/paused > 15
  // seconds
  if (m_paused) {
    if (!m_hibernated && m_pausedSinceTick != 0 &&
        (GetTickCount64() - m_pausedSinceTick) >= kHibernateDelayMs) {
      Hibernate();
      m_warmupTrimCountdown =
          2; // One follow-up self-trim after Chromium teardown finishes
    } else if (m_hibernated && m_warmupTrimCountdown > 0) {
      --m_warmupTrimCountdown;
      if (m_warmupTrimCountdown == 0) {
        SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1),
                                 static_cast<SIZE_T>(-1));
      }
    }
    return;
  }

  if (!m_webview)
    return;

  // 2. Capture live 16:9 preview thumbnail once WebGL/page settles
  if (m_thumbCountdown > 0) {
    --m_thumbCountdown;
    if (m_thumbCountdown == 0) {
      CapturePreviewToCache();
    }
  }

  // 3. Dual-stage post-warmup & periodic Working-Set trim on WebView2 tree
  if (m_warmupTrimCountdown > 0) {
    --m_warmupTrimCountdown;
    if (m_warmupTrimCountdown == 0) {
      TrimProcessTree(false);
      SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1),
                               static_cast<SIZE_T>(-1));
    }
  } else if (m_secondTrimCountdown > 0) {
    --m_secondTrimCountdown;
    if (m_secondTrimCountdown == 0) {
      TrimProcessTree(false);
      SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1),
                               static_cast<SIZE_T>(-1));
    }
  } else if (m_lastTrimTick != 0 &&
             (GetTickCount64() - m_lastTrimTick) >= kPeriodicTrimIntervalMs) {
    TrimProcessTree(false);
  }
}

void WebEngine::CapturePreviewToCache() {
  if (!m_webview || m_sourceUrl.empty())
    return;
  std::wstring outPath = GetCachedThumbnailPath(m_sourceUrl);
  if (outPath.empty())
    return;

  IStream *stream = nullptr;
  if (FAILED(SHCreateStreamOnFileEx(
          outPath.c_str(), STGM_CREATE | STGM_WRITE | STGM_SHARE_DENY_WRITE,
          FILE_ATTRIBUTE_NORMAL, TRUE, nullptr, &stream)) ||
      !stream) {
    return;
  }

  auto *done = new PreviewDoneHandler(stream, outPath, [this](bool ok) {
    if (ok) {
      if (m_onThumbReady)
        m_onThumbReady();
    } else if (m_active && !m_paused && m_thumbRetries > 0) {
      --m_thumbRetries;
      m_thumbCountdown = 5;
    }
  });
  HRESULT hr = m_webview->CapturePreview(
      COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG, stream, done);
  done->Release();
  if (FAILED(hr)) {
    DeleteFileW(outPath.c_str());
  }
}

void WebEngine::UpdateBounds() {
  if (!m_hostHwnd || !IsWindow(m_hostHwnd))
    return;
  RECT rc{};
  GetClientRect(m_hostHwnd, &rc);
  int w = rc.right - rc.left;
  int h = rc.bottom - rc.top;
  if (w <= 0 || h <= 0)
    return;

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
  if (!m_controller || !m_webview)
    return;

  ICoreWebView2_8 *wv8 = nullptr;
  if (SUCCEEDED(m_webview->QueryInterface(IID_ICoreWebView2_8,
                                          reinterpret_cast<void **>(&wv8))) &&
      wv8) {
    wv8->put_IsMuted(m_paused ? TRUE : FALSE);
    wv8->Release();
  }

  ICoreWebView2_3 *wv3 = nullptr;
  bool hasWv3 = SUCCEEDED(m_webview->QueryInterface(
                    IID_ICoreWebView2_3, reinterpret_cast<void **>(&wv3))) &&
                wv3;

  if (m_paused) {
    m_controller->put_IsVisible(FALSE);
    if (hasWv3) {
      auto *sh = new NoopSuspendHandler();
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

  if (wv3)
    wv3->Release();
  SyncRawInputState();
}

void WebEngine::Play() {
  if (!m_active)
    return;
  m_paused = false;
  m_pausedSinceTick = 0;

  if (m_hibernated) {
    // Wake back up automatically when returning to desktop
    m_hibernated = false;
    if (m_hostHwnd && IsWindow(m_hostHwnd)) {
      ShowWindow(m_hostHwnd, SW_SHOWNOACTIVATE);
    }
    m_warmupTrimCountdown = 3;
    StartWebViewRuntime();
    return;
  }

  if (m_hostHwnd && IsWindow(m_hostHwnd)) {
    ShowWindow(m_hostHwnd, SW_SHOWNOACTIVATE);
  }
  ApplyVisibilityAndSuspendState();
  TrimProcessTree(false);
}

void WebEngine::Pause() {
  if (!m_active)
    return;
  if (!m_paused) {
    m_pausedSinceTick = GetTickCount64();
  }
  m_paused = true;
  if (!m_hibernated) {
    ApplyVisibilityAndSuspendState();
    TrimProcessTree(true);
  }
}

void WebEngine::Unload() {
  ++m_generation;
  m_active = false;
  m_paused = false;
  m_hibernated = false;
  m_initializing = false;
  m_thumbCountdown = 0;
  m_warmupTrimCountdown = 0;
  m_secondTrimCountdown = 0;
  m_pausedSinceTick = 0;
  m_lastTrimTick = 0;
  DestroyRawInputWindow();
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
  m_browserPid = 0;
  DestroyWebChildWindow();
  if (m_ebDll) {
    FreeLibrary(m_ebDll);
    m_ebDll = nullptr;
  }
  if (m_hostHwnd && IsWindow(m_hostHwnd)) {
    ShowWindow(m_hostHwnd, SW_HIDE);
  }
  SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1),
                           static_cast<SIZE_T>(-1));
}
