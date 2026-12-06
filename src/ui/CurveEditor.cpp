#include "ui/CurveEditor.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "platform/Tr.h"

namespace mm::ui {

namespace {
constexpr wchar_t kClass[] = L"MultiMouseCurveEditor";

void registerClass() {
    static bool done = false;
    if (done) return;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_DBLCLKS | CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = DefWindowProcW;  // replaced once the object is attached
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_CROSS);
    wc.lpszClassName = kClass;
    RegisterClassExW(&wc);
    done = true;
}

int scale(HWND h, int v) {
    UINT dpi = GetDpiForWindow(h);
    return MulDiv(v, dpi ? static_cast<int>(dpi) : 96, 96);
}
}  // namespace

HWND CurveEditor::create(HWND parent, Layout& layout, int x, int y, int w, int h, int id) {
    registerClass();
    hwnd_ = layout.add(parent, kClass, L"", WS_VISIBLE | WS_TABSTOP, WS_EX_CLIENTEDGE, x, y, w, h, id);
    if (hwnd_) {
        SetWindowLongPtrW(hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        SetWindowLongPtrW(hwnd_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&CurveEditor::proc));
    }
    return hwnd_;
}

void CurveEditor::setPoints(const std::vector<SpeedPoint>& pts) {
    pts_ = normalizeSpeedCurve(pts);
    drag_ = hover_ = -1;
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void CurveEditor::setColor(COLORREF c) {
    color_ = c;
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

LRESULT CALLBACK CurveEditor::proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<CurveEditor*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self) return self->handle(msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

RECT CurveEditor::plotRect() const {
    RECT rc;
    GetClientRect(hwnd_, &rc);
    rc.left += scale(hwnd_, 34);
    rc.right -= scale(hwnd_, 10);
    rc.top += scale(hwnd_, 10);
    rc.bottom -= scale(hwnd_, 24);
    if (rc.right <= rc.left) rc.right = rc.left + 1;
    if (rc.bottom <= rc.top) rc.bottom = rc.top + 1;
    return rc;
}

POINT CurveEditor::toScreen(const SpeedPoint& p) const {
    RECT r = plotRect();
    double fx = std::clamp(p.in / kMaxIn, 0.0, 1.0);
    double fy = std::clamp(p.out / kMaxOut, 0.0, 1.0);
    return {r.left + static_cast<LONG>(std::lround(fx * (r.right - r.left))),
            r.bottom - static_cast<LONG>(std::lround(fy * (r.bottom - r.top)))};
}

SpeedPoint CurveEditor::fromScreen(int x, int y) const {
    RECT r = plotRect();
    double fx = static_cast<double>(x - r.left) / (r.right - r.left);
    double fy = static_cast<double>(r.bottom - y) / (r.bottom - r.top);
    SpeedPoint p;
    p.in = std::round(std::clamp(fx, 0.0, 1.0) * kMaxIn * 2.0) / 2.0;     // 0.5 count steps
    p.out = std::round(std::clamp(fy, 0.0, 1.0) * kMaxOut * 20.0) / 20.0;  // 0.05 steps
    return p;
}

int CurveEditor::hitTest(int x, int y) const {
    int best = -1;
    int bestD = scale(hwnd_, 8) * scale(hwnd_, 8);
    for (size_t i = 0; i < pts_.size(); ++i) {
        POINT s = toScreen(pts_[i]);
        int d = (s.x - x) * (s.x - x) + (s.y - y) * (s.y - y);
        if (d <= bestD) {
            bestD = d;
            best = static_cast<int>(i);
        }
    }
    return best;
}

void CurveEditor::notifyParent() {
    SendMessageW(GetParent(hwnd_), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(hwnd_), EN_CHANGE),
                 reinterpret_cast<LPARAM>(hwnd_));
}

void CurveEditor::paint(HDC dc) {
    RECT client;
    GetClientRect(hwnd_, &client);
    bool enabled = IsWindowEnabled(hwnd_) != FALSE;
    FillRect(dc, &client, GetSysColorBrush(COLOR_WINDOW));
    RECT r = plotRect();
    HFONT font = reinterpret_cast<HFONT>(SendMessageW(GetParent(hwnd_), WM_GETFONT, 0, 0));
    HGDIOBJ oldFont = font ? SelectObject(dc, font) : nullptr;
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, GetSysColor(COLOR_GRAYTEXT));

    HPEN grid = CreatePen(PS_SOLID, 1, RGB(225, 225, 225));
    HPEN unity = CreatePen(PS_DOT, 1, RGB(150, 150, 150));
    HPEN axis = CreatePen(PS_SOLID, 1, RGB(120, 120, 120));
    HGDIOBJ oldPen = SelectObject(dc, grid);
    wchar_t buf[32];
    for (int i = 0; i <= 6; ++i) {  // gain lines
        POINT a = toScreen({0.0, static_cast<double>(i)});
        SelectObject(dc, i == 1 ? unity : grid);
        MoveToEx(dc, r.left, a.y, nullptr);
        LineTo(dc, r.right, a.y);
        swprintf(buf, 32, L"%d", i);
        RECT t{client.left + 2, a.y - 8, r.left - 4, a.y + 8};
        DrawTextW(dc, buf, -1, &t, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
    }
    SelectObject(dc, grid);
    for (int v = 0; v <= 60; v += 10) {  // speed lines
        POINT a = toScreen({static_cast<double>(v), 0.0});
        MoveToEx(dc, a.x, r.top, nullptr);
        LineTo(dc, a.x, r.bottom);
        swprintf(buf, 32, L"%d", v);
        RECT t{a.x - 20, r.bottom + 2, a.x + 20, r.bottom + scale(hwnd_, 20)};
        DrawTextW(dc, buf, -1, &t, DT_CENTER | DT_SINGLELINE | DT_TOP);
    }
    SelectObject(dc, axis);
    MoveToEx(dc, r.left, r.top, nullptr);
    LineTo(dc, r.left, r.bottom);
    LineTo(dc, r.right, r.bottom);

    // Curve: flat before the first and after the last point, like the engine.
    COLORREF lineColor = enabled ? color_ : RGB(170, 170, 170);
    HPEN curve = CreatePen(PS_SOLID, scale(hwnd_, 2), lineColor);
    SelectObject(dc, curve);
    if (!pts_.empty()) {
        POINT first = toScreen({0.0, pts_.front().out});
        MoveToEx(dc, first.x, first.y, nullptr);
        for (const auto& p : pts_) {
            POINT s = toScreen(p);
            LineTo(dc, s.x, s.y);
        }
        POINT last = toScreen({kMaxIn, pts_.back().out});
        LineTo(dc, last.x, last.y);
    }
    HBRUSH fill = CreateSolidBrush(lineColor);
    HBRUSH hot = CreateSolidBrush(RGB(230, 60, 60));
    HGDIOBJ oldBrush = SelectObject(dc, fill);
    int rad = scale(hwnd_, 4);
    for (size_t i = 0; i < pts_.size(); ++i) {
        POINT s = toScreen(pts_[i]);
        bool active = static_cast<int>(i) == drag_ || (drag_ < 0 && static_cast<int>(i) == hover_);
        SelectObject(dc, active && enabled ? hot : fill);
        Ellipse(dc, s.x - rad, s.y - rad, s.x + rad + 1, s.y + rad + 1);
    }
    int shown = drag_ >= 0 ? drag_ : hover_;
    SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
    if (shown >= 0 && shown < static_cast<int>(pts_.size()) && enabled) {
        wchar_t in[16], out[16];
        swprintf(in, 16, L"%.1f", pts_[shown].in);
        swprintf(out, 16, L"%.2f", pts_[shown].out);
        std::wstring t = trf(L"速さ %1 → 倍率 %2", {in, out});
        RECT tr2{r.left + 6, r.top + 2, r.right - 4, r.top + scale(hwnd_, 20)};
        DrawTextW(dc, t.c_str(), -1, &tr2, DT_LEFT | DT_SINGLELINE | DT_TOP);
    } else {
        RECT tr2{r.left + 6, r.top + 2, r.right - 4, r.top + scale(hwnd_, 20)};
        SetTextColor(dc, GetSysColor(COLOR_GRAYTEXT));
        DrawTextW(dc, tr(L"縦: 倍率　横: 速さ（カウント/回）"), -1, &tr2, DT_LEFT | DT_SINGLELINE | DT_TOP);
    }
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    if (oldFont) SelectObject(dc, oldFont);
    DeleteObject(grid);
    DeleteObject(unity);
    DeleteObject(axis);
    DeleteObject(curve);
    DeleteObject(fill);
    DeleteObject(hot);
}

LRESULT CurveEditor::handle(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd_, &ps);
            RECT rc;
            GetClientRect(hwnd_, &rc);
            HDC mem = CreateCompatibleDC(dc);
            HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
            HGDIOBJ old = SelectObject(mem, bmp);
            paint(mem);
            BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteObject(bmp);
            DeleteDC(mem);
            EndPaint(hwnd_, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_ENABLE:
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        case WM_LBUTTONDOWN: {
            SetFocus(hwnd_);
            int i = hitTest(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            if (i >= 0) {
                drag_ = i;
                SetCapture(hwnd_);
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }
        case WM_MOUSEMOVE: {
            int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            if (drag_ >= 0 && drag_ < static_cast<int>(pts_.size())) {
                SpeedPoint p = fromScreen(x, y);
                // Keep the order: a point stays between its neighbours.
                double lo = drag_ > 0 ? pts_[drag_ - 1].in + 0.5 : 0.0;
                double hi = drag_ + 1 < static_cast<int>(pts_.size()) ? pts_[drag_ + 1].in - 0.5 : kMaxIn;
                if (hi >= lo) p.in = std::clamp(p.in, lo, hi);
                pts_[drag_] = p;
                InvalidateRect(hwnd_, nullptr, FALSE);
            } else {
                int h = hitTest(x, y);
                if (h != hover_) {
                    hover_ = h;
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
                TrackMouseEvent(&tme);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            if (hover_ >= 0) {
                hover_ = -1;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        case WM_LBUTTONUP:
            if (drag_ >= 0) {
                drag_ = -1;
                ReleaseCapture();
                pts_ = normalizeSpeedCurve(pts_);
                InvalidateRect(hwnd_, nullptr, FALSE);
                notifyParent();
            }
            return 0;
        case WM_CAPTURECHANGED:
            if (drag_ >= 0 && reinterpret_cast<HWND>(lp) != hwnd_) {
                drag_ = -1;
                pts_ = normalizeSpeedCurve(pts_);
                InvalidateRect(hwnd_, nullptr, FALSE);
                notifyParent();
            }
            return 0;
        case WM_LBUTTONDBLCLK: {
            if (pts_.size() >= 12) return 0;
            SpeedPoint p = fromScreen(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            for (const auto& q : pts_) {
                if (std::fabs(q.in - p.in) < 0.5) return 0;
            }
            pts_.push_back(p);
            pts_ = normalizeSpeedCurve(pts_);
            InvalidateRect(hwnd_, nullptr, FALSE);
            notifyParent();
            return 0;
        }
        case WM_RBUTTONUP: {
            int i = hitTest(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            if (i >= 0 && pts_.size() > 2) {
                pts_.erase(pts_.begin() + i);
                hover_ = -1;
                InvalidateRect(hwnd_, nullptr, FALSE);
                notifyParent();
            }
            return 0;
        }
        case WM_GETDLGCODE:
            return DLGC_WANTARROWS;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

}  // namespace mm::ui
