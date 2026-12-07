#include "platform/Overlay.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "platform/CursorWindow.h"
#include "platform/GdiPlus.h"
#include "platform/InputHook.h"
#include "platform/Log.h"

namespace mm {

namespace {
constexpr wchar_t kAnnotationClass[] = L"MultiMouseAnnotation";
constexpr wchar_t kShadeClass[] = L"MultiMouseShade";
constexpr DWORD kExcludeFromCapture = 0x00000011;  // WDA_EXCLUDEFROMCAPTURE
ATOM g_annotationAtom = 0;
ATOM g_shadeAtom = 0;

LRESULT CALLBACK annotationProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    }
    auto* self = reinterpret_cast<AnnotationOverlay*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self) return self->handle(hwnd, msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT CALLBACK shadeProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_NCHITTEST: return HTTRANSPARENT;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        default: return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

void registerClasses() {
    if (g_annotationAtom && g_shadeAtom) return;
    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = annotationProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_CROSS);  // pointers show "precision" while drawing
    wc.lpszClassName = kAnnotationClass;
    if (!g_annotationAtom) g_annotationAtom = RegisterClassExW(&wc);
    wc.lpfnWndProc = shadeProc;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    wc.lpszClassName = kShadeClass;
    if (!g_shadeAtom) g_shadeAtom = RegisterClassExW(&wc);
}

// 32 bit top-down DIB section selected into a memory DC.
struct Dib {
    HDC dc = nullptr;
    HBITMAP bmp = nullptr;
    HGDIOBJ old = nullptr;
    uint32_t* bits = nullptr;
    int w = 0;
    int h = 0;
    bool create(int width, int height) {
        reset();
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = width;
        bi.bmiHeader.biHeight = -height;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        HDC screen = GetDC(nullptr);
        dc = CreateCompatibleDC(screen);
        void* p = nullptr;
        bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &p, nullptr, 0);
        ReleaseDC(nullptr, screen);
        if (!dc || !bmp) {
            reset();
            return false;
        }
        old = SelectObject(dc, bmp);
        bits = static_cast<uint32_t*>(p);
        w = width;
        h = height;
        return true;
    }
    void reset() {
        if (dc && old) SelectObject(dc, old);
        if (bmp) DeleteObject(bmp);
        if (dc) DeleteDC(dc);
        dc = nullptr;
        bmp = nullptr;
        old = nullptr;
        bits = nullptr;
        w = h = 0;
    }
    ~Dib() { reset(); }
};

Gdiplus::Color gdiColor(const Color& c) { return Gdiplus::Color(c.a, c.r, c.g, c.b); }
}  // namespace

bool isOverlayWindow(HWND h) {
    wchar_t cls[64] = {};
    if (!h || GetClassNameW(h, cls, 64) <= 0) return false;
    return wcscmp(cls, kAnnotationClass) == 0 || wcscmp(cls, kShadeClass) == 0;
}

// ====================================================================== annotation

struct AnnotationOverlay::Surface {
    HWND hwnd = nullptr;
    RectI rect;
    Dib dib;
    RECT dirty{0, 0, 0, 0};
    bool hasDirty = false;
    void markDirty(int l, int t, int r, int b) {
        l = std::max(l, 0);
        t = std::max(t, 0);
        r = std::min(r, dib.w);
        b = std::min(b, dib.h);
        if (l >= r || t >= b) return;
        if (!hasDirty) {
            dirty = {l, t, r, b};
            hasDirty = true;
        } else {
            dirty.left = std::min<LONG>(dirty.left, l);
            dirty.top = std::min<LONG>(dirty.top, t);
            dirty.right = std::max<LONG>(dirty.right, r);
            dirty.bottom = std::max<LONG>(dirty.bottom, b);
        }
    }
    ~Surface() {
        if (hwnd) DestroyWindow(hwnd);
    }
};

AnnotationOverlay::AnnotationOverlay() = default;
AnnotationOverlay::~AnnotationOverlay() { destroy(); }

bool AnnotationOverlay::create(const std::vector<MonitorInfo>& monitors) {
    destroy();
    registerClasses();
    for (const auto& m : monitors) {
        auto s = std::make_unique<Surface>();
        s->rect = m.rect;
        if (!s->dib.create(m.rect.width(), m.rect.height())) {
            logf("annotation: no memory for a %dx%d surface", m.rect.width(), m.rect.height());
            continue;
        }
        s->hwnd = createBandWindow(g_annotationAtom, kAnnotationClass, WS_EX_LAYERED | WS_EX_TRANSPARENT, m.rect.left,
                                   m.rect.top, m.rect.width(), m.rect.height(), this);
        if (!s->hwnd) continue;
        if (CursorWindow::captureExclusionSupported()) {
            // Drawings are meant to be seen by the audience: never excluded.
        }
        surfaces_.push_back(std::move(s));
    }
    interactive_ = false;
    visible_ = false;
    drawn_ = false;
    for (auto& s : surfaces_) {
        fillBackground(*s);
        s->markDirty(0, 0, s->dib.w, s->dib.h);
    }
    return !surfaces_.empty();
}

void AnnotationOverlay::destroy() {
    surfaces_.clear();
    interactive_ = false;
    visible_ = false;
    drawn_ = false;
}

HWND AnnotationOverlay::firstWindow() const { return surfaces_.empty() ? nullptr : surfaces_.front()->hwnd; }

namespace {
constexpr UINT kRaiseFlags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_NOSENDCHANGING;
}

void AnnotationOverlay::raise() {
    if (!visible_) return;
    for (auto& s : surfaces_) SetWindowPos(s->hwnd, HWND_TOPMOST, 0, 0, 0, 0, kRaiseFlags);
}

bool AnnotationOverlay::isOverlayWindow(HWND h) const {
    for (const auto& s : surfaces_) {
        if (s->hwnd == h) return true;
    }
    return false;
}

// Interactive: the background is not quite transparent (alpha 1) so the windows
// catch pen / touch / mouse input instead of the applications below.
void AnnotationOverlay::fillBackground(Surface& s) {
    const uint32_t bg = interactive_ ? 0x01000000u : 0u;
    size_t n = static_cast<size_t>(s.dib.w) * static_cast<size_t>(s.dib.h);
    uint32_t* px = s.dib.bits;
    for (size_t i = 0; i < n; ++i) {
        if ((px[i] >> 24) <= 1) px[i] = bg;
    }
}

void AnnotationOverlay::setInteractive(bool interactive) {
    if (interactive == interactive_) return;
    interactive_ = interactive;
    for (auto& s : surfaces_) {
        LONG_PTR ex = GetWindowLongPtrW(s->hwnd, GWL_EXSTYLE);
        ex = interactive ? (ex & ~static_cast<LONG_PTR>(WS_EX_TRANSPARENT)) : (ex | WS_EX_TRANSPARENT);
        SetWindowLongPtrW(s->hwnd, GWL_EXSTYLE, ex);
        fillBackground(*s);
        s->markDirty(0, 0, s->dib.w, s->dib.h);
    }
    flush();
}

void AnnotationOverlay::show(bool visible) {
    if (visible == visible_) return;
    visible_ = visible;
    for (auto& s : surfaces_) {
        if (visible) {
            s->markDirty(0, 0, s->dib.w, s->dib.h);
        } else {
            ShowWindow(s->hwnd, SW_HIDE);
        }
    }
    if (visible) {
        flush();
        for (auto& s : surfaces_) {
            ShowWindow(s->hwnd, SW_SHOWNOACTIVATE);
            SetWindowPos(s->hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
    }
}

void AnnotationOverlay::line(PointD a, PointD b, const Color& c, float width, bool erase) {
    width = std::clamp(width, 1.0f, 200.0f);
    float pad = width * (erase ? 2.0f : 1.0f) + 2.0f;
    for (auto& s : surfaces_) {
        const RectI& r = s->rect;
        double minX = std::min(a.x, b.x) - pad, maxX = std::max(a.x, b.x) + pad;
        double minY = std::min(a.y, b.y) - pad, maxY = std::max(a.y, b.y) + pad;
        if (maxX < r.left || minX >= r.right || maxY < r.top || minY >= r.bottom) continue;
        Gdiplus::Bitmap bmp(s->dib.w, s->dib.h, s->dib.w * 4, PixelFormat32bppPARGB,
                            reinterpret_cast<BYTE*>(s->dib.bits));
        Gdiplus::Graphics g(&bmp);
        g.SetSmoothingMode(erase ? Gdiplus::SmoothingModeNone : Gdiplus::SmoothingModeAntiAlias);
        Gdiplus::PointF pa(static_cast<float>(a.x - r.left), static_cast<float>(a.y - r.top));
        Gdiplus::PointF pb(static_cast<float>(b.x - r.left), static_cast<float>(b.y - r.top));
        if (erase) {
            g.SetCompositingMode(Gdiplus::CompositingModeSourceCopy);
            Gdiplus::Pen pen(Gdiplus::Color(interactive_ ? 1 : 0, 0, 0, 0), width * 2.0f);
            pen.SetStartCap(Gdiplus::LineCapRound);
            pen.SetEndCap(Gdiplus::LineCapRound);
            if (pa.X == pb.X && pa.Y == pb.Y) pb.X += 0.5f;
            g.DrawLine(&pen, pa, pb);
        } else {
            Gdiplus::Pen pen(gdiColor(c), width);
            pen.SetStartCap(Gdiplus::LineCapRound);
            pen.SetEndCap(Gdiplus::LineCapRound);
            pen.SetLineJoin(Gdiplus::LineJoinRound);
            if (pa.X == pb.X && pa.Y == pb.Y) {
                Gdiplus::SolidBrush br(gdiColor(c));
                g.FillEllipse(&br, pa.X - width / 2, pa.Y - width / 2, width, width);
            } else {
                g.DrawLine(&pen, pa, pb);
            }
            drawn_ = true;
        }
        s->markDirty(static_cast<int>(minX - r.left), static_cast<int>(minY - r.top),
                     static_cast<int>(std::ceil(maxX - r.left)) + 1, static_cast<int>(std::ceil(maxY - r.top)) + 1);
    }
}

void AnnotationOverlay::dot(PointD p, const Color& c, float width) { line(p, p, c, width, false); }

void AnnotationOverlay::clear() {
    for (auto& s : surfaces_) {
        std::memset(s->dib.bits, 0, static_cast<size_t>(s->dib.w) * static_cast<size_t>(s->dib.h) * 4);
        fillBackground(*s);
        s->markDirty(0, 0, s->dib.w, s->dib.h);
    }
    drawn_ = false;
    flush();
}

void AnnotationOverlay::flush() {
    if (!visible_) return;
    for (auto& s : surfaces_) {
        if (!s->hasDirty) continue;
        s->hasDirty = false;
        POINT dst{s->rect.left, s->rect.top};
        SIZE size{s->dib.w, s->dib.h};
        POINT src{0, 0};
        BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        UPDATELAYEREDWINDOWINFO info{};
        info.cbSize = sizeof(info);
        info.pptDst = &dst;
        info.psize = &size;
        info.hdcSrc = s->dib.dc;
        info.pptSrc = &src;
        info.pblend = &bf;
        info.dwFlags = ULW_ALPHA;
        info.prcDirty = &s->dirty;
        if (!UpdateLayeredWindowIndirect(s->hwnd, &info)) {
            UpdateLayeredWindow(s->hwnd, nullptr, &dst, &size, s->dib.dc, &src, 0, &bf, ULW_ALPHA);
        }
    }
}

LRESULT AnnotationOverlay::handle(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_POINTERACTIVATE: return PA_NOACTIVATE;
        case WM_POINTERDOWN:
        case WM_POINTERUPDATE:
        case WM_POINTERUP: {
            UINT32 id = GET_POINTERID_WPARAM(wp);
            POINTER_INPUT_TYPE type = PT_POINTER;
            if (!GetPointerType(id, &type) || (type != PT_PEN && type != PT_TOUCH)) break;
            POINTER_INFO pi{};
            if (!GetPointerInfo(id, &pi)) break;
            NativeStroke s;
            s.id = id;
            s.pen = type == PT_PEN;
            s.pos = {static_cast<double>(pi.ptPixelLocation.x), static_cast<double>(pi.ptPixelLocation.y)};
            bool contact = (pi.pointerFlags & POINTER_FLAG_INCONTACT) != 0;
            if (msg == WM_POINTERDOWN) s.phase = NativeStroke::Phase::Down;
            else if (msg == WM_POINTERUP || !contact) s.phase = NativeStroke::Phase::Up;
            else s.phase = NativeStroke::Phase::Move;
            if (s.pen) {
                POINTER_PEN_INFO pen{};
                if (GetPointerPenInfo(id, &pen)) {
                    if (pen.penMask & PEN_MASK_PRESSURE) s.pressure = std::clamp(pen.pressure / 1024.0, 0.0, 1.0);
                    s.erase = (pen.penFlags & (PEN_FLAG_ERASER | PEN_FLAG_INVERTED | PEN_FLAG_BARREL)) != 0;
                }
            }
            if (onNative && (contact || s.phase == NativeStroke::Phase::Up)) onNative(s);
            return 0;  // handled: no mouse messages are made from it
        }
        case WM_NCHITTEST:
            return interactive_ ? HTCLIENT : HTTRANSPARENT;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ====================================================================== spotlight

SpotlightOverlay::~SpotlightOverlay() { destroy(); }

bool SpotlightOverlay::create(const std::vector<MonitorInfo>& monitors, int dimPercent) {
    destroy();
    registerClasses();
    BYTE alpha = static_cast<BYTE>(std::clamp(dimPercent, 10, 95) * 255 / 100);
    for (const auto& m : monitors) {
        HWND h = createBandWindow(g_shadeAtom, kShadeClass, WS_EX_LAYERED | WS_EX_TRANSPARENT, m.rect.left, m.rect.top,
                                  m.rect.width(), m.rect.height(), nullptr);
        if (!h) continue;
        SetLayeredWindowAttributes(h, 0, alpha, LWA_ALPHA);
        windows_.push_back({h, m.rect});
    }
    last_.clear();
    lastRadius_ = -1;
    for (auto& w : windows_) ShowWindow(w.hwnd, SW_SHOWNOACTIVATE);
    return !windows_.empty();
}

void SpotlightOverlay::destroy() {
    for (auto& w : windows_) DestroyWindow(w.hwnd);
    windows_.clear();
    last_.clear();
}

void SpotlightOverlay::raise() {
    for (auto& w : windows_) SetWindowPos(w.hwnd, HWND_TOPMOST, 0, 0, 0, 0, kRaiseFlags);
}

bool SpotlightOverlay::isOverlayWindow(HWND h) const {
    for (const auto& w : windows_) {
        if (w.hwnd == h) return true;
    }
    return false;
}

void SpotlightOverlay::update(const std::vector<PointD>& centers, int radius) {
    std::vector<POINT> pts;
    pts.reserve(centers.size());
    for (const auto& c : centers) pts.push_back({static_cast<LONG>(std::lround(c.x)), static_cast<LONG>(std::lround(c.y))});
    bool same = radius == lastRadius_ && pts.size() == last_.size() &&
                std::equal(pts.begin(), pts.end(), last_.begin(),
                           [](const POINT& a, const POINT& b) { return a.x == b.x && a.y == b.y; });
    if (same) return;
    last_ = pts;
    lastRadius_ = radius;
    for (auto& w : windows_) {
        HRGN rgn = CreateRectRgn(0, 0, w.rect.width(), w.rect.height());
        for (const auto& p : pts) {
            int x = p.x - w.rect.left;
            int y = p.y - w.rect.top;
            if (x < -radius || y < -radius || x > w.rect.width() + radius || y > w.rect.height() + radius) continue;
            HRGN hole = CreateEllipticRgn(x - radius, y - radius, x + radius + 1, y + radius + 1);
            CombineRgn(rgn, rgn, hole, RGN_DIFF);
            DeleteObject(hole);
        }
        SetWindowRgn(w.hwnd, rgn, TRUE);  // the window owns the region from now on
    }
}

// ====================================================================== magnifier

namespace {
Dib g_lens;
}

Magnifier::~Magnifier() { destroy(); }

bool Magnifier::create(int size, int zoomPercent) {
    destroy();
    registerClasses();
    size_ = std::clamp(size, 120, 600);
    zoom_ = std::clamp(zoomPercent, 150, 800);
    hwnd_ = createBandWindow(g_shadeAtom, kShadeClass, WS_EX_LAYERED | WS_EX_TRANSPARENT, 0, 0, size_, size_, nullptr);
    if (!hwnd_) return false;
    excluded_ = CursorWindow::captureExclusionSupported() && SetWindowDisplayAffinity(hwnd_, kExcludeFromCapture);
    if (!g_lens.create(size_, size_)) {
        destroy();
        return false;
    }
    return true;
}

void Magnifier::raise() {
    if (hwnd_ && IsWindowVisible(hwnd_)) SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, kRaiseFlags);
}

void Magnifier::destroy() {
    if (hwnd_) DestroyWindow(hwnd_);
    hwnd_ = nullptr;
    g_lens.reset();
}

void Magnifier::update(PointD center, const RectI& mon) {
    if (!hwnd_ || !g_lens.dc || mon.empty()) return;
    int src = std::max(8, size_ * 100 / zoom_);
    int cx = static_cast<int>(std::lround(center.x));
    int cy = static_cast<int>(std::lround(center.y));
    int sx = std::clamp(cx - src / 2, mon.left, std::max(mon.left, mon.right - src));
    int sy = std::clamp(cy - src / 2, mon.top, std::max(mon.top, mon.bottom - src));

    HDC screen = GetDC(nullptr);
    SetStretchBltMode(g_lens.dc, COLORONCOLOR);
    StretchBlt(g_lens.dc, 0, 0, size_, size_, screen, sx, sy, src, src, SRCCOPY | CAPTUREBLT);
    ReleaseDC(nullptr, screen);
    GdiFlush();

    // Round lens: opaque inside, a soft edge, transparent outside.
    double r = size_ / 2.0 - 1.0;
    double c = size_ / 2.0;
    for (int y = 0; y < size_; ++y) {
        uint32_t* row = g_lens.bits + static_cast<size_t>(y) * static_cast<size_t>(size_);
        double dy = y + 0.5 - c;
        for (int x = 0; x < size_; ++x) {
            double dx = x + 0.5 - c;
            double d = std::sqrt(dx * dx + dy * dy);
            if (d >= r) {
                row[x] = 0;
            } else if (d > r - 1.5) {
                double a = (r - d) / 1.5;
                uint32_t px = row[x];
                auto ch = [&](int shift) { return static_cast<uint32_t>(((px >> shift) & 0xFF) * a) << shift; };
                row[x] = ch(0) | ch(8) | ch(16) | (static_cast<uint32_t>(255 * a) << 24);
            } else {
                row[x] |= 0xFF000000u;
            }
        }
    }
    {
        Gdiplus::Bitmap bmp(size_, size_, size_ * 4, PixelFormat32bppPARGB, reinterpret_cast<BYTE*>(g_lens.bits));
        Gdiplus::Graphics g(&bmp);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        Gdiplus::Pen ring(Gdiplus::Color(230, 40, 40, 40), 3.0f);
        g.DrawEllipse(&ring, 2.0f, 2.0f, size_ - 5.0f, size_ - 5.0f);
        Gdiplus::Pen inner(Gdiplus::Color(200, 255, 255, 255), 1.0f);
        g.DrawEllipse(&inner, 4.0f, 4.0f, size_ - 9.0f, size_ - 9.0f);
    }

    // Next to the pointer, never over the magnified area.
    int gap = 24;
    int lx = cx + src / 2 + gap;
    if (lx + size_ > mon.right) lx = cx - src / 2 - gap - size_;
    if (lx < mon.left) lx = std::clamp(lx, mon.left, std::max(mon.left, mon.right - size_));
    int ly = std::clamp(cy - size_ / 2, mon.top, std::max(mon.top, mon.bottom - size_));
    POINT dst{lx, ly};
    SIZE sz{size_, size_};
    POINT origin{0, 0};
    BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(hwnd_, nullptr, &dst, &sz, g_lens.dc, &origin, 0, &bf, ULW_ALPHA);
    if (!IsWindowVisible(hwnd_)) ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
}

}  // namespace mm
