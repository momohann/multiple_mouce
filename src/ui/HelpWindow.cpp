#include "ui/HelpWindow.h"

#include <commctrl.h>
#include <commdlg.h>  // FR_DOWN
#include <richedit.h>

#include <algorithm>

#include "core/Lang.h"
#include "platform/Log.h"
#include "platform/Tr.h"
#include "ui/Theme.h"
#include "ui/Tray.h"

namespace mm::ui {

namespace {
constexpr wchar_t kClass[] = L"MultiMouseHelp";
constexpr int kClientW = 900, kClientH = 620;
constexpr int kSearchId = 1, kListId = 2, kTextId = 3;

unsigned rgbOf(COLORREF c) { return (GetRValue(c) << 16) | (GetGValue(c) << 8) | GetBValue(c); }

bool loadRichEdit() {
    static HMODULE lib = LoadLibraryExW(L"Msftedit.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    return lib != nullptr;
}

std::wstring windowText(HWND h) {
    int n = GetWindowTextLengthW(h);
    std::wstring s(static_cast<size_t>(std::max(n, 0)) + 1, L'\0');
    GetWindowTextW(h, s.data(), n + 1);
    s.resize(static_cast<size_t>(std::max(n, 0)));
    return s;
}
}  // namespace

std::string loadHelpText() {
    const int id = lang::english() ? kHelpResourceEn : kHelpResourceJa;
    HMODULE self = GetModuleHandleW(nullptr);
    HRSRC r = FindResourceW(self, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));  // RT_RCDATA
    if (!r) return {};
    HGLOBAL g = LoadResource(self, r);
    const void* data = g ? LockResource(g) : nullptr;
    DWORD size = SizeofResource(self, r);
    if (!data || size == 0) return {};
    return std::string(static_cast<const char*>(data), size);
}

HelpWindow::~HelpWindow() { close(); }

void HelpWindow::show(HWND owner, const std::string& topicId, const std::wstring& heading, int scale) {
    if (hwnd_) {
        if (!topicId.empty()) {
            SetWindowTextW(search_, L"");  // the list shows every topic again (EN_CHANGE)
            int i = indexOf(topicId);
            if (i >= 0) showTopic(i, heading);
            fillList();
        }
        ShowWindow(hwnd_, IsIconic(hwnd_) ? SW_RESTORE : SW_SHOW);
        SetForegroundWindow(hwnd_);
        return;
    }
    if (!loadRichEdit()) {
        logf("help: Msftedit.dll could not be loaded");
        return;
    }
    topics_ = parseHelp(loadHelpText());
    if (topics_.empty()) {
        logf("help: no help text in the resources");
        return;
    }
    scale_ = scale;
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;  // WM_ERASEBKGND: the colour of the theme
        wc.lpszClassName = kClass;
        wc.hIcon = makeAppIcon(true, GetSystemMetrics(SM_CXICON));
        wc.hIconSm = makeAppIcon(true, GetSystemMetrics(SM_CXSMICON));
        RegisterClassExW(&wc);
        registered = true;
    }
    const DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    hwnd_ = CreateWindowExW(WS_EX_CONTROLPARENT, kClass, tr(L"MultiMouse - ヘルプ"), style, CW_USEDEFAULT, CW_USEDEFAULT,
                            200, 200, nullptr, nullptr, GetModuleHandleW(nullptr), this);
    (void)owner;  // not owned: it stays open beside the settings window and has its own taskbar button
    if (!hwnd_) return;
    layout_.init(hwnd_);
    layout_.setScale(scale_);
    RECT rc{0, 0, layout_.px(kClientW), layout_.px(kClientH)};
    AdjustWindowRectExForDpi(&rc, style, FALSE, WS_EX_CONTROLPARENT, layout_.dpi());
    SetWindowPos(hwnd_, nullptr, 0, 0, rc.right - rc.left, rc.bottom - rc.top, SWP_NOMOVE | SWP_NOZORDER);
    build();
    applyTheme();
    int first = topicId.empty() ? 0 : std::max(indexOf(topicId), 0);
    current_ = first;
    fillList();
    showTopic(first, heading);
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
}

void HelpWindow::close() {
    if (hwnd_) DestroyWindow(hwnd_);
}

int HelpWindow::indexOf(const std::string& id) const {
    for (size_t i = 0; i < topics_.size(); ++i) {
        if (topics_[i].id == id) return static_cast<int>(i);
    }
    return -1;
}

bool HelpWindow::preTranslate(MSG* msg) {
    if (!hwnd_ || (msg->hwnd != hwnd_ && !IsChild(hwnd_, msg->hwnd))) return false;
    if (msg->message == WM_KEYDOWN) {
        if (msg->wParam == VK_ESCAPE) {
            close();
            return true;
        }
        if (msg->wParam == 'F' && (GetKeyState(VK_CONTROL) & 0x8000)) {
            SetFocus(search_);
            SendMessageW(search_, EM_SETSEL, 0, -1);
            return true;
        }
    }
    return IsDialogMessageW(hwnd_, msg) != FALSE;
}

void HelpWindow::build() {
    search_ = layout_.add(hwnd_, WC_EDITW, L"", WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL, 0, 12, 12, 220,
                          28, kSearchId);
    SendMessageW(search_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(tr(L"ヘルプ内を検索 (Ctrl+F)")));
    list_ = layout_.add(hwnd_, WC_LISTBOXW, L"",
                        WS_VISIBLE | WS_TABSTOP | WS_BORDER | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, 0, 12, 48,
                        220, 560, kListId);
    text_ = layout_.add(hwnd_, MSFTEDIT_CLASS, L"",
                        WS_VISIBLE | WS_TABSTOP | WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_NOHIDESEL |
                            ES_AUTOVSCROLL,
                        0, 244, 12, 644, 596, kTextId);
    SendMessageW(text_, EM_SETEVENTMASK, 0, 0);
    SendMessageW(text_, EM_SETTEXTMODE, TM_RICHTEXT, 0);
    place();
}

void HelpWindow::place() {
    if (!hwnd_ || !text_) return;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const int pad = layout_.px(12), gap = layout_.px(10);
    const int listW = layout_.px(230), searchH = layout_.px(30);
    const int w = rc.right - rc.left, h = rc.bottom - rc.top;
    SetWindowPos(search_, nullptr, pad, pad, listW, searchH, SWP_NOZORDER | SWP_NOACTIVATE);
    SetWindowPos(list_, nullptr, pad, pad + searchH + gap, listW, std::max(1, h - 2 * pad - searchH - gap),
                 SWP_NOZORDER | SWP_NOACTIVATE);
    SetWindowPos(text_, nullptr, pad + listW + gap, pad, std::max(1, w - 2 * pad - listW - gap), std::max(1, h - 2 * pad),
                 SWP_NOZORDER | SWP_NOACTIVATE);
    // Room between the frame and the text.
    RECT inner{};
    GetClientRect(text_, &inner);
    InflateRect(&inner, -layout_.px(18), -layout_.px(12));
    SendMessageW(text_, EM_SETRECT, 0, reinterpret_cast<LPARAM>(&inner));
    SendMessageW(list_, LB_SETITEMHEIGHT, 0, layout_.px(30));
}

void HelpWindow::applyTheme() {
    if (!hwnd_) return;
    theme::titleBar(hwnd_);
    for (HWND c = GetWindow(hwnd_, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) theme::control(c);
    SendMessageW(text_, EM_SETBKGNDCOLOR, 0, static_cast<LPARAM>(theme::colors().surface));
    if (current_ >= 0) showTopic(current_, {});
    InvalidateRect(hwnd_, nullptr, TRUE);
}

void HelpWindow::fillList() {
    const std::string query = narrow(windowText(search_));
    shown_.clear();
    SendMessageW(list_, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list_, LB_RESETCONTENT, 0, 0);
    int select = -1;
    for (size_t i = 0; i < topics_.size(); ++i) {
        if (!helpTopicMatches(topics_[i], query)) continue;
        if (static_cast<int>(i) == current_) select = static_cast<int>(shown_.size());
        shown_.push_back(static_cast<int>(i));
        SendMessageW(list_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(widen(topics_[i].title).c_str()));
    }
    SendMessageW(list_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list_, nullptr, TRUE);
    if (select < 0 && !shown_.empty()) {
        // The topic shown does not contain the text: show the first one that does.
        select = 0;
        showTopic(shown_[0], {});
    }
    SendMessageW(list_, LB_SETCURSEL, static_cast<WPARAM>(select), 0);
}

void HelpWindow::showTopic(int index, const std::wstring& heading) {
    if (index < 0 || index >= static_cast<int>(topics_.size()) || !text_) return;
    current_ = index;
    const theme::Palette& c = theme::colors();
    HelpRtfStyle st;
    if (lang::english()) {
        st.font = "Segoe UI";
        st.charset = 0;
    } else {
        st.font = "Meiryo UI";
        st.charset = 128;
    }
    st.sizeHalfPoints = std::clamp(21 * scale_ / 100, 16, 40);
    st.text = rgbOf(c.text);
    st.heading = rgbOf(c.header);
    st.note = rgbOf(c.note);
    st.accent = rgbOf(c.accent);
    st.code = rgbOf(c.text);
    const std::string rtf = helpToRtf(topics_[static_cast<size_t>(index)], st);
    SETTEXTEX set{ST_DEFAULT, CP_ACP};
    SendMessageW(text_, WM_SETREDRAW, FALSE, 0);
    SendMessageW(text_, EM_SETTEXTEX, reinterpret_cast<WPARAM>(&set), reinterpret_cast<LPARAM>(rtf.c_str()));
    SendMessageW(text_, EM_SETBKGNDCOLOR, 0, static_cast<LPARAM>(c.surface));
    CHARRANGE none{0, 0};
    SendMessageW(text_, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&none));
    SendMessageW(text_, EM_LINESCROLL, 0, -SendMessageW(text_, EM_GETFIRSTVISIBLELINE, 0, 0));
    const std::wstring query = windowText(search_);
    if (!heading.empty()) scrollToText(L"\r" + heading + L"\r", false);
    else if (!query.empty()) scrollToText(query, true);
    SendMessageW(text_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(text_, nullptr, TRUE);
}

void HelpWindow::scrollToText(const std::wstring& text, bool select) {
    FINDTEXTEXW ft{};
    ft.chrg.cpMin = 0;
    ft.chrg.cpMax = -1;
    ft.lpstrText = text.c_str();
    if (SendMessageW(text_, EM_FINDTEXTEXW, FR_DOWN, reinterpret_cast<LPARAM>(&ft)) < 0) return;
    CHARRANGE r = ft.chrgText;
    if (!select) r.cpMin = r.cpMax = r.cpMin + 1;  // the heading's paragraph, after the "\r"
    SendMessageW(text_, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&r));
    LRESULT line = SendMessageW(text_, EM_EXLINEFROMCHAR, 0, r.cpMin);
    LRESULT first = SendMessageW(text_, EM_GETFIRSTVISIBLELINE, 0, 0);
    SendMessageW(text_, EM_LINESCROLL, 0, line - first - (select ? 3 : 0));
}

LRESULT CALLBACK HelpWindow::proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    HelpWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        self = static_cast<HelpWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<HelpWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (!self) return DefWindowProcW(hwnd, msg, wp, lp);
    return self->handle(msg, wp, lp);
}

LRESULT HelpWindow::handle(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_COMMAND:
            if (LOWORD(wp) == kSearchId && HIWORD(wp) == EN_CHANGE) {
                fillList();
                if (current_ >= 0) showTopic(current_, {});
                return 0;
            }
            if (LOWORD(wp) == kListId && HIWORD(wp) == LBN_SELCHANGE) {
                LRESULT row = SendMessageW(list_, LB_GETCURSEL, 0, 0);
                if (row >= 0 && row < static_cast<LRESULT>(shown_.size())) showTopic(shown_[static_cast<size_t>(row)], {});
                return 0;
            }
            break;
        case WM_SIZE:
            place();
            return 0;
        case WM_GETMINMAXINFO: {
            auto* mm = reinterpret_cast<MINMAXINFO*>(lp);
            mm->ptMinTrackSize.x = layout_.px(560);
            mm->ptMinTrackSize.y = layout_.px(360);
            return 0;
        }
        case WM_ERASEBKGND: {
            RECT rc{};
            GetClientRect(hwnd_, &rc);
            FillRect(reinterpret_cast<HDC>(wp), &rc, theme::brush(theme::colors().bg));
            return 1;
        }
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX:
        case WM_CTLCOLORSTATIC: {
            const theme::Palette& c = theme::colors();
            HDC dc = reinterpret_cast<HDC>(wp);
            SetTextColor(dc, c.text);
            SetBkColor(dc, c.surface);
            return reinterpret_cast<LRESULT>(theme::brush(c.surface));
        }
        case WM_DPICHANGED: {
            auto* r = reinterpret_cast<RECT*>(lp);
            layout_.onDpiChanged(HIWORD(wp));
            SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            place();
            return 0;
        }
        case WM_SETTINGCHANGE:
            applyTheme();  // Windows' light / dark mode may have changed
            break;
        case WM_CLOSE:
            DestroyWindow(hwnd_);
            return 0;
        case WM_DESTROY:
            SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);  // later messages go to DefWindowProc
            hwnd_ = nullptr;
            search_ = list_ = text_ = nullptr;
            current_ = -1;
            if (standalone_) PostQuitMessage(0);
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

}  // namespace mm::ui
