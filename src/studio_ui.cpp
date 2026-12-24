#include "studio_ui.h"

#include <commdlg.h>
#include <dwmapi.h>
#include <gdiplus.h>
#include <psapi.h>
#include <shellapi.h>
#include <shobjidl.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwctype>

#include "i18n.h"
#include "web_engine.h"

namespace {

constexpr wchar_t kStudioClassName[] = L"ZeroWall_StudioUI";
constexpr UINT_PTR kTimerRamRefresh = 201;

constexpr DWORD kDwmAttrDarkMode = 20;
constexpr DWORD kDwmAttrCornerPref = 33;
constexpr DWORD kDwmAttrCaptionColor = 35;
constexpr DWORD kDwmAttrBorderColor = 34;

std::wstring GetShortTitleFromPath(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    std::wstring name = (slash == std::wstring::npos) ? path : path.substr(slash + 1);
    size_t dot = name.find_last_of(L'.');
    if (dot != std::wstring::npos && dot > 0) {
        name = name.substr(0, dot);
    }
    return name;
}

bool IsSupportedVideoExt(const std::wstring& path) {
    size_t dot = path.find_last_of(L'.');
    if (dot == std::wstring::npos) return false;
    std::wstring ext = path.substr(dot);
    for (auto& c : ext) c = static_cast<wchar_t>(towlower(c));
    return (ext == L".mp4" || ext == L".mkv" || ext == L".mov" ||
            ext == L".wmv" || ext == L".m4v" || ext == L".avi" ||
            ext == L".webm" || ext == L".html" || ext == L".htm");
}

void AddRoundedRect(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
    float maxR = std::min(w, h) * 0.5f;
    r = std::min(r, maxR);
    if (r <= 0.5f) {
        path.AddRectangle(Gdiplus::RectF(x, y, w, h));
        return;
    }
    float d = r * 2.0f;
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

void FillRoundedRect(Gdiplus::Graphics& g, const Gdiplus::Brush& brush,
                     float x, float y, float w, float h, float r) {
    Gdiplus::GraphicsPath p;
    AddRoundedRect(p, x, y, w, h, r);
    g.FillPath(&brush, &p);
}

void DrawRoundedRect(Gdiplus::Graphics& g, const Gdiplus::Pen& pen,
                     float x, float y, float w, float h, float r) {
    Gdiplus::GraphicsPath p;
    AddRoundedRect(p, x, y, w, h, r);
    g.DrawPath(&pen, &p);
}

Gdiplus::LinearGradientBrush* CreateRainbowBrush(float x, float y, float w, float h, BYTE alpha = 255) {
    auto* brush = new Gdiplus::LinearGradientBrush(
        Gdiplus::PointF(x, y),
        Gdiplus::PointF(x + std::max(1.0f, w), y + std::max(1.0f, h)),
        Gdiplus::Color(alpha, 255, 78, 92),
        Gdiplus::Color(alpha, 168, 85, 247));
    Gdiplus::Color colors[6] = {
        Gdiplus::Color(alpha, 255, 72, 92),
        Gdiplus::Color(alpha, 255, 196, 46),
        Gdiplus::Color(alpha, 52, 232, 118),
        Gdiplus::Color(alpha, 34, 211, 238),
        Gdiplus::Color(alpha, 82, 128, 255),
        Gdiplus::Color(alpha, 192, 76, 255),
    };
    Gdiplus::REAL pos[6] = {0.0f, 0.20f, 0.42f, 0.62f, 0.82f, 1.0f};
    brush->SetInterpolationColors(colors, pos, 6);
    return brush;
}

void DrawRainbowZeroMark(Gdiplus::Graphics& g, float x, float y, float size) {
    float cx = x + size * 0.5f;
    float cy = y + size * 0.5f;
    float rx = size * 0.27f;
    float ry = size * 0.36f;
    float stroke = std::max(2.2f, size * 0.16f);

    Gdiplus::GraphicsPath zeroPath;
    AddRoundedRect(zeroPath, cx - rx, cy - ry, rx * 2.0f, ry * 2.0f, rx);

    Gdiplus::LinearGradientBrush* glowBrush = CreateRainbowBrush(x, y, size, size, 75);
    Gdiplus::Pen glowPen(glowBrush, stroke * 1.6f);
    g.DrawPath(&glowPen, &zeroPath);
    delete glowBrush;

    Gdiplus::LinearGradientBrush* rb = CreateRainbowBrush(x, y, size, size, 255);
    Gdiplus::Pen ringPen(rb, stroke);
    g.DrawPath(&ringPen, &zeroPath);
    delete rb;
}

// Square-cornered minimalist toggle (NO circular dot anywhere)
void DrawMinimalToggle(Gdiplus::Graphics& g, float x, float y, float w, float h, bool on, bool hover) {
    float r = 4.0f;
    if (on) {
        Gdiplus::LinearGradientBrush* rb = CreateRainbowBrush(x, y, w, h, hover ? 255 : 230);
        FillRoundedRect(g, *rb, x, y, w, h, r);
        delete rb;
    } else {
        Gdiplus::SolidBrush bg(hover ? Gdiplus::Color(255, 44, 48, 62) : Gdiplus::Color(255, 30, 33, 44));
        FillRoundedRect(g, bg, x, y, w, h, r);
        Gdiplus::Pen border(Gdiplus::Color(255, 58, 63, 80), 1.0f);
        DrawRoundedRect(g, border, x, y, w, h, r);
    }

    float pad = 3.0f;
    float thumbW = w * 0.44f;
    float thumbH = h - pad * 2.0f;
    float thumbX = on ? (x + w - thumbW - pad) : (x + pad);
    Gdiplus::SolidBrush thumb(on ? Gdiplus::Color(255, 252, 253, 255) : Gdiplus::Color(255, 154, 162, 182));
    FillRoundedRect(g, thumb, thumbX, y + pad, thumbW, thumbH, 2.5f);
}

void DrawChevronDown(Gdiplus::Graphics& g, float cx, float cy, float sz, const Gdiplus::Color& col, bool flipped) {
    Gdiplus::Pen pen(col, std::max(1.3f, sz * 0.22f));
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    float dy = flipped ? -sz * 0.28f : sz * 0.28f;
    Gdiplus::PointF pts[3] = {
        {cx - sz * 0.5f, cy - dy},
        {cx, cy + dy},
        {cx + sz * 0.5f, cy - dy}
    };
    g.DrawLines(&pen, pts, 3);
}

void DrawPodStylePreview(Gdiplus::Graphics& g, PodStyle st, float x, float y, float w, float h) {
    if (st == PodStyle::MinimalHud) {
        Gdiplus::Pen linePen(Gdiplus::Color(150, 225, 232, 245), 1.0f);
        g.DrawLine(&linePen, x + w * 0.16f, y + h * 0.28f, x + w * 0.56f, y + h * 0.28f);
        Gdiplus::SolidBrush tile(Gdiplus::Color(70, 255, 255, 255));
        for (int c = 0; c < 3; ++c) {
            FillRoundedRect(g, tile, x + w * (0.16f + c * 0.24f), y + h * 0.44f, w * 0.18f, h * 0.34f, 3.0f);
        }
    } else if (st == PodStyle::ObsidianHud) {
        Gdiplus::SolidBrush bg(Gdiplus::Color(220, 14, 16, 22));
        FillRoundedRect(g, bg, x + w * 0.12f, y + h * 0.16f, w * 0.76f, h * 0.68f, 6.0f);
        Gdiplus::Pen bd(Gdiplus::Color(140, 160, 175, 200), 1.0f);
        DrawRoundedRect(g, bd, x + w * 0.12f, y + h * 0.16f, w * 0.76f, h * 0.68f, 6.0f);
        Gdiplus::SolidBrush tile(Gdiplus::Color(80, 255, 255, 255));
        for (int c = 0; c < 3; ++c) {
            FillRoundedRect(g, tile, x + w * (0.20f + c * 0.21f), y + h * 0.36f, w * 0.16f, h * 0.32f, 3.0f);
        }
    } else if (st == PodStyle::ChamferStealth) {
        float cut = 7.0f;
        float bx = x + w * 0.12f, by = y + h * 0.16f, bw = w * 0.76f, bh = h * 0.68f;
        Gdiplus::PointF pts[6] = {
            {bx + cut, by}, {bx + bw, by}, {bx + bw, by + bh - cut},
            {bx + bw - cut, by + bh}, {bx, by + bh}, {bx, by + cut}
        };
        Gdiplus::SolidBrush bg(Gdiplus::Color(225, 18, 20, 26));
        g.FillPolygon(&bg, pts, 6);
        Gdiplus::Pen bd(Gdiplus::Color(165, 195, 210, 230), 1.0f);
        g.DrawPolygon(&bd, pts, 6);
        Gdiplus::SolidBrush tile(Gdiplus::Color(85, 220, 232, 248));
        for (int c = 0; c < 3; ++c) {
            g.FillRectangle(&tile, x + w * (0.20f + c * 0.21f), y + h * 0.36f, w * 0.16f, h * 0.32f);
        }
    } else {
        Gdiplus::SolidBrush bg(Gdiplus::Color(65, 235, 240, 255));
        FillRoundedRect(g, bg, x + w * 0.12f, y + h * 0.16f, w * 0.76f, h * 0.68f, 8.0f);
        Gdiplus::Pen bd(Gdiplus::Color(110, 255, 255, 255), 1.0f);
        DrawRoundedRect(g, bd, x + w * 0.12f, y + h * 0.16f, w * 0.76f, h * 0.68f, 8.0f);
        Gdiplus::SolidBrush tile(Gdiplus::Color(95, 255, 255, 255));
        for (int c = 0; c < 3; ++c) {
            FillRoundedRect(g, tile, x + w * (0.20f + c * 0.21f), y + h * 0.36f, w * 0.16f, h * 0.32f, 4.0f);
        }
    }
}

void DrawWidgetMiniPreview(Gdiplus::Graphics& g, WidgetModel m, const Gdiplus::Font& miniFont,
                           float x, float y, float w, float h) {
    Gdiplus::SolidBrush fg(Gdiplus::Color(235, 240, 245, 255));
    Gdiplus::SolidBrush dim(Gdiplus::Color(135, 180, 192, 214));
    Gdiplus::StringFormat sf;
    sf.SetAlignment(Gdiplus::StringAlignmentCenter);
    sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    Gdiplus::RectF box(x, y, w, h);

    switch (m) {
        case WidgetModel::HudTelemetry:
            g.DrawString(L"09:41", -1, &miniFont, Gdiplus::RectF(x, y, w, h * 0.62f), &sf, &fg);
            g.FillRectangle(&dim, x + w * 0.18f, y + h * 0.72f, w * 0.18f, 3.0f);
            g.FillRectangle(&dim, x + w * 0.41f, y + h * 0.72f, w * 0.18f, 3.0f);
            g.FillRectangle(&dim, x + w * 0.64f, y + h * 0.72f, w * 0.18f, 3.0f);
            break;
        case WidgetModel::HeroClock:
            g.DrawString(L"THURSDAY", -1, &miniFont, Gdiplus::RectF(x, y + h * 0.08f, w, h * 0.38f), &sf, &dim);
            g.DrawString(L"09:41", -1, &miniFont, Gdiplus::RectF(x, y + h * 0.42f, w, h * 0.48f), &sf, &fg);
            break;
        case WidgetModel::FlipClock: {
            Gdiplus::SolidBrush card(Gdiplus::Color(120, 42, 46, 60));
            FillRoundedRect(g, card, x + w * 0.18f, y + h * 0.18f, w * 0.28f, h * 0.64f, 4.0f);
            FillRoundedRect(g, card, x + w * 0.54f, y + h * 0.18f, w * 0.28f, h * 0.64f, 4.0f);
            g.DrawString(L"09", -1, &miniFont, Gdiplus::RectF(x + w * 0.18f, y + h * 0.18f, w * 0.28f, h * 0.64f), &sf, &fg);
            g.DrawString(L"41", -1, &miniFont, Gdiplus::RectF(x + w * 0.54f, y + h * 0.18f, w * 0.28f, h * 0.64f), &sf, &fg);
            break;
        }
        case WidgetModel::AnalogClock: {
            float r = std::min(w, h) * 0.34f;
            float cx = x + w * 0.5f, cy = y + h * 0.5f;
            Gdiplus::Pen ring(Gdiplus::Color(200, 225, 235, 250), 1.6f);
            g.DrawEllipse(&ring, cx - r, cy - r, r * 2.0f, r * 2.0f);
            g.DrawLine(&ring, cx, cy, cx, cy - r * 0.65f);
            g.DrawLine(&ring, cx, cy, cx + r * 0.5f, cy + r * 0.2f);
            break;
        }
        case WidgetModel::WeeklyCalendar: {
            Gdiplus::SolidBrush hi(Gdiplus::Color(220, 240, 246, 255));
            for (int i = 0; i < 7; ++i) {
                float bx = x + w * (0.10f + i * 0.118f);
                FillRoundedRect(g, i == 3 ? hi : dim, bx, y + h * 0.26f, w * 0.085f, h * 0.48f, 2.0f);
            }
            break;
        }
        case WidgetModel::SystemMonitor: {
            float barW = w * 0.64f;
            float bx = x + w * 0.18f;
            const float fill[3] = {0.35f, 0.68f, 0.86f};
            for (int i = 0; i < 3; ++i) {
                float by = y + h * (0.24f + i * 0.23f);
                FillRoundedRect(g, dim, bx, by, barW, 4.0f, 2.0f);
                FillRoundedRect(g, fg, bx, by, barW * fill[i], 4.0f, 2.0f);
            }
            break;
        }
        case WidgetModel::CompactStrip:
            g.DrawString(Tr(L"09:41  24 DEC", L"09:41  24 DES"), -1, &miniFont, box, &sf, &fg);
            break;
        case WidgetModel::JapaneseModern:
            g.DrawString(L"木曜日 09:41", -1, &miniFont, box, &sf, &fg);
            break;
        case WidgetModel::JapaneseVertical:
            g.DrawString(L"十二月", -1, &miniFont, box, &sf, &fg);
            break;
        case WidgetModel::MusicPlayer: {
            const float bars[7] = {0.3f, 0.65f, 0.9f, 0.5f, 0.8f, 0.45f, 0.25f};
            for (int i = 0; i < 7; ++i) {
                float bh = h * 0.54f * bars[i];
                float bx = x + w * (0.22f + i * 0.085f);
                FillRoundedRect(g, fg, bx, y + h * 0.5f - bh * 0.5f, 3.5f, bh, 1.5f);
            }
            break;
        }
        case WidgetModel::ClockMusic: {
            g.DrawString(L"09:41", -1, &miniFont, Gdiplus::RectF(x, y + h * 0.06f, w, h * 0.48f), &sf, &fg);
            const float bars[9] = {0.3f, 0.7f, 1.0f, 0.6f, 0.85f, 0.4f, 0.9f, 0.55f, 0.3f};
            for (int i = 0; i < 9; ++i) {
                float bh = h * 0.26f * bars[i];
                float bx = x + w * (0.18f + i * 0.075f);
                FillRoundedRect(g, dim, bx, y + h * 0.86f - bh, 3.0f, bh, 1.0f);
            }
            break;
        }
        case WidgetModel::AudioVisualizer: {
            const float bars[11] = {0.25f, 0.55f, 0.85f, 0.6f, 0.95f, 1.0f, 0.75f, 0.9f, 0.5f, 0.7f, 0.3f};
            Gdiplus::LinearGradientBrush* rb = CreateRainbowBrush(x, y, w, h, 240);
            for (int i = 0; i < 11; ++i) {
                float bh = h * 0.68f * bars[i];
                float bx = x + w * (0.14f + i * 0.068f);
                FillRoundedRect(g, *rb, bx, y + h * 0.5f - bh * 0.5f, 3.5f, bh, 1.5f);
            }
            delete rb;
            break;
        }
    }
}

Gdiplus::Bitmap* LoadPngThumbnailCopy(const std::wstring& pngPath) {
    if (pngPath.empty() || GetFileAttributesW(pngPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        return nullptr;
    }
    Gdiplus::Bitmap src(pngPath.c_str());
    if (src.GetLastStatus() != Gdiplus::Ok || src.GetWidth() == 0 || src.GetHeight() == 0) {
        return nullptr;
    }
    UINT w = src.GetWidth();
    UINT h = src.GetHeight();
    UINT tw = std::min<UINT>(w, 480u);
    UINT th = std::max<UINT>(1u, static_cast<UINT>(std::lround(static_cast<double>(h) * tw / w)));
    auto* copy = new Gdiplus::Bitmap(static_cast<INT>(tw), static_cast<INT>(th), PixelFormat32bppPARGB);
    Gdiplus::Graphics cg(copy);
    cg.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    cg.DrawImage(&src, 0, 0, static_cast<INT>(tw), static_cast<INT>(th));
    return copy;
}

Gdiplus::Bitmap* ExtractShellThumbnail(const std::wstring& path, int targetW, int targetH) {
    if (path.empty() || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        return nullptr;
    }
    IShellItemImageFactory* factory = nullptr;
    HRESULT hr = SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&factory));
    if (FAILED(hr) || !factory) {
        return nullptr;
    }
    SIZE sz{targetW, targetH};
    HBITMAP hbmp = nullptr;
    hr = factory->GetImage(sz, SIIGBF_BIGGERSIZEOK | SIIGBF_THUMBNAILONLY, &hbmp);
    if (FAILED(hr) || !hbmp) {
        hr = factory->GetImage(sz, SIIGBF_BIGGERSIZEOK, &hbmp);
    }
    factory->Release();
    if (FAILED(hr) || !hbmp) {
        return nullptr;
    }

    BITMAP bm{};
    Gdiplus::Bitmap* result = nullptr;
    if (GetObjectW(hbmp, sizeof(bm), &bm) > 0 && bm.bmWidth > 0 && bm.bmHeight > 0) {
        Gdiplus::Bitmap src(hbmp, nullptr);
        if (src.GetLastStatus() == Gdiplus::Ok) {
            result = new Gdiplus::Bitmap(bm.bmWidth, bm.bmHeight, PixelFormat32bppPARGB);
            Gdiplus::Graphics cg(result);
            cg.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            cg.DrawImage(&src, 0, 0, bm.bmWidth, bm.bmHeight);
        }
    }
    DeleteObject(hbmp);
    return result;
}

const wchar_t* AnchorDisplayName(WidgetAnchor a) {
    switch (a) {
        case WidgetAnchor::DockedPod:   return Tr(L"Docked to Pod", L"Menyatu Pod");
        case WidgetAnchor::Center:      return Tr(L"Center", L"Tengah");
        case WidgetAnchor::TopCenter:   return Tr(L"Top Center", L"Tengah Atas");
        case WidgetAnchor::TopLeft:     return Tr(L"Top Left", L"Kiri Atas");
        case WidgetAnchor::TopRight:    return Tr(L"Top Right", L"Kanan Atas");
        case WidgetAnchor::BottomLeft:  return Tr(L"Bottom Left", L"Kiri Bawah");
        case WidgetAnchor::BottomRight: return Tr(L"Bottom Right", L"Kanan Bawah");
        case WidgetAnchor::Free:        return Tr(L"Free", L"Bebas");
    }
    return Tr(L"Docked to Pod", L"Menyatu Pod");
}

const wchar_t* WidgetCardLabel(WidgetModel m) {
    switch (m) {
        case WidgetModel::HudTelemetry:     return Tr(L"HUD Telemetry", L"HUD Telemetri");
        case WidgetModel::HeroClock:        return L"Mond Editorial";
        case WidgetModel::FlipClock:        return Tr(L"Flip Clock", L"Jam Flip");
        case WidgetModel::AnalogClock:      return Tr(L"Analog Clock", L"Jam Analog");
        case WidgetModel::WeeklyCalendar:   return Tr(L"Calendar", L"Kalender");
        case WidgetModel::SystemMonitor:    return Tr(L"System Monitor", L"Monitor Sistem");
        case WidgetModel::CompactStrip:     return Tr(L"Compact", L"Ringkas");
        case WidgetModel::JapaneseModern:   return Tr(L"Japanese Modern", L"Jepang Modern");
        case WidgetModel::JapaneseVertical: return Tr(L"Japanese Vertical", L"Jepang Vertikal");
        case WidgetModel::MusicPlayer:      return Tr(L"Music Player", L"Pemutar Musik");
        case WidgetModel::ClockMusic:       return Tr(L"Clock + Music", L"Jam + Musik");
        case WidgetModel::AudioVisualizer:  return L"Visualizer";
    }
    return L"HUD Telemetry";
}

}  // namespace

StudioUI::~StudioUI() {
    Close();
    if (m_gdiplusToken) {
        Gdiplus::GdiplusShutdown(m_gdiplusToken);
        m_gdiplusToken = 0;
    }
}

void StudioUI::Configure(HINSTANCE hInstance, const StudioUiCallbacks& callbacks) {
    m_hInstance = hInstance;
    m_cb = callbacks;
}

float StudioUI::DpiScale() const {
    UINT dpi = 96;
    if (m_hwnd) {
        HMODULE u32 = GetModuleHandleW(L"user32.dll");
        if (u32) {
            using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
            auto fn = reinterpret_cast<GetDpiForWindowFn>(GetProcAddress(u32, "GetDpiForWindow"));
            if (fn) dpi = fn(m_hwnd);
        }
    }
    return std::max(1.0f, static_cast<float>(dpi) / 96.0f);
}

int StudioUI::S(int px) const {
    return static_cast<int>(std::lround(px * DpiScale()));
}

bool StudioUI::IsOpen() const {
    return m_hwnd && IsWindow(m_hwnd);
}

void StudioUI::Show() {
    if (m_hwnd && IsWindow(m_hwnd)) {
        if (IsIconic(m_hwnd)) {
            ShowWindow(m_hwnd, SW_RESTORE);
        }
        SetForegroundWindow(m_hwnd);
        Refresh();
        return;
    }

    if (!m_gdiplusToken) {
        Gdiplus::GdiplusStartupInput gsi;
        Gdiplus::GdiplusStartup(&m_gdiplusToken, &gsi, nullptr);
    }

    if (!m_classRegistered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = WndProc;
        wc.hInstance = m_hInstance;
        wc.hIcon = static_cast<HICON>(LoadImageW(m_hInstance, MAKEINTRESOURCEW(101),
                                                 IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR));
        wc.hIconSm = static_cast<HICON>(LoadImageW(m_hInstance, MAKEINTRESOURCEW(101),
                                                   IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR));
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;
        wc.lpszClassName = kStudioClassName;
        RegisterClassExW(&wc);
        m_classRegistered = true;
    }

    POINT pt{};
    GetCursorPos(&pt);
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    RECT work{0, 0, 1280, 720};
    if (GetMonitorInfoW(mon, &mi)) {
        work = mi.rcWork;
    }

    HDC sdc = GetDC(nullptr);
    float initScale = sdc ? std::max(1.0f, static_cast<float>(GetDeviceCaps(sdc, LOGPIXELSX)) / 96.0f) : 1.0f;
    if (sdc) ReleaseDC(nullptr, sdc);

    int w = std::min(static_cast<int>(std::lround(840 * initScale)),
                     static_cast<int>(work.right - work.left - 48));
    int h = std::min(static_cast<int>(std::lround(560 * initScale)),
                     static_cast<int>(work.bottom - work.top - 48));
    int x = work.left + ((work.right - work.left) - w) / 2;
    int y = work.top + ((work.bottom - work.top) - h) / 2;

    m_scrollY = 0;
    m_hoverIdx = -1;
    m_hoverCardIdx = -1;
    m_openDropdown = DropdownId::None;

    m_hwnd = CreateWindowExW(
        WS_EX_APPWINDOW,
        kStudioClassName,
        L"ZeroWall",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        x, y, w, h,
        nullptr, nullptr, m_hInstance, this);

    if (!m_hwnd) return;

    BOOL dark = TRUE;
    DwmSetWindowAttribute(m_hwnd, kDwmAttrDarkMode, &dark, sizeof(dark));
    DWORD corner = 2;
    DwmSetWindowAttribute(m_hwnd, kDwmAttrCornerPref, &corner, sizeof(corner));
    COLORREF captionCol = RGB(14, 15, 21);
    DwmSetWindowAttribute(m_hwnd, kDwmAttrCaptionColor, &captionCol, sizeof(captionCol));
    COLORREF borderCol = RGB(36, 40, 54);
    DwmSetWindowAttribute(m_hwnd, kDwmAttrBorderColor, &borderCol, sizeof(borderCol));

    DragAcceptFiles(m_hwnd, TRUE);
    SetTimer(m_hwnd, kTimerRamRefresh, 2000, nullptr);

    ShowWindow(m_hwnd, SW_SHOWNORMAL);
    UpdateWindow(m_hwnd);
    SetForegroundWindow(m_hwnd);
}

void StudioUI::Close() {
    if (m_hwnd && IsWindow(m_hwnd)) {
        DestroyWindow(m_hwnd);
    }
    m_hwnd = nullptr;
    m_openDropdown = DropdownId::None;
    ReleaseBackBuffer();
    ClearThumbnails();
    m_hits.clear();
    m_cardRects.clear();
}

void StudioUI::Refresh() {
    if (m_hwnd && IsWindow(m_hwnd)) {
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }
}

void StudioUI::InvalidateWebThumbnails() {
    for (auto it = m_thumbs.begin(); it != m_thumbs.end();) {
        if (WebEngine::IsWebSource(it->path)) {
            if (it->bmp) {
                delete static_cast<Gdiplus::Bitmap*>(it->bmp);
            }
            it = m_thumbs.erase(it);
        } else {
            ++it;
        }
    }
    Refresh();
}

namespace {

struct WebUrlPromptState {
    HWND hwnd = nullptr;
    HWND editHwnd = nullptr;
    HFONT font = nullptr;
    HBRUSH bgBrush = nullptr;
    HBRUSH editBrush = nullptr;
    std::wstring result;
    bool accepted = false;
    bool done = false;
};

constexpr int kIdUrlEdit = 4001;
constexpr int kIdUrlBrowse = 4002;
constexpr int kIdUrlOk = 4003;
constexpr int kIdUrlCancel = 4004;

LRESULT CALLBACK WebUrlDialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<WebUrlPromptState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_NCCREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORDLG: {
            if (!st) break;
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetTextColor(hdc, RGB(230, 236, 248));
            SetBkColor(hdc, RGB(18, 20, 28));
            return reinterpret_cast<INT_PTR>(st->bgBrush);
        }
        case WM_CTLCOLOREDIT: {
            if (!st) break;
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetTextColor(hdc, RGB(244, 247, 252));
            SetBkColor(hdc, RGB(28, 31, 44));
            return reinterpret_cast<INT_PTR>(st->editBrush);
        }
        case WM_COMMAND: {
            if (!st) break;
            WORD id = LOWORD(wParam);
            if (id == kIdUrlOk || id == IDOK) {
                wchar_t buf[2048]{};
                GetWindowTextW(st->editHwnd, buf, static_cast<int>(std::size(buf)));
                std::wstring u = buf;
                while (!u.empty() && iswspace(u.front())) u.erase(u.begin());
                while (!u.empty() && iswspace(u.back())) u.pop_back();
                if (!u.empty()) {
                    if (!WebEngine::IsWebSource(u) && GetFileAttributesW(u.c_str()) == INVALID_FILE_ATTRIBUTES) {
                        u = L"https://" + u;
                    }
                    st->result = u;
                    st->accepted = true;
                    st->done = true;
                    DestroyWindow(hwnd);
                }
                return 0;
            }
            if (id == kIdUrlCancel || id == IDCANCEL) {
                st->done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            if (id == kIdUrlBrowse) {
                wchar_t fbuf[4096]{};
                OPENFILENAMEW ofn{};
                ofn.lStructSize = sizeof(ofn);
                ofn.hwndOwner = hwnd;
                ofn.lpstrFilter = L"HTML (*.html;*.htm)\0*.html;*.htm\0All (*.*)\0*.*\0";
                ofn.lpstrFile = fbuf;
                ofn.nMaxFile = static_cast<DWORD>(std::size(fbuf));
                ofn.lpstrTitle = Tr(L"Select HTML Wallpaper", L"Pilih Wallpaper HTML");
                ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER;
                if (GetOpenFileNameW(&ofn)) {
                    SetWindowTextW(st->editHwnd, fbuf);
                    SetFocus(st->editHwnd);
                }
                return 0;
            }
            break;
        }
        case WM_CLOSE:
            if (st) st->done = true;
            DestroyWindow(hwnd);
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

}  // namespace

bool StudioUI::PromptWebUrl(HINSTANCE hInstance, HWND ownerHwnd, std::wstring& outUrl) {
    static bool reg = false;
    constexpr wchar_t kCls[] = L"ZeroWall_UrlDialog";
    if (!reg) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = WebUrlDialogProc;
        wc.hInstance = hInstance;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = CreateSolidBrush(RGB(18, 20, 28));
        wc.lpszClassName = kCls;
        RegisterClassExW(&wc);
        reg = true;
    }

    HDC sdc = GetDC(nullptr);
    float sc = sdc ? std::max(1.0f, static_cast<float>(GetDeviceCaps(sdc, LOGPIXELSX)) / 96.0f) : 1.0f;
    if (sdc) ReleaseDC(nullptr, sdc);
    auto sx = [sc](int v) { return static_cast<int>(std::lround(v * sc)); };

    int w = sx(480);
    int h = sx(178);
    RECT ref{};
    if (ownerHwnd && IsWindow(ownerHwnd)) {
        GetWindowRect(ownerHwnd, &ref);
    } else {
        ref = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    }
    int x = ref.left + ((ref.right - ref.left) - w) / 2;
    int y = ref.top + ((ref.bottom - ref.top) - h) / 2;

    WebUrlPromptState st;
    st.bgBrush = CreateSolidBrush(RGB(18, 20, 28));
    st.editBrush = CreateSolidBrush(RGB(28, 31, 44));
    st.font = CreateFontW(-sx(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                          DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                          CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

    HWND dlg = CreateWindowExW(
        WS_EX_DLGMODALFRAME,
        kCls,
        Tr(L"Add Web Wallpaper", L"Tambah Wallpaper Web"),
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        x, y, w, h,
        ownerHwnd, nullptr, hInstance, &st);
    if (!dlg) {
        DeleteObject(st.bgBrush);
        DeleteObject(st.editBrush);
        DeleteObject(st.font);
        return false;
    }
    st.hwnd = dlg;

    BOOL dark = TRUE;
    DwmSetWindowAttribute(dlg, kDwmAttrDarkMode, &dark, sizeof(dark));
    DWORD corner = 2;
    DwmSetWindowAttribute(dlg, kDwmAttrCornerPref, &corner, sizeof(corner));
    COLORREF cap = RGB(18, 20, 28);
    DwmSetWindowAttribute(dlg, kDwmAttrCaptionColor, &cap, sizeof(cap));

    RECT cr{};
    GetClientRect(dlg, &cr);
    int cw = cr.right - cr.left;

    HWND lbl = CreateWindowExW(0, L"STATIC",
                               Tr(L"Website URL or HTML file", L"URL Website atau file HTML"),
                               WS_CHILD | WS_VISIBLE,
                               sx(18), sx(16), cw - sx(36), sx(20),
                               dlg, nullptr, hInstance, nullptr);
    st.editHwnd = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                  sx(18), sx(42), cw - sx(36), sx(30),
                                  dlg, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdUrlEdit)),
                                  hInstance, nullptr);
    constexpr UINT kEmSetCueBanner = 0x1501;
    SendMessageW(st.editHwnd, kEmSetCueBanner, TRUE,
                 reinterpret_cast<LPARAM>(L"https://louie.co.nz/25th_hour/"));

    HWND btnBrowse = CreateWindowExW(0, L"BUTTON",
                                     Tr(L"HTML File...", L"File HTML..."),
                                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                     sx(18), sx(88), sx(104), sx(32),
                                     dlg, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdUrlBrowse)),
                                     hInstance, nullptr);
    HWND btnCancel = CreateWindowExW(0, L"BUTTON",
                                     Tr(L"Cancel", L"Batal"),
                                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                     cw - sx(18) - sx(82) - sx(8) - sx(82), sx(88), sx(82), sx(32),
                                     dlg, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdUrlCancel)),
                                     hInstance, nullptr);
    HWND btnOk = CreateWindowExW(0, L"BUTTON",
                                 Tr(L"Add", L"Tambah"),
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                                 cw - sx(18) - sx(82), sx(88), sx(82), sx(32),
                                 dlg, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdUrlOk)),
                                 hInstance, nullptr);

    for (HWND c : {lbl, st.editHwnd, btnBrowse, btnCancel, btnOk}) {
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(st.font), TRUE);
    }

    if (ownerHwnd && IsWindow(ownerHwnd)) {
        EnableWindow(ownerHwnd, FALSE);
    }
    ShowWindow(dlg, SW_SHOWNORMAL);
    UpdateWindow(dlg);
    SetFocus(st.editHwnd);

    MSG msg{};
    while (!st.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) {
            SendMessageW(dlg, WM_COMMAND, kIdUrlOk, 0);
            continue;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            SendMessageW(dlg, WM_COMMAND, kIdUrlCancel, 0);
            continue;
        }
        if (!IsDialogMessageW(dlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    if (ownerHwnd && IsWindow(ownerHwnd)) {
        EnableWindow(ownerHwnd, TRUE);
        SetForegroundWindow(ownerHwnd);
    }
    DeleteObject(st.bgBrush);
    DeleteObject(st.editBrush);
    DeleteObject(st.font);

    if (st.accepted) {
        outUrl = st.result;
        return true;
    }
    return false;
}

void StudioUI::EnsureBackBuffer(int w, int h) {
    if (w <= 0 || h <= 0) return;
    if (m_backDc && m_backDib && m_backW == w && m_backH == h) return;
    ReleaseBackBuffer();

    HDC screenDc = GetDC(nullptr);
    m_backDc = CreateCompatibleDC(screenDc);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    m_backDib = CreateDIBSection(screenDc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screenDc);

    if (m_backDc && m_backDib) {
        m_backOldBmp = SelectObject(m_backDc, m_backDib);
        m_backW = w;
        m_backH = h;
    } else {
        ReleaseBackBuffer();
    }
}

void StudioUI::ReleaseBackBuffer() {
    if (m_backDc && m_backOldBmp) {
        SelectObject(m_backDc, m_backOldBmp);
        m_backOldBmp = nullptr;
    }
    if (m_backDib) {
        DeleteObject(m_backDib);
        m_backDib = nullptr;
    }
    if (m_backDc) {
        DeleteDC(m_backDc);
        m_backDc = nullptr;
    }
    m_backW = 0;
    m_backH = 0;
}

void StudioUI::ClearThumbnails() {
    for (auto& e : m_thumbs) {
        if (e.bmp) {
            delete static_cast<Gdiplus::Bitmap*>(e.bmp);
            e.bmp = nullptr;
        }
    }
    m_thumbs.clear();
}

void* StudioUI::GetOrLoadThumbnail(const std::wstring& path) {
    for (auto& e : m_thumbs) {
        if (_wcsicmp(e.path.c_str(), path.c_str()) == 0) {
            return e.bmp;
        }
    }
    ThumbEntry entry;
    entry.path = path;
    entry.attempted = true;
    if (WebEngine::IsWebSource(path)) {
        entry.bmp = LoadPngThumbnailCopy(WebEngine::GetCachedThumbnailPath(path));
    } else {
        entry.bmp = ExtractShellThumbnail(path, 384, 216);
    }
    m_thumbs.push_back(entry);
    return entry.bmp;
}

std::vector<StudioUI::DropdownItem> StudioUI::BuildDropdownItems(DropdownId id) const {
    std::vector<DropdownItem> items;
    DesktopPodsManager* pods = m_cb.getPods ? m_cb.getPods() : nullptr;
    const AppConfig* cfg = m_cb.getConfig ? &m_cb.getConfig() : nullptr;

    switch (id) {
        case DropdownId::AddWallpaper:
            items.push_back({Tr(L"Video File...", L"File Video..."), 0, false});
            items.push_back({Tr(L"Web URL / HTML...", L"URL Web / HTML..."), 1, false});
            break;
        case DropdownId::WidgetPosition: {
            WidgetAnchor cur = pods ? pods->GetWidgetAnchor() : WidgetAnchor::DockedPod;
            const WidgetAnchor order[8] = {
                WidgetAnchor::DockedPod, WidgetAnchor::Center, WidgetAnchor::TopCenter,
                WidgetAnchor::TopLeft, WidgetAnchor::TopRight, WidgetAnchor::BottomLeft,
                WidgetAnchor::BottomRight, WidgetAnchor::Free
            };
            for (WidgetAnchor a : order) {
                items.push_back({AnchorDisplayName(a), static_cast<int>(a), cur == a});
            }
            break;
        }
        case DropdownId::WidgetScale: {
            int cur = pods ? pods->GetWidgetScalePercent() : 100;
            const int vals[6] = {75, 100, 125, 150, 175, 200};
            for (int v : vals) {
                items.push_back({std::to_wstring(v) + L"%", v, cur == v});
            }
            break;
        }
        case DropdownId::PodScale: {
            int cur = pods ? pods->GetUiScalePercent() : 0;
            items.push_back({Tr(L"Auto", L"Otomatis"), 0, cur == 0});
            const int vals[5] = {75, 90, 100, 115, 130};
            for (int v : vals) {
                items.push_back({std::to_wstring(v) + L"%", v, cur == v});
            }
            break;
        }
        case DropdownId::FpsLimit: {
            int cur = cfg ? cfg->maxFps : 24;
            items.push_back({L"15 FPS", 15, cur == 15});
            items.push_back({L"24 FPS", 24, cur == 24});
            items.push_back({L"30 FPS", 30, cur == 30});
            items.push_back({Tr(L"Native", L"Asli"), 0, cur == 0});
            break;
        }
        case DropdownId::Resolution: {
            int cur = cfg ? cfg->renderHeight : 0;
            items.push_back({Tr(L"Auto", L"Otomatis"), 0, cur == 0});
            items.push_back({L"720p", 720, cur == 720});
            items.push_back({L"1080p", 1080, cur == 1080});
            items.push_back({L"1440p", 1440, cur == 1440});
            break;
        }
        case DropdownId::VideoScale: {
            int cur = cfg ? cfg->scaleMode : 0;
            items.push_back({Tr(L"Fill", L"Penuh"), 0, cur == 0});
            items.push_back({Tr(L"Fit", L"Utuh"), 1, cur == 1});
            items.push_back({Tr(L"Stretch", L"Regangkan"), 2, cur == 2});
            break;
        }
        case DropdownId::DisplayTarget: {
            int cur = cfg ? cfg->displayMode : 0;
            auto mons = DesktopHost::EnumerateMonitors();
            items.push_back({Tr(L"Primary", L"Utama"), 0, cur == 0});
            if (mons.size() > 1) {
                items.push_back({Tr(L"Span All", L"Semua Layar"), -1, cur == -1});
                for (const auto& m : mons) {
                    items.push_back({L"Monitor " + std::to_wstring(m.index), m.index, cur == m.index});
                }
            }
            break;
        }
        case DropdownId::Language: {
            int cur = cfg ? cfg->language : 0;
            items.push_back({L"English", 0, cur == 0});
            items.push_back({L"Bahasa Indonesia", 1, cur == 1});
            break;
        }
        default:
            break;
    }
    return items;
}

void StudioUI::ApplyDropdownSelection(DropdownId id, int value) {
    DesktopPodsManager* pods = m_cb.getPods ? m_cb.getPods() : nullptr;
    switch (id) {
        case DropdownId::AddWallpaper:
            if (value == 0 && m_cb.openVideoPicker) m_cb.openVideoPicker();
            else if (value == 1 && m_cb.openWebUrlPicker) m_cb.openWebUrlPicker();
            break;
        case DropdownId::WidgetPosition:
            if (pods) pods->SetWidgetAnchor(static_cast<WidgetAnchor>(value));
            break;
        case DropdownId::WidgetScale:
            if (pods) pods->SetWidgetScalePercent(value);
            break;
        case DropdownId::PodScale:
            if (pods) pods->SetUiScalePercent(value);
            break;
        case DropdownId::FpsLimit:
            if (m_cb.setMaxFps) m_cb.setMaxFps(value);
            break;
        case DropdownId::Resolution:
            if (m_cb.setRenderHeight) m_cb.setRenderHeight(value);
            break;
        case DropdownId::VideoScale:
            if (m_cb.setScaleMode) m_cb.setScaleMode(value);
            break;
        case DropdownId::DisplayTarget:
            if (m_cb.setDisplayMode) m_cb.setDisplayMode(value);
            break;
        case DropdownId::Language:
            if (m_cb.setLanguage) m_cb.setLanguage(value);
            break;
        default:
            break;
    }
}

LRESULT CALLBACK StudioUI::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    StudioUI* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<StudioUI*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->m_hwnd = hwnd;
    } else {
        self = reinterpret_cast<StudioUI*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) {
        return self->HandleMessage(msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT StudioUI::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
            mmi->ptMinTrackSize.x = S(720);
            mmi->ptMinTrackSize.y = S(480);
            return 0;
        }

        case WM_SIZE:
            m_openDropdown = DropdownId::None;
            InvalidateRect(m_hwnd, nullptr, FALSE);
            return 0;

        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE && m_openDropdown != DropdownId::None) {
                m_openDropdown = DropdownId::None;
                InvalidateRect(m_hwnd, nullptr, FALSE);
                return 0;
            }
            break;

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(m_hwnd, &ps);
            Render();
            if (m_backDc && m_backW > 0 && m_backH > 0) {
                BitBlt(hdc, 0, 0, m_backW, m_backH, m_backDc, 0, 0, SRCCOPY);
            }
            EndPaint(m_hwnd, &ps);
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (!m_mouseTracking) {
                TRACKMOUSEEVENT tme{};
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = m_hwnd;
                TrackMouseEvent(&tme);
                m_mouseTracking = true;
            }
            m_mousePt.x = static_cast<short>(LOWORD(lParam));
            m_mousePt.y = static_cast<short>(HIWORD(lParam));

            int newHover = -1;
            for (int i = static_cast<int>(m_hits.size()) - 1; i >= 0; --i) {
                if (PtInRect(&m_hits[i].rect, m_mousePt)) {
                    newHover = i;
                    break;
                }
            }
            int newCard = -1;
            if (m_openDropdown == DropdownId::None) {
                for (int i = 0; i < static_cast<int>(m_cardRects.size()); ++i) {
                    if (PtInRect(&m_cardRects[i], m_mousePt)) {
                        newCard = i;
                        break;
                    }
                }
            }
            if (newHover != m_hoverIdx || newCard != m_hoverCardIdx) {
                m_hoverIdx = newHover;
                m_hoverCardIdx = newCard;
                SetCursor(LoadCursorW(nullptr, newHover >= 0 ? IDC_HAND : IDC_ARROW));
                InvalidateRect(m_hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT) {
                SetCursor(LoadCursorW(nullptr, m_hoverIdx >= 0 ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;

        case WM_MOUSELEAVE:
            m_mouseTracking = false;
            m_mousePt = {-1, -1};
            if (m_hoverIdx != -1 || m_hoverCardIdx != -1) {
                m_hoverIdx = -1;
                m_hoverCardIdx = -1;
                InvalidateRect(m_hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_LBUTTONUP: {
            POINT pt{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};

            // When a dropdown is open, handle dropdown item clicks first or close if clicked outside
            if (m_openDropdown != DropdownId::None) {
                bool handled = false;
                for (int i = static_cast<int>(m_hits.size()) - 1; i >= 0; --i) {
                    if (m_hits[i].action == HitAction::PickDropdownItem &&
                        PtInRect(&m_hits[i].rect, pt)) {
                        DropdownId id = m_openDropdown;
                        int val = m_hits[i].param;
                        m_openDropdown = DropdownId::None;
                        ApplyDropdownSelection(id, val);
                        handled = true;
                        break;
                    }
                }
                if (!handled) {
                    // Clicking the same anchor closes it; clicking another dropdown switches cleanly
                    bool switched = false;
                    if (!PtInRect(&m_dropdownAnchor, pt)) {
                        for (int i = static_cast<int>(m_hits.size()) - 1; i >= 0; --i) {
                            if (m_hits[i].action == HitAction::OpenDropdown &&
                                PtInRect(&m_hits[i].rect, pt)) {
                                m_openDropdown = static_cast<DropdownId>(m_hits[i].param);
                                m_dropdownAnchor = m_hits[i].rect;
                                switched = true;
                                break;
                            }
                        }
                    }
                    if (!switched) {
                        m_openDropdown = DropdownId::None;
                    }
                }
                InvalidateRect(m_hwnd, nullptr, FALSE);
                return 0;
            }

            for (int i = static_cast<int>(m_hits.size()) - 1; i >= 0; --i) {
                if (PtInRect(&m_hits[i].rect, pt)) {
                    HitRegion hit = m_hits[i];
                    ExecuteHit(hit);
                    InvalidateRect(m_hwnd, nullptr, FALSE);
                    break;
                }
            }
            return 0;
        }

        case WM_MOUSEWHEEL: {
            if (m_openDropdown != DropdownId::None) {
                m_openDropdown = DropdownId::None;
                InvalidateRect(m_hwnd, nullptr, FALSE);
                return 0;
            }
            int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            if (m_maxScrollY > 0) {
                m_scrollY -= (delta / 120) * S(56);
                m_scrollY = std::clamp(m_scrollY, 0, m_maxScrollY);
                InvalidateRect(m_hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_DROPFILES: {
            HDROP hDrop = reinterpret_cast<HDROP>(wParam);
            UINT count = DragQueryFileW(hDrop, 0xFFFFFFFF, nullptr, 0);
            std::vector<std::wstring> files;
            for (UINT i = 0; i < count; ++i) {
                UINT len = DragQueryFileW(hDrop, i, nullptr, 0);
                if (len > 0) {
                    std::wstring p(len, L'\0');
                    DragQueryFileW(hDrop, i, p.data(), len + 1);
                    if (IsSupportedVideoExt(p)) {
                        files.push_back(std::move(p));
                    }
                }
            }
            DragFinish(hDrop);
            if (!files.empty() && m_cb.addVideos) {
                m_openDropdown = DropdownId::None;
                m_activeTab = 0;
                m_cb.addVideos(files);
                InvalidateRect(m_hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_TIMER:
            if (wParam == kTimerRamRefresh && m_activeTab == 3 && m_openDropdown == DropdownId::None) {
                InvalidateRect(m_hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_CLOSE:
            DestroyWindow(m_hwnd);
            return 0;

        case WM_DESTROY:
            KillTimer(m_hwnd, kTimerRamRefresh);
            m_hwnd = nullptr;
            m_openDropdown = DropdownId::None;
            ReleaseBackBuffer();
            ClearThumbnails();
            m_hits.clear();
            m_cardRects.clear();
            if (m_cb.onClosed) {
                m_cb.onClosed();
            }
            return 0;

        default:
            break;
    }
    return DefWindowProcW(m_hwnd, msg, wParam, lParam);
}

void StudioUI::ExecuteHit(const HitRegion& hit) {
    DesktopPodsManager* pods = m_cb.getPods ? m_cb.getPods() : nullptr;
    const AppConfig* cfg = m_cb.getConfig ? &m_cb.getConfig() : nullptr;

    switch (hit.action) {
        case HitAction::SelectTab:
            m_openDropdown = DropdownId::None;
            m_activeTab = std::clamp(hit.param, 0, 3);
            m_scrollY = 0;
            break;
        case HitAction::OpenDropdown: {
            DropdownId id = static_cast<DropdownId>(hit.param);
            if (m_openDropdown == id) {
                m_openDropdown = DropdownId::None;
            } else {
                m_openDropdown = id;
                m_dropdownAnchor = hit.rect;
            }
            break;
        }
        case HitAction::AddVideo:
            if (m_cb.openVideoPicker) m_cb.openVideoPicker();
            break;
        case HitAction::TogglePause:
            if (m_cb.togglePause) m_cb.togglePause();
            break;
        case HitAction::SelectVideo:
            if (m_cb.selectVideo) m_cb.selectVideo(hit.strParam);
            break;
        case HitAction::RemoveVideo:
            if (m_cb.removeLibraryVideo) m_cb.removeLibraryVideo(hit.strParam);
            break;
        case HitAction::TogglePods:
            if (pods) pods->SetEnabled(!pods->IsEnabled());
            break;
        case HitAction::SetPodStyle:
            if (pods) pods->SetStyle(static_cast<PodStyle>(hit.param));
            break;
        case HitAction::NewPod:
            if (pods) pods->CreateNewPodInteractive();
            break;
        case HitAction::ResetPodPos:
            if (pods) pods->ResetPositions();
            break;
        case HitAction::ToggleMoveDesktop:
            if (pods) pods->SetMoveFromDesktopEnabled(!pods->IsMoveFromDesktopEnabled());
            break;
        case HitAction::ToggleLockPos:
            if (pods) pods->SetPositionLocked(!pods->IsPositionLocked());
            break;
        case HitAction::ToggleHideNative:
            DesktopPodsManager::ToggleNativeDesktopIcons();
            if (pods) pods->EnsurePodsAboveListView();
            break;
        case HitAction::RestoreVault:
            if (m_cb.restoreAllVault) m_cb.restoreAllVault();
            break;
        case HitAction::ToggleWidget:
            if (pods) pods->SetClockEnabled(!pods->IsClockEnabled());
            break;
        case HitAction::SetWidgetModel:
            if (pods) pods->SetWidgetModel(static_cast<WidgetModel>(hit.param));
            break;
        case HitAction::ToggleAutoStart:
            if (cfg && m_cb.setAutoStart) m_cb.setAutoStart(!cfg->autoStart);
            break;
        case HitAction::TogglePauseFs:
            if (cfg && m_cb.setPauseOnFullscreen) m_cb.setPauseOnFullscreen(!cfg->pauseOnFullscreen);
            break;
        case HitAction::TogglePauseBat:
            if (cfg && m_cb.setPauseOnBattery) m_cb.setPauseOnBattery(!cfg->pauseOnBattery);
            break;
        case HitAction::ToggleWebInteractive:
            if (cfg && m_cb.setWebInteractive) m_cb.setWebInteractive(!cfg->webInteractive);
            break;
        default:
            break;
    }
}

void StudioUI::Render() {
    if (!m_hwnd || !m_cb.getConfig) return;
    RECT rc{};
    GetClientRect(m_hwnd, &rc);
    int W = rc.right - rc.left;
    int H = rc.bottom - rc.top;
    if (W <= 0 || H <= 0) return;

    EnsureBackBuffer(W, H);
    if (!m_backDc) return;

    m_hits.clear();
    m_cardRects.clear();

    Gdiplus::Graphics g(m_backDc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);

    Gdiplus::SolidBrush canvasBrush(Gdiplus::Color(255, 14, 15, 21));
    g.FillRectangle(&canvasBrush, 0, 0, W, H);

    const float sc = DpiScale();
    Gdiplus::FontFamily ffVar(L"Segoe UI Variable Text");
    Gdiplus::FontFamily ffFallback(L"Segoe UI");
    const Gdiplus::FontFamily& ff = (ffVar.GetLastStatus() == Gdiplus::Ok) ? ffVar : ffFallback;

    Gdiplus::Font fontBrand(&ff, 15.0f * sc, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font fontTab(&ff, 12.5f * sc, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font fontSection(&ff, 13.5f * sc, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font fontBody(&ff, 12.5f * sc, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::Font fontBtn(&ff, 12.0f * sc, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font fontMini(&ff, 11.0f * sc, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);

    Gdiplus::SolidBrush txtHi(Gdiplus::Color(255, 244, 247, 252));
    Gdiplus::SolidBrush txtMid(Gdiplus::Color(255, 168, 176, 196));
    Gdiplus::SolidBrush txtDim(Gdiplus::Color(255, 120, 128, 150));

    Gdiplus::StringFormat sfCenter;
    sfCenter.SetAlignment(Gdiplus::StringAlignmentCenter);
    sfCenter.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sfCenter.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    sfCenter.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

    Gdiplus::StringFormat sfLeft;
    sfLeft.SetAlignment(Gdiplus::StringAlignmentNear);
    sfLeft.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sfLeft.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    sfLeft.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

    Gdiplus::StringFormat sfRight;
    sfRight.SetAlignment(Gdiplus::StringAlignmentFar);
    sfRight.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sfRight.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

    auto addHit = [&](int x, int y, int w, int h, HitAction act, int param = 0,
                      const std::wstring& sp = L"") -> bool {
        RECT r{x, y, x + w, y + h};
        m_hits.push_back({r, act, param, sp});
        return (m_openDropdown == DropdownId::None) && (PtInRect(&r, m_mousePt) != FALSE);
    };

    auto drawButton = [&](int x, int y, int w, int h, const wchar_t* label,
                          HitAction act, int param = 0, bool rainbow = false) {
        bool hov = addHit(x, y, w, h, act, param);
        float rx = static_cast<float>(x), ry = static_cast<float>(y);
        float rw = static_cast<float>(w), rh = static_cast<float>(h);
        Gdiplus::SolidBrush bg(hov ? Gdiplus::Color(255, 36, 40, 54) : Gdiplus::Color(255, 24, 27, 38));
        FillRoundedRect(g, bg, rx, ry, rw, rh, 7.0f * sc);
        if (rainbow) {
            Gdiplus::LinearGradientBrush* rb = CreateRainbowBrush(rx, ry, rw, rh, hov ? 255 : 210);
            Gdiplus::Pen bp(rb, 1.25f * sc);
            DrawRoundedRect(g, bp, rx, ry, rw, rh, 7.0f * sc);
            delete rb;
        } else {
            Gdiplus::Pen bp(hov ? Gdiplus::Color(255, 76, 84, 108) : Gdiplus::Color(255, 42, 46, 62), 1.0f);
            DrawRoundedRect(g, bp, rx, ry, rw, rh, 7.0f * sc);
        }
        g.DrawString(label, -1, &fontBtn, Gdiplus::RectF(rx + 2, ry, rw - 4, rh),
                     &sfCenter, rainbow || hov ? &txtHi : &txtMid);
    };

    // Clean clickable dropdown button: [ Value    ▾ ]
    auto drawDropdownButton = [&](int x, int y, int w, int h, const wchar_t* valueText, DropdownId id) {
        bool isOpen = (m_openDropdown == id);
        bool hov = addHit(x, y, w, h, HitAction::OpenDropdown, static_cast<int>(id));
        if (isOpen) {
            m_dropdownAnchor = {x, y, x + w, y + h};
        }

        float rx = static_cast<float>(x), ry = static_cast<float>(y);
        float rw = static_cast<float>(w), rh = static_cast<float>(h);
        Gdiplus::SolidBrush bg((isOpen || hov) ? Gdiplus::Color(255, 30, 34, 48) : Gdiplus::Color(255, 22, 24, 34));
        FillRoundedRect(g, bg, rx, ry, rw, rh, 7.0f * sc);

        if (isOpen) {
            Gdiplus::LinearGradientBrush* rb = CreateRainbowBrush(rx, ry, rw, rh, 245);
            Gdiplus::Pen rp(rb, 1.35f * sc);
            DrawRoundedRect(g, rp, rx, ry, rw, rh, 7.0f * sc);
            delete rb;
        } else {
            Gdiplus::Pen bd(hov ? Gdiplus::Color(255, 78, 86, 112) : Gdiplus::Color(255, 42, 46, 62), 1.0f);
            DrawRoundedRect(g, bd, rx, ry, rw, rh, 7.0f * sc);
        }

        g.DrawString(valueText, -1, &fontBtn,
                     Gdiplus::RectF(rx + S(10), ry, rw - S(30), rh), &sfLeft, &txtHi);
        DrawChevronDown(g, rx + rw - S(14), ry + rh * 0.5f, 7.5f * sc,
                        isOpen ? Gdiplus::Color(255, 244, 247, 252) : Gdiplus::Color(255, 162, 170, 192),
                        isOpen);
    };

    // ===== TOP HORIZONTAL NAVIGATION BAR =====
    const int padX = S(24);
    const int topBarH = S(58);

    DrawRainbowZeroMark(g, static_cast<float>(padX), static_cast<float>(S(15)), static_cast<float>(S(28)));
    g.DrawString(L"ZeroWall", -1, &fontBrand,
                 Gdiplus::RectF(static_cast<float>(padX + S(36)), 0.0f, static_cast<float>(S(110)),
                                static_cast<float>(topBarH)),
                 &sfLeft, &txtHi);

    const wchar_t* tabLabels[4] = {
        L"Wallpaper",
        L"Pod",
        L"Widget",
        Tr(L"Settings", L"Pengaturan")
    };
    const int tabWidths[4] = {S(94), S(62), S(78), S(98)};
    const int tabH = S(32);
    const int tabGap = S(4);
    const int totalTabsW = tabWidths[0] + tabWidths[1] + tabWidths[2] + tabWidths[3] + tabGap * 3;
    int tabsX = (W >= S(780)) ? ((W - totalTabsW) / 2) : (padX + S(130));
    const int tabsY = (topBarH - tabH) / 2;

    Gdiplus::SolidBrush tabRailBrush(Gdiplus::Color(255, 20, 22, 30));
    FillRoundedRect(g, tabRailBrush, static_cast<float>(tabsX - S(4)), static_cast<float>(tabsY - S(3)),
                    static_cast<float>(totalTabsW + S(8)), static_cast<float>(tabH + S(6)), 9.0f * sc);
    Gdiplus::Pen tabRailPen(Gdiplus::Color(255, 34, 38, 52), 1.0f);
    DrawRoundedRect(g, tabRailPen, static_cast<float>(tabsX - S(4)), static_cast<float>(tabsY - S(3)),
                    static_cast<float>(totalTabsW + S(8)), static_cast<float>(tabH + S(6)), 9.0f * sc);

    int curTx = tabsX;
    for (int i = 0; i < 4; ++i) {
        bool active = (m_activeTab == i);
        bool hov = addHit(curTx, tabsY, tabWidths[i], tabH, HitAction::SelectTab, i);
        if (active) {
            Gdiplus::SolidBrush ab(Gdiplus::Color(255, 32, 36, 48));
            FillRoundedRect(g, ab, static_cast<float>(curTx), static_cast<float>(tabsY),
                            static_cast<float>(tabWidths[i]), static_cast<float>(tabH), 7.0f * sc);
            Gdiplus::LinearGradientBrush* rb = CreateRainbowBrush(
                static_cast<float>(curTx + S(12)), static_cast<float>(tabsY + tabH - S(3)),
                static_cast<float>(tabWidths[i] - S(24)), static_cast<float>(S(2)), 255);
            FillRoundedRect(g, *rb, static_cast<float>(curTx + S(12)),
                            static_cast<float>(tabsY + tabH - S(3)),
                            static_cast<float>(tabWidths[i] - S(24)), static_cast<float>(S(2)), 1.0f);
            delete rb;
        } else if (hov) {
            Gdiplus::SolidBrush hb(Gdiplus::Color(150, 32, 35, 46));
            FillRoundedRect(g, hb, static_cast<float>(curTx), static_cast<float>(tabsY),
                            static_cast<float>(tabWidths[i]), static_cast<float>(tabH), 7.0f * sc);
        }
        g.DrawString(tabLabels[i], -1, &fontTab,
                     Gdiplus::RectF(static_cast<float>(curTx), static_cast<float>(tabsY),
                                    static_cast<float>(tabWidths[i]), static_cast<float>(tabH)),
                     &sfCenter, active ? &txtHi : &txtMid);
        curTx += tabWidths[i] + tabGap;
    }

    const AppConfig& cfg = m_cb.getConfig();
    if (m_activeTab == 0) {
        int btnH = S(32);
        int btnY = (topBarH - btnH) / 2;
        int addW = S(96);
        int addX = W - padX - addW;
        bool addOpen = (m_openDropdown == DropdownId::AddWallpaper);
        bool addHov = addHit(addX, btnY, addW, btnH, HitAction::OpenDropdown,
                             static_cast<int>(DropdownId::AddWallpaper));
        if (addOpen) {
            m_dropdownAnchor = {addX, btnY, addX + addW, btnY + btnH};
        }
        {
            float rx = static_cast<float>(addX), ry = static_cast<float>(btnY);
            float rw = static_cast<float>(addW), rh = static_cast<float>(btnH);
            Gdiplus::SolidBrush bg((addOpen || addHov) ? Gdiplus::Color(255, 36, 40, 54)
                                                       : Gdiplus::Color(255, 24, 27, 38));
            FillRoundedRect(g, bg, rx, ry, rw, rh, 7.0f * sc);
            Gdiplus::LinearGradientBrush* rb = CreateRainbowBrush(rx, ry, rw, rh, (addOpen || addHov) ? 255 : 215);
            Gdiplus::Pen bp(rb, 1.3f * sc);
            DrawRoundedRect(g, bp, rx, ry, rw, rh, 7.0f * sc);
            delete rb;
            g.DrawString(Tr(L"+ Add", L"+ Tambah"), -1, &fontBtn,
                         Gdiplus::RectF(rx + S(10), ry, rw - S(28), rh), &sfLeft, &txtHi);
            DrawChevronDown(g, rx + rw - S(14), ry + rh * 0.5f, 7.0f * sc,
                            Gdiplus::Color(255, 232, 238, 250), addOpen);
        }
        if (m_cb.hasVideo && m_cb.hasVideo()) {
            int pW = S(72);
            bool paused = m_cb.isManualPaused && m_cb.isManualPaused();
            drawButton(addX - S(8) - pW, btnY, pW, btnH,
                       paused ? Tr(L"Resume", L"Lanjut") : Tr(L"Pause", L"Jeda"),
                       HitAction::TogglePause, 0, paused);
        }
    }

    Gdiplus::Pen sepPen(Gdiplus::Color(255, 28, 31, 44), 1.0f);
    g.DrawLine(&sepPen, 0, topBarH, W, topBarH);

    const int contentTop = topBarH + S(20);
    const int innerW = W - padX * 2;
    DesktopPodsManager* pods = m_cb.getPods ? m_cb.getPods() : nullptr;

    // ===== TAB 0: WALLPAPER =====
    if (m_activeTab == 0) {
        const int viewH = std::max(S(160), H - contentTop - S(16));
        g.SetClip(Gdiplus::Rect(0, topBarH + 1, W, H - topBarH));

        int cols = (W >= S(1040)) ? 4 : 3;
        int gap = S(16);
        int cardW = (innerW - gap * (cols - 1)) / cols;
        int cardH = static_cast<int>(std::lround(cardW * 9.0 / 16.0)) + S(32);

        const int totalItems = static_cast<int>(cfg.libraryPaths.size()) + 1;
        int rows = (totalItems + cols - 1) / cols;
        int totalH = rows * cardH + std::max(0, rows - 1) * gap + S(16);
        m_maxScrollY = std::max(0, totalH - viewH);
        m_scrollY = std::clamp(m_scrollY, 0, m_maxScrollY);

        for (int i = 0; i < totalItems; ++i) {
            int r = i / cols;
            int c = i % cols;
            int cx = padX + c * (cardW + gap);
            int cy = contentTop + r * (cardH + gap) - m_scrollY;
            if (cy + cardH < topBarH || cy > H) continue;

            float fx = static_cast<float>(cx), fy = static_cast<float>(cy);
            float fw = static_cast<float>(cardW), fh = static_cast<float>(cardH);
            float rad = 10.0f * sc;

            if (i < static_cast<int>(cfg.libraryPaths.size())) {
                const std::wstring& vpath = cfg.libraryPaths[i];
                bool isActive = (!cfg.videoPath.empty() && _wcsicmp(cfg.videoPath.c_str(), vpath.c_str()) == 0);
                int cardIdx = static_cast<int>(m_cardRects.size());
                m_cardRects.push_back({cx, cy, cx + cardW, cy + cardH});
                bool cardHov = addHit(cx, cy, cardW, cardH, HitAction::SelectVideo, i, vpath);

                Gdiplus::SolidBrush cardBg(Gdiplus::Color(255, 22, 24, 34));
                FillRoundedRect(g, cardBg, fx, fy, fw, fh, rad);

                int thumbH = cardH - S(32);
                Gdiplus::GraphicsPath clipPath;
                AddRoundedRect(clipPath, fx, fy, fw, fh, rad);
                Gdiplus::GraphicsState st = g.Save();
                g.SetClip(&clipPath, Gdiplus::CombineModeIntersect);

                bool isWeb = WebEngine::IsWebSource(vpath);
                auto* thumb = static_cast<Gdiplus::Bitmap*>(GetOrLoadThumbnail(vpath));
                if (thumb && thumb->GetWidth() > 0 && thumb->GetHeight() > 0) {
                    float tw = static_cast<float>(thumb->GetWidth());
                    float th = static_cast<float>(thumb->GetHeight());
                    float scale = std::max(fw / tw, static_cast<float>(thumbH) / th);
                    float dw = tw * scale, dh = th * scale;
                    g.DrawImage(thumb, fx + (fw - dw) * 0.5f, fy + (thumbH - dh) * 0.5f, dw, dh);
                } else {
                    Gdiplus::LinearGradientBrush ph(
                        Gdiplus::PointF(fx, fy), Gdiplus::PointF(fx + fw, fy + thumbH),
                        Gdiplus::Color(255, 28, 32, 46), Gdiplus::Color(255, 18, 20, 30));
                    g.FillRectangle(&ph, fx, fy, fw, static_cast<float>(thumbH));
                    DrawRainbowZeroMark(g, fx + fw * 0.5f - S(16), fy + thumbH * 0.5f - S(16), static_cast<float>(S(32)));
                }

                // Subtle compact "WEB" badge top-left for webpage cards
                if (isWeb) {
                    int bw = S(36), bh = S(18);
                    Gdiplus::SolidBrush wbg(Gdiplus::Color(195, 14, 16, 24));
                    FillRoundedRect(g, wbg, fx + S(8), fy + S(8), static_cast<float>(bw), static_cast<float>(bh), 4.0f * sc);
                    Gdiplus::Pen wbd(Gdiplus::Color(150, 96, 110, 145), 1.0f);
                    DrawRoundedRect(g, wbd, fx + S(8), fy + S(8), static_cast<float>(bw), static_cast<float>(bh), 4.0f * sc);
                    Gdiplus::Font fTag(&ff, 9.5f * sc, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
                    g.DrawString(L"WEB", -1, &fTag,
                                 Gdiplus::RectF(fx + S(8), fy + S(8), static_cast<float>(bw), static_cast<float>(bh)),
                                 &sfCenter, &txtHi);
                }

                Gdiplus::SolidBrush barBg(isActive ? Gdiplus::Color(255, 24, 27, 38) : Gdiplus::Color(255, 20, 22, 31));
                g.FillRectangle(&barBg, fx, fy + thumbH, fw, static_cast<float>(S(32)));

                std::wstring title = isWeb ? WebEngine::FormatDisplayTitle(vpath) : GetShortTitleFromPath(vpath);
                g.DrawString(title.c_str(), -1, &fontBody,
                             Gdiplus::RectF(fx + S(10), fy + thumbH, fw - S(20), static_cast<float>(S(32))),
                             &sfLeft, isActive ? &txtHi : &txtMid);
                g.Restore(st);

                if (cardHov || m_hoverCardIdx == cardIdx) {
                    int delSz = S(24);
                    int delX = cx + cardW - delSz - S(8);
                    int delY = cy + S(8);
                    bool delHov = addHit(delX, delY, delSz, delSz, HitAction::RemoveVideo, i, vpath);
                    Gdiplus::SolidBrush delBg(delHov ? Gdiplus::Color(235, 215, 55, 72) : Gdiplus::Color(195, 16, 18, 26));
                    FillRoundedRect(g, delBg, static_cast<float>(delX), static_cast<float>(delY),
                                    static_cast<float>(delSz), static_cast<float>(delSz), 6.0f * sc);
                    g.DrawString(L"\u00D7", -1, &fontTab,
                                 Gdiplus::RectF(static_cast<float>(delX), static_cast<float>(delY - 1),
                                                static_cast<float>(delSz), static_cast<float>(delSz)),
                                 &sfCenter, &txtHi);
                }

                if (isActive) {
                    Gdiplus::LinearGradientBrush* rb = CreateRainbowBrush(fx, fy, fw, fh, 255);
                    Gdiplus::Pen rp(rb, 2.0f * sc);
                    DrawRoundedRect(g, rp, fx + 0.5f, fy + 0.5f, fw - 1.0f, fh - 1.0f, rad);
                    delete rb;
                } else {
                    Gdiplus::Pen bp(cardHov ? Gdiplus::Color(255, 92, 102, 130) : Gdiplus::Color(255, 36, 40, 54), 1.0f);
                    DrawRoundedRect(g, bp, fx, fy, fw, fh, rad);
                }
            } else {
                bool addHov = addHit(cx, cy, cardW, cardH, HitAction::OpenDropdown,
                                     static_cast<int>(DropdownId::AddWallpaper));
                Gdiplus::SolidBrush bg(addHov ? Gdiplus::Color(255, 24, 27, 38) : Gdiplus::Color(255, 18, 20, 28));
                FillRoundedRect(g, bg, fx, fy, fw, fh, rad);
                Gdiplus::Pen dashPen(addHov ? Gdiplus::Color(255, 110, 120, 150) : Gdiplus::Color(255, 48, 53, 72), 1.2f);
                dashPen.SetDashStyle(Gdiplus::DashStyleDash);
                DrawRoundedRect(g, dashPen, fx + 1.0f, fy + 1.0f, fw - 2.0f, fh - 2.0f, rad);

                Gdiplus::Font fontPlus(&ff, 26.0f * sc, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
                g.DrawString(L"+", -1, &fontPlus,
                             Gdiplus::RectF(fx, fy + fh * 0.22f, fw, fh * 0.36f), &sfCenter,
                             addHov ? &txtHi : &txtMid);
                g.DrawString(Tr(L"Add Wallpaper", L"Tambah Wallpaper"), -1, &fontBtn,
                             Gdiplus::RectF(fx, fy + fh * 0.56f, fw, fh * 0.24f), &sfCenter,
                             addHov ? &txtHi : &txtDim);
            }
        }
        g.ResetClip();
    } else if (m_activeTab == 1) {
        // ===== TAB 1: POD =====
        m_maxScrollY = 0;
        m_scrollY = 0;

        int maxW = std::min(S(740), innerW);
        int leftX = (W - maxW) / 2;
        int y = contentTop + S(4);

        bool podsOn = pods ? pods->IsEnabled() : false;
        g.DrawString(Tr(L"Show Pod", L"Tampilkan Pod"), -1, &fontSection,
                     Gdiplus::RectF(static_cast<float>(leftX), static_cast<float>(y), static_cast<float>(S(130)), static_cast<float>(S(28))),
                     &sfLeft, &txtHi);
        {
            int tw = S(44), th = S(24);
            int tx = leftX + (IsIndonesian() ? S(124) : S(92));
            bool hov = addHit(tx, y + S(2), tw, th, HitAction::TogglePods);
            DrawMinimalToggle(g, static_cast<float>(tx), static_cast<float>(y + S(2)),
                              static_cast<float>(tw), static_cast<float>(th), podsOn, hov);
        }
        int rx = leftX + maxW;
        int bResetW = S(104), bNewW = S(96);
        rx -= bResetW;
        drawButton(rx, y, bResetW, S(28), Tr(L"Reset Position", L"Reset Posisi"), HitAction::ResetPodPos);
        rx -= (bNewW + S(8));
        drawButton(rx, y, bNewW, S(28), Tr(L"+ New Pod", L"+ Pod Baru"), HitAction::NewPod);

        y += S(44);

        const PodStyle podStyles[4] = {
            PodStyle::MinimalHud, PodStyle::ObsidianHud, PodStyle::ChamferStealth, PodStyle::FrostedGhost
        };
        const wchar_t* podNames[4] = {L"Minimal HUD", L"Obsidian", L"Chamfer", L"Ghost"};
        int psGap = S(14);
        int psW = (maxW - psGap * 3) / 4;
        int psH = S(104);
        PodStyle curStyle = pods ? pods->GetStyle() : PodStyle::MinimalHud;

        for (int i = 0; i < 4; ++i) {
            int cx = leftX + i * (psW + psGap);
            bool active = (curStyle == podStyles[i]);
            bool hov = addHit(cx, y, psW, psH, HitAction::SetPodStyle, static_cast<int>(podStyles[i]));

            Gdiplus::SolidBrush bg(active ? Gdiplus::Color(255, 26, 29, 42)
                                          : (hov ? Gdiplus::Color(255, 22, 25, 36) : Gdiplus::Color(255, 19, 21, 30)));
            FillRoundedRect(g, bg, static_cast<float>(cx), static_cast<float>(y),
                            static_cast<float>(psW), static_cast<float>(psH), 10.0f * sc);

            DrawPodStylePreview(g, podStyles[i], static_cast<float>(cx + S(4)), static_cast<float>(y + S(8)),
                                static_cast<float>(psW - S(8)), static_cast<float>(psH - S(34)));
            g.DrawString(podNames[i], -1, &fontBtn,
                         Gdiplus::RectF(static_cast<float>(cx), static_cast<float>(y + psH - S(28)),
                                        static_cast<float>(psW), static_cast<float>(S(22))),
                         &sfCenter, active ? &txtHi : &txtMid);

            if (active) {
                Gdiplus::LinearGradientBrush* rb = CreateRainbowBrush(
                    static_cast<float>(cx), static_cast<float>(y), static_cast<float>(psW), static_cast<float>(psH), 250);
                Gdiplus::Pen rp(rb, 1.8f * sc);
                DrawRoundedRect(g, rp, static_cast<float>(cx), static_cast<float>(y),
                                static_cast<float>(psW), static_cast<float>(psH), 10.0f * sc);
                delete rb;
            } else {
                Gdiplus::Pen bp(Gdiplus::Color(255, 36, 40, 54), 1.0f);
                DrawRoundedRect(g, bp, static_cast<float>(cx), static_cast<float>(y),
                                static_cast<float>(psW), static_cast<float>(psH), 10.0f * sc);
            }
        }

        y += psH + S(22);

        int rowH = S(50);
        int panelH = rowH * 3;
        Gdiplus::SolidBrush panelBg(Gdiplus::Color(255, 19, 21, 30));
        FillRoundedRect(g, panelBg, static_cast<float>(leftX), static_cast<float>(y),
                        static_cast<float>(maxW), static_cast<float>(panelH), 11.0f * sc);
        Gdiplus::Pen panelPen(Gdiplus::Color(255, 34, 38, 52), 1.0f);
        DrawRoundedRect(g, panelPen, static_cast<float>(leftX), static_cast<float>(y),
                        static_cast<float>(maxW), static_cast<float>(panelH), 11.0f * sc);

        // Row 0: Scale dropdown
        {
            int ry = y;
            g.DrawString(Tr(L"Scale", L"Skala Pod"), -1, &fontBody,
                         Gdiplus::RectF(static_cast<float>(leftX + S(20)), static_cast<float>(ry),
                                        static_cast<float>(S(240)), static_cast<float>(rowH)),
                         &sfLeft, &txtHi);
            int curScale = pods ? pods->GetUiScalePercent() : 0;
            wchar_t sBuf[32]{};
            if (curScale == 0) wcscpy_s(sBuf, Tr(L"Auto", L"Otomatis"));
            else swprintf_s(sBuf, L"%d%%", curScale);
            int dw = S(132), dh = S(30);
            drawDropdownButton(leftX + maxW - S(20) - dw, ry + (rowH - dh) / 2, dw, dh, sBuf, DropdownId::PodScale);
        }

        // Row 1: Move Desktop Icons
        {
            int ry = y + rowH;
            g.DrawLine(&sepPen, leftX + S(18), ry, leftX + maxW - S(18), ry);
            g.DrawString(Tr(L"Move Icons from Desktop", L"Pindah Ikon dari Desktop"), -1, &fontBody,
                         Gdiplus::RectF(static_cast<float>(leftX + S(20)), static_cast<float>(ry),
                                        static_cast<float>(S(300)), static_cast<float>(rowH)),
                         &sfLeft, &txtHi);
            bool moveDesk = pods ? pods->IsMoveFromDesktopEnabled() : true;
            int tw = S(44), th = S(24);
            int tx = leftX + maxW - S(20) - tw;
            int ty = ry + (rowH - th) / 2;
            bool hov = addHit(tx, ty, tw, th, HitAction::ToggleMoveDesktop);
            DrawMinimalToggle(g, static_cast<float>(tx), static_cast<float>(ty),
                              static_cast<float>(tw), static_cast<float>(th), moveDesk, hov);
        }

        // Row 2: Lock Position
        {
            int ry = y + rowH * 2;
            g.DrawLine(&sepPen, leftX + S(18), ry, leftX + maxW - S(18), ry);
            g.DrawString(Tr(L"Lock Position", L"Kunci Posisi"), -1, &fontBody,
                         Gdiplus::RectF(static_cast<float>(leftX + S(20)), static_cast<float>(ry),
                                        static_cast<float>(S(300)), static_cast<float>(rowH)),
                         &sfLeft, &txtHi);
            bool locked = pods ? pods->IsPositionLocked() : false;
            int tw = S(44), th = S(24);
            int tx = leftX + maxW - S(20) - tw;
            int ty = ry + (rowH - th) / 2;
            bool hov = addHit(tx, ty, tw, th, HitAction::ToggleLockPos);
            DrawMinimalToggle(g, static_cast<float>(tx), static_cast<float>(ty),
                              static_cast<float>(tw), static_cast<float>(th), locked, hov);
        }
    } else if (m_activeTab == 2) {
        // ===== TAB 2: WIDGET (labeled Position & Scale dropdowns + 12 cards) =====
        m_maxScrollY = 0;
        m_scrollY = 0;

        int y = contentTop + S(2);

        // Left: Show toggle
        bool widgetOn = pods ? pods->IsClockEnabled() : false;
        g.DrawString(Tr(L"Show", L"Tampilkan"), -1, &fontSection,
                     Gdiplus::RectF(static_cast<float>(padX), static_cast<float>(y), static_cast<float>(S(88)), static_cast<float>(S(30))),
                     &sfLeft, &txtHi);
        {
            int tw = S(44), th = S(24);
            int tx = padX + (IsIndonesian() ? S(86) : S(54));
            bool hov = addHit(tx, y + S(3), tw, th, HitAction::ToggleWidget);
            DrawMinimalToggle(g, static_cast<float>(tx), static_cast<float>(y + S(3)),
                              static_cast<float>(tw), static_cast<float>(th), widgetOn, hov);
        }

        // Right: Clear labels + Clickable Dropdown buttons:  Position [ Docked to Pod ▾ ]   Scale [ 125% ▾ ]
        int rx = padX + innerW;
        int dh = S(30);

        int scaleDropW = S(88);
        rx -= scaleDropW;
        wchar_t wsBuf[24]{};
        swprintf_s(wsBuf, L"%d%%", pods ? pods->GetWidgetScalePercent() : 100);
        drawDropdownButton(rx, y, scaleDropW, dh, wsBuf, DropdownId::WidgetScale);

        int scaleLblW = S(46);
        rx -= (scaleLblW + S(4));
        g.DrawString(Tr(L"Scale", L"Skala"), -1, &fontMini,
                     Gdiplus::RectF(static_cast<float>(rx), static_cast<float>(y),
                                    static_cast<float>(scaleLblW), static_cast<float>(dh)),
                     &sfRight, &txtDim);

        rx -= S(16);
        int posDropW = S(148);
        rx -= posDropW;
        WidgetAnchor curAnchor = pods ? pods->GetWidgetAnchor() : WidgetAnchor::DockedPod;
        drawDropdownButton(rx, y, posDropW, dh, AnchorDisplayName(curAnchor), DropdownId::WidgetPosition);

        int posLblW = S(58);
        rx -= (posLblW + S(4));
        g.DrawString(Tr(L"Position", L"Posisi"), -1, &fontMini,
                     Gdiplus::RectF(static_cast<float>(rx), static_cast<float>(y),
                                    static_cast<float>(posLblW), static_cast<float>(dh)),
                     &sfRight, &txtDim);

        y += S(46);

        // 12 Spacious Visual Widget Cards (4 x 3)
        const WidgetModel wOrder[12] = {
            WidgetModel::HudTelemetry, WidgetModel::HeroClock, WidgetModel::FlipClock, WidgetModel::AnalogClock,
            WidgetModel::WeeklyCalendar, WidgetModel::SystemMonitor, WidgetModel::CompactStrip, WidgetModel::JapaneseModern,
            WidgetModel::JapaneseVertical, WidgetModel::MusicPlayer, WidgetModel::ClockMusic, WidgetModel::AudioVisualizer
        };
        WidgetModel curModel = pods ? pods->GetWidgetModel() : WidgetModel::HudTelemetry;
        int cols = 4;
        int gap = S(12);
        int cardW = (innerW - gap * (cols - 1)) / cols;
        int availH = std::max(S(240), H - y - S(22));
        int cardH = std::clamp((availH - gap * 2) / 3, S(76), S(112));

        for (int i = 0; i < 12; ++i) {
            int r = i / cols;
            int c = i % cols;
            int cx = padX + c * (cardW + gap);
            int cy = y + r * (cardH + gap);
            bool active = (curModel == wOrder[i]);
            bool hov = addHit(cx, cy, cardW, cardH, HitAction::SetWidgetModel, static_cast<int>(wOrder[i]));

            Gdiplus::SolidBrush bg(active ? Gdiplus::Color(255, 26, 29, 42)
                                          : (hov ? Gdiplus::Color(255, 22, 25, 36) : Gdiplus::Color(255, 19, 21, 30)));
            FillRoundedRect(g, bg, static_cast<float>(cx), static_cast<float>(cy),
                            static_cast<float>(cardW), static_cast<float>(cardH), 10.0f * sc);

            DrawWidgetMiniPreview(g, wOrder[i], fontMini, static_cast<float>(cx + S(8)), static_cast<float>(cy + S(8)),
                                  static_cast<float>(cardW - S(16)), static_cast<float>(cardH - S(34)));

            g.DrawString(WidgetCardLabel(wOrder[i]), -1, &fontBtn,
                         Gdiplus::RectF(static_cast<float>(cx + S(6)), static_cast<float>(cy + cardH - S(26)),
                                        static_cast<float>(cardW - S(12)), static_cast<float>(S(20))),
                         &sfCenter, active ? &txtHi : &txtMid);

            if (active) {
                Gdiplus::LinearGradientBrush* rb = CreateRainbowBrush(
                    static_cast<float>(cx), static_cast<float>(cy), static_cast<float>(cardW), static_cast<float>(cardH), 250);
                Gdiplus::Pen rp(rb, 1.8f * sc);
                DrawRoundedRect(g, rp, static_cast<float>(cx), static_cast<float>(cy),
                                static_cast<float>(cardW), static_cast<float>(cardH), 10.0f * sc);
                delete rb;
            } else {
                Gdiplus::Pen bp(Gdiplus::Color(255, 36, 40, 54), 1.0f);
                DrawRoundedRect(g, bp, static_cast<float>(cx), static_cast<float>(cy),
                                static_cast<float>(cardW), static_cast<float>(cardH), 10.0f * sc);
            }
        }
    } else {
        // ===== TAB 3: SETTINGS =====
        const int viewH = std::max(S(180), H - topBarH - S(16));
        g.SetClip(Gdiplus::Rect(0, topBarH + 1, W, H - topBarH));

        int panelW = std::min(S(540), innerW);
        int panelX = (W - panelW) / 2;
        int y = contentTop - m_scrollY;
        int rowH = S(44);

        auto mons = DesktopHost::EnumerateMonitors();
        bool multiMon = mons.size() > 1;
        int vidRows = multiMon ? 5 : 4;  // Language + FPS + Resolution + Scale (+ Display)
        int sysRows = 6;

        Gdiplus::SolidBrush panelBg(Gdiplus::Color(255, 19, 21, 30));
        Gdiplus::Pen panelPen(Gdiplus::Color(255, 34, 38, 52), 1.0f);

        // Card 1: General & Video Dropdowns
        int card1H = rowH * vidRows;
        FillRoundedRect(g, panelBg, static_cast<float>(panelX), static_cast<float>(y),
                        static_cast<float>(panelW), static_cast<float>(card1H), 11.0f * sc);
        DrawRoundedRect(g, panelPen, static_cast<float>(panelX), static_cast<float>(y),
                        static_cast<float>(panelW), static_cast<float>(card1H), 11.0f * sc);

        auto drawDropRow = [&](int baseY, int idx, const wchar_t* label, const wchar_t* val, DropdownId id) {
            int ry = baseY + idx * rowH;
            if (idx > 0) g.DrawLine(&sepPen, panelX + S(18), ry, panelX + panelW - S(18), ry);
            g.DrawString(label, -1, &fontBody,
                         Gdiplus::RectF(static_cast<float>(panelX + S(20)), static_cast<float>(ry),
                                        static_cast<float>(panelW - S(190)), static_cast<float>(rowH)),
                         &sfLeft, &txtHi);
            int dw = S(156), dh = S(28);
            drawDropdownButton(panelX + panelW - S(18) - dw, ry + (rowH - dh) / 2, dw, dh, val, id);
        };

        drawDropRow(y, 0, Tr(L"Language", L"Bahasa"),
                    cfg.language == 1 ? L"Bahasa Indonesia" : L"English", DropdownId::Language);

        wchar_t fpsTxt[24]{};
        if (cfg.maxFps == 0) wcscpy_s(fpsTxt, Tr(L"Native", L"Asli"));
        else swprintf_s(fpsTxt, L"%d FPS", cfg.maxFps);
        drawDropRow(y, 1, Tr(L"FPS Limit", L"Batas FPS"), fpsTxt, DropdownId::FpsLimit);

        wchar_t resTxt[24]{};
        if (cfg.renderHeight == 0) wcscpy_s(resTxt, Tr(L"Auto", L"Otomatis"));
        else swprintf_s(resTxt, L"%dp", cfg.renderHeight);
        drawDropRow(y, 2, Tr(L"Resolution", L"Resolusi"), resTxt, DropdownId::Resolution);

        const wchar_t* scaleTxt = (cfg.scaleMode == 0) ? Tr(L"Fill", L"Penuh")
                                : (cfg.scaleMode == 1 ? Tr(L"Fit", L"Utuh") : Tr(L"Stretch", L"Regangkan"));
        drawDropRow(y, 3, Tr(L"Video Scale", L"Skala Video"), scaleTxt, DropdownId::VideoScale);

        if (multiMon) {
            wchar_t monTxt[32]{};
            if (cfg.displayMode == 0) wcscpy_s(monTxt, Tr(L"Primary", L"Utama"));
            else if (cfg.displayMode == -1) wcscpy_s(monTxt, Tr(L"Span All", L"Semua Layar"));
            else swprintf_s(monTxt, L"Monitor %d", cfg.displayMode);
            drawDropRow(y, 4, Tr(L"Display", L"Target Layar"), monTxt, DropdownId::DisplayTarget);
        }

        y += card1H + S(12);

        // Card 2: System Toggles
        int card2H = rowH * sysRows;
        FillRoundedRect(g, panelBg, static_cast<float>(panelX), static_cast<float>(y),
                        static_cast<float>(panelW), static_cast<float>(card2H), 11.0f * sc);
        DrawRoundedRect(g, panelPen, static_cast<float>(panelX), static_cast<float>(y),
                        static_cast<float>(panelW), static_cast<float>(card2H), 11.0f * sc);

        auto drawSwitchRow = [&](int baseY, int idx, const wchar_t* label, bool val, HitAction act) {
            int ry = baseY + idx * rowH;
            if (idx > 0) g.DrawLine(&sepPen, panelX + S(18), ry, panelX + panelW - S(18), ry);
            g.DrawString(label, -1, &fontBody,
                         Gdiplus::RectF(static_cast<float>(panelX + S(20)), static_cast<float>(ry),
                                        static_cast<float>(panelW - S(100)), static_cast<float>(rowH)),
                         &sfLeft, &txtHi);
            int tw = S(42), th = S(22);
            int tx = panelX + panelW - S(18) - tw;
            int ty = ry + (rowH - th) / 2;
            bool hov = addHit(tx, ty, tw, th, act);
            DrawMinimalToggle(g, static_cast<float>(tx), static_cast<float>(ty),
                              static_cast<float>(tw), static_cast<float>(th), val, hov);
        };

        drawSwitchRow(y, 0, Tr(L"Start with Windows", L"Auto-Start Windows"), cfg.autoStart, HitAction::ToggleAutoStart);
        drawSwitchRow(y, 1, Tr(L"Pause on Fullscreen", L"Pause saat Fullscreen"), cfg.pauseOnFullscreen, HitAction::TogglePauseFs);
        drawSwitchRow(y, 2, Tr(L"Pause on Battery", L"Pause saat Baterai"), cfg.pauseOnBattery, HitAction::TogglePauseBat);
        drawSwitchRow(y, 3, Tr(L"Interactive Web", L"Web Interaktif"), cfg.webInteractive, HitAction::ToggleWebInteractive);
        drawSwitchRow(y, 4, Tr(L"Hide Desktop Icons", L"Sembunyikan Ikon Desktop"),
                      !DesktopPodsManager::AreNativeDesktopIconsVisible(), HitAction::ToggleHideNative);

        {
            int ry = y + 5 * rowH;
            g.DrawLine(&sepPen, panelX + S(18), ry, panelX + panelW - S(18), ry);
            g.DrawString(Tr(L"Pod Icons", L"Ikon di Dalam Pod"), -1, &fontBody,
                         Gdiplus::RectF(static_cast<float>(panelX + S(20)), static_cast<float>(ry),
                                        static_cast<float>(S(220)), static_cast<float>(rowH)),
                         &sfLeft, &txtHi);
            int bw = S(170), bh = S(28);
            drawButton(panelX + panelW - S(18) - bw, ry + (rowH - bh) / 2, bw, bh,
                       Tr(L"Restore to Desktop", L"Kembalikan ke Desktop"), HitAction::RestoreVault);
        }

        y += card2H + S(12);

        PROCESS_MEMORY_COUNTERS pmc{};
        double ramMb = 0.0;
        if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
            ramMb = static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);
        }
        wchar_t ramBuf[64]{};
        swprintf_s(ramBuf, L"RAM %.1f MB", ramMb);

        g.DrawString(L"ZeroWall 1.0", -1, &fontMini,
                     Gdiplus::RectF(static_cast<float>(panelX + S(4)), static_cast<float>(y),
                                    static_cast<float>(S(140)), static_cast<float>(S(20))),
                     &sfLeft, &txtDim);
        g.DrawString(ramBuf, -1, &fontMini,
                     Gdiplus::RectF(static_cast<float>(panelX + panelW - S(124)), static_cast<float>(y),
                                    static_cast<float>(S(120)), static_cast<float>(S(20))),
                     &sfRight, &txtDim);

        y += S(26);
        int contentH = (y + m_scrollY) - contentTop;
        m_maxScrollY = std::max(0, contentH - viewH);
        m_scrollY = std::clamp(m_scrollY, 0, m_maxScrollY);

        g.ResetClip();
    }

    // ===== FLOATING DARK DROPDOWN OVERLAY (painted on top of all content) =====
    if (m_openDropdown != DropdownId::None) {
        auto items = BuildDropdownItems(m_openDropdown);
        if (!items.empty()) {
            int itemH = S(32);
            int pad = S(5);
            int menuW = std::max(static_cast<int>(m_dropdownAnchor.right - m_dropdownAnchor.left), S(148));
            int menuH = static_cast<int>(items.size()) * itemH + pad * 2;

            int mx = m_dropdownAnchor.right - menuW;
            if (mx < padX) mx = m_dropdownAnchor.left;
            if (mx + menuW > W - S(12)) mx = W - menuW - S(12);

            int my = m_dropdownAnchor.bottom + S(5);
            if (my + menuH > H - S(10)) {
                my = m_dropdownAnchor.top - menuH - S(5);
            }
            if (my < topBarH + S(4)) my = topBarH + S(4);

            m_dropdownPopupRect = {mx, my, mx + menuW, my + menuH};

            float fx = static_cast<float>(mx), fy = static_cast<float>(my);
            float fw = static_cast<float>(menuW), fh = static_cast<float>(menuH);

            // Soft drop shadow
            Gdiplus::SolidBrush shadow1(Gdiplus::Color(95, 0, 0, 0));
            FillRoundedRect(g, shadow1, fx - 2, fy + 4, fw + 4, fh + 4, 11.0f * sc);

            // Floating obsidian panel
            Gdiplus::SolidBrush popBg(Gdiplus::Color(250, 22, 24, 34));
            FillRoundedRect(g, popBg, fx, fy, fw, fh, 9.0f * sc);
            Gdiplus::Pen popBorder(Gdiplus::Color(255, 62, 68, 92), 1.0f);
            DrawRoundedRect(g, popBorder, fx, fy, fw, fh, 9.0f * sc);

            for (size_t i = 0; i < items.size(); ++i) {
                int iy = my + pad + static_cast<int>(i) * itemH;
                RECT ir{mx + pad, iy, mx + menuW - pad, iy + itemH};
                m_hits.push_back({ir, HitAction::PickDropdownItem, items[i].value, L""});
                bool hov = PtInRect(&ir, m_mousePt) != FALSE;

                if (items[i].selected || hov) {
                    Gdiplus::SolidBrush ib(items[i].selected ? Gdiplus::Color(255, 34, 38, 54)
                                                             : Gdiplus::Color(255, 29, 32, 46));
                    FillRoundedRect(g, ib, static_cast<float>(ir.left), static_cast<float>(ir.top),
                                    static_cast<float>(ir.right - ir.left), static_cast<float>(itemH), 6.0f * sc);
                }

                // Crisp left rainbow bar on currently selected item (NO bullet dots!)
                if (items[i].selected) {
                    Gdiplus::LinearGradientBrush* rb = CreateRainbowBrush(
                        static_cast<float>(ir.left + S(3)), static_cast<float>(ir.top + S(6)),
                        static_cast<float>(S(3)), static_cast<float>(itemH - S(12)), 255);
                    FillRoundedRect(g, *rb, static_cast<float>(ir.left + S(3)), static_cast<float>(ir.top + S(6)),
                                    static_cast<float>(S(3)), static_cast<float>(itemH - S(12)), 1.5f);
                    delete rb;
                }

                g.DrawString(items[i].label.c_str(), -1, items[i].selected ? &fontBtn : &fontBody,
                             Gdiplus::RectF(static_cast<float>(ir.left + S(12)), static_cast<float>(ir.top),
                                            static_cast<float>(ir.right - ir.left - S(18)), static_cast<float>(itemH)),
                             &sfLeft, (items[i].selected || hov) ? &txtHi : &txtMid);
            }
        }
    }
}
