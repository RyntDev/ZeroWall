#pragma once

#include <windows.h>

#include <string>
#include <vector>

#include "audio_spectrum.h"
#include "media_controller.h"

namespace Gdiplus {
class Bitmap;
class Font;
}

struct IDWriteFactory;
struct IDWriteTextFormat;
struct IDWriteRenderingParams;
struct IDWriteInlineObject;

class PodDropTarget;

enum class PodStyle : int {
    ObsidianHud = 0,
    ChamferStealth = 1,
    FrostedGhost = 2,
    MinimalHud = 6,        // Borderless Tactical HUD matching Floating Widget
};

enum class WidgetModel : int {
    HudTelemetry = 0,      // HUD Jam + Telemetri (default)
    HeroClock = 1,         // Mond Editorial (Jam Besar Minimalis)
    AnalogClock = 2,       // Jam Analog Presisi
    SystemMonitor = 3,     // Monitor Sistem (CPU / RAM / BAT)
    CompactStrip = 4,      // Ringkas (1 Baris Minimal)
    JapaneseModern = 5,    // Jam Jepang Editorial (Kanji Bold)
    JapaneseVertical = 6,  // Jam Jepang Vertikal (Tategaki / Anime Pillar)
    MusicPlayer = 7,       // Pemutar Musik (Now Playing + Gelombang Live + Kontrol)
    ClockMusic = 8,        // Jam + Musik (All-in-One + Gelombang Live)
    FlipClock = 9,         // Jam Flip Mekanik (Split-Flap Cards)
    AudioVisualizer = 10,  // Visualizer Audio (36-Band Live Mirrored Spectrum)
    WeeklyCalendar = 11,   // Kalender Mingguan (7-Hari Strip + Jam)
};

inline bool IsMusicWidgetModel(WidgetModel m) {
    return m == WidgetModel::MusicPlayer || m == WidgetModel::ClockMusic;
}

inline bool IsAudioWidgetModel(WidgetModel m) {
    return m == WidgetModel::MusicPlayer || m == WidgetModel::ClockMusic ||
           m == WidgetModel::AudioVisualizer;
}

enum class WidgetAnchor : int {
    DockedPod = 0,         // Menyatu dengan Pod
    Free = 1,              // Terpisah (Geser Bebas)
    Center = 2,            // Tengah Layar
    TopCenter = 3,         // Tengah Atas
    TopLeft = 4,           // Kiri Atas
    TopRight = 5,          // Kanan Atas
    BottomLeft = 6,        // Kiri Bawah
    BottomRight = 7,       // Kanan Bawah
};

inline bool IsMinimalHudStyle(PodStyle s) {
    return s == PodStyle::MinimalHud;
}

enum class AppCategory : int {
    All = 0,
    Game = 1,
    Browser = 2,
    Video = 3,
    Audio = 4,
    Design = 5,
    Code = 6,
    Office = 7,
    Tools = 8,
    Folder = 9,
    Other = 10,
};

enum class DropActionKind : int {
    None = 0,
    AddToPod = 1,
    Reorder = 2,
    OpenWithApp = 3,
    MoveToFolder = 4,
    SendToRecycleBin = 5,
};

struct PodItem {
    std::wstring path;
    std::wstring label;
    std::wstring originalDesktopPath;
    AppCategory category = AppCategory::Other;
    bool customCategory = false;
};

struct PodGroup {
    std::wstring name;
    int x = -1;
    int y = -1;
    float normX = -1.0f;  // Resolution-independent anchor [0..1] in work area
    float normY = -1.0f;
    std::vector<PodItem> items;

    HWND hwnd = nullptr;
    PodDropTarget* dropTarget = nullptr;

    AppCategory activeCategory = AppCategory::All;
    int catScrollX = 0;
    float catScrollVisualX = 0.0f;
    float catScrollVelX = 0.0f;
    float pillVisualX = -1.0f;  // Strip-local X of sliding underline (Minimal HUD)
    float pillVisualW = 0.0f;
    float pillVelX = 0.0f;
    float pillVelW = 0.0f;
    int hoverCatIdx = -1;  // Index into visible category strip (-2 = left arrow, -3 = right arrow)
    bool draggingCatStrip = false;
    bool movedCatStrip = false;
    int catDragStartScrollX = 0;
    int pendingCatClickIdx = -1;

    int hoverItem = -1;       // Real index into items[]
    int selectedItem = -1;    // Real index into items[]
    int dragTargetItem = -1;  // Real index into items[]
    DropActionKind dragAction = DropActionKind::None;
    bool dragOverActive = false;

    bool draggingPod = false;
    bool movedPodDuringDrag = false;
    bool pendingGridGesture = false;
    bool swipingCategory = false;
    bool swipingCategoryRmb = false;
    bool movedCategorySwipe = false;
    float gridSwipeOffsetX = 0.0f;
    float gridSwipeTargetX = 0.0f;
    float gridSwipeVelX = 0.0f;
    float dragLastOffsetX = 0.0f;
    ULONGLONG dragLastMoveTick = 0;
    bool gridSwipeAnimating = false;
    bool hwheelActive = false;
    int hwheelLastDir = 0;
    ULONGLONG lastHwheelMsgTick = 0;
    ULONGLONG lastSwipeAnimTick = 0;
    ULONGLONG lastSwipeRenderTick = 0;
    ULONGLONG hwheelSnapCooldownUntil = 0;
    bool draggingCurtainY = false;
    bool draggingCurtainX = false;
    bool movedCurtainDuringDrag = false;
    bool handleYHovered = false;
    bool handleXHovered = false;
    bool moveGripHovered = false;
    float curtainProgressY = 1.0f;  // 1.0 = open vertically, 0.0 = rolled down to bottom bar
    float curtainTargetY = 1.0f;
    float curtainVelY = 0.0f;
    float curtainProgressX = 1.0f;  // 1.0 = open horizontally, 0.0 = rolled sideways to edge bar
    float curtainTargetX = 1.0f;
    float curtainVelX = 0.0f;
    float curtainDragStartProgress = 1.0f;
    bool curtainAnimating = false;
    ULONGLONG lastCurtainAnimTick = 0;
    int pendingItemDrag = -1;  // Real index into items[]
    POINT dragStartScreen{};
    POINT dragOriginPos{};
    int scrollY = 0;

    // Persistent DIB back-buffer for zero-allocation 60-100 FPS UpdateLayeredWindow
    HDC backDc = nullptr;
    HBITMAP backDib = nullptr;
    HGDIOBJ backOldBmp = nullptr;
    void* backBits = nullptr;
    int backW = 0;
    int backH = 0;

    // Temporary motion caches (created only while swiping/sliding curtain, freed on idle!)
    struct CachedPageBmp {
        bool valid = false;
        AppCategory category = AppCategory::All;
        int scrollY = 0;
        int width = 0;
        int height = 0;
        HDC hdc = nullptr;
        HBITMAP dib = nullptr;
        HGDIOBJ oldBmp = nullptr;
        void* bits = nullptr;
        Gdiplus::Bitmap* bmp = nullptr;
    };
    CachedPageBmp pageCache[2]{};
    int pageCacheNextSlot = 0;
    Gdiplus::Bitmap* bgCache = nullptr;
    int bgCacheW = 0;
    int bgCacheH = 0;
    PodStyle bgCacheStyle = PodStyle::ObsidianHud;
};

class DesktopPodsManager {
public:
    DesktopPodsManager() = default;
    ~DesktopPodsManager();

    DesktopPodsManager(const DesktopPodsManager&) = delete;
    DesktopPodsManager& operator=(const DesktopPodsManager&) = delete;

    bool Initialize(HINSTANCE hInstance, HWND ownerNotifyHwnd);
    void Shutdown();

    bool IsEnabled() const { return m_enabled; }
    void SetEnabled(bool enabled);

    PodStyle GetStyle() const { return m_style; }
    void SetStyle(PodStyle style);

    bool IsPositionLocked() const { return m_positionLocked; }
    void SetPositionLocked(bool locked);

    bool IsMoveFromDesktopEnabled() const { return m_moveFromDesktop; }
    void SetMoveFromDesktopEnabled(bool enable);

    bool IsClockEnabled() const { return m_showClock; }
    void SetClockEnabled(bool enabled);

    bool IsClockDetached() const { return m_clockDetached; }
    void SetClockDetached(bool detached);
    void ResetClockPosition();

    WidgetModel GetWidgetModel() const { return m_widgetModel; }
    void SetWidgetModel(WidgetModel model);

    WidgetAnchor GetWidgetAnchor() const { return m_widgetAnchor; }
    void SetWidgetAnchor(WidgetAnchor anchor);

    int GetWidgetScalePercent() const { return m_widgetScalePercent; } // 75/100/125/150/175/200
    void SetWidgetScalePercent(int percent);

    int GetUiScalePercent() const { return m_uiScalePercent; }  // 0 = Auto (adaptive), 75/90/100/115/130
    void SetUiScalePercent(int percent);

    void SetTargetWorkArea(const RECT& workArea);

    void CreateNewPodInteractive();
    void ResetPositions();
    int RestoreAllItemsToDesktop();
    static int RestoreAllVaultItemsHeadless();
    void OnLanguageChanged();
    void OnDisplayOrShellChanged();
    void OnDesktopGuardTick(bool desktopVisible);
    void KeepDesktopIconsClearOfPods();
    void EnsurePodsAboveListView();

    static bool AreNativeDesktopIconsVisible();
    static void ToggleNativeDesktopIcons();

    DWORD OnOleDragUpdate(HWND hwnd, POINT screenPt, const std::vector<std::wstring>& draggedPaths, bool active);
    DWORD OnOleDrop(HWND hwnd, POINT screenPt, const std::vector<std::wstring>& droppedPaths);

private:
    static LRESULT CALLBACK PodWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK ClockWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    void LoadFromIni();
    void SaveToIni() const;
    std::wstring GetPodsIniPath() const;
    std::wstring GetVaultDirectory() const;

    void RebuildPodWindows();
    void DestroyPodWindows();
    void CreatePodWindow(size_t idx);
    void AttachPodToDesktop(size_t idx);
    void PositionPodWindow(size_t idx);
    void RenderPod(size_t idx);
    void RenderAllPods();

    void CreateClockWindow();
    void DestroyClockWindow();
    void AttachClockToDesktop();
    void GetClockRect(int& outX, int& outY, int& outW, int& outH) const;
    void PositionClockWindow();
    void UpdateClockNormalizedAnchor();
    void UpdateClockInteractivity();
    void ShowClockMenu();
    bool EnsureClockBackBuffer(int w, int h);
    void ReleaseClockBackBuffer();
    void SampleSystemStats(bool force);
    void SyncAudioVisualizerState();
    void ScheduleNextClockTick();
    void UpdateClock(bool forceRender);
    void RenderClock();
    float GetWidgetScale() const;
    int WS(int px) const;
    int HitTestMusicButton(int x, int y) const; // -1=none, 0=prev, 1=play/pause, 2=next

    void GetPodMetrics(int& outW, int& outH, int& outCellW, int& outCellH,
                       int& outGridLeft, int& outCatTop, int& outCatH, int& outGridTop) const;
    int GetCollapsedThickness() const;
    bool IsPodAnchoredRight(size_t idx) const;
    void GetCurrentPodRect(size_t idx, int& outX, int& outY, int& outW, int& outH) const;
    bool HitTestCurtainHandleY(size_t idx, int y) const;
    bool HitTestCurtainHandleX(size_t idx, int x, int y) const;
    bool HitTestPodMoveGrip(size_t idx, int x, int y) const;
    void StartCurtainAnimation(size_t idx, float targetX, float targetY);
    void StepCurtainAnimation(size_t idx);

    std::vector<AppCategory> GetVisibleCategories(size_t idx) const;
    std::vector<int> GetFilteredItemIndices(size_t idx) const;
    int GetMaxCategoryScroll(size_t idx) const;
    void EnsureActiveCategoryPillVisible(size_t idx);
    bool SwitchCategoryByOffset(size_t idx, int delta, bool animate);
    void StartGridSwipeAnimation(size_t idx);
    void StepGridSwipeAnimation(size_t idx);
    void SettleHwheelSwipe(size_t idx);
    void FinishGridCategorySwipe(size_t idx, int dx);
    int HitTestCategoryTab(size_t idx, int x, int y) const;
    bool IsPointInCategoryStrip(size_t idx, int y) const;

    int GetMaxScroll(size_t idx) const;
    int HitTestItem(size_t idx, int x, int y) const;

    DropActionKind EvaluateDropAction(size_t podIdx, int targetRealItem,
                                      const std::vector<std::wstring>& paths) const;
    void BeginItemOleDrag(size_t podIdx, int realItemIdx);
    bool TryPositionDesktopIcon(const std::wstring& filePath, POINT desiredScreenPt);
    void ScheduleDesktopIconPlacement(const std::wstring& filePath, POINT desiredScreenPt);
    void ProcessPendingIconPlacement();
    bool IsPointInsideAnyPod(POINT screenPt) const;
    bool IsPointOverDesktopSurface(POINT screenPt) const;

    void AddItemsToGroup(size_t groupIdx, const std::vector<std::wstring>& paths);
    void RemoveItemFromGroup(size_t groupIdx, int realItemIdx, bool restoreToDesktop);
    void DeleteGroup(size_t groupIdx);
    void ShowPodMenu(size_t groupIdx, int realItemIdx);

    void LaunchItem(const std::wstring& path);
    void LaunchOpenWith(const std::wstring& appPath, const std::vector<std::wstring>& files);
    void MoveFilesIntoFolder(const std::wstring& folderPath, const std::vector<std::wstring>& files);
    void SendFilesToRecycleBin(const std::vector<std::wstring>& files);
    void RevealItemInExplorer(const std::wstring& path);

    Gdiplus::Bitmap* GetCachedIcon(const std::wstring& path);
    void ClearIconCache();
    void EnsureFonts();
    void ClearFonts();
    bool EnsureTextEngine();
    void ReleaseTextEngine();
    int MeasureCategoryPillWidth(const wchar_t* text, float sc) const;
    bool EnsurePodBackBuffer(PodGroup& g, int w, int h);
    void ReleasePodBackBuffer(PodGroup& g);
    void ClearPodMotionCaches(PodGroup& g);
    Gdiplus::Bitmap* GetOrBuildPageBitmap(size_t idx, AppCategory cat, int scrollY, int pageW, int gridH);
    bool EnsureStaticShellCache(size_t idx, int w, int h);
    void ComputeCategoryPillTarget(size_t idx, float& outX, float& outW) const;
    bool IsAnyPodAnimating() const;

    int FindPodIndexByHwnd(HWND hwnd) const;
    RECT GetActiveWorkArea() const;
    void UpdatePodNormalizedAnchor(size_t idx);
    void ApplyNormalizedPositions();
    void RefreshDpiScale();
    float GetDpiScale() const;
    int S(int px) const;

    HINSTANCE m_hInstance = nullptr;
    HWND m_notifyHwnd = nullptr;
    HWND m_defViewParent = nullptr;
    ULONG_PTR m_gdiplusToken = 0;
    bool m_classesRegistered = false;

    bool m_enabled = true;
    PodStyle m_style = PodStyle::ObsidianHud;
    bool m_positionLocked = false;
    bool m_moveFromDesktop = true;
    bool m_showClock = true;
    bool m_desktopVisible = true;
    int m_uiScalePercent = 0;  // 0 = Auto (adaptive across resolutions)
    bool m_hasCustomWorkArea = false;
    RECT m_targetWorkArea{};
    int m_savedWorkW = 0;
    int m_savedWorkH = 0;

    int m_internalDragPod = -1;
    int m_internalDragItem = -1;  // Real index into items[]
    bool m_internalDragHandled = false;

    struct PendingDesktopPlace {
        std::wstring filePath;
        POINT desiredPt{};
        int retriesLeft = 0;
    };
    std::vector<PendingDesktopPlace> m_pendingPlacements;
    int m_guardTickCounter = 0;
    int m_lastDesktopIconCount = -1;
    mutable float m_cachedDpiScale = 0.0f;

    std::vector<PodGroup> m_groups;

    struct IconCacheEntry {
        std::wstring key;
        Gdiplus::Bitmap* bmp = nullptr;
    };
    std::vector<IconCacheEntry> m_iconCache;

    float m_cachedFontDpi = 0.0f;
    Gdiplus::Font* m_fontItem = nullptr;
    Gdiplus::Font* m_fontCat = nullptr;
    Gdiplus::Font* m_fontCatActive = nullptr;
    Gdiplus::Font* m_fontArrow = nullptr;

    // Pure DirectWrite-to-DIB typography engine (zero d2d1.dll / D3D10Warp.dll overhead!)
    IDWriteFactory* m_dwFactory = nullptr;
    IDWriteRenderingParams* m_dwAppleParams = nullptr;
    IDWriteTextFormat* m_dwItemFmt = nullptr;
    IDWriteTextFormat* m_dwCatFmt = nullptr;
    IDWriteTextFormat* m_dwCatActiveFmt = nullptr;
    IDWriteTextFormat* m_dwArrowFmt = nullptr;
    IDWriteTextFormat* m_dwClockTimeFmt = nullptr;
    IDWriteTextFormat* m_dwClockSecFmt = nullptr;
    IDWriteTextFormat* m_dwClockMetaFmt = nullptr;
    IDWriteTextFormat* m_dwClockStatLblFmt = nullptr;
    IDWriteTextFormat* m_dwClockStatValFmt = nullptr;
    IDWriteTextFormat* m_dwHeroTimeFmt = nullptr;
    IDWriteTextFormat* m_dwHeroDateFmt = nullptr;
    IDWriteTextFormat* m_dwCompactTimeFmt = nullptr;
    IDWriteTextFormat* m_dwMondDayFmt = nullptr;
    IDWriteTextFormat* m_dwJpMetaFmt = nullptr;
    IDWriteTextFormat* m_dwJpTimeFmt = nullptr;
    IDWriteTextFormat* m_dwJpVertFmt = nullptr;
    IDWriteTextFormat* m_dwMusicTitleFmt = nullptr;
    IDWriteTextFormat* m_dwMusicArtistFmt = nullptr;
    IDWriteTextFormat* m_dwFlipDigitFmt = nullptr;
    IDWriteTextFormat* m_dwCalDayFmt = nullptr;
    IDWriteTextFormat* m_dwCalNumFmt = nullptr;
    IDWriteInlineObject* m_dwEllipsis = nullptr;
    IDWriteInlineObject* m_dwMusicEllipsis = nullptr;
    std::wstring m_appleFontFamily;
    std::wstring m_clockDisplayFontFamily;
    std::wstring m_jpFontFamily;
    std::wstring m_mondFontFamily;
    std::vector<BYTE> m_dwAlphaScratch;

    // Floating Widget overlay (docked to Pod 0 or detached anywhere/snapped to center/corners)
    HWND m_clockHwnd = nullptr;
    WidgetModel m_widgetModel = WidgetModel::HudTelemetry;
    WidgetAnchor m_widgetAnchor = WidgetAnchor::DockedPod;
    int m_widgetScalePercent = 100; // Independent Widget zoom: 75..200%
    float m_cachedWidgetFontScale = 0.0f;
    bool m_clockDetached = false;
    int m_clockX = -1;
    int m_clockY = -1;
    float m_clockNormX = -1.0f;
    float m_clockNormY = -1.0f;
    bool m_draggingClock = false;
    bool m_movedClockDuringDrag = false;
    bool m_clockHovered = false;
    int m_musicHoverBtn = -1; // -1=none, 0=prev, 1=play/pause, 2=next
    POINT m_clockDragStartScreen{};
    POINT m_clockDragOrigin{};
    MediaController m_media;
    MediaSnapshot m_mediaSnap{};
    AudioSpectrum m_spectrum;
    bool m_wasSpectrumActive = false;
    HDC m_clockBackDc = nullptr;
    HBITMAP m_clockBackDib = nullptr;
    HGDIOBJ m_clockBackOldBmp = nullptr;
    void* m_clockBackBits = nullptr;
    int m_clockBackW = 0;
    int m_clockBackH = 0;
    int m_clockLastYear = -1;
    int m_clockLastMonth = -1;
    int m_clockLastDay = -1;
    int m_clockLastHour = -1;
    int m_clockLastMinute = -1;
    int m_clockLastSecond = -1;
    int m_cpuPercent = 0;
    int m_ramPercent = 0;
    float m_ramUsedGb = 0.0f;
    float m_ramTotalGb = 0.0f;
    int m_batteryPercent = -1;
    bool m_batteryCharging = false;
    bool m_hasCpuPrev = false;
    uint64_t m_prevIdleTime = 0;
    uint64_t m_prevKernelTime = 0;
    uint64_t m_prevUserTime = 0;
    ULONGLONG m_lastStatsSampleTick = 0;
};
