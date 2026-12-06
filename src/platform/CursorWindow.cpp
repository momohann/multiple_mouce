#include "platform/CursorWindow.h"

#include <cmath>
#include <map>
#include <mutex>

#include "platform/CursorImages.h"
#include "platform/GdiPlus.h"
#include "platform/Log.h"

namespace mm {

namespace {

constexpr wchar_t kClassName[] = L"MultiMousePointer";
constexpr double kPi = 3.14159265358979323846;

Gdiplus::Color gp(const Color& c, double alphaScale = 1.0) {
    double a = std::clamp(c.a * alphaScale, 0.0, 255.0);
    return Gdiplus::Color(static_cast<BYTE>(a), c.r, c.g, c.b);
}

// ------------------------------------------------------------------ image cache

struct CachedImage {
    std::unique_ptr<Gdiplus::Bitmap> bmp;
    int hotX = 0;
    int hotY = 0;
    bool ownHotspot = false;  // .cur/.ani carry their own hotspot
};

std::mutex g_imageMutex;
std::map<std::wstring, CachedImage> g_images;

bool endsWithI(const std::wstring& s, const wchar_t* suffix) {
    size_t n = wcslen(suffix);
    return s.size() >= n && _wcsicmp(s.c_str() + s.size() - n, suffix) == 0;
}

std::unique_ptr<Gdiplus::Bitmap> toBitmap(const cursor_images::Image& img) {
    if (!img.valid()) return nullptr;
    auto bmp = std::make_unique<Gdiplus::Bitmap>(img.w, img.h, PixelFormat32bppARGB);
    Gdiplus::BitmapData data{};
    Gdiplus::Rect r(0, 0, img.w, img.h);
    if (bmp->LockBits(&r, Gdiplus::ImageLockModeWrite, PixelFormat32bppARGB, &data) != Gdiplus::Ok) return nullptr;
    for (int y = 0; y < img.h; ++y) {
        memcpy(static_cast<BYTE*>(data.Scan0) + y * data.Stride, img.px.data() + static_cast<size_t>(y) * img.w,
               static_cast<size_t>(img.w) * 4);
    }
    bmp->UnlockBits(&data);
    return bmp;
}

const CachedImage* loadImage(const std::wstring& path) {
    auto it = g_images.find(path);
    if (it != g_images.end()) return it->second.bmp ? &it->second : nullptr;
    CachedImage img;
    if (endsWithI(path, L".cur") || endsWithI(path, L".ani") || endsWithI(path, L".ico")) {
        UINT type = endsWithI(path, L".ico") ? IMAGE_ICON : IMAGE_CURSOR;
        HANDLE h = LoadImageW(nullptr, path.c_str(), type, 0, 0, LR_LOADFROMFILE);
        if (h) {
            cursor_images::Image pixels;
            if (cursor_images::iconToImage(static_cast<HICON>(h), pixels)) {
                img.bmp = toBitmap(pixels);
                img.hotX = pixels.hotX;
                img.hotY = pixels.hotY;
            }
            img.ownHotspot = type == IMAGE_CURSOR;
            if (type == IMAGE_CURSOR) DestroyCursor(static_cast<HCURSOR>(h));
            else DestroyIcon(static_cast<HICON>(h));
        }
    } else {
        // Copy into our own bitmap so the file is not kept locked.
        Gdiplus::Bitmap file(path.c_str());
        if (file.GetLastStatus() == Gdiplus::Ok && file.GetWidth() > 0) {
            img.bmp = std::make_unique<Gdiplus::Bitmap>(file.GetWidth(), file.GetHeight(), PixelFormat32bppPARGB);
            Gdiplus::Graphics g(img.bmp.get());
            g.DrawImage(&file, 0, 0, file.GetWidth(), file.GetHeight());
        }
    }
    if (!img.bmp) logf("could not load cursor image '%s'", narrow(path).c_str());
    auto& slot = g_images[path];
    slot = std::move(img);
    return slot.bmp ? &slot : nullptr;
}

std::unique_ptr<Gdiplus::Font> makeFont(float px) {
    for (const wchar_t* family : {L"Yu Gothic UI", L"Meiryo UI", L"Segoe UI"}) {
        auto f = std::make_unique<Gdiplus::Font>(family, px, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        if (f->GetLastStatus() == Gdiplus::Ok && f->IsAvailable()) return f;
    }
    return std::make_unique<Gdiplus::Font>(Gdiplus::FontFamily::GenericSansSerif(), px, Gdiplus::FontStyleBold,
                                           Gdiplus::UnitPixel);
}

// ------------------------------------------------------------------ glyph geometry

const Gdiplus::PointF kArrow[] = {{0.0f, 0.0f},   {0.0f, 17.0f},  {4.2f, 13.2f}, {7.0f, 19.5f},
                                  {9.6f, 18.4f}, {6.9f, 12.3f}, {12.2f, 12.3f}};

struct Glyph {
    Gdiplus::RectF bounds;                     // relative to hotspot
    CursorShape shape = CursorShape::Arrow;    // vector shape when there is no image
    const CachedImage* image = nullptr;        // image chosen for the state
    std::unique_ptr<Gdiplus::Bitmap> windows;  // Windows cursor in the pointer colour
};

bool arrowLike(const Glyph& g) { return g.image || g.windows || g.shape == CursorShape::Arrow; }

// `s`: scale of vector shapes and images (1 = Windows size at 96 DPI).
Glyph measureGlyph(const CursorVisual& v, float s, float ds) {
    Glyph g;
    const auto& a = v.appearance;
    g.shape = a.shape;
    int role = static_cast<int>(v.role);
    if (role < 0 || role >= kCursorRoleCount) role = 0;

    // 1. An image chosen for this state (Drag falls back to the Normal image).
    const CursorImage* chosen = &a.images[role];
    if (chosen->empty() && v.role == CursorRole::Drag) chosen = &a.images[static_cast<int>(CursorRole::Normal)];
    if (!chosen->empty()) {
        g.image = loadImage(widen(chosen->path));
        if (g.image) {
            // Cursor files are authored for 96 DPI at 32px; PNGs at their native size.
            float hx = static_cast<float>(g.image->ownHotspot ? g.image->hotX : chosen->hotspotX);
            float hy = static_cast<float>(g.image->ownHotspot ? g.image->hotY : chosen->hotspotY);
            float w = static_cast<float>(g.image->bmp->GetWidth()) * s;
            float h = static_cast<float>(g.image->bmp->GetHeight()) * s;
            g.bounds = {-hx * s, -hy * s, w, h};
            return g;
        }
    }
    // 2. The Windows cursor for the state, drawn in the pointer's colours.
    if (a.shape == CursorShape::Windows) {
        float scale = static_cast<float>(a.size) * (a.scaleWithDpi ? ds : 1.0f);
        int px = static_cast<int>(std::lround(v.baseSize * scale));
        cursor_images::Image img;
        if (cursor_images::windowsCursor(v.role, px, img)) {
            cursor_images::tint(img, a.fill, a.outline);
            g.windows = toBitmap(img);
            if (g.windows) {
                g.bounds = {static_cast<float>(-img.hotX), static_cast<float>(-img.hotY), static_cast<float>(img.w),
                            static_cast<float>(img.h)};
                return g;
            }
        }
        g.shape = CursorShape::Arrow;  // scheme unavailable: the arrow looks closest
    }
    // 3. Vector shapes.
    float o = std::max(1.0f, 1.3f * s);
    switch (g.shape) {
        case CursorShape::Windows:
        case CursorShape::Arrow:
            g.bounds = {-o, -o, 12.2f * s + 2 * o, 19.5f * s + 2 * o};
            break;
        case CursorShape::Circle: {
            float r = 9.0f * s + 2.0f * s;
            g.bounds = {-r, -r, 2 * r, 2 * r};
            break;
        }
        case CursorShape::Crosshair: {
            float r = 11.0f * s + 2.0f * s;
            g.bounds = {-r, -r, 2 * r, 2 * r};
            break;
        }
        case CursorShape::Dot: {
            float r = 5.0f * s + 1.5f * s;
            g.bounds = {-r, -r, 2 * r, 2 * r};
            break;
        }
    }
    return g;
}

void drawGlyph(Gdiplus::Graphics& gr, const CursorVisual& v, float s, const Glyph& glyph) {
    const auto& a = v.appearance;
    float o = std::max(1.0f, 1.3f * s);
    Gdiplus::SolidBrush fill(gp(a.fill));
    Gdiplus::Pen outline(gp(a.outline), o);
    outline.SetLineJoin(Gdiplus::LineJoinRound);

    if (glyph.image) {
        gr.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        gr.DrawImage(glyph.image->bmp.get(), glyph.bounds);
    } else if (glyph.windows) {
        // Already at its final pixel size: copy it pixel for pixel.
        gr.SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
        gr.DrawImage(glyph.windows.get(), static_cast<INT>(glyph.bounds.X), static_cast<INT>(glyph.bounds.Y),
                     static_cast<INT>(glyph.bounds.Width), static_cast<INT>(glyph.bounds.Height));
    } else {
        switch (glyph.shape) {
            case CursorShape::Windows:
            case CursorShape::Arrow: {
                Gdiplus::PointF pts[7];
                for (int i = 0; i < 7; ++i) pts[i] = {kArrow[i].X * s, kArrow[i].Y * s};
                gr.FillPolygon(&fill, pts, 7);
                gr.DrawPolygon(&outline, pts, 7);
                break;
            }
            case CursorShape::Circle: {
                float r = 9.0f * s;
                Gdiplus::SolidBrush inner(gp(a.fill, 0.3));
                gr.FillEllipse(&inner, -r, -r, 2 * r, 2 * r);
                Gdiplus::Pen outer(gp(a.outline), 1.0f * s + 1.0f);
                gr.DrawEllipse(&outer, -r - 1.25f * s, -r - 1.25f * s, 2 * r + 2.5f * s, 2 * r + 2.5f * s);
                Gdiplus::Pen ring(gp(a.fill), 2.5f * s);
                gr.DrawEllipse(&ring, -r, -r, 2 * r, 2 * r);
                Gdiplus::SolidBrush center(gp(a.fill));
                gr.FillEllipse(&center, -1.5f * s, -1.5f * s, 3.0f * s, 3.0f * s);
                break;
            }
            case CursorShape::Crosshair: {
                float arm = 11.0f * s;
                float gap = 3.0f * s;
                float t = 2.0f * s;
                Gdiplus::Pen back(gp(a.outline), t + 2.0f * o);
                Gdiplus::Pen front(gp(a.fill), t);
                for (Gdiplus::Pen* p : {&back, &front}) {
                    p->SetStartCap(Gdiplus::LineCapRound);
                    p->SetEndCap(Gdiplus::LineCapRound);
                    gr.DrawLine(p, -arm, 0.0f, -gap, 0.0f);
                    gr.DrawLine(p, gap, 0.0f, arm, 0.0f);
                    gr.DrawLine(p, 0.0f, -arm, 0.0f, -gap);
                    gr.DrawLine(p, 0.0f, gap, 0.0f, arm);
                }
                Gdiplus::SolidBrush dot(gp(a.fill));
                gr.FillEllipse(&dot, -t * 0.6f, -t * 0.6f, t * 1.2f, t * 1.2f);
                break;
            }
            case CursorShape::Dot: {
                float r = 5.0f * s;
                gr.FillEllipse(&fill, -r, -r, 2 * r, 2 * r);
                Gdiplus::Pen p(gp(a.outline), 1.5f * s);
                gr.DrawEllipse(&p, -r, -r, 2 * r, 2 * r);
                break;
            }
        }
    }
    if (v.ownerBadge) {
        // Owner indicator: a small green dot at the top right of the pointer.
        float r = 3.2f * std::max(1.0f, s);
        float cx = glyph.bounds.X + glyph.bounds.Width + r * 0.4f;
        float cy = glyph.bounds.Y + r * 0.6f;
        Gdiplus::SolidBrush b(Gdiplus::Color(255, 40, 200, 90));
        Gdiplus::Pen p(Gdiplus::Color(255, 255, 255, 255), 1.4f);
        gr.FillEllipse(&b, cx - r, cy - r, 2 * r, 2 * r);
        gr.DrawEllipse(&p, cx - r, cy - r, 2 * r, 2 * r);
    }
    if (v.mark != 0) {
        // The last click was sent as touch (blue) or could not be delivered (red cross).
        float r = 4.5f * std::max(1.0f, s);
        float cx = glyph.bounds.X + glyph.bounds.Width + r * 0.4f;
        float cy = glyph.bounds.Y + glyph.bounds.Height - r * 0.4f;
        Gdiplus::Color c = v.mark == 1 ? Gdiplus::Color(240, 40, 120, 255) : Gdiplus::Color(240, 230, 40, 40);
        Gdiplus::SolidBrush b(c);
        gr.FillEllipse(&b, cx - r, cy - r, 2 * r, 2 * r);
        Gdiplus::Pen w(Gdiplus::Color(255, 255, 255, 255), std::max(1.2f, r * 0.3f));
        if (v.mark == 1) {
            gr.DrawLine(&w, cx - r * 0.45f, cy - r * 0.45f, cx + r * 0.45f, cy - r * 0.45f);  // a "T"
            gr.DrawLine(&w, cx, cy - r * 0.45f, cx, cy + r * 0.5f);
        } else {
            gr.DrawLine(&w, cx - r * 0.45f, cy - r * 0.45f, cx + r * 0.45f, cy + r * 0.45f);
            gr.DrawLine(&w, cx + r * 0.45f, cy - r * 0.45f, cx - r * 0.45f, cy + r * 0.45f);
        }
    }
    if (v.clickLocked) {
        // Small badge showing that ClickLock holds the button.
        float r = 3.5f * std::max(1.0f, s);
        float cx = glyph.bounds.X + glyph.bounds.Width - r;
        float cy = glyph.bounds.Y + glyph.bounds.Height - r;
        Gdiplus::SolidBrush b(Gdiplus::Color(255, 255, 255, 255));
        Gdiplus::Pen p(Gdiplus::Color(255, 0, 0, 0), 1.2f);
        gr.FillRectangle(&b, cx - r, cy - r, 2 * r, 2 * r);
        gr.DrawRectangle(&p, cx - r, cy - r, 2 * r, 2 * r);
    }
}

// Highlight radius (outer extent) for the current animation state.
float highlightExtent(const CursorVisual& v, float ds) {
    const auto& h = v.highlight;
    float R = h.radius * ds;
    float T = h.thickness * ds;
    float ext = 0.0f;
    if (h.always) ext = R + T;
    switch (v.anim) {
        case HighlightAnim::Ripple: ext = std::max(ext, R * 1.2f + T); break;
        case HighlightAnim::Locate: ext = std::max(ext, R * 3.0f + T); break;
        case HighlightAnim::Flash: ext = std::max(ext, R * 1.3f + 1.5f * T); break;
        case HighlightAnim::None: break;
    }
    if (v.dwellProgress >= 0.0) ext = std::max(ext, 15.0f * ds + 3.0f);
    return ext;
}

// Dwell click: an arc that closes when the click happens.
void drawDwell(Gdiplus::Graphics& gr, const CursorVisual& v, float ds) {
    if (v.dwellProgress < 0.0) return;
    float r = 13.0f * ds;
    Gdiplus::Pen back(Gdiplus::Color(110, 0, 0, 0), 4.0f * ds);
    gr.DrawEllipse(&back, -r, -r, 2 * r, 2 * r);
    Gdiplus::Pen arc(gp(v.highlight.color, 1.0), 3.0f * ds);
    float sweep = static_cast<float>(std::clamp(v.dwellProgress, 0.0, 1.0) * 360.0);
    if (sweep > 0.5f) gr.DrawArc(&arc, -r, -r, 2 * r, 2 * r, -90.0f, sweep);
}

void drawRing(Gdiplus::Graphics& gr, const Color& c, double alphaScale, float r, float t, bool filled) {
    if (r <= 0) return;
    if (filled) {
        Gdiplus::SolidBrush b(gp(c, alphaScale * 0.6));
        gr.FillEllipse(&b, -r, -r, 2 * r, 2 * r);
    } else {
        Gdiplus::Pen p(gp(c, alphaScale), t);
        gr.DrawEllipse(&p, -r, -r, 2 * r, 2 * r);
    }
}

void drawHighlight(Gdiplus::Graphics& gr, const CursorVisual& v, float ds) {
    const auto& h = v.highlight;
    float R = h.radius * ds;
    float T = h.thickness * ds;
    bool halo = h.style == HighlightStyle::Halo;
    if (h.always) drawRing(gr, h.color, 1.0, R, T, halo);
    double p = std::clamp(v.animProgress, 0.0, 1.0);
    switch (v.anim) {
        case HighlightAnim::Ripple:
            drawRing(gr, h.color, 1.0 - p, R * static_cast<float>(0.3 + 0.9 * p), T, halo);
            break;
        case HighlightAnim::Locate: {
            float r1 = R * static_cast<float>(3.0 - 2.0 * p);
            drawRing(gr, h.color, 1.0 - 0.5 * p, r1, T, false);
            drawRing(gr, h.color, 1.0 - 0.5 * p, r1 * 0.55f, T, false);
            break;
        }
        case HighlightAnim::Flash: {
            float r = R * static_cast<float>(1.0 + 0.25 * std::sin(p * kPi * 4.0));
            drawRing(gr, h.color, 1.0 - 0.6 * p, r, T * 1.5f, halo);
            break;
        }
        case HighlightAnim::None: break;
    }
}

}  // namespace

// ------------------------------------------------------------------ surface

void CursorWindow::Surface::reset() {
    if (dc) {
        SelectObject(dc, old);
        DeleteDC(dc);
    }
    if (bmp) DeleteObject(bmp);
    dc = nullptr;
    bmp = nullptr;
    old = nullptr;
    bits = nullptr;
    w = h = 0;
}

bool CursorWindow::Surface::ensure(int nw, int nh) {
    if (dc && nw == w && nh == h) {
        memset(bits, 0, static_cast<size_t>(w) * h * 4);
        return true;
    }
    reset();
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = nw;
    bi.bmiHeader.biHeight = -nh;  // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    HDC screen = GetDC(nullptr);
    dc = CreateCompatibleDC(screen);
    bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screen);
    if (!dc || !bmp) {
        reset();
        return false;
    }
    old = SelectObject(dc, bmp);
    w = nw;
    h = nh;
    memset(bits, 0, static_cast<size_t>(w) * h * 4);
    return true;
}

// ------------------------------------------------------------------ window

namespace {
ATOM g_classAtom = 0;
bool g_bandTried = false;
bool g_inBand = false;

// CreateWindowInBand (user32, undocumented but stable since Windows 8) puts the window
// into a z-order band. Only UI Access processes may use the UI Access band, which lies
// above the taskbar, Start, Task Manager's "always on top" and the lock screen.
using CreateWindowInBandFn = HWND(WINAPI*)(DWORD, ATOM, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE,
                                           LPVOID, DWORD);
constexpr DWORD kZbidUiAccess = 2;

bool isPointerWindow(HWND h) {
    wchar_t cls[64] = {};
    return GetClassNameW(h, cls, 64) > 0 && wcscmp(cls, kClassName) == 0;
}
}  // namespace

void CursorWindow::registerClass() {
    if (g_classAtom) return;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kClassName;
    g_classAtom = RegisterClassExW(&wc);
}

void CursorWindow::clearImageCache() {
    std::lock_guard<std::mutex> lock(g_imageMutex);
    g_images.clear();
}

CursorWindow::CursorWindow() = default;
CursorWindow::~CursorWindow() { destroy(); }

static HWND createLayered() {
    const DWORD ex = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    HINSTANCE inst = GetModuleHandleW(nullptr);
    if (!g_bandTried || g_inBand) {
        static auto createInBand = reinterpret_cast<CreateWindowInBandFn>(
            reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "CreateWindowInBand")));
        if (createInBand && g_classAtom && hasUiAccess()) {
            HWND h = createInBand(ex, g_classAtom, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, inst, nullptr,
                                  kZbidUiAccess);
            if (!g_bandTried) {
                g_bandTried = true;
                g_inBand = h != nullptr;
                logf("pointer windows: %s", h ? "UI Access band" : "normal top-most (CreateWindowInBand refused)");
            }
            if (h) return h;
        }
        g_bandTried = true;
    }
    return CreateWindowExW(ex, kClassName, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, inst, nullptr);
}

HWND createBandWindow(ATOM atom, const wchar_t* className, DWORD exStyle, int x, int y, int w, int h, void* param) {
    HINSTANCE inst = GetModuleHandleW(nullptr);
    exStyle |= WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    static auto createInBand = reinterpret_cast<CreateWindowInBandFn>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "CreateWindowInBand")));
    if (createInBand && atom && hasUiAccess() && CursorWindow::inUiAccessBand()) {
        if (HWND hw = createInBand(exStyle, atom, L"", WS_POPUP, x, y, w, h, nullptr, nullptr, inst, param, kZbidUiAccess)) {
            return hw;
        }
    }
    return CreateWindowExW(exStyle, className, L"", WS_POPUP, x, y, w, h, nullptr, nullptr, inst, param);
}

bool CursorWindow::isPointer(HWND h) { return isPointerWindow(h); }

bool CursorWindow::inUiAccessBand() {
    if (!g_bandTried && hasUiAccess()) {
        // No pointer window yet: try once with a throw-away window.
        registerClass();
        if (HWND probe = createLayered()) DestroyWindow(probe);
    }
    return g_inBand;
}

bool CursorWindow::create() {
    registerClass();
    hwnd_ = createLayered();
    return hwnd_ != nullptr;
}

void CursorWindow::destroy() {
    setTrailCount(0);
    if (hwnd_) DestroyWindow(hwnd_);
    hwnd_ = nullptr;
    main_.reset();
    glyph_.reset();
    hasContent_ = false;
    visible_ = false;
}

void CursorWindow::pushSurface(HWND hwnd, Surface& s, POINT topLeft, BYTE alpha) {
    if (!hwnd || !s.dc) return;
    SIZE size{s.w, s.h};
    POINT src{0, 0};
    BLENDFUNCTION bf{AC_SRC_OVER, 0, alpha, AC_SRC_ALPHA};
    UpdateLayeredWindow(hwnd, nullptr, &topLeft, &size, s.dc, &src, 0, &bf, ULW_ALPHA);
}

void CursorWindow::render(const CursorVisual& v) {
    if (!hwnd_) return;
    float ds = v.dpi / 96.0f;
    float s = static_cast<float>(v.appearance.size) * (v.appearance.scaleWithDpi ? ds : 1.0f) *
              (static_cast<float>(std::max(v.baseSize, 16)) / 32.0f);
    std::lock_guard<std::mutex> lock(g_imageMutex);
    Glyph glyph = measureGlyph(v, s, ds);

    // Label metrics.
    std::unique_ptr<Gdiplus::Font> font;
    Gdiplus::RectF labelRect;
    bool label = v.showLabel && !v.label.empty();
    if (label) {
        font = makeFont(11.0f * ds);
        Gdiplus::Bitmap tmp(1, 1, PixelFormat32bppPARGB);
        Gdiplus::Graphics mg(&tmp);
        Gdiplus::RectF measured;
        mg.MeasureString(v.label.c_str(), -1, font.get(), Gdiplus::PointF(0, 0), &measured);
        float padX = 4.0f * ds;
        float padY = 1.5f * ds;
        float w = measured.Width + 2 * padX;
        float h = measured.Height + 2 * padY;
        bool below = arrowLike(glyph);
        float x = glyph.bounds.X + glyph.bounds.Width + 2.0f * ds;
        float y = below ? glyph.bounds.Y + glyph.bounds.Height - h * 0.6f : -h / 2;
        labelRect = {x, y, w, h};
    }

    // Total bounds relative to the hotspot.
    float ext = highlightExtent(v, ds);
    float minX = std::min(glyph.bounds.X, -ext);
    float minY = std::min(glyph.bounds.Y, -ext);
    float maxX = std::max(glyph.bounds.X + glyph.bounds.Width, ext);
    float maxY = std::max(glyph.bounds.Y + glyph.bounds.Height, ext);
    if (label) {
        minY = std::min(minY, labelRect.Y);
        maxX = std::max(maxX, labelRect.X + labelRect.Width);
        maxY = std::max(maxY, labelRect.Y + labelRect.Height);
    }
    int hx = static_cast<int>(std::ceil(-minX)) + 2;
    int hy = static_cast<int>(std::ceil(-minY)) + 2;
    int w = hx + static_cast<int>(std::ceil(maxX)) + 2;
    int h = hy + static_cast<int>(std::ceil(maxY)) + 2;
    w = std::clamp(w, 1, 4096);
    h = std::clamp(h, 1, 4096);
    if (!main_.ensure(w, h)) return;
    hot_ = {hx, hy};
    alpha_ = static_cast<BYTE>(std::clamp(v.appearance.opacity, 0.1, 1.0) * 255.0);

    {
        Gdiplus::Bitmap bmp(w, h, w * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(main_.bits));
        Gdiplus::Graphics gr(&bmp);
        gr.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        gr.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        gr.TranslateTransform(static_cast<float>(hx), static_cast<float>(hy));
        drawHighlight(gr, v, ds);
        drawDwell(gr, v, ds);
        drawGlyph(gr, v, s, glyph);
        if (label) {
            const Color& f = v.appearance.fill;
            Gdiplus::SolidBrush bg(Gdiplus::Color(215, f.r, f.g, f.b));
            float r = 3.0f * ds;
            Gdiplus::GraphicsPath path;
            const auto& R = labelRect;
            path.AddArc(R.X, R.Y, 2 * r, 2 * r, 180, 90);
            path.AddArc(R.X + R.Width - 2 * r, R.Y, 2 * r, 2 * r, 270, 90);
            path.AddArc(R.X + R.Width - 2 * r, R.Y + R.Height - 2 * r, 2 * r, 2 * r, 0, 90);
            path.AddArc(R.X, R.Y + R.Height - 2 * r, 2 * r, 2 * r, 90, 90);
            path.CloseFigure();
            gr.FillPath(&bg, &path);
            double lum = 0.299 * f.r + 0.587 * f.g + 0.114 * f.b;
            Gdiplus::SolidBrush text(lum > 150 ? Gdiplus::Color(255, 0, 0, 0) : Gdiplus::Color(255, 255, 255, 255));
            gr.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
            gr.DrawString(v.label.c_str(), -1, font.get(), Gdiplus::PointF(R.X + 4.0f * ds, R.Y + 1.5f * ds), &text);
        }
    }
    hasContent_ = true;
    pushSurface(hwnd_, main_, {x_ - hot_.x, y_ - hot_.y}, alpha_);

    // Glyph-only surface for trails.
    if (!trails_.empty()) {
        int gx = static_cast<int>(std::ceil(-glyph.bounds.X)) + 1;
        int gy = static_cast<int>(std::ceil(-glyph.bounds.Y)) + 1;
        int gw = gx + static_cast<int>(std::ceil(glyph.bounds.X + glyph.bounds.Width)) + 1;
        int gh = gy + static_cast<int>(std::ceil(glyph.bounds.Y + glyph.bounds.Height)) + 1;
        if (glyph_.ensure(std::clamp(gw, 1, 1024), std::clamp(gh, 1, 1024))) {
            glyphHot_ = {gx, gy};
            CursorVisual plain = v;
            plain.clickLocked = false;
            plain.ownerBadge = false;
            plain.mark = 0;
            Gdiplus::Bitmap bmp(glyph_.w, glyph_.h, glyph_.w * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(glyph_.bits));
            Gdiplus::Graphics gr(&bmp);
            gr.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            gr.TranslateTransform(static_cast<float>(gx), static_cast<float>(gy));
            drawGlyph(gr, plain, s, glyph);
            int n = static_cast<int>(trails_.size());
            for (int i = 0; i < n; ++i) {
                BYTE a = static_cast<BYTE>(alpha_ * (i + 1) / (n + 2));
                pushSurface(trails_[static_cast<size_t>(i)], glyph_, {x_ - glyphHot_.x, y_ - glyphHot_.y}, a);
            }
        }
    }
}

void CursorWindow::moveTo(int x, int y) {
    x_ = x;
    y_ = y;
    if (!hwnd_ || !hasContent_) return;
    SetWindowPos(hwnd_, nullptr, x - hot_.x, y - hot_.y, 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

void CursorWindow::setVisible(bool visible) {
    if (!hwnd_ || visible == visible_) return;
    visible_ = visible;
    ShowWindow(hwnd_, visible ? SW_SHOWNOACTIVATE : SW_HIDE);
    if (!visible) {
        for (HWND t : trails_) ShowWindow(t, SW_HIDE);
    }
}

bool CursorWindow::captureExclusionSupported() {
    // WDA_EXCLUDEFROMCAPTURE exists since Windows 10 2004 (build 19041); older systems
    // would show a black box instead.
    static int supported = -1;
    if (supported < 0) {
        using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
        auto fn = reinterpret_cast<RtlGetVersionFn>(
            reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")));
        OSVERSIONINFOW vi{};
        vi.dwOSVersionInfoSize = sizeof(vi);
        supported = fn && fn(&vi) == 0 && (vi.dwMajorVersion > 10 || (vi.dwMajorVersion == 10 && vi.dwBuildNumber >= 19041));
    }
    return supported == 1;
}

void CursorWindow::setExcludeFromCapture(bool exclude) {
    if (exclude == excludeCapture_ || !hwnd_) return;
    if (exclude && !captureExclusionSupported()) return;
    excludeCapture_ = exclude;
    constexpr DWORD kExcludeFromCapture = 0x00000011;  // WDA_EXCLUDEFROMCAPTURE
    DWORD affinity = exclude ? kExcludeFromCapture : 0;
    SetWindowDisplayAffinity(hwnd_, affinity);
    for (HWND t : trails_) SetWindowDisplayAffinity(t, affinity);
}

void CursorWindow::bringToTop() {
    if (!hwnd_ || !visible_) return;
    const UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_NOSENDCHANGING;
    for (HWND t : trails_) SetWindowPos(t, HWND_TOPMOST, 0, 0, 0, 0, flags);
    SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, flags);
}

bool CursorWindow::coveredByOther() const {
    if (!hwnd_ || !visible_) return false;
    // Is any visible window that is not one of our pointers above this one?
    HWND above = GetWindow(hwnd_, GW_HWNDPREV);
    for (int i = 0; above && i < 256; ++i) {
        if (IsWindowVisible(above) && !isPointerWindow(above)) return true;
        above = GetWindow(above, GW_HWNDPREV);
    }
    return false;
}

void CursorWindow::setTrailCount(int count) {
    count = std::clamp(count, 0, 7);
    while (static_cast<int>(trails_.size()) > count) {
        DestroyWindow(trails_.back());
        trails_.pop_back();
    }
    while (static_cast<int>(trails_.size()) < count) {
        HWND t = createLayered();
        if (!t) break;
        if (excludeCapture_) SetWindowDisplayAffinity(t, 0x00000011);
        trails_.push_back(t);
    }
}

void CursorWindow::updateTrail(const std::vector<POINT>& positions) {
    size_t n = trails_.size();
    for (size_t i = 0; i < n; ++i) {
        HWND t = trails_[i];
        bool show = visible_ && glyph_.dc && i < positions.size() &&
                    !(positions[i].x == x_ && positions[i].y == y_);
        if (show) {
            SetWindowPos(t, nullptr, positions[i].x - glyphHot_.x, positions[i].y - glyphHot_.y, 0, 0,
                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        } else if (IsWindowVisible(t)) {
            ShowWindow(t, SW_HIDE);
        }
    }
}

}  // namespace mm
