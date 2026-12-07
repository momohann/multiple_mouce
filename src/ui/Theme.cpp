#include "ui/Theme.h"

#include <dwmapi.h>
#include <uxtheme.h>
#include <vsstyle.h>
#include <windowsx.h>

#include <algorithm>
#include <map>
#include <vector>

namespace mm::ui::theme {

namespace {

Palette g_palette;
bool g_set = false;

Palette lightPalette() {
    Palette p;
    p.bg = RGB(0xFF, 0xFF, 0xFF);
    p.surface = RGB(0xFF, 0xFF, 0xFF);
    p.text = RGB(0x1F, 0x1F, 0x1F);
    p.note = RGB(0x5A, 0x5A, 0x5A);
    p.header = RGB(0x1F, 0x1F, 0x1F);
    p.rule = RGB(0xE3, 0xE3, 0xE3);
    p.border = RGB(0xC4, 0xC4, 0xC4);
    p.accent = RGB(0x00, 0x67, 0xC0);
    p.disabled = RGB(0xA0, 0xA0, 0xA0);
    p.tabHover = RGB(0xF2, 0xF2, 0xF2);
    p.tabSelected = RGB(0xEA, 0xF2, 0xFB);
    p.good = RGB(0x10, 0x7C, 0x10);
    p.faint = RGB(0x80, 0x80, 0x80);
    return p;
}

Palette darkPalette() {
    Palette p;
    p.dark = true;
    p.bg = RGB(0x20, 0x20, 0x20);
    p.surface = RGB(0x2B, 0x2B, 0x2B);
    p.text = RGB(0xEE, 0xEE, 0xEE);
    p.note = RGB(0xB4, 0xB4, 0xB4);
    p.header = RGB(0xFF, 0xFF, 0xFF);
    p.rule = RGB(0x3A, 0x3A, 0x3A);
    p.border = RGB(0x5C, 0x5C, 0x5C);
    p.accent = RGB(0x4C, 0xC2, 0xFF);
    p.disabled = RGB(0x78, 0x78, 0x78);
    p.tabHover = RGB(0x2D, 0x2D, 0x2D);
    p.tabSelected = RGB(0x33, 0x3B, 0x45);
    p.good = RGB(0x6C, 0xCB, 0x5F);
    p.faint = RGB(0x90, 0x90, 0x90);
    return p;
}

Palette systemPalette() {
    Palette p;
    p.highContrast = true;
    p.bg = GetSysColor(COLOR_WINDOW);
    p.surface = GetSysColor(COLOR_WINDOW);
    p.text = GetSysColor(COLOR_WINDOWTEXT);
    p.note = GetSysColor(COLOR_WINDOWTEXT);
    p.header = GetSysColor(COLOR_WINDOWTEXT);
    p.rule = GetSysColor(COLOR_WINDOWTEXT);
    p.border = GetSysColor(COLOR_WINDOWTEXT);
    p.accent = GetSysColor(COLOR_HIGHLIGHT);
    p.disabled = GetSysColor(COLOR_GRAYTEXT);
    p.tabHover = GetSysColor(COLOR_WINDOW);
    p.tabSelected = GetSysColor(COLOR_HIGHLIGHT);
    p.good = GetSysColor(COLOR_WINDOWTEXT);
    p.faint = GetSysColor(COLOR_GRAYTEXT);
    return p;
}

bool highContrastOn() {
    HIGHCONTRASTW hc{};
    hc.cbSize = sizeof(hc);
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON);
}

std::wstring className(HWND h) {
    wchar_t cls[64] = {};
    GetClassNameW(h, cls, 64);
    return cls;
}

int scaled(HWND h, int v) {
    UINT dpi = GetDpiForWindow(h);
    return MulDiv(v, dpi ? static_cast<int>(dpi) : 96, 96);
}

// ---------------------------------------------------------------- thin frames

constexpr UINT_PTR kBorderId = 0x4D4D01;
constexpr UINT_PTR kTabId = 0x4D4D02;

// A one-line edit box: its text is centred vertically (Windows puts it at the top).
bool singleLineEdit(HWND h) {
    return className(h) == WC_EDITW && !(GetWindowLongW(h, GWL_STYLE) & (ES_MULTILINE | WS_VSCROLL | WS_HSCROLL));
}

int textHeight(HWND h) {
    HDC dc = GetDC(h);
    if (!dc) return 0;
    HFONT font = reinterpret_cast<HFONT>(SendMessageW(h, WM_GETFONT, 0, 0));
    HGDIOBJ old = font ? SelectObject(dc, font) : nullptr;
    TEXTMETRICW tm{};
    GetTextMetricsW(dc, &tm);
    if (old) SelectObject(dc, old);
    ReleaseDC(h, dc);
    return tm.tmHeight;
}

void paintBorder(HWND h) {
    if (!(GetWindowLongW(h, GWL_STYLE) & WS_BORDER)) return;
    HDC dc = GetWindowDC(h);
    if (!dc) return;
    RECT r;
    GetWindowRect(h, &r);
    if (singleLineEdit(h)) {
        // The room above and below the text belongs to the frame: the box's colour.
        RECT client;
        GetClientRect(h, &client);
        MapWindowPoints(h, nullptr, reinterpret_cast<POINT*>(&client), 2);
        OffsetRect(&client, -r.left, -r.top);
        RECT all = r;
        OffsetRect(&all, -all.left, -all.top);
        ExcludeClipRect(dc, client.left, client.top, client.right, client.bottom);
        FillRect(dc, &all, brush(colors().surface));
        SelectClipRgn(dc, nullptr);
    }
    OffsetRect(&r, -r.left, -r.top);
    const Palette& c = colors();
    COLORREF col = c.border;
    if (!IsWindowEnabled(h)) col = c.rule;
    else if (GetFocus() == h && className(h) == WC_EDITW && !(GetWindowLongW(h, GWL_STYLE) & ES_READONLY)) col = c.accent;
    FrameRect(dc, &r, brush(col));
    ReleaseDC(h, dc);
}

LRESULT CALLBACK borderProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR) {
    switch (msg) {
        case WM_NCCALCSIZE:
            if (wp && singleLineEdit(h)) {
                LRESULT r = DefSubclassProc(h, msg, wp, lp);
                RECT& rc = reinterpret_cast<NCCALCSIZE_PARAMS*>(lp)->rgrc[0];
                const int room = (rc.bottom - rc.top) - textHeight(h);
                if (room > 1) {
                    rc.top += room / 2;
                    rc.bottom -= room - room / 2;
                }
                return r;
            }
            break;
        case WM_SETFONT: {
            LRESULT r = DefSubclassProc(h, msg, wp, lp);
            if (singleLineEdit(h)) {
                SetWindowPos(h, nullptr, 0, 0, 0, 0,
                             SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
            return r;
        }
        case WM_NCPAINT: {
            LRESULT r = DefSubclassProc(h, msg, wp, lp);
            paintBorder(h);
            return r;
        }
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
        case WM_ENABLE:
        case WM_MOUSEMOVE:
        case WM_MOUSELEAVE: {
            // Themed edit boxes redraw their own frame on these.
            LRESULT r = DefSubclassProc(h, msg, wp, lp);
            if (msg != WM_MOUSEMOVE && msg != WM_MOUSELEAVE) RedrawWindow(h, nullptr, nullptr, RDW_FRAME | RDW_INVALIDATE);
            else paintBorder(h);
            return r;
        }
        case WM_NCDESTROY:
            RemoveWindowSubclass(h, borderProc, id);
            break;
    }
    return DefSubclassProc(h, msg, wp, lp);
}

// ---------------------------------------------------------------- flat tabs

struct TabState {
    int hot = -1;
    bool tracking = false;
};

void paintTabs(HWND h, HDC target, int hot) {
    RECT rc;
    GetClientRect(h, &rc);
    if (rc.right <= 0 || rc.bottom <= 0) return;
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bmp = CreateCompatibleBitmap(target, rc.right, rc.bottom);
    HGDIOBJ oldBmp = SelectObject(dc, bmp);
    const Palette& c = colors();
    FillRect(dc, &rc, brush(c.bg));
    HFONT font = reinterpret_cast<HFONT>(SendMessageW(h, WM_GETFONT, 0, 0));
    HGDIOBJ oldFont = font ? SelectObject(dc, font) : nullptr;
    SetBkMode(dc, TRANSPARENT);
    const int n = TabCtrl_GetItemCount(h);
    const int sel = TabCtrl_GetCurSel(h);
    const bool focus = GetFocus() == h && !(SendMessageW(h, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS);
    int stripBottom = 0;
    for (int i = 0; i < n; ++i) {
        RECT r;
        if (!TabCtrl_GetItemRect(h, i, &r)) continue;
        stripBottom = std::max(stripBottom, static_cast<int>(r.bottom));
        wchar_t text[128] = {};
        TCITEMW it{};
        it.mask = TCIF_TEXT;
        it.pszText = text;
        it.cchTextMax = 127;
        TabCtrl_GetItem(h, i, &it);
        if (i == sel) {
            FillRect(dc, &r, brush(c.tabSelected));
            RECT bar{r.left, r.bottom - scaled(h, 3), r.right, r.bottom};
            FillRect(dc, &bar, brush(c.accent));
        } else if (i == hot) {
            FillRect(dc, &r, brush(c.tabHover));
        }
        COLORREF textColor = c.text;
        if (c.highContrast && i == sel) textColor = GetSysColor(COLOR_HIGHLIGHTTEXT);
        if (!IsWindowEnabled(h)) textColor = c.disabled;
        SetTextColor(dc, textColor);
        RECT t = r;
        t.bottom -= scaled(h, 2);
        DrawTextW(dc, text, -1, &t, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        if (focus && i == sel) {
            RECT f = r;
            InflateRect(&f, -scaled(h, 2), -scaled(h, 2));
            DrawFocusRect(dc, &f);
        }
    }
    if (stripBottom > 0) {
        RECT line{0, stripBottom + scaled(h, 2), rc.right, stripBottom + scaled(h, 2) + std::max(1, scaled(h, 1))};
        FillRect(dc, &line, brush(c.rule));
    }
    BitBlt(target, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
    if (oldFont) SelectObject(dc, oldFont);
    SelectObject(dc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(dc);
}

LRESULT CALLBACK tabProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref) {
    auto* st = reinterpret_cast<TabState*>(ref);
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(h, &ps);
            paintTabs(h, dc, st->hot);
            EndPaint(h, &ps);
            return 0;
        }
        case WM_PRINTCLIENT:
            paintTabs(h, reinterpret_cast<HDC>(wp), st->hot);
            return 0;
        case WM_MOUSEMOVE: {
            TCHITTESTINFO hti{};
            hti.pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            int i = TabCtrl_HitTest(h, &hti);
            if (i != st->hot) {
                st->hot = i;
                InvalidateRect(h, nullptr, FALSE);
            }
            if (!st->tracking) {
                TRACKMOUSEEVENT t{};
                t.cbSize = sizeof(t);
                t.dwFlags = TME_LEAVE;
                t.hwndTrack = h;
                st->tracking = TrackMouseEvent(&t) != FALSE;
            }
            break;
        }
        case WM_MOUSELEAVE:
            st->tracking = false;
            if (st->hot >= 0) {
                st->hot = -1;
                InvalidateRect(h, nullptr, FALSE);
            }
            break;
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
        case WM_ENABLE:
        case WM_UPDATEUISTATE:
            InvalidateRect(h, nullptr, FALSE);
            break;
        case WM_NCDESTROY:
            RemoveWindowSubclass(h, tabProc, id);
            delete st;
            break;
    }
    return DefSubclassProc(h, msg, wp, lp);
}

void setTheme(HWND h, const wchar_t* dark) {
    // nullptr: the normal look of the class again.
    SetWindowTheme(h, colors().dark ? dark : nullptr, nullptr);
}

}  // namespace

// ---------------------------------------------------------------- public

void set(const std::string& setting) {
    if (highContrastOn()) g_palette = systemPalette();
    else if (setting == "dark" || (setting == "system" && systemPrefersDark())) g_palette = darkPalette();
    else g_palette = lightPalette();
    g_set = true;
}

const Palette& colors() {
    if (!g_set) set("light");
    return g_palette;
}

bool systemPrefersDark() {
    DWORD value = 1, size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size) != ERROR_SUCCESS) {
        return false;
    }
    return value == 0;
}

HBRUSH brush(COLORREF c) {
    static std::map<COLORREF, HBRUSH> cache;
    auto& b = cache[c];
    if (!b) b = CreateSolidBrush(c);
    return b;
}

void titleBar(HWND top) {
    BOOL dark = colors().dark ? TRUE : FALSE;
    constexpr DWORD kUseImmersiveDarkMode = 20;  // DWMWA_USE_IMMERSIVE_DARK_MODE
    DwmSetWindowAttribute(top, kUseImmersiveDarkMode, &dark, sizeof(dark));
}

void control(HWND h) {
    if (!h) return;
    const std::wstring cls = className(h);
    const LONG style = GetWindowLongW(h, GWL_STYLE);
    if (style & WS_BORDER) {
        DWORD_PTR ref = 0;
        const bool had = GetWindowSubclass(h, borderProc, kBorderId, &ref) != FALSE;
        SetWindowSubclass(h, borderProc, kBorderId, 0);
        if (!had && singleLineEdit(h)) {  // the text moves to the middle
            SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }
    if (cls == WC_TABCONTROLW) {
        DWORD_PTR ref = 0;
        if (!GetWindowSubclass(h, tabProc, kTabId, &ref)) SetWindowSubclass(h, tabProc, kTabId, reinterpret_cast<DWORD_PTR>(new TabState));
        InvalidateRect(h, nullptr, TRUE);
        return;
    }
    if (cls == WC_BUTTONW) {
        UINT type = style & BS_TYPEMASK;
        if (type == BS_PUSHBUTTON || type == BS_DEFPUSHBUTTON) setTheme(h, L"DarkMode_Explorer");
    } else if (cls == WC_COMBOBOXW) {
        setTheme(h, L"DarkMode_CFD");
    } else if (cls == WC_EDITW || cls == WC_LISTBOXW) {
        setTheme(h, L"DarkMode_Explorer");  // scroll bars
    } else if (cls == WC_LISTVIEWW) {
        const Palette& c = colors();
        SetWindowTheme(h, c.dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
        ListView_SetBkColor(h, c.surface);
        ListView_SetTextBkColor(h, c.surface);
        ListView_SetTextColor(h, c.text);
        if (HWND header = ListView_GetHeader(h)) setTheme(header, L"DarkMode_ItemsView");
    } else if (cls == L"MultiMousePanel") {
        setTheme(h, L"DarkMode_Explorer");  // scroll bars of a long page
    }
    if (style & WS_BORDER) RedrawWindow(h, nullptr, nullptr, RDW_FRAME | RDW_INVALIDATE | RDW_ERASE);
    else InvalidateRect(h, nullptr, TRUE);
}

bool customDrawButton(const NMHDR* nm, LRESULT& result) {
    const Palette& c = colors();
    if (!c.dark || nm->code != NM_CUSTOMDRAW || className(nm->hwndFrom) != WC_BUTTONW) return false;
    HWND h = nm->hwndFrom;
    const LONG style = GetWindowLongW(h, GWL_STYLE);
    const UINT type = style & BS_TYPEMASK;
    const bool check = type == BS_CHECKBOX || type == BS_AUTOCHECKBOX || type == BS_3STATE || type == BS_AUTO3STATE;
    const bool radio = type == BS_RADIOBUTTON || type == BS_AUTORADIOBUTTON;
    if (!check && !radio) return false;
    const auto* cd = reinterpret_cast<const NMCUSTOMDRAW*>(nm);
    if (cd->dwDrawStage != CDDS_PREPAINT) {
        result = CDRF_DODEFAULT;
        return true;
    }
    HDC dc = cd->hdc;
    RECT rc = cd->rc;
    FillRect(dc, &rc, brush(c.bg));
    const bool enabled = IsWindowEnabled(h) != FALSE;
    const int checked = static_cast<int>(SendMessageW(h, BM_GETCHECK, 0, 0));
    int offset = !enabled ? 3 : (cd->uItemState & CDIS_SELECTED) ? 2 : (cd->uItemState & CDIS_HOT) ? 1 : 0;
    int state = 1 + offset;  // CBS_UNCHECKEDNORMAL / RBS_UNCHECKEDNORMAL ...
    if (checked == BST_CHECKED) state = 5 + offset;
    else if (checked == BST_INDETERMINATE && check) state = 9 + offset;
    const int part = radio ? BP_RADIOBUTTON : BP_CHECKBOX;
    HTHEME th = OpenThemeData(h, L"Button");
    SIZE box{scaled(h, 13), scaled(h, 13)};
    if (th) GetThemePartSize(th, dc, part, state, nullptr, TS_DRAW, &box);
    RECT b{rc.left, rc.top + (rc.bottom - rc.top - box.cy) / 2, rc.left + box.cx, 0};
    b.bottom = b.top + box.cy;
    if (th) {
        DrawThemeBackground(th, dc, part, state, &b, nullptr);
    } else {
        UINT f = DFCS_FLAT | (radio ? DFCS_BUTTONRADIO : DFCS_BUTTONCHECK) | (checked ? DFCS_CHECKED : 0) |
                 (enabled ? 0 : DFCS_INACTIVE);
        DrawFrameControl(dc, &b, DFC_BUTTON, f);
    }
    if (th) CloseThemeData(th);

    int len = GetWindowTextLengthW(h);
    std::vector<wchar_t> text(static_cast<size_t>(len) + 1, L'\0');
    GetWindowTextW(h, text.data(), len + 1);
    HFONT font = reinterpret_cast<HFONT>(SendMessageW(h, WM_GETFONT, 0, 0));
    HGDIOBJ oldFont = font ? SelectObject(dc, font) : nullptr;
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, enabled ? c.text : c.disabled);
    UINT fmt = DT_LEFT | DT_NOCLIP | ((style & BS_MULTILINE) ? DT_WORDBREAK : DT_SINGLELINE);
    if (!(cd->uItemState & CDIS_SHOWKEYBOARDCUES)) fmt |= DT_HIDEPREFIX;
    RECT t = rc;
    t.left = b.right + scaled(h, 5);
    RECT calc = t;
    DrawTextW(dc, text.data(), -1, &calc, fmt | DT_CALCRECT);
    int height = calc.bottom - calc.top;
    t.top = rc.top + std::max(0, (static_cast<int>(rc.bottom - rc.top) - height) / 2);
    t.bottom = t.top + height;
    DrawTextW(dc, text.data(), -1, &t, fmt);
    if ((cd->uItemState & CDIS_FOCUS) && (cd->uItemState & CDIS_SHOWKEYBOARDCUES)) {
        RECT f{t.left - 1, t.top, std::min(t.left + (calc.right - calc.left) + 1, static_cast<LONG>(rc.right)), t.bottom};
        DrawFocusRect(dc, &f);
    }
    if (oldFont) SelectObject(dc, oldFont);
    result = CDRF_SKIPDEFAULT;
    return true;
}

}  // namespace mm::ui::theme
