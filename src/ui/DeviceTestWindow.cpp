#include "ui/DeviceTestWindow.h"

#include <commctrl.h>

#include <cstdio>

#include "platform/Tr.h"
#include "ui/Theme.h"
#include "ui/Tray.h"

namespace mm::ui {

namespace {
constexpr wchar_t kClass[] = L"MultiMouseDeviceTest";
constexpr UINT_PTR kTimer = 1;
constexpr int kClientW = 940, kClientH = 440;
constexpr int kCloseId = 2;
constexpr int kResetId = 3;

std::wstring buttonsText(unsigned bits) {
    const wchar_t* names[] = {tr(L"左"), tr(L"右"), tr(L"中"), tr(L"戻る"), tr(L"進む")};
    std::wstring out;
    for (int i = 0; i < 5; ++i) {
        if (!(bits & (1u << i))) continue;
        if (!out.empty()) out += L' ';
        out += names[i];
    }
    return out.empty() ? std::wstring(L"-") : out;
}

std::wstring keyName(unsigned vk) {
    if (!vk) return L"-";
    UINT sc = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    wchar_t buf[64] = {};
    LONG lp = static_cast<LONG>(sc << 16);
    switch (vk) {  // extended keys
        case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN: case VK_PRIOR: case VK_NEXT: case VK_END:
        case VK_HOME: case VK_INSERT: case VK_DELETE: case VK_DIVIDE: case VK_NUMLOCK: case VK_RCONTROL:
        case VK_RMENU: case VK_LWIN: case VK_RWIN: case VK_APPS:
            lp |= 1 << 24;
            break;
        default: break;
    }
    if (GetKeyNameTextW(lp, buf, 64) > 0) return buf;
    wchar_t hex[16];
    swprintf(hex, 16, L"VK %02X", vk);
    return hex;
}
}  // namespace

DeviceTestWindow::~DeviceTestWindow() { close(); }

void DeviceTestWindow::show(HWND owner) {
    if (hwnd_) {
        ShowWindow(hwnd_, IsIconic(hwnd_) ? SW_RESTORE : SW_SHOW);
        SetForegroundWindow(hwnd_);
        return;
    }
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
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    hwnd_ = CreateWindowExW(WS_EX_CONTROLPARENT, kClass, tr(L"MultiMouse - デバイステスト"), style, CW_USEDEFAULT,
                            CW_USEDEFAULT, 200, 200, owner, nullptr, GetModuleHandleW(nullptr), this);
    if (!hwnd_) return;
    layout_.init(hwnd_);
    RECT rc{0, 0, layout_.px(kClientW), layout_.px(kClientH)};
    AdjustWindowRectExForDpi(&rc, style, FALSE, WS_EX_CONTROLPARENT, layout_.dpi());
    SetWindowPos(hwnd_, nullptr, 0, 0, rc.right - rc.left, rc.bottom - rc.top, SWP_NOMOVE | SWP_NOZORDER);
    build();
    applyTheme();
    engine_.setDeviceTest(true);
    SetTimer(hwnd_, kTimer, 100, nullptr);
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
}

void DeviceTestWindow::close() {
    if (hwnd_) DestroyWindow(hwnd_);
}

bool DeviceTestWindow::preTranslate(MSG* msg) {
    if (!hwnd_ || !IsChild(hwnd_, msg->hwnd)) return false;
    return IsDialogMessageW(hwnd_, msg) != FALSE;
}

void DeviceTestWindow::build() {
    HWND note = layout_.add(hwnd_, L"STATIC",
                            tr(L"デバイスを動かしたり、ボタン・キーを押したりすると、その行が更新されます。"
                               L"ペン・タッチは位置（0〜1）と筆圧を表示します。"),
                            WS_VISIBLE, 0, 12, 10, 916, 36);
    (void)note;
    list_ = layout_.add(hwnd_, WC_LISTVIEWW, L"",
                        WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_NOSORTHEADER | WS_BORDER, 0, 12, 48,
                        916, 330, 1);
    ListView_SetExtendedListViewStyle(list_, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_GRIDLINES);
    struct Col {
        const wchar_t* text;
        int w;
    } cols[] = {{tr(L"デバイス"), 180}, {tr(L"種類"), 70},       {tr(L"回/秒"), 52},  {tr(L"移動"), 70},
                {tr(L"移動の合計"), 100}, {tr(L"押下中"), 70}, {tr(L"押したボタン"), 104}, {tr(L"ホイール"), 70},
                {tr(L"ペン・タッチ"), 120}, {tr(L"キー"), 56}};
    for (int i = 0; i < 10; ++i) {
        LVCOLUMNW c{};
        c.mask = LVCF_TEXT | LVCF_WIDTH;
        c.pszText = const_cast<wchar_t*>(cols[i].text);
        c.cx = layout_.px(cols[i].w);
        ListView_InsertColumn(list_, i, &c);
    }
    summary_ = layout_.add(hwnd_, L"STATIC", L"", WS_VISIBLE | SS_ENDELLIPSIS, 0, 12, 392, 600, 20);
    layout_.add(hwnd_, WC_BUTTONW, tr(L"リセット"), WS_VISIBLE | WS_TABSTOP, 0, 724, 388, 100, 28, kResetId);
    layout_.add(hwnd_, WC_BUTTONW, tr(L"閉じる"), WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 0, 828, 388, 100, 28,
                kCloseId);
}

// The colours of the settings window (light, dark or high contrast; ui/Theme).
void DeviceTestWindow::applyTheme() {
    if (!hwnd_) return;
    theme::titleBar(hwnd_);
    for (HWND c = GetWindow(hwnd_, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) theme::control(c);
    InvalidateRect(hwnd_, nullptr, TRUE);
}

void DeviceTestWindow::refresh() {
    std::vector<DeviceTestInfo> infos = engine_.deviceTest();
    std::vector<std::string> keys;
    keys.reserve(infos.size());
    for (const auto& d : infos) keys.push_back(d.key);
    SendMessageW(list_, WM_SETREDRAW, FALSE, 0);
    if (keys != rows_) {
        ListView_DeleteAllItems(list_);
        for (size_t i = 0; i < infos.size(); ++i) {
            LVITEMW it{};
            it.mask = LVIF_TEXT;
            it.iItem = static_cast<int>(i);
            std::wstring name = widen(infos[i].name);
            it.pszText = name.data();
            ListView_InsertItem(list_, &it);
        }
        rows_ = keys;
    }
    uint64_t now = GetTickCount64();
    int active = 0;
    for (size_t i = 0; i < infos.size(); ++i) {
        const DeviceTestInfo& d = infos[i];
        bool recent = d.lastTick && now - d.lastTick < 1000;
        if (recent) ++active;
        wchar_t buf[128];
        auto set = [&](int col, const std::wstring& text) {
            wchar_t cur[160] = {};
            ListView_GetItemText(list_, static_cast<int>(i), col, cur, 160);
            if (text != cur) ListView_SetItemText(list_, static_cast<int>(i), col, const_cast<wchar_t*>(text.c_str()));
        };
        set(0, (recent ? L"● " : L"　") + widen(d.name));
        set(1, d.keyboard ? tr(L"キーボード") : deviceKindText(d.kind));
        set(2, std::to_wstring(recent ? d.rate : 0));
        swprintf(buf, 128, L"%+d, %+d", d.lastDx, d.lastDy);
        set(3, d.keyboard ? L"-" : buf);
        swprintf(buf, 128, L"%lld, %lld", d.sumX, d.sumY);
        set(4, d.keyboard ? L"-" : buf);
        set(5, d.keyboard ? L"-" : buttonsText(d.buttons));
        set(6, d.keyboard ? L"-" : buttonsText(d.pressedEver));
        swprintf(buf, 128, L"%d / %d", d.wheel, d.hwheel);
        set(7, d.keyboard ? L"-" : buf);
        std::wstring pen = L"-";
        if (d.x >= 0) {
            swprintf(buf, 128, L"%.2f, %.2f", d.x, d.y);
            pen = buf;
            if (d.pressure >= 0) {
                swprintf(buf, 128, L" %.0f%%", d.pressure * 100.0);
                pen += buf;
            }
            if (d.tip) pen += tr(L" 接触");
            else if (d.inRange) pen += tr(L" 近接");
            if (d.eraser) pen += tr(L" 消しゴム");
            if (d.barrel) pen += tr(L" サイド");
            if (d.contacts > 1) pen += L" ×" + std::to_wstring(d.contacts);
        }
        set(8, pen);
        set(9, d.keyboard ? keyName(d.lastKey) : L"-");
    }
    SendMessageW(list_, WM_SETREDRAW, TRUE, 0);
    setText(summary_, trf(L"デバイス: %1　入力中: %2", {std::to_wstring(infos.size()), std::to_wstring(active)}));
}

LRESULT CALLBACK DeviceTestWindow::proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<DeviceTestWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        self = static_cast<DeviceTestWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    }
    if (self) return self->handle(msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT DeviceTestWindow::handle(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_TIMER:
            if (wp == kTimer) refresh();
            return 0;
        case WM_ERASEBKGND: {
            RECT rc;
            GetClientRect(hwnd_, &rc);
            FillRect(reinterpret_cast<HDC>(wp), &rc, theme::brush(theme::colors().bg));
            return 1;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN: {
            const theme::Palette& c = theme::colors();
            auto dc = reinterpret_cast<HDC>(wp);
            SetTextColor(dc, c.text);
            SetBkColor(dc, c.bg);
            return reinterpret_cast<LRESULT>(theme::brush(c.bg));
        }
        case WM_COMMAND:
            if (LOWORD(wp) == kCloseId || LOWORD(wp) == IDCANCEL) {
                DestroyWindow(hwnd_);
            } else if (LOWORD(wp) == kResetId) {
                engine_.setDeviceTest(false);
                engine_.setDeviceTest(true);
                rows_.clear();
                ListView_DeleteAllItems(list_);
            }
            return 0;
        case WM_DPICHANGED: {
            auto* r = reinterpret_cast<RECT*>(lp);
            layout_.onDpiChanged(HIWORD(wp));
            SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_CLOSE:
            DestroyWindow(hwnd_);
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd_, kTimer);
            engine_.setDeviceTest(false);
            SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
            hwnd_ = nullptr;
            list_ = summary_ = nullptr;
            rows_.clear();
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

}  // namespace mm::ui
