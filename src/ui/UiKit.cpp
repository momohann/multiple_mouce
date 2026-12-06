#include "ui/UiKit.h"

#include <commctrl.h>

#include "core/Lang.h"
#include "platform/Tr.h"

namespace mm::ui {

namespace {
constexpr wchar_t kPanelClass[] = L"MultiMousePanel";

LRESULT CALLBACK panelProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_COMMAND:
        case WM_NOTIFY:
        case WM_HSCROLL:
        case WM_VSCROLL:
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
        case WM_DRAWITEM:
            return SendMessageW(GetAncestor(hwnd, GA_ROOT), msg, wp, lp);
        case WM_ERASEBKGND: {
            RECT rc;
            GetClientRect(hwnd, &rc);
            FillRect(reinterpret_cast<HDC>(wp), &rc, GetSysColorBrush(COLOR_WINDOW));
            return 1;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
}  // namespace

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
    font_ = CreateFontIndirectW(&ncm.lfMessageFont);
    LOGFONTW b = ncm.lfMessageFont;
    b.lfWeight = FW_BOLD;
    bold_ = CreateFontIndirectW(&b);
}

HWND Layout::add(HWND parent, const wchar_t* cls, const wchar_t* text, DWORD style, DWORD exStyle, int x, int y,
                 int w, int h, int id) {
    HWND hwnd = CreateWindowExW(exStyle, cls, text, style | WS_CHILD, px(x), px(y), px(w), px(h), parent,
                                reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
    if (hwnd) {
        SendMessageW(hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
        items_.push_back({hwnd, parent, {x, y, x + w, y + h}, false});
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

void Layout::apply(const Item& it) {
    SetWindowPos(it.hwnd, nullptr, px(it.design.left), px(it.design.top), px(it.design.right - it.design.left),
                 px(it.design.bottom - it.design.top), SWP_NOZORDER | SWP_NOACTIVATE);
}

void Layout::onDpiChanged(UINT newDpi) {
    dpi_ = newDpi;
    createFonts();
    for (const auto& it : items_) {
        SendMessageW(it.hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(it.bold ? bold_ : font_), FALSE);
        apply(it);
    }
    InvalidateRect(top_, nullptr, TRUE);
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
