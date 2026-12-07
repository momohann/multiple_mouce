#include "ui/UiKit.h"

#include <commctrl.h>

#include <algorithm>
#include <cmath>

#include "core/Lang.h"
#include "platform/Tr.h"

namespace mm::ui {

namespace {
constexpr wchar_t kPanelClass[] = L"MultiMousePanel";
COLORREF g_panelBg = CLR_INVALID;

LRESULT CALLBACK panelProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    // Set by Layout::makeScrollable: the page scrolls.
    auto* layout = reinterpret_cast<Layout*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_VSCROLL:
        case WM_HSCROLL:
            if (!lp && layout) {  // the page's own scroll bar (lp: a slider)
                layout->onScroll(hwnd, msg == WM_VSCROLL, LOWORD(wp));
                return 0;
            }
            return SendMessageW(GetAncestor(hwnd, GA_ROOT), msg, wp, lp);
        case WM_MOUSEWHEEL:
        case WM_MOUSEHWHEEL:
            if (layout) {
                layout->onWheel(hwnd, msg == WM_MOUSEHWHEEL, GET_WHEEL_DELTA_WPARAM(wp));
                return 0;
            }
            break;
        case WM_COMMAND:
        case WM_NOTIFY:
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX:
        case WM_DRAWITEM:
            return SendMessageW(GetAncestor(hwnd, GA_ROOT), msg, wp, lp);
        case WM_ERASEBKGND: {
            RECT rc;
            GetClientRect(hwnd, &rc);
            HBRUSH b = GetSysColorBrush(COLOR_WINDOW);
            bool own = g_panelBg != CLR_INVALID;
            if (own) b = CreateSolidBrush(g_panelBg);
            FillRect(reinterpret_cast<HDC>(wp), &rc, b);
            if (own) DeleteObject(b);
            return 1;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// Sliders and drop-down lists change their value on the wheel. On a scrolling page the
// wheel scrolls the page unless the control was clicked first (has the focus).
LRESULT CALLBACK wheelGuardProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR isCombo) {
    if ((msg == WM_MOUSEWHEEL || msg == WM_MOUSEHWHEEL) && GetFocus() != h &&
        !(isCombo && SendMessageW(h, CB_GETDROPPEDSTATE, 0, 0))) {
        return SendMessageW(GetParent(h), msg, wp, lp);
    }
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(h, wheelGuardProc, id);
    return DefSubclassProc(h, msg, wp, lp);
}
}  // namespace

void setPanelBackground(COLORREF c) { g_panelBg = c; }

void registerPanelClass() {
    static bool done = false;
    if (done) return;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = panelProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kPanelClass;
    RegisterClassExW(&wc);
    done = true;
}

HWND createPanel(HWND parent) {
    registerPanelClass();
    return CreateWindowExW(WS_EX_CONTROLPARENT, kPanelClass, L"", WS_CHILD | WS_CLIPCHILDREN, 0, 0, 10, 10, parent,
                           nullptr, GetModuleHandleW(nullptr), nullptr);
}

// ------------------------------------------------------------------ Layout

Layout::~Layout() {
    if (font_) DeleteObject(font_);
    if (bold_) DeleteObject(bold_);
}

void Layout::init(HWND top) {
    top_ = top;
    dpi_ = GetDpiForWindow(top);
    if (dpi_ == 0) dpi_ = 96;
    createFonts();
}

void preferReadableFace(LOGFONTW& lf) {
    if (lang::english()) return;
    static int available = -1;  // Meiryo UI installed?
    if (available < 0) {
        LOGFONTW q{};
        q.lfCharSet = DEFAULT_CHARSET;
        wcscpy_s(q.lfFaceName, L"Meiryo UI");
        HDC dc = GetDC(nullptr);
        available = 0;
        EnumFontFamiliesExW(
            dc, &q,
            [](const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM p) -> int {
                *reinterpret_cast<int*>(p) = 1;
                return 0;
            },
            reinterpret_cast<LPARAM>(&available), 0);
        ReleaseDC(nullptr, dc);
    }
    if (available) wcscpy_s(lf.lfFaceName, L"Meiryo UI");
}

void Layout::createFonts() {
    if (font_) DeleteObject(font_);
    if (bold_) DeleteObject(bold_);
    NONCLIENTMETRICSW ncm{};
    ncm.cbSize = sizeof(ncm);
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0, dpi_);
    preferReadableFace(ncm.lfMessageFont);
    ncm.lfMessageFont.lfQuality = CLEARTYPE_QUALITY;
    ncm.lfMessageFont.lfHeight = MulDiv(ncm.lfMessageFont.lfHeight, scale_, 100);
    font_ = CreateFontIndirectW(&ncm.lfMessageFont);
    LOGFONTW b = ncm.lfMessageFont;
    b.lfWeight = FW_BOLD;
    bold_ = CreateFontIndirectW(&b);
}

HWND Layout::add(HWND parent, const wchar_t* cls, const wchar_t* text, DWORD style, DWORD exStyle, int x, int y,
                 int w, int h, int id) {
    HWND hwnd = CreateWindowExW(exStyle, cls, text, style | WS_CHILD, 0, 0, px(w), px(h), parent,
                                reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
    if (hwnd) {
        SendMessageW(hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
        items_.push_back({hwnd, parent, {x, y, x + w, y + h}, false});
        apply(items_.back());
        if (scroller(parent)) {
            bool isCombo = lstrcmpiW(cls, WC_COMBOBOXW) == 0;
            if (isCombo || lstrcmpiW(cls, TRACKBAR_CLASSW) == 0) {
                SetWindowSubclass(hwnd, wheelGuardProc, 1, isCombo ? 1 : 0);
            }
        }
    }
    return hwnd;
}

void Layout::track(HWND hwnd, HWND parent, int x, int y, int w, int h) {
    items_.push_back({hwnd, parent, {x, y, x + w, y + h}, false});
    apply(items_.back());
}

void Layout::move(HWND hwnd, int x, int y, int w, int h) {
    for (auto& it : items_) {
        if (it.hwnd == hwnd) {
            it.design = {x, y, x + w, y + h};
            apply(it);
            return;
        }
    }
}

void Layout::setBold(HWND hwnd) {
    for (auto& it : items_) {
        if (it.hwnd == hwnd) it.bold = true;
    }
    SendMessageW(hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(bold_), TRUE);
}

bool Layout::designRect(HWND hwnd, RECT& out) const {
    for (const auto& it : items_) {
        if (it.hwnd == hwnd) {
            out = it.design;
            return true;
        }
    }
    return false;
}

Layout::Scroller* Layout::scroller(HWND panel) {
    for (auto& [h, sc] : scrollers_) {
        if (h == panel) return &sc;
    }
    return nullptr;
}

void Layout::setScale(int percent) { scale_ = std::clamp(percent, 50, 300); }
void Layout::setSpacing(double factor) { spacing_ = std::clamp(factor, 1.0, 2.0); }

void Layout::apply(const Item& it) {
    int x = px(it.design.left), y = px(it.design.top);
    int w = px(it.design.right - it.design.left), h = px(it.design.bottom - it.design.top);
    if (const Scroller* sc = scroller(it.parent)) {
        // Rows of a scrolling page move apart by the spacing; the controls keep their size.
        y = px(static_cast<int>(std::lround(it.design.top * spacing_)));
        x -= sc->x;
        y -= sc->y;
    }
    SetWindowPos(it.hwnd, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

void Layout::onDpiChanged(UINT newDpi) {
    dpi_ = newDpi;
    relayout();
}

void Layout::relayout() {
    createFonts();
    for (auto& [h, sc] : scrollers_) sc = Scroller{};
    for (const auto& it : items_) {
        SendMessageW(it.hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(it.bold ? bold_ : font_), FALSE);
        apply(it);
    }
    updateAllScroll();
    InvalidateRect(top_, nullptr, TRUE);
}

void Layout::makeScrollable(HWND panel) {
    if (!panel || scroller(panel)) return;
    SetWindowLongPtrW(panel, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    scrollers_.push_back({panel, Scroller{}});
}

void Layout::updateAllScroll() {
    for (auto& [h, sc] : scrollers_) updateScroll(h);
}

void Layout::updateScroll(HWND panel) {
    Scroller* sc = scroller(panel);
    if (!sc) return;
    RECT wr;
    GetWindowRect(panel, &wr);
    const int W = wr.right - wr.left, H = wr.bottom - wr.top;
    if (W <= 0 || H <= 0) return;
    // Extent of the visible children with the page scrolled to its start.
    int cw = 0, ch = 0;
    for (HWND c = GetWindow(panel, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) {
        if (!(GetWindowLongW(c, GWL_STYLE) & WS_VISIBLE)) continue;
        RECT r;
        GetWindowRect(c, &r);
        MapWindowPoints(nullptr, panel, reinterpret_cast<POINT*>(&r), 2);
        cw = std::max(cw, static_cast<int>(r.right) + sc->x);
        ch = std::max(ch, static_cast<int>(r.bottom) + sc->y);
    }
    cw += px(8);
    ch += px(16);
    const int sbw = GetSystemMetricsForDpi(SM_CXVSCROLL, dpi_), sbh = GetSystemMetricsForDpi(SM_CYHSCROLL, dpi_);
    bool needV = ch > H;
    bool needH = cw > (needV ? W - sbw : W);
    if (needH && !needV) needV = ch > H - sbh;
    const int clientW = W - (needV ? sbw : 0), clientH = H - (needH ? sbh : 0);
    const int maxX = needH ? cw - clientW : 0, maxY = needV ? ch - clientH : 0;
    const int nx = std::clamp(sc->x, 0, maxX), ny = std::clamp(sc->y, 0, maxY);
    SCROLLINFO si{};
    si.cbSize = sizeof(si);
    si.fMask = SIF_RANGE | SIF_PAGE;
    si.nMin = 0;
    si.nMax = needV ? ch - 1 : 0;
    si.nPage = needV ? static_cast<UINT>(clientH) : 1;
    SetScrollInfo(panel, SB_VERT, &si, TRUE);
    si.nMax = needH ? cw - 1 : 0;
    si.nPage = needH ? static_cast<UINT>(clientW) : 1;
    SetScrollInfo(panel, SB_HORZ, &si, TRUE);
    if (nx != sc->x || ny != sc->y) {
        scrollTo(panel, nx, ny);
    } else {
        SetScrollPos(panel, SB_VERT, sc->y, TRUE);
        SetScrollPos(panel, SB_HORZ, sc->x, TRUE);
    }
}

void Layout::scrollTo(HWND panel, int x, int y) {
    Scroller* sc = scroller(panel);
    if (!sc) return;
    auto limit = [&](int bar) {
        SCROLLINFO si{};
        si.cbSize = sizeof(si);
        si.fMask = SIF_RANGE | SIF_PAGE;
        if (!GetScrollInfo(panel, bar, &si) || si.nPage == 0) return 0;
        return std::max(0, si.nMax - static_cast<int>(si.nPage) + 1);
    };
    x = std::clamp(x, 0, limit(SB_HORZ));
    y = std::clamp(y, 0, limit(SB_VERT));
    const int dx = sc->x - x, dy = sc->y - y;
    if (dx == 0 && dy == 0) return;
    sc->x = x;
    sc->y = y;
    SetScrollPos(panel, SB_HORZ, x, TRUE);
    SetScrollPos(panel, SB_VERT, y, TRUE);
    int n = 0;
    for (HWND c = GetWindow(panel, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) ++n;
    HDWP dwp = BeginDeferWindowPos(n);
    for (HWND c = GetWindow(panel, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) {
        RECT r;
        GetWindowRect(c, &r);
        MapWindowPoints(nullptr, panel, reinterpret_cast<POINT*>(&r), 2);
        const UINT flags = SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE;
        if (dwp) dwp = DeferWindowPos(dwp, c, nullptr, r.left + dx, r.top + dy, 0, 0, flags);
        else SetWindowPos(c, nullptr, r.left + dx, r.top + dy, 0, 0, flags);
    }
    if (dwp) EndDeferWindowPos(dwp);
    RedrawWindow(panel, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
}

void Layout::onScroll(HWND panel, bool vertical, int code) {
    Scroller* sc = scroller(panel);
    if (!sc) return;
    SCROLLINFO si{};
    si.cbSize = sizeof(si);
    si.fMask = SIF_ALL;
    GetScrollInfo(panel, vertical ? SB_VERT : SB_HORZ, &si);
    int pos = si.nPos;
    const int line = px(32);
    const int page = std::max(line, static_cast<int>(si.nPage) - line);
    switch (code) {
        case SB_LINEUP: pos -= line; break;
        case SB_LINEDOWN: pos += line; break;
        case SB_PAGEUP: pos -= page; break;
        case SB_PAGEDOWN: pos += page; break;
        case SB_THUMBTRACK:
        case SB_THUMBPOSITION: pos = si.nTrackPos; break;
        case SB_TOP: pos = 0; break;
        case SB_BOTTOM: pos = si.nMax; break;
        default: return;
    }
    if (vertical) scrollTo(panel, sc->x, pos);
    else scrollTo(panel, pos, sc->y);
}

void Layout::onWheel(HWND panel, bool hwheel, int delta) {
    Scroller* sc = scroller(panel);
    if (!sc) return;
    bool horizontal = hwheel || GetKeyState(VK_SHIFT) < 0;
    UINT lines = 3;
    SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
    if (lines == WHEEL_PAGESCROLL || lines > 20) lines = 10;
    const int step = px(16) * static_cast<int>(std::max(1u, lines));  // pixels per notch
    const int total = sc->wheel + delta * step;
    const int amount = total / WHEEL_DELTA;
    sc->wheel = total % WHEEL_DELTA;
    if (amount == 0) return;
    if (hwheel) scrollTo(panel, sc->x + amount, sc->y);
    else if (horizontal) scrollTo(panel, sc->x - amount, sc->y);
    else scrollTo(panel, sc->x, sc->y - amount);
}

void Layout::ensureVisible(HWND ctrl) {
    HWND panel = ctrl ? GetParent(ctrl) : nullptr;
    while (panel && !scroller(panel)) panel = GetParent(panel);
    if (!panel || !IsWindowVisible(panel)) return;
    Scroller* sc = scroller(panel);
    RECT r, cr;
    GetWindowRect(ctrl, &r);
    MapWindowPoints(nullptr, panel, reinterpret_cast<POINT*>(&r), 2);
    GetClientRect(panel, &cr);
    const int m = px(8);
    int x = sc->x, y = sc->y;
    if (r.top < m) y += r.top - m;
    else if (r.bottom > cr.bottom - m) y += std::min<int>(r.bottom - cr.bottom + m, r.top - m);
    if (r.left < m) x += r.left - m;
    else if (r.right > cr.right - m) x += std::min<int>(r.right - cr.right + m, r.left - m);
    scrollTo(panel, x, y);
}

// ------------------------------------------------------------------ helpers

std::wstring getText(HWND hwnd) {
    int n = GetWindowTextLengthW(hwnd);
    std::wstring s(static_cast<size_t>(n) + 1, L'\0');
    GetWindowTextW(hwnd, s.data(), n + 1);
    s.resize(static_cast<size_t>(n));
    return s;
}

void setText(HWND hwnd, const std::wstring& text) {
    if (getText(hwnd) != text) SetWindowTextW(hwnd, text.c_str());
}

void setCheck(HWND hwnd, int state) { SendMessageW(hwnd, BM_SETCHECK, static_cast<WPARAM>(state), 0); }
int getCheck(HWND hwnd) { return static_cast<int>(SendMessageW(hwnd, BM_GETCHECK, 0, 0)); }

void comboAdd(HWND combo, const wchar_t* text) {
    SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text));
}
void comboSelect(HWND combo, int index) { SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(index), 0); }
int comboSelected(HWND combo) { return static_cast<int>(SendMessageW(combo, CB_GETCURSEL, 0, 0)); }

void sliderSetup(HWND slider, int minV, int maxV, int page) {
    SendMessageW(slider, TBM_SETRANGEMIN, FALSE, minV);
    SendMessageW(slider, TBM_SETRANGEMAX, TRUE, maxV);
    if (page > 0) SendMessageW(slider, TBM_SETPAGESIZE, 0, page);
}
void sliderSet(HWND slider, int v) { SendMessageW(slider, TBM_SETPOS, TRUE, v); }
int sliderGet(HWND slider) { return static_cast<int>(SendMessageW(slider, TBM_GETPOS, 0, 0)); }

const wchar_t* deviceKindText(DeviceKind k) {
    switch (k) {
        case DeviceKind::Mouse: return tr(L"マウス");
        case DeviceKind::AbsoluteMouse: return tr(L"絶対座標");
        case DeviceKind::Touchpad: return tr(L"タッチパッド");
        case DeviceKind::Touchscreen: return tr(L"タッチ");
        case DeviceKind::Pen: return tr(L"ペン");
        case DeviceKind::Synthetic: return tr(L"合成入力");
        case DeviceKind::Gamepad: return tr(L"ゲームパッド");
        case DeviceKind::Unknown: break;
    }
    return L"-";
}

}  // namespace mm::ui
