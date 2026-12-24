
#pragma once

#include <d3d11.h>
#include <dxgi1_3.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <windows.h>

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

constexpr UINT WM_APP_MEDIA_ERROR = WM_APP + 10;

class VideoEngine {
public:
  VideoEngine() = default;
  ~VideoEngine();

  VideoEngine(const VideoEngine &) = delete;
  VideoEngine &operator=(const VideoEngine &) = delete;

  bool Initialize(HWND videoHwnd, HWND notifyHwnd);
  void Shutdown();

  bool LoadVideo(const std::wstring &filePath);
  void Play();
  void Pause(bool trimMemory = true);

  void SetFillScreen(bool fill);
  void SetScaleMode(int mode);       // 0 = Fill, 1 = Fit, 2 = Stretch
  void SetRenderMaxHeight(int maxH); // 0 = Native, 720, 1080, 1440
  void SetMaxFps(int maxFps);
  void UpdateVideoRect();

  bool HasVideo() const;
  bool HasError() const { return m_hasError.load(std::memory_order_acquire); }
  std::wstring GetLastErrorText() const;

private:
  bool InitD3D11();
  void ShutdownD3D11();
  bool CreateOrResizeSwapChain(UINT width, UINT height);
  bool EnsureVideoProcessor(UINT inW, UINT inH, UINT outW, UINT outH);
  bool OpenReader(const std::wstring &path, LONGLONG seekPts);
  void CloseReader();
  void ReleaseVideoProcessor();
  void ReleaseSwapChainViews();
  void RenderSample(IMFSample *sample);
  void TrimRamAndGpu();
  void CancelProxyBuild();
  void MaybeStartProxyBuild(const std::wstring &srcPath, UINT srcW, UINT srcH, double srcFps);
  std::wstring ComputeProxyCachePath(const std::wstring &srcPath, UINT targetH, int targetFps) const;
  static DWORD WINAPI ProxyWorkerProc(LPVOID param);
  bool BuildGpuOptimizedProxy(const std::wstring &srcPath, const std::wstring &dstPath,
                              UINT targetW, UINT targetH, int targetFps);

  static DWORD WINAPI WorkerThreadProc(LPVOID param);
  void RunPlaybackLoop();

  HWND m_videoHwnd = nullptr;
  HWND m_notifyHwnd = nullptr;

  bool m_mfStarted = false;
  std::atomic<bool> m_stopRequested{false};
  std::atomic<bool> m_wantPlay{false};
  std::atomic<bool> m_fillScreen{true};
  std::atomic<int> m_scaleMode{0};
  std::atomic<int> m_renderMaxHeight{0};
  std::atomic<int> m_maxFps{24};
  std::atomic<bool> m_resizeNeeded{false};
  std::atomic<bool> m_reloadNeeded{false};
  std::atomic<bool> m_hasError{false};

  mutable std::mutex m_stateMutex;
  std::wstring m_videoPath;
  std::wstring m_lastError;

  HANDLE m_workerThread = nullptr;
  HANDLE m_wakeEvent = nullptr;

  // D3D11 Hardware Video Pipeline (created on play, released on pause!)
  ID3D11Device *m_d3dDevice = nullptr;
  ID3D11DeviceContext *m_d3dContext = nullptr;
  ID3D11VideoDevice *m_videoDevice = nullptr;
  ID3D11VideoContext *m_videoContext = nullptr;
  IMFDXGIDeviceManager *m_dxgiManager = nullptr;
  UINT m_dxgiResetToken = 0;

  IDXGISwapChain1 *m_swapChain = nullptr;
  ID3D11Texture2D *m_backBuffer = nullptr;
  ID3D11VideoProcessorOutputView *m_outputView = nullptr;
  UINT m_swapW = 0;
  UINT m_swapH = 0;

  ID3D11VideoProcessorEnumerator *m_vpEnum = nullptr;
  ID3D11VideoProcessor *m_videoProc = nullptr;
  struct CachedVpInput {
    ID3D11Texture2D *tex = nullptr;
    UINT subIdx = 0;
    ID3D11VideoProcessorInputView *view = nullptr;
  };
  std::vector<CachedVpInput> m_vpInputCache;
  UINT m_vpInW = 0;
  UINT m_vpInH = 0;
  UINT m_vpOutW = 0;
  UINT m_vpOutH = 0;

  ID3D11Texture2D *m_swTex = nullptr;
  UINT m_swTexW = 0;
  UINT m_swTexH = 0;
  DXGI_FORMAT m_swTexFmt = DXGI_FORMAT_UNKNOWN;

  IMFSourceReader *m_reader = nullptr;
  IMFByteStream *m_mappedStream = nullptr;
  UINT m_videoW = 0;
  UINT m_videoH = 0;
  RECT m_apertureRect{};
  bool m_hasAperture = false;
  RECT m_lastVpSrc{};
  RECT m_lastVpDst{};
  bool m_vpRectsValid = false;
  LONGLONG m_lastPts100ns = 0;
  bool m_readerIsNV12 = true;
  double m_videoFps = 0.0;
  UINT m_windowW = 0;
  UINT m_windowH = 0;

  // Automatic one-shot GPU proxy optimizer (downscales 4K/60fps -> screen/FPS-matched H.264 cache)
  struct ProxyJob {
    VideoEngine *self = nullptr;
    std::wstring srcPath;
    std::wstring dstPath;
    UINT targetW = 0;
    UINT targetH = 0;
    int targetFps = 24;
  };
  HANDLE m_proxyThread = nullptr;
  std::atomic<bool> m_proxyCancel{false};
  std::wstring m_proxyActiveDst;
  std::wstring m_proxyFailedDst;
  std::wstring m_activePlaybackPath;
};
