#include "ui/MainWindow.h"

#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "core/DeviceId.h"
#include "core/Lang.h"
#include "core/Profiles.h"
#include "platform/Log.h"
#include "platform/Maintenance.h"
#include "platform/Monitors.h"
#include "platform/SecureDesktop.h"
#include "platform/ShellOpen.h"
#include "platform/Tr.h"
#include "platform/Win.h"
#include "ui/Theme.h"

namespace mm::ui {

namespace {
constexpr int kClientW = 960;  // default size (design units); the window can be resized
constexpr int kClientH = 700;
constexpr int kMinClientW = 720;
constexpr int kMinClientH = 460;
constexpr DWORD kWindowStyle = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
constexpr UINT_PTR kSaveTimer = 1;
MainWindow* g_window = nullptr;  // for the foreground WinEvent callback

std::wstring lower(std::wstring s) {
    if (!s.empty()) CharLowerBuffW(s.data(), static_cast<DWORD>(s.size()));
    return s;
}

COLORREF toColorRef(const Color& c) { return RGB(c.r, c.g, c.b); }

// The default size of the window, inside the work area of its monitor.
void fitWindow(HWND hwnd, const Layout& layout) {
    RECT rc{0, 0, layout.px(kClientW), layout.px(kClientH)};
    AdjustWindowRectExForDpi(&rc, kWindowStyle, FALSE, WS_EX_CONTROLPARENT, layout.dpi());
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi);
    const RECT wa = mi.rcWork;
    const int w = std::min<int>(rc.right - rc.left, wa.right - wa.left);
    const int h = std::min<int>(rc.bottom - rc.top, wa.bottom - wa.top);
    RECT cur;
    GetWindowRect(hwnd, &cur);
    const int x = std::clamp<int>(cur.left, wa.left, wa.right - w);
    const int y = std::clamp<int>(cur.top, wa.top, wa.bottom - h);
    SetWindowPos(hwnd, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

// Column widths of every list follow a change of the window's size setting or DPI.
void scaleColumns(const Layout& layout, double ratio) {
    if (ratio <= 0.0 || std::abs(ratio - 1.0) < 0.001) return;
    layout.forEach([&](HWND h) {
        wchar_t cls[32] = {};
        GetClassNameW(h, cls, 32);
        if (lstrcmpiW(cls, WC_LISTVIEWW) != 0) return;
        HWND header = ListView_GetHeader(h);
        int n = header ? Header_GetItemCount(header) : 0;
        for (int i = 0; i < n; ++i) {
            int w = ListView_GetColumnWidth(h, i);
            ListView_SetColumnWidth(h, i, static_cast<int>(w * ratio + 0.5));
        }
    });
}

// A settings entry of a connected device that its physical device's pointer does not
// use (an entry of another collection of the same device is used instead).
bool superseded(const std::string& key, const DeviceStatus* s) {
    if (!s || s->pointerKey.empty()) return false;
    std::string base;
    int slot = 0;
    return (splitSlotKey(key, base, slot) ? base : key) != s->pointerKey;
}

std::string groupClass(const DeviceStatus& s) { return s.group + (isDigitizer(s.kind) ? "#digitizer" : "#mouse"); }

// Windows that never count as "the window the user was working in".
bool isShellWindow(HWND w) {
    wchar_t cls[64] = {};
    GetClassNameW(w, cls, 64);
    static const wchar_t* kShell[] = {L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd", L"NotifyIconOverflowWindow",
                                      L"TopLevelWindowForOverflowXamlIsland", L"Progman", L"WorkerW",
                                      L"XamlExplorerHostIslandWindow", L"Windows.UI.Core.CoreWindow", L"#32768"};
    for (const wchar_t* c : kShell) {
        if (wcscmp(cls, c) == 0) return true;
    }
    return false;
}
}  // namespace

MainWindow::MainWindow(ConfigStore& store, Engine& engine) : store_(store), engine_(engine) {}

MainWindow::~MainWindow() {
    if (foregroundHook_) UnhookWinEvent(foregroundHook_);
    if (g_window == this) g_window = nullptr;
    worker_.stop();
    for (auto& [c, b] : brushes_) DeleteObject(b);
    tray_.destroy();
    if (hwnd_) DestroyWindow(hwnd_);
    if (monoFont_) DeleteObject(monoFont_);
}

bool MainWindow::create() {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = wndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;  // the theme's background (WM_ERASEBKGND)
    wc.lpszClassName = kClassName;
    wc.hIcon = makeAppIcon(true, GetSystemMetrics(SM_CXICON));
    wc.hIconSm = makeAppIcon(true, GetSystemMetrics(SM_CXSMICON));
    RegisterClassExW(&wc);

    std::wstring title = safeMode_ ? std::wstring(tr(L"MultiMouse - ポインタ設定（セーフモード）"))
                                   : std::wstring(tr(L"MultiMouse - ポインタ設定"));
    hwnd_ = CreateWindowExW(WS_EX_CONTROLPARENT, kClassName, title.c_str(), kWindowStyle, CW_USEDEFAULT, CW_USEDEFAULT,
                            200, 200, nullptr, nullptr, wc.hInstance, this);
    if (!hwnd_) return false;
    // A copy started by the helper service has UI Access, and Windows then drops these
    // messages from ordinary processes (the setup closing it, a second instance) unless
    // they are allowed.
    ChangeWindowMessageFilterEx(hwnd_, WM_MM_EXIT_FOR_UNINSTALL, MSGFLT_ALLOW, nullptr);
    ChangeWindowMessageFilterEx(hwnd_, WM_MM_SHOW_SETTINGS, MSGFLT_ALLOW, nullptr);
    // The look chosen on the "設定画面" page (theme, size, spacing, sliders).
    {
        const GlobalSettings& g = store_.snapshot().global;
        theme::set(g.uiTheme);
        setPanelBackground(theme::colors().bg);
        layout_.setScale(g.uiScale);
        layout_.setSpacing(g.uiSpacing / 100.0);
        sliderSize_ = g.uiSliderSize;
    }
    layout_.init(hwnd_);
    fitWindow(hwnd_, layout_);

    taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
    store_.addListener(hwnd_, WM_MM_CONFIG_CHANGED);
    snapshot_ = store_.snapshot();
    buildFrame();
    buildPages();
    applyLook(true);
    applyFeatureVisibility();
    featureState_ = engine_.featureState();
    worker_.start();
    tray_.create(hwnd_, WM_MM_TRAY);
    tray_.setState(snapshot_.global.enabled, !safeMode_ && engine_.active());
    g_window = this;
    foregroundHook_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, foregroundProc, 0, 0,
                                      WINEVENT_OUTOFCONTEXT);
    refreshList();
    fillTagCombo();
    updateStatusText();
    return true;
}

// Tray menu: every pointer may go to every window and display again, for good: the
// window / display / edge limits and "view only" are removed from the settings of all
// pointers (also those not connected now), and "lock the other pointers" ends.
void MainWindow::clearAllLimits() {
    int r = MessageBoxW(hwnd_,
                        tr(L"すべてのポインタの制限を完全に解除します。\n"
                           L"・固定したウィンドウやタブの中に閉じ込める設定\n"
                           L"・使えるディスプレイの制限と、画面の端の動作（止まる・反対側に出る）\n"
                           L"・「見るだけ」（クリックしない）の設定\n"
                           L"・他のポインタのロック\n"
                           L"を、接続していないデバイスの分も含めてすべて元に戻します。よろしいですか？"),
                        tr(L"制限の解除"), MB_ICONQUESTION | MB_YESNO | MB_DEFBUTTON2 | MB_SETFOREGROUND);
    if (r != IDYES) return;
    int changed = 0;
    store_.modify([&](AppConfig& c) {
        for (auto& [key, s] : c.pointers) {
            bool limited = !s.display.monitors.empty() || s.display.edges.mode != EdgeMode::Normal ||
                           (s.target.mode == WindowTargetMode::Fixed && s.target.confine) || s.assist.viewOnly;
            if (!limited) continue;
            ++changed;
            s.display.monitors.clear();
            s.display.edges.mode = EdgeMode::Normal;
            s.target.confine = false;
            s.assist.viewOnly = false;
        }
    }, hwnd_);
    if (featureState_.othersLocked) engine_.toggleLockOthers();
    engine_.setConfinementSuspended(false);
    logf("ui: limits of %d pointer(s) removed from the tray menu", changed);
    tray_.balloon(L"MultiMouse", trf(L"%1 個のポインタの制限を解除しました。すべてのポインタがどのウィンドウ・ディスプレイにも移動できます。",
                                     {std::to_wstring(changed)}));
}

void MainWindow::showWindow() {
    ShowWindow(hwnd_, IsIconic(hwnd_) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(hwnd_);
}

bool MainWindow::preTranslate(MSG* msg) {
    if (deviceTest_ && deviceTest_->preTranslate(msg)) return true;
    if (help_ && help_->preTranslate(msg)) return true;
    if (!hwnd_ || !IsWindowVisible(hwnd_)) return false;
    if (msg->message == WM_KEYDOWN && msg->wParam == VK_F1 && (msg->hwnd == hwnd_ || IsChild(hwnd_, msg->hwnd))) {
        openHelp();  // F1: the user manual
        return true;
    }
    if (msg->message == WM_KEYDOWN && msg->wParam == VK_TAB && GetKeyState(VK_CONTROL) < 0 &&
        (msg->hwnd == hwnd_ || IsChild(hwnd_, msg->hwnd))) {
        selectTab(GetKeyState(VK_SHIFT) < 0 ? -1 : 1);  // Ctrl+Tab: the next page
        return true;
    }
    bool handled = IsDialogMessageW(hwnd_, msg) != FALSE;
    // The keyboard moved to a control further down a long page: scroll it into view.
    if (handled && msg->message == WM_KEYDOWN &&
        (msg->wParam == VK_TAB || msg->wParam == VK_UP || msg->wParam == VK_DOWN || msg->wParam == VK_LEFT ||
         msg->wParam == VK_RIGHT)) {
        layout_.ensureVisible(GetFocus());
    }
    return handled;
}

// ====================================================================== frame

void MainWindow::buildFrame() {
    HWND title = layout_.add(hwnd_, L"STATIC", tr(L"ポインタ / デバイス"), WS_VISIBLE, 0, 12, 10, 226, 20);
    layout_.setBold(title);
    HWND help = layout_.add(hwnd_, WC_BUTTONW, tr(L"ヘルプ (F1)"), WS_VISIBLE | WS_TABSTOP, 0, 242, 5, 86, 26,
                            nextId_++);
    actions_[help] = [this] { openHelp(); };
    filter_ = layout_.add(hwnd_, WC_EDITW, L"", WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | WS_BORDER, 0, 12, 34, 316, 24,
                          nextId_++);
    SendMessageW(filter_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(tr(L"名前・タグ・デバイス名で絞り込み")));

    list_ = layout_.add(hwnd_, WC_LISTVIEWW, L"",
                        WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER |
                            WS_BORDER,
                        0, 12, 64, 316, 444, nextId_++);
    ListView_SetExtendedListViewStyle(list_, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    themeList(list_);
    struct Col {
        const wchar_t* text;
        int w;
    } cols[] = {{tr(L"名前"), 116}, {tr(L"種類"), 62}, {tr(L"状態"), 56}, {tr(L"タグ"), 58}};
    for (int i = 0; i < 4; ++i) {
        LVCOLUMNW c{};
        c.mask = LVCF_TEXT | LVCF_WIDTH;
        c.pszText = const_cast<wchar_t*>(cols[i].text);
        c.cx = layout_.px(cols[i].w);
        ListView_InsertColumn(list_, i, &c);
    }

    showUnused_ = layout_.add(hwnd_, WC_BUTTONW, tr(L"ポインタを持たないデバイスも表示する"),
                              WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, 0, 12, 512, 316, 24, nextId_++);
    actions_[showUnused_] = [this] {
        bool on = getCheck(showUnused_) == BST_CHECKED;
        store_.modify([&](AppConfig& c) { c.global.showUnusedDevices = on; }, hwnd_);
        snapshot_.global.showUnusedDevices = on;
        global_.showUnusedDevices = on;
        refreshList();
        scheduleSave();
    };

    tagCombo_ = layout_.add(hwnd_, WC_COMBOBOXW, L"", WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 0, 12,
                            542, 200, 240, nextId_++);
    tagButton_ = layout_.add(hwnd_, WC_BUTTONW, tr(L"タグでハイライト"), WS_VISIBLE | WS_TABSTOP, 0, 218, 541, 110, 26,
                             nextId_++);
    actions_[tagButton_] = [this] { highlightTag(); };
    HWND ident = layout_.add(hwnd_, WC_BUTTONW, tr(L"識別"), WS_VISIBLE | WS_TABSTOP, 0, 12, 574, 72, 28, nextId_++);
    actions_[ident] = [this] { engine_.identify(); };
    HWND hl = layout_.add(hwnd_, WC_BUTTONW, tr(L"ハイライト"), WS_VISIBLE | WS_TABSTOP, 0, 88, 574, 76, 28, nextId_++);
    actions_[hl] = [this] { highlightSelected(); };
    HWND del = layout_.add(hwnd_, WC_BUTTONW, tr(L"設定を削除"), WS_VISIBLE | WS_TABSTOP, 0, 168, 574, 78, 28, nextId_++);
    actions_[del] = [this] { deleteSelected(); };
    HWND hide = layout_.add(hwnd_, WC_BUTTONW, tr(L"閉じる"), WS_VISIBLE | WS_TABSTOP, 0, 250, 574, 78, 28, nextId_++);
    actions_[hide] = [this] { ShowWindow(hwnd_, SW_HIDE); };
    frameButtons_[0] = ident;
    frameButtons_[1] = hl;
    frameButtons_[2] = del;
    frameButtons_[3] = hide;

    // Flat tabs in as many rows as they need (no scroll arrows), painted by ui/Theme.
    const DWORD tabStyle = WS_TABSTOP | WS_CLIPSIBLINGS | TCS_MULTILINE | TCS_BUTTONS | TCS_FLATBUTTONS;
    tab_ = layout_.add(hwnd_, WC_TABCONTROLW, L"", WS_VISIBLE | tabStyle, 0, 340, 10, 588, 592, nextId_++);
    const wchar_t* tabs[] = {tr(L"一般"),   tr(L"移動"),       tr(L"ボタン"),   tr(L"ウィンドウ・タブ"), tr(L"ディスプレイ"),
                             tr(L"外観"),   tr(L"ハイライト"), tr(L"補助"),     tr(L"自動操作"), tr(L"Windows設定")};
    static_assert(sizeof(tabs) / sizeof(tabs[0]) == PageCount, "one tab per page");
    for (int i = 0; i < PageCount; ++i) {
        TCITEMW t{};
        t.mask = TCIF_TEXT;
        t.pszText = const_cast<wchar_t*>(tabs[i]);
        TabCtrl_InsertItem(tab_, i, &t);
    }
    globalTab_ = layout_.add(hwnd_, WC_TABCONTROLW, L"", tabStyle, 0, 340, 10, 588, 592, nextId_++);
    const wchar_t* gtabs[] = {tr(L"基本"),     tr(L"設定画面"),     tr(L"機能"),       tr(L"発表・共同作業"),
                              tr(L"デバイス"), tr(L"プロファイル"), tr(L"メンテナンス")};
    static_assert(sizeof(gtabs) / sizeof(gtabs[0]) == GPageCount, "one tab per global page");
    for (int i = 0; i < GPageCount; ++i) {
        TCITEMW t{};
        t.mask = TCIF_TEXT;
        t.pszText = const_cast<wchar_t*>(gtabs[i]);
        TabCtrl_InsertItem(globalTab_, i, &t);
    }
    status_ = layout_.add(hwnd_, L"STATIC", L"", WS_VISIBLE | SS_ENDELLIPSIS, 0, 12, 612, 916, 20);
}

void MainWindow::layoutFrame() {
    if (!hwnd_ || !tab_ || IsIconic(hwnd_)) return;
    RECT cr;
    GetClientRect(hwnd_, &cr);
    if (cr.right <= 0 || cr.bottom <= 0) return;
    const double unit = layout_.px(1000) / 1000.0;
    const int cw = std::max(kMinClientW, static_cast<int>(cr.right / unit));
    const int ch = std::max(kMinClientH, static_cast<int>(cr.bottom / unit));
    layout_.move(list_, 12, 64, 316, ch - 196);
    layout_.move(showUnused_, 12, ch - 128, 316, 24);
    layout_.move(tagCombo_, 12, ch - 98, 200, 240);
    layout_.move(tagButton_, 218, ch - 99, 110, 26);
    const int bx[4] = {12, 88, 168, 250}, bw[4] = {72, 76, 78, 78};
    for (int i = 0; i < 4; ++i) layout_.move(frameButtons_[i], bx[i], ch - 66, bw[i], 28);
    layout_.move(tab_, 340, 10, cw - 352, ch - 48);
    layout_.move(globalTab_, 340, 10, cw - 352, ch - 48);
    layout_.move(status_, 12, ch - 28, cw - 24, 20);
    // The pages fill the tabs' display area, under the line below the tab rows.
    auto place = [&](HWND tab, HWND* pages, int count) {
        RECT d;
        GetClientRect(tab, &d);
        TabCtrl_AdjustRect(tab, FALSE, &d);
        MapWindowPoints(tab, hwnd_, reinterpret_cast<POINT*>(&d), 2);
        d.top += layout_.px(6);
        for (int i = 0; i < count; ++i) {
            SetWindowPos(pages[i], nullptr, d.left, d.top, std::max<int>(1, d.right - d.left),
                         std::max<int>(1, d.bottom - d.top), SWP_NOZORDER | SWP_NOACTIVATE);
            layout_.updateScroll(pages[i]);
        }
    };
    place(tab_, pages_, PageCount);
    place(globalTab_, gpages_, GPageCount);
}

void MainWindow::resizeSliders() {
    static const int kHeight[3] = {22, 26, 34}, kThumb[3] = {16, 20, 28};
    const int i = std::clamp(sliderSize_, 0, 2);
    for (const auto& s : sliders_) {
        layout_.move(s.hwnd, s.x, s.y - (kHeight[i] - 26) / 2, s.w, kHeight[i]);
        SendMessageW(s.hwnd, TBM_SETTHUMBLENGTH, static_cast<WPARAM>(layout_.px(kThumb[i])), 0);
    }
}

void MainWindow::applyLook(bool initial) {
    const GlobalSettings& g = snapshot_.global;
    theme::set(g.uiTheme);
    setPanelBackground(theme::colors().bg);
    const bool resized = layout_.scale() != g.uiScale;
    const double before = layout_.px(1000);
    layout_.setScale(g.uiScale);
    layout_.setSpacing(g.uiSpacing / 100.0);
    sliderSize_ = g.uiSliderSize;
    if (!initial) {
        layout_.relayout();
        scaleColumns(layout_, layout_.px(1000) / before);
    }
    resizeSliders();
    applyMonoFont();
    for (HWND t : {tab_, globalTab_}) {
        TabCtrl_SetPadding(t, layout_.px(10), layout_.px(5));
        SendMessageW(t, WM_SETFONT, reinterpret_cast<WPARAM>(layout_.font()), TRUE);  // sizes the tabs again
    }
    theme::titleBar(hwnd_);
    layout_.forEach([](HWND h) { theme::control(h); });
    for (HWND p : pages_) theme::control(p);
    for (HWND p : gpages_) theme::control(p);
    if (!initial && resized && !IsZoomed(hwnd_)) fitWindow(hwnd_, layout_);
    layoutFrame();
    RedrawWindow(hwnd_, nullptr, nullptr, RDW_ERASE | RDW_INVALIDATE | RDW_FRAME | RDW_ALLCHILDREN);
    if (deviceTest_) deviceTest_->applyTheme();
    if (help_) help_->applyTheme();
}

void MainWindow::openHelp(bool forPage) {
    std::string topic;
    std::wstring heading;
    if (forPage) {
        // The help topic of the page shown, and its heading there (the tab's name).
        const Row* row = currentRow();
        const bool global = row && row->global;
        HWND tab = global ? globalTab_ : tab_;
        const int page = TabCtrl_GetCurSel(tab);
        if (!global && page == PageMacro) {
            topic = "macro";
        } else if (global && page == GPageView) {
            topic = "look";
        } else if (page >= 0) {
            topic = global ? "global" : "pointer";
            wchar_t text[128] = {};
            TCITEMW item{};
            item.mask = TCIF_TEXT;
            item.pszText = text;
            item.cchTextMax = 128;
            if (TabCtrl_GetItem(tab, page, &item)) heading = text;
        }
    }
    if (!help_) help_ = std::make_unique<HelpWindow>();
    help_->show(hwnd_, topic, heading, snapshot_.global.uiScale);
    if (!help_->isOpen()) {
        MessageBoxW(hwnd_, tr(L"ヘルプを開けませんでした。同じ内容は README.md にもあります。"), L"MultiMouse",
                    MB_ICONWARNING);
    }
}

void MainWindow::openFolder(const std::wstring& dir) {
    if (dir.empty()) return;
    CreateDirectoryW(dir.c_str(), nullptr);  // the logs folder may not exist yet
    if (!shellOpen(hwnd_, dir)) {
        logf("folder: cannot open %s (%lu)", narrow(dir).c_str(), GetLastError());
        MessageBoxW(hwnd_, trf(L"フォルダを開けませんでした。エクスプローラーで次のフォルダを開いてください。\n%1", {dir}).c_str(),
                    L"MultiMouse", MB_ICONWARNING);
    }
}

void MainWindow::selectTab(int delta) {
    const Row* row = currentRow();
    HWND tab = row && row->global ? globalTab_ : tab_;
    const int n = TabCtrl_GetItemCount(tab);
    if (n <= 0) return;
    TabCtrl_SetCurSel(tab, (TabCtrl_GetCurSel(tab) + delta + n) % n);
    NMHDR nm{};
    nm.hwndFrom = tab;
    nm.idFrom = static_cast<UINT_PTR>(GetDlgCtrlID(tab));
    nm.code = TCN_SELCHANGE;
    SendMessageW(hwnd_, WM_NOTIFY, nm.idFrom, reinterpret_cast<LPARAM>(&nm));
}

// ====================================================================== list

const MainWindow::Row* MainWindow::currentRow() const {
    for (const auto& r : rows_) {
        if (r.key == selectedKey_) return &r;
    }
    return nullptr;
}

void MainWindow::refreshList() {
    snapshot_ = store_.snapshot();
    std::vector<DeviceStatus> statuses = engine_.deviceStatuses();
    std::vector<Row> rows;

    Row g;
    g.global = true;
    g.key = "*global*";
    g.name = narrow(std::wstring(tr(L"⚙ 全体設定")));
    rows.push_back(g);

    auto statusFor = [&](const std::string& key) -> const DeviceStatus* {
        std::string base;
        int slot = 0;
        bool isSlot = splitSlotKey(key, base, slot);
        for (const auto& s : statuses) {
            if (s.configKey == key || (isSlot && s.configKey == base)) return &s;
        }
        return nullptr;
    };

    bool showUnused = snapshot_.global.showUnusedDevices;
    setCheck(showUnused_, showUnused ? BST_CHECKED : BST_UNCHECKED);
    std::set<std::string> listedDevices;  // physical devices that already have a row
    std::vector<Row> body;
    for (const auto& [key, ps] : snapshot_.pointers) {
        Row r;
        r.key = key;
        r.configured = true;
        r.name = ps.name;
        r.tags = ps.tags;
        r.kind = ps.kind;
        r.product = ps.product;
        const DeviceStatus* s = statusFor(key);
        if (superseded(key, s)) {
            // Another collection of the same device carries its pointer.
            if (!showUnused) continue;
            r.unused = true;
            r.name = narrow(std::wstring(tr(L"(未使用) "))) + ps.name;
        }
        if (s) {
            r.connected = true;
            r.path = s->path;
            r.kind = s->kind == DeviceKind::AbsoluteMouse ? s->kind : r.kind;
            std::string base;
            int slot = 0;
            if (!splitSlotKey(key, base, slot) && !r.unused) r.activePointers = s->activePointers;
            if (!r.unused) listedDevices.insert(groupClass(*s));
        }
        body.push_back(std::move(r));
    }
    // Connected devices that have no settings yet: one row per physical device, and
    // only on request (a pen display or a gaming keyboard brings several collections).
    for (const auto& s : statuses) {
        bool known = false;
        for (const auto& r : body) {
            std::string base;
            int slot = 0;
            if (r.key == s.configKey || (splitSlotKey(r.key, base, slot) && base == s.configKey)) known = true;
        }
        if (known || listedDevices.count(groupClass(s))) continue;
        listedDevices.insert(groupClass(s));
        if (!showUnused) continue;
        Row r;
        r.key = s.configKey;
        r.connected = true;
        r.unused = true;
        r.kind = s.kind;
        r.product = s.groupName.empty() ? s.product : s.groupName;
        r.path = s.path;
        r.activePointers = s.activePointers;
        r.editable = !isDigitizer(s.kind);
        r.name = narrow(std::wstring(isDigitizer(s.kind) ? tr(L"(接触待ち) ") : tr(L"(未使用) "))) + r.product;
        body.push_back(std::move(r));
    }

    // Filter.
    std::wstring f = lower(getText(filter_));
    if (!f.empty()) {
        body.erase(std::remove_if(body.begin(), body.end(),
                                  [&](const Row& r) {
                                      std::wstring hay = widen(r.name + " " + joinTags(r.tags) + " " + r.product +
                                                               " " + r.key);
                                      return lower(hay).find(f) == std::wstring::npos;
                                  }),
                   body.end());
    }
    std::stable_sort(body.begin(), body.end(), [](const Row& a, const Row& b) {
        if (a.unused != b.unused) return b.unused;
        if (a.connected != b.connected) return a.connected;
        return a.name < b.name;
    });
    for (auto& r : body) rows.push_back(std::move(r));
    rows_ = std::move(rows);

    loading_ = true;
    SendMessageW(list_, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(list_);
    int selIndex = -1;
    for (size_t i = 0; i < rows_.size(); ++i) {
        const Row& r = rows_[i];
        std::wstring name = widen(r.name);
        LVITEMW it{};
        it.mask = LVIF_TEXT | LVIF_PARAM;
        it.iItem = static_cast<int>(i);
        it.pszText = name.data();
        it.lParam = static_cast<LPARAM>(i);
        ListView_InsertItem(list_, &it);
        if (!r.global) {
            std::wstring kind = deviceKindText(r.kind);
            std::wstring state = r.activePointers > 0 ? tr(L"使用中") : r.connected ? tr(L"接続") : tr(L"未接続");
            std::wstring tags = widen(joinTags(r.tags));
            ListView_SetItemText(list_, static_cast<int>(i), 1, kind.data());
            ListView_SetItemText(list_, static_cast<int>(i), 2, state.data());
            ListView_SetItemText(list_, static_cast<int>(i), 3, tags.data());
        }
        if (r.key == selectedKey_) selIndex = static_cast<int>(i);
    }
    if (selIndex < 0) {
        selIndex = rows_.size() > 1 ? 1 : 0;
        selectedKey_ = rows_[static_cast<size_t>(selIndex)].key;
        ListView_SetItemState(list_, selIndex, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        loading_ = false;
        SendMessageW(list_, WM_SETREDRAW, TRUE, 0);
        onSelectionChanged();
        return;
    }
    ListView_SetItemState(list_, selIndex, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    SendMessageW(list_, WM_SETREDRAW, TRUE, 0);
    loading_ = false;
}

void MainWindow::fillTagCombo() {
    std::set<std::string> tags;
    for (const auto& [key, ps] : snapshot_.pointers) {
        for (const auto& t : ps.tags) tags.insert(t);
    }
    std::wstring cur = getText(tagCombo_);
    SendMessageW(tagCombo_, CB_RESETCONTENT, 0, 0);
    int sel = 0, i = 0;
    for (const auto& t : tags) {
        std::wstring w = widen(t);
        comboAdd(tagCombo_, w.c_str());
        if (w == cur) sel = i;
        ++i;
    }
    if (!tags.empty()) comboSelect(tagCombo_, sel);
}

void MainWindow::onSelectionChanged() {
    int sel = ListView_GetNextItem(list_, -1, LVNI_SELECTED);
    if (sel < 0 || sel >= static_cast<int>(rows_.size())) return;
    selectedKey_ = rows_[static_cast<size_t>(sel)].key;
    const Row* row = currentRow();
    showPageFor(row);
    loadCurrent();
}

void MainWindow::showPageFor(const Row* row) {
    bool global = row && row->global;
    ShowWindow(tab_, global ? SW_HIDE : SW_SHOW);
    ShowWindow(globalTab_, global ? SW_SHOW : SW_HIDE);
    int tab = TabCtrl_GetCurSel(tab_);
    for (int i = 0; i < PageCount; ++i) {
        ShowWindow(pages_[i], !global && i == tab ? SW_SHOW : SW_HIDE);
        EnableWindow(pages_[i], row && row->editable);
    }
    int gtab = TabCtrl_GetCurSel(globalTab_);
    for (int i = 0; i < GPageCount; ++i) ShowWindow(gpages_[i], global && i == gtab ? SW_SHOW : SW_HIDE);
}

void MainWindow::applyFeatureVisibility() {
    const GlobalSettings& g = snapshot_.global;
    for (const auto& c : scoped_) {
        bool any = false;
        for (Feature f : c.features) any = any || featureOn(g, f);
        ShowWindow(c.hwnd, any != c.inverse ? SW_SHOWNA : SW_HIDE);
    }
    layout_.updateAllScroll();  // pages got shorter or longer
}

void MainWindow::loadCurrent() {
    const Row* row = currentRow();
    if (!row) return;
    loading_ = true;
    if (row->global) {
        global_ = snapshot_.global;
        for (auto& b : globalBindings_.items) {
            if (b.load) b.load(global_);
        }
        updateSecureStatus();
        updateMaintenanceStatus();
    } else {
        auto it = snapshot_.pointers.find(row->key);
        if (it != snapshot_.pointers.end()) {
            current_ = it->second;
        } else {
            current_ = makeDefaultPointer(static_cast<int>(snapshot_.pointers.size()), row->kind, row->product);
        }
        for (auto& b : pointerBindings_.items) {
            if (b.load) b.load(current_);
        }
        std::wstring info = trf(L"デバイス: %1", {widen(row->product.empty() ? current_.product : row->product)}) + L"\r\n";
        info += trf(L"種類: %1", {deviceKindText(row->kind)}) + L"\r\n";
        DeviceIdentity id = parseDeviceIdentity(row->key);
        std::string vp = formatVidPid(id);
        if (!vp.empty()) info += L"ID: " + widen(vp) + L"\r\n";
        info += trf(L"設定キー: %1", {widen(row->key)});
        if (!row->editable) info += std::wstring(L"\r\n\r\n") + tr(L"ペン・タッチは接触(ペン先)が検出されると、接触ごとにポインタと設定が作られます。");
        setText(infoLabel_, info);
        bool digitizer = isDigitizer(row->kind);
        setText(kindNote_, digitizer ? tr(L"※ ペン・タッチの操作自体はWindowsが直接処理します。ここでは表示と割り当て先を設定します。")
                                     : L"");
        updateTargetStatus();
    }
    loading_ = false;
    refreshControls();
}

void MainWindow::refreshControls() {
    const Row* row = currentRow();
    if (!row) return;
    if (row->global) {
        for (auto& b : globalBindings_.items) {
            if (b.refresh) b.refresh(global_);
        }
    } else {
        for (auto& b : pointerBindings_.items) {
            if (b.refresh) b.refresh(current_);
        }
    }
    for (auto& [h, c] : swatches_) InvalidateRect(h, nullptr, TRUE);
}

// ====================================================================== editing

void MainWindow::onControl(HWND ctrl) {
    if (loading_) return;
    const Row* row = currentRow();
    if (!row) return;
    if (row->global) {
        if (auto* b = globalBindings_.find(ctrl)) {
            if (b->store) b->store(global_);
            commitGlobal();
            refreshControls();
        }
        return;
    }
    if (!row->editable) return;
    if (auto* b = pointerBindings_.find(ctrl)) {
        if (b->store) b->store(current_);
        commitPointer();
        refreshControls();
    }
}

void MainWindow::commitPointer() {
    const Row* row = currentRow();
    if (!row || row->global || !row->editable) return;
    std::string key = row->key;
    PointerSettings s = current_;
    bool hotkeysChanged = false;
    {
        const PointerSettings& old = snapshot_.pointers[key];
        hotkeysChanged = old.macro.autoClick.hotkey != s.macro.autoClick.hotkey ||
                         old.macro.macros.size() != s.macro.macros.size();
        for (size_t i = 0; !hotkeysChanged && i < s.macro.macros.size(); ++i) {
            hotkeysChanged = old.macro.macros[i].hotkey != s.macro.macros[i].hotkey;
        }
    }
    store_.modify([&](AppConfig& c) {
        auto it = c.pointers.find(key);
        if (it != c.pointers.end()) {
            // product/kind are maintained by the engine
            s.product = it->second.product;
            s.kind = it->second.kind;
        }
        c.pointers[key] = s;
    }, hwnd_);
    bool tagsChanged = snapshot_.pointers[key].tags != s.tags;
    snapshot_.pointers[key] = s;

    for (size_t i = 0; i < rows_.size(); ++i) {
        if (rows_[i].key != key) continue;
        bool wasConfigured = rows_[i].configured;
        rows_[i].name = s.name;
        rows_[i].tags = s.tags;
        rows_[i].configured = true;
        std::wstring name = widen(s.name);
        std::wstring tags = widen(joinTags(s.tags));
        ListView_SetItemText(list_, static_cast<int>(i), 0, name.data());
        ListView_SetItemText(list_, static_cast<int>(i), 3, tags.data());
        if (!wasConfigured) PostMessageW(hwnd_, WM_MM_DEVICES_CHANGED, 0, 0);
    }
    if (tagsChanged) fillTagCombo();
    if (hotkeysChanged && onHotkeysChanged) onHotkeysChanged();
    scheduleSave();
}

void MainWindow::commitGlobal() {
    GlobalSettings before = snapshot_.global;
    GlobalSettings g = global_;
    store_.modify([&](AppConfig& c) { c.global = g; }, hwnd_);
    snapshot_.global = g;
    bool featuresChanged = before.disabledFeatures != g.disabledFeatures;
    if (featuresChanged || before.toggleHotkey != g.toggleHotkey || before.highlightHotkey != g.highlightHotkey ||
        before.identifyHotkey != g.identifyHotkey || before.menuHotkey != g.menuHotkey ||
        before.gatherHotkey != g.gatherHotkey || before.annotateHotkey != g.annotateHotkey ||
        before.spotlightHotkey != g.spotlightHotkey || before.magnifierHotkey != g.magnifierHotkey ||
        before.lockOthersHotkey != g.lockOthersHotkey || before.macroStopHotkey != g.macroStopHotkey) {
        if (onHotkeysChanged) onHotkeysChanged();
    }
    if (featuresChanged) {
        applyFeatureVisibility();
        refreshControls();
    }
    if (before.enabled != g.enabled) tray_.setState(g.enabled, !safeMode_ && engine_.active());
    if (before.uiTheme != g.uiTheme || before.uiScale != g.uiScale || before.uiSpacing != g.uiSpacing ||
        before.uiSliderSize != g.uiSliderSize) {
        applyLook(false);
    }
    scheduleSave();
}

void MainWindow::scheduleSave() { SetTimer(hwnd_, kSaveTimer, 800, nullptr); }

void MainWindow::toggleEnabled() {
    bool enabled = false;
    store_.modify([&](AppConfig& c) {
        c.global.enabled = !c.global.enabled;
        enabled = c.global.enabled;
    }, hwnd_);
    snapshot_.global.enabled = enabled;
    global_.enabled = enabled;
    const Row* row = currentRow();
    if (row && row->global) loadCurrent();
    tray_.setState(enabled, !safeMode_ && engine_.active());
    tray_.balloon(L"MultiMouse", enabled ? tr(L"マルチポインタを有効にしました")
                                         : tr(L"マルチポインタを無効にしました（通常のマウスに戻りました）"));
    updateStatusText();
    scheduleSave();
}

void MainWindow::highlightSelected() {
    const Row* row = currentRow();
    if (!row || row->global) {
        engine_.highlight({});
    } else {
        engine_.highlight({row->key});
    }
}

void MainWindow::highlightTag() {
    std::string tag = narrow(getText(tagCombo_));
    if (tag.empty()) return;
    std::vector<std::string> keys;
    for (const auto& [key, ps] : snapshot_.pointers) {
        if (std::find(ps.tags.begin(), ps.tags.end(), tag) != ps.tags.end()) keys.push_back(key);
    }
    if (!keys.empty()) engine_.highlight(keys);
}

void MainWindow::deleteSelected() {
    const Row* row = currentRow();
    if (!row || row->global || !row->configured) return;
    std::wstring msg = trf(L"「%1」の設定を削除しますか？\n接続中のデバイスは次に使ったときに初期設定で作り直されます。",
                           {widen(row->name)});
    if (MessageBoxW(hwnd_, msg.c_str(), L"MultiMouse", MB_OKCANCEL | MB_ICONQUESTION) != IDOK) return;
    std::string key = row->key;
    store_.modify([&](AppConfig& c) { c.pointers.erase(key); });
    selectedKey_.clear();
    refreshList();
    fillTagCombo();
    scheduleSave();
}

void MainWindow::chooseColor(Color& c) {
    static COLORREF custom[16] = {};
    CHOOSECOLORW cc{};
    cc.lStructSize = sizeof(cc);
    cc.hwndOwner = hwnd_;
    cc.rgbResult = toColorRef(c);
    cc.lpCustColors = custom;
    cc.Flags = CC_FULLOPEN | CC_RGBINIT;
    if (ChooseColorW(&cc)) {
        c.r = GetRValue(cc.rgbResult);
        c.g = GetGValue(cc.rgbResult);
        c.b = GetBValue(cc.rgbResult);
    }
}

void MainWindow::browseRoleImage() {
    if (selectedRole_ < 0 || selectedRole_ >= kCursorRoleCount) return;
    CursorImage& img = current_.appearance.images[selectedRole_];
    wchar_t file[MAX_PATH] = {};
    std::wstring cur = widen(img.path);
    wcsncpy_s(file, cur.c_str(), _TRUNCATE);
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    std::wstring filter = std::wstring(tr(L"カーソル・画像 (*.cur;*.ani;*.ico;*.png;*.bmp;*.gif)")) + L'\0' +
                          L"*.cur;*.ani;*.ico;*.png;*.bmp;*.gif" + L'\0' + tr(L"すべてのファイル") + L'\0' + L"*.*" +
                          L'\0' + L'\0';
    ofn.lpstrFilter = filter.c_str();
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return;
    img.path = narrow(std::wstring(file));
    commitPointer();
    loadCurrent();
}

// ====================================================================== tray menu

void CALLBACK MainWindow::foregroundProc(HWINEVENTHOOK, DWORD, HWND w, LONG, LONG, DWORD, DWORD) {
    MainWindow* self = g_window;
    if (!self || !w || GetAncestor(w, GA_ROOT) != w) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId() || isShellWindow(w) || GetWindowTextLengthW(w) == 0) return;
    self->lastForeground_ = w;
    self->onForegroundChanged(w);
}

void MainWindow::showTrayMenu() {
    snapshot_ = store_.snapshot();
    std::vector<DeviceStatus> statuses = engine_.deviceStatuses();
    std::vector<PointerInfo> infos = engine_.pointerInfos();
    auto statusFor = [&](const std::string& key) -> const DeviceStatus* {
        std::string base;
        int slot = 0;
        bool isSlot = splitSlotKey(key, base, slot);
        for (const auto& s : statuses) {
            if (s.configKey == key || (isSlot && s.configKey == base)) return &s;
        }
        return nullptr;
    };

    TrayMenuModel m;
    const GlobalSettings& g = snapshot_.global;
    m.enabled = g.enabled;
    m.safeMode = safeMode_;
    m.confineSuspended = engine_.confinementSuspended();
    m.toggleHotkey = widen(g.toggleHotkey);
    m.identifyHotkey = widen(g.identifyHotkey);
    if (!safeMode_) {
        featureState_ = engine_.featureState();
        m.gather = featureOn(g, Feature::Gather);
        m.gatherHotkey = widen(g.gatherHotkey);
        m.annotation = featureOn(g, Feature::Annotation);
        m.annotating = featureState_.annotating;
        m.annotationShown = featureState_.annotationShown;
        m.annotateHotkey = widen(g.annotateHotkey);
        m.spotlight = featureOn(g, Feature::Spotlight);
        m.spotlightOn = featureState_.spotlight;
        m.magnifierOn = featureState_.magnifier;
        m.spotlightHotkey = widen(g.spotlightHotkey);
        m.magnifierHotkey = widen(g.magnifierHotkey);
        m.priority = featureOn(g, Feature::Priority);
        m.othersLocked = featureState_.othersLocked;
        m.lockHotkey = widen(g.lockOthersHotkey);
        m.macros = featureOn(g, Feature::Macros);
        m.macrosRunning = engine_.macroState().any();
        m.macroStopHotkey = widen(g.macroStopHotkey);
        m.deviceTest = featureOn(g, Feature::DeviceTest);
    }
    m.profiles = featureOn(g, Feature::Profiles);
    m.updateVersion = widen(updateAvailable_);
    trayProfiles_.clear();
    for (const auto& pe : snapshot_.profiles) {
        if (pe.name == g.activeProfile) m.activeProfile = static_cast<int>(trayProfiles_.size());
        trayProfiles_.push_back(pe.name);
        m.profileNames.push_back(widen(pe.name));
    }
    trayFixExe_.clear();
    trayFixTitle_.clear();
    if (lastForeground_ && IsWindow(lastForeground_)) {
        DWORD pid = 0;
        GetWindowThreadProcessId(lastForeground_, &pid);
        trayFixExe_ = narrow(processImageName(pid));
        trayFixTitle_ = narrow(getText(lastForeground_));
        if (!trayFixExe_.empty() && !trayFixTitle_.empty()) m.previousWindow = widen(trayFixTitle_);
    }

    struct Entry {
        std::string key;
        TrayPointerItem item;
    };
    std::vector<Entry> entries;
    for (const auto& [key, ps] : snapshot_.pointers) {
        const DeviceStatus* s = statusFor(key);
        if (superseded(key, s)) continue;
        Entry e;
        e.key = key;
        e.item.name = widen(ps.name);
        e.item.enabled = ps.enabled;
        e.item.connected = s != nullptr;
        e.item.fixed = ps.target.mode == WindowTargetMode::Fixed;
        if (e.item.fixed) {
            e.item.fixedText = !ps.target.tabContains.empty() ? trf(L"タブ「%1」", {widen(ps.target.tabContains)})
                               : !ps.target.titleContains.empty() ? trf(L"「%1」", {widen(ps.target.titleContains)})
                                                                  : widen(ps.target.process);
            if (e.item.fixedText.size() > 40) e.item.fixedText = e.item.fixedText.substr(0, 40) + L"…";
        }
        e.item.confine = ps.target.confine;
        e.item.displaysLimited = !ps.display.monitors.empty();
        entries.push_back(std::move(e));
    }
    std::stable_sort(entries.begin(), entries.end(),
                     [](const Entry& a, const Entry& b) { return a.item.connected && !b.item.connected; });
    if (entries.size() > 40) entries.resize(40);
    trayKeys_.clear();
    for (auto& e : entries) {
        trayKeys_.push_back(e.key);
        m.pointers.push_back(std::move(e.item));
    }
    onTrayCommand(tray_.showMenu(m));
}

void MainWindow::modifyPointer(const std::string& key, const std::function<void(PointerSettings&)>& fn) {
    store_.modify([&](AppConfig& c) {
        auto it = c.pointers.find(key);
        if (it != c.pointers.end()) fn(it->second);
    }, hwnd_);
    snapshot_ = store_.snapshot();
    if (key == selectedKey_) loadCurrent();
    refreshList();
    scheduleSave();
}

void MainWindow::onTrayCommand(UINT cmd) {
    switch (cmd) {
        case 0: return;
        case IDM_TRAY_SETTINGS: showWindow(); return;
        case IDM_TRAY_UPDATE: checkForUpdates(true); return;  // reads the branch again, then asks
        case IDM_TRAY_TOGGLE: toggleEnabled(); return;
        case IDM_TRAY_HIGHLIGHT: engine_.highlight({}); return;
        case IDM_TRAY_MACRO_STOP: engine_.stopMacros(); return;
        case IDM_TRAY_HELP: openHelp(false); return;
        case IDM_TRAY_IDENTIFY: engine_.identify(); return;
        case IDM_TRAY_UNCONFINE: {
            bool lift = !engine_.confinementSuspended();
            engine_.setConfinementSuspended(lift);
            tray_.balloon(L"MultiMouse", lift ? tr(L"すべてのポインタがどのウィンドウ・ディスプレイにも移動できるようにしました。"
                                                   L"もう一度選ぶと元の制限に戻ります。")
                                              : tr(L"ウィンドウ・ディスプレイの制限を元に戻しました。"));
            return;
        }
        case IDM_TRAY_CLEAR_LIMITS: clearAllLimits(); return;
        case IDM_TRAY_GATHER: engine_.gather(""); return;
        case IDM_TRAY_ANNOTATE: engine_.toggleAnnotation(); return;
        case IDM_TRAY_ANNOTATE_CLEAR: engine_.clearAnnotation(); return;
        case IDM_TRAY_SPOTLIGHT: engine_.toggleSpotlight(); return;
        case IDM_TRAY_MAGNIFIER: engine_.toggleMagnifier(); return;
        case IDM_TRAY_LOCK_OTHERS: engine_.toggleLockOthers(); return;
        case IDM_TRAY_DEVICE_TEST: openDeviceTest(); return;
        case IDM_TRAY_PROFILE_NONE: profileDetach(); return;
        case IDM_TRAY_EXIT:
            if (onExit) onExit();
            return;
        default: break;
    }
    if (cmd >= IDM_TRAY_PROFILE && cmd < IDM_TRAY_PROFILE + 100) {
        size_t i = cmd - IDM_TRAY_PROFILE;
        if (i < trayProfiles_.size()) profileSwitch(trayProfiles_[i]);
        return;
    }
    if (cmd < IDM_TRAY_POINTER) return;
    size_t index = (cmd - IDM_TRAY_POINTER) / kTrayPointerStride;
    UINT action = (cmd - IDM_TRAY_POINTER) % kTrayPointerStride;
    if (index >= trayKeys_.size()) return;
    std::string key = trayKeys_[index];
    switch (action) {
        case TrayStandard:
            modifyPointer(key, [](PointerSettings& s) { s.target.mode = WindowTargetMode::Standard; });
            break;
        case TrayFixPrevious: {
            std::string exe = trayFixExe_, title = trayFixTitle_;
            if (exe.empty()) break;
            modifyPointer(key, [&](PointerSettings& s) {
                s.target.mode = WindowTargetMode::Fixed;
                s.target.process = exe;
                s.target.titleContains = title;
                s.target.tabContains.clear();
            });
            break;
        }
        case TrayConfine:
            modifyPointer(key, [](PointerSettings& s) { s.target.confine = !s.target.confine; });
            break;
        case TrayAllDisplays:
            modifyPointer(key, [](PointerSettings& s) { s.display.monitors.clear(); });
            break;
        case TrayEnable:
            modifyPointer(key, [](PointerSettings& s) { s.enabled = !s.enabled; });
            break;
        case TraySettings:
            openPointerPage(key, PageTarget);
            break;
        default: break;
    }
}

void MainWindow::openPointerPage(const std::string& key, int page) {
    showWindow();
    if (!getText(filter_).empty()) setText(filter_, L"");
    selectedKey_ = key;
    refreshList();
    onSelectionChanged();
    TabCtrl_SetCurSel(tab_, page);
    showPageFor(currentRow());
    if (page == PageTarget) refreshTargetList();
}

void MainWindow::maybeOfferService() {
    if (safeMode_) return;
    // After an update the service's copy of the program is outdated: offer to update it once per version.
    secure_desktop::State state = secure_desktop::queryState();
    // MultiMouse installed for all users by the setup: the service uses that program
    // and the setup keeps it up to date, a different copy here never replaces it.
    bool setupManagedService =
        GetFileAttributesW((secure_desktop::installDir() + L"\\install.json").c_str()) != INVALID_FILE_ATTRIBUTES &&
        GetFileAttributesW((secure_desktop::installDir() + L"\\installed-by-multimouse.txt").c_str()) ==
            INVALID_FILE_ATTRIBUTES;
    if (state != secure_desktop::State::NotInstalled && state != secure_desktop::State::Unknown &&
        !secure_desktop::installedCopyMatches() && !setupManagedService) {
        wchar_t seen[32] = {};
        DWORD size = sizeof(seen);
        RegGetValueW(HKEY_CURRENT_USER, L"Software\\MultiMouse", L"ServiceUpdatePrompt", RRF_RT_REG_SZ, nullptr, seen,
                     &size);
        std::wstring version = widen(MM_VERSION);
        if (version != seen) {
            RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\MultiMouse", L"ServiceUpdatePrompt", REG_SZ, version.c_str(),
                            static_cast<DWORD>((version.size() + 1) * sizeof(wchar_t)));
            if (MessageBoxW(hwnd_,
                            tr(L"補助サービスが使っているプログラムが古いままです（ロック画面・管理者のウィンドウでの表示に"
                               L"使われます）。今すぐ更新しますか？（管理者の確認が必要です）"),
                            L"MultiMouse", MB_ICONQUESTION | MB_YESNO) == IDYES) {
                runSecureCommand(true);
            }
        }
        return;
    }
    if (snapshot_.global.servicePrompted || hasUiAccess() || isProcessElevated()) return;
    // Installed with the setup: the user chose about the service there.
    InstallManifest installed;
    if (maintenance::readInstallManifest(installed)) return;
    store_.modify([](AppConfig& c) { c.global.servicePrompted = true; }, hwnd_);
    snapshot_.global.servicePrompted = true;
    global_.servicePrompted = true;
    scheduleSave();
    if (secure_desktop::queryState() != secure_desktop::State::NotInstalled) return;
    int r = MessageBoxW(hwnd_,
                        tr(L"ロック画面、タスクマネージャーなどの管理者のウィンドウ、タスクバーの上でもポインタを正しく"
                           L"表示・操作するには、MultiMouse の補助サービスが必要です（管理者の確認が必要です）。\n\n"
                           L"今すぐ有効にしますか？（後から「全体設定」の「メンテナンス」でも変更できます）"),
                        L"MultiMouse", MB_ICONQUESTION | MB_YESNO);
    if (r == IDYES) runSecureCommand(true);
}

// ====================================================================== status / notifications

void MainWindow::updateStatusText() {
    std::vector<DeviceStatus> st = engine_.deviceStatuses();
    std::map<std::string, int> perDevice;  // collections of one device report the same pointers
    for (const auto& s : st) perDevice[s.group] = std::max(perDevice[s.group], s.activePointers);
    int active = 0;
    for (const auto& [g, n] : perDevice) active += n;
    std::wstring state = safeMode_                   ? tr(L"セーフモード（ポインタの機能は停止中）")
                         : !snapshot_.global.enabled ? tr(L"無効")
                         : engine_.active()          ? tr(L"動作中")
                                                     : tr(L"一時停止中（ロック画面・UACの画面）");
    std::wstring rights = isProcessElevated() ? tr(L"管理者") : hasUiAccess() ? tr(L"UI Access") : tr(L"標準");
    std::wstring text = trf(L"状態: %1    デバイス: %2    表示中のポインタ: %3    権限: %4",
                            {state, std::to_wstring(perDevice.size()), std::to_wstring(active), rights});
    if (!updateAvailable_.empty()) {
        text = trf(L"新しいバージョン %1 があります（メンテナンス／トレイメニューから更新）", {widen(updateAvailable_)}) +
               L"    " + text;
    }
    if (featureOn(snapshot_.global, Feature::Profiles) && !snapshot_.global.activeProfile.empty()) {
        text += L"    " + trf(L"プロファイル: %1", {widen(snapshot_.global.activeProfile)});
    }
    text += L"    " + trf(L"名前を表示: %1    メニュー: %2",
                          {widen(snapshot_.global.identifyHotkey), widen(snapshot_.global.menuHotkey)});
    setText(status_, text);
}

void MainWindow::updateSecureStatus() {
    if (!secureStatus_) return;
    secure_desktop::State st = secure_desktop::queryState();
    bool installed = st != secure_desktop::State::NotInstalled;
    bool outdated = installed && !secure_desktop::installedCopyMatches();
    std::wstring text = trf(L"状態: %1", {secure_desktop::describe(st)});
    if (outdated) text += tr(L"（プログラムの更新が必要）");
    else if (st == secure_desktop::State::Running && !hasUiAccess() && !isProcessElevated()) text += tr(L"（再起動で有効）");
    setText(secureStatus_, text);
    setText(secureOn_, !installed ? tr(L"オンにする") : outdated ? tr(L"更新する") : tr(L"設定を反映"));
    EnableWindow(secureOff_, installed);
}

void MainWindow::runSecureCommand(bool enable) {
    // The elevated copy reads the settings file: write the latest state first.
    store_.save();
    secure_desktop::State st = secure_desktop::queryState();
    std::wstring args;
    if (!enable) {
        if (MessageBoxW(hwnd_, tr(L"ロック画面・サインイン画面でのポインタ表示をオフにしますか？"), L"MultiMouse",
                        MB_ICONQUESTION | MB_YESNO) != IDYES) {
            return;
        }
        args = L"--secure-uninstall";
    } else if (st == secure_desktop::State::Running && secure_desktop::installedCopyMatches()) {
        args = L"--secure-apply \"" + store_.path() + L"\"";
    } else {
        args = L"--secure-install \"" + store_.path() + L"\"";
    }
    DWORD code = 1;
    if (!secure_desktop::runElevated(hwnd_, args, code)) return;  // UAC cancelled
    std::wstring text = secure_desktop::describeExitCode(code);
    bool restart = code == secure_desktop::kOk && enable && !hasUiAccess() && !isProcessElevated();
    if (code == secure_desktop::kOk && enable) {
        text += std::wstring(L"\n\n") +
                tr(L"ロック画面（Windows キー + L）・サインイン画面・管理者のウィンドウ・タスクバーの上でも、"
                   L"マウスごとのポインタが表示されます。\n画像カーソルは Program Files 内にコピーしたものを使います。");
        if (restart) text += std::wstring(L"\n\n") + tr(L"MultiMouse を再起動して有効にします。");
    }
    MessageBoxW(hwnd_, text.c_str(), L"MultiMouse", code == secure_desktop::kOk ? MB_ICONINFORMATION : MB_ICONWARNING);
    updateSecureStatus();
    if (restart && onRestartUiAccess) onRestartUiAccess();
}

void MainWindow::onNotify(NotifyCode code) {
    switch (code) {
        case NotifyCode::ElevatedWindow:
            tray_.balloon(tr(L"管理者権限のウィンドウ"),
                          tr(L"管理者として実行中のウィンドウはクリックできません。「全体設定」の「メンテナンス」で"
                             L"補助サービスをオンにしてください。"));
            break;
        case NotifyCode::ElevatedYield: {
            bool running = secure_desktop::queryState() == secure_desktop::State::Running;
            tray_.balloon(tr(L"管理者のウィンドウ"),
                          running ? tr(L"タスクマネージャーなど管理者のウィンドウの上では、一時的に通常のマウスに戻しています。"
                                       L"「メンテナンス」の補助サービスを更新して MultiMouse を再起動すると、そのまま使えます。")
                                  : tr(L"タスクマネージャーなど管理者のウィンドウの上では、一時的に通常のマウスに戻しています。"
                                       L"「メンテナンス」で補助サービスをオンにすると、そのまま使えます。"));
            break;
        }
        case NotifyCode::HookFailed:
            MessageBoxW(hwnd_, tr(L"マウスフックを登録できませんでした。ポインタは表示されますが、実カーソルも同時に動きます。"),
                        L"MultiMouse", MB_ICONWARNING);
            break;
        case NotifyCode::HookLost:
            MessageBoxW(hwnd_,
                        tr(L"Windows がマウスフックを何度も外したため、クリックが別のポインタやペンの位置に届かないよう、"
                           L"通常のマウスに戻しました。\n「全体設定」で有効にし直すと再試行します。"),
                        L"MultiMouse", MB_ICONWARNING);
            break;
        case NotifyCode::AllMiceOff:
            tray_.balloon(L"MultiMouse", tr(L"すべてのマウスのポインタが「無効」になっているため、MultiMouse を操作できるよう"
                                            L"通常のマウスに戻しています。どれかを有効にすると元に戻ります。"));
            break;
        case NotifyCode::WatchdogTripped:
            tray_.balloon(L"MultiMouse", tr(L"応答が遅れたため一時的に通常のマウスに戻しました。"));
            break;
        case NotifyCode::RawInputUnavailable:
            MessageBoxW(hwnd_,
                        tr(L"このPCでは、実カーソルを止めた状態でデバイスごとの入力(Raw Input)を受け取れませんでした。\n"
                           L"安全のため通常のマウスに戻しました。「メンテナンス」の「診断情報を保存」で作ったファイルを添えて"
                           L"報告してください。\n「全体設定」で有効にし直すと再試行します。"),
                        L"MultiMouse", MB_ICONWARNING);
            break;
        case NotifyCode::MacroBlocked:
            tray_.balloon(tr(L"自動操作を止めた場所"),
                          tr(L"安全のため、オートクリックとマクロは管理者として実行中のウィンドウ（タスクマネージャーなど）"
                             L"には操作を送りません。"));
            break;
        case NotifyCode::MacroNoPointer:
            tray_.balloon(tr(L"自動操作"), tr(L"そのマウスが接続されていないか、まだ一度も動かしていません。"
                                              L"マウスを少し動かしてから、もう一度試してください。"));
            break;
        case NotifyCode::AnnotationOn:
            tray_.balloon(tr(L"書き込みモード"),
                          tr(L"左ボタンで描く、右ボタンで消す、中ボタンで全部消す。Esc キーかホットキーで終了します。"));
            break;
    }
}

// ====================================================================== drawing

LRESULT MainWindow::onCtlColor(HDC dc, HWND ctrl) {
    auto it = swatches_.find(ctrl);
    if (it != swatches_.end()) {
        COLORREF c = toColorRef(it->second());
        auto& brush = brushes_[c];
        if (!brush) brush = CreateSolidBrush(c);
        SetBkColor(dc, c);
        return reinterpret_cast<LRESULT>(brush);
    }
    const theme::Palette& c = theme::colors();
    if (rules_.count(ctrl)) return reinterpret_cast<LRESULT>(theme::brush(c.rule));
    wchar_t cls[16] = {};
    GetClassNameW(ctrl, cls, 16);
    const bool edit = lstrcmpiW(cls, WC_EDITW) == 0;  // read-only or disabled edit box
    const COLORREF bg = edit ? c.surface : c.bg;
    COLORREF text = c.text;
    if (headers_.count(ctrl)) text = c.header;       // section heading
    else if (notes_.count(ctrl)) text = c.note;      // explanation
    if (!IsWindowEnabled(ctrl)) text = c.disabled;
    SetTextColor(dc, text);
    SetBkColor(dc, bg);
    SetBkMode(dc, edit ? OPAQUE : TRANSPARENT);
    return reinterpret_cast<LRESULT>(theme::brush(bg));
}

LRESULT MainWindow::onListCustomDraw(LPARAM lp) {
    auto* cd = reinterpret_cast<NMLVCUSTOMDRAW*>(lp);
    auto rowOf = [&]() -> const Row* {
        size_t i = static_cast<size_t>(cd->nmcd.lItemlParam);
        return i < rows_.size() ? &rows_[i] : nullptr;
    };
    switch (cd->nmcd.dwDrawStage) {
        case CDDS_PREPAINT:
            return CDRF_NOTIFYITEMDRAW;
        case CDDS_ITEMPREPAINT: {
            const Row* r = rowOf();
            if (r && r->global) {
                SelectObject(cd->nmcd.hdc, layout_.boldFont());
                return CDRF_NEWFONT;
            }
            SelectObject(cd->nmcd.hdc, layout_.font());
            return CDRF_NEWFONT | CDRF_NOTIFYSUBITEMDRAW;
        }
        case CDDS_ITEMPREPAINT | CDDS_SUBITEM: {
            const Row* r = rowOf();
            const theme::Palette& pal = theme::colors();
            COLORREF c = pal.text;
            if (r && (r->unused || !r->connected)) {
                c = pal.faint;  // not connected / no pointer of its own
            } else if (r && cd->iSubItem == 2 && r->activePointers > 0) {
                c = pal.good;  // "in use"
            }
            cd->clrText = c;
            return CDRF_NEWFONT;
        }
    }
    return CDRF_DODEFAULT;
}

// ====================================================================== window proc

LRESULT CALLBACK MainWindow::wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    MainWindow* self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        self = static_cast<MainWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    }
    if (self) return self->handle(msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT MainWindow::handle(UINT msg, WPARAM wp, LPARAM lp) {
    if (taskbarCreated_ && msg == taskbarCreated_) {
        tray_.recreate();
        tray_.setState(snapshot_.global.enabled, engine_.active());
        return 0;
    }
    switch (msg) {
        case WM_COMMAND: {
            HWND ctrl = reinterpret_cast<HWND>(lp);
            UINT code = HIWORD(wp);
            if (!ctrl) {
                onTrayCommand(LOWORD(wp));
                return 0;
            }
            if (ctrl == filter_) {
                if (code == EN_CHANGE) refreshList();
                return 0;
            }
            if (ctrl && ctrl == macroList_) {
                if (code == LBN_SELCHANGE) onMacroPicked();
                return 0;
            }
            if (ctrl && ctrl == profileList_) {
                if (code == LBN_SELCHANGE) setText(profileName_, widen(selectedProfile()));
                else if (code == LBN_DBLCLK) profileSwitch(selectedProfile());
                return 0;
            }
            if (code == BN_CLICKED) {
                auto it = actions_.find(ctrl);
                if (it != actions_.end()) {
                    it->second();
                    return 0;
                }
            }
            if (code == EN_CHANGE || code == BN_CLICKED || code == CBN_SELCHANGE) onControl(ctrl);
            return 0;
        }
        case WM_HSCROLL:
            if (lp) onControl(reinterpret_cast<HWND>(lp));
            return 0;
        case WM_NOTIFY: {
            auto* nm = reinterpret_cast<NMHDR*>(lp);
            if (LRESULT r = 0; theme::customDrawButton(nm, r)) return r;  // check boxes in the dark theme
            if (nm->hwndFrom == list_ && nm->code == NM_CUSTOMDRAW) return onListCustomDraw(lp);
            if (nm->hwndFrom == list_ && nm->code == LVN_ITEMCHANGED) {
                auto* lv = reinterpret_cast<NMLISTVIEW*>(lp);
                if (!loading_ && (lv->uChanged & LVIF_STATE) && (lv->uNewState & LVIS_SELECTED) &&
                    !(lv->uOldState & LVIS_SELECTED)) {
                    onSelectionChanged();
                }
            } else if (nm->hwndFrom == tab_ && nm->code == TCN_SELCHANGE) {
                showPageFor(currentRow());
                if (TabCtrl_GetCurSel(tab_) == PageTarget && targetRows_.empty()) refreshTargetList();
                if (TabCtrl_GetCurSel(tab_) == PageAssist) fillKeyboardCombo();
            } else if (nm->hwndFrom == globalTab_ && nm->code == TCN_SELCHANGE) {
                showPageFor(currentRow());
                if (TabCtrl_GetCurSel(globalTab_) == GPageMaintenance) {
                    updateSecureStatus();
                    updateMaintenanceStatus();
                }
            } else if (nm->hwndFrom == gestureList_ && nm->code == LVN_ITEMCHANGED) {
                auto* lv = reinterpret_cast<NMLISTVIEW*>(lp);
                if (!loading_ && (lv->uChanged & LVIF_STATE) && (lv->uNewState & LVIS_SELECTED) &&
                    !(lv->uOldState & LVIS_SELECTED)) {
                    selectedGesture_ = lv->iItem;
                    loadGestureAction();
                }
            } else if (nm->hwndFrom == featureList_ && nm->code == LVN_ITEMCHANGED) {
                auto* lv = reinterpret_cast<NMLISTVIEW*>(lp);
                if (lv->uChanged & LVIF_STATE) {
                    if ((lv->uNewState ^ lv->uOldState) & LVIS_STATEIMAGEMASK) onFeatureToggled(lv->iItem);
                    if ((lv->uNewState & LVIS_SELECTED) && !(lv->uOldState & LVIS_SELECTED)) showFeatureDescription(lv->iItem);
                }
            } else if (nm->hwndFrom == ruleList_ && nm->code == LVN_ITEMCHANGED) {
                auto* lv = reinterpret_cast<NMLISTVIEW*>(lp);
                if ((lv->uChanged & LVIF_STATE) && (lv->uNewState & LVIS_SELECTED) && !(lv->uOldState & LVIS_SELECTED)) {
                    onRulePicked(lv->iItem);
                }
            } else if (nm->hwndFrom == targetList_ && nm->code == LVN_ITEMCHANGED) {
                auto* lv = reinterpret_cast<NMLISTVIEW*>(lp);
                if (!loading_ && (lv->uChanged & LVIF_STATE) && (lv->uNewState & LVIS_SELECTED) &&
                    !(lv->uOldState & LVIS_SELECTED)) {
                    onTargetPicked(lv->iItem);
                }
            } else if (nm->hwndFrom == roleList_ && nm->code == LVN_ITEMCHANGED) {
                auto* lv = reinterpret_cast<NMLISTVIEW*>(lp);
                if ((lv->uChanged & LVIF_STATE) && (lv->uNewState & LVIS_SELECTED) && !(lv->uOldState & LVIS_SELECTED)) {
                    selectedRole_ = static_cast<int>(lv->lParam);
                    loadRoleHotspot();
                }
            } else if (nm->hwndFrom == roleList_ && nm->code == NM_DBLCLK) {
                browseRoleImage();
            } else if (nm->hwndFrom == monitorList_ && nm->code == LVN_ITEMCHANGED) {
                auto* lv = reinterpret_cast<NMLISTVIEW*>(lp);
                if ((lv->uChanged & LVIF_STATE) && ((lv->uNewState ^ lv->uOldState) & LVIS_STATEIMAGEMASK)) {
                    onControl(monitorList_);
                }
            }
            return 0;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
            return onCtlColor(reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp));
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX: {
            const theme::Palette& c = theme::colors();
            HDC dc = reinterpret_cast<HDC>(wp);
            SetTextColor(dc, c.text);
            SetBkColor(dc, c.surface);
            return reinterpret_cast<LRESULT>(theme::brush(c.surface));
        }
        case WM_ERASEBKGND: {
            RECT rc;
            GetClientRect(hwnd_, &rc);
            FillRect(reinterpret_cast<HDC>(wp), &rc, theme::brush(theme::colors().bg));
            return 1;
        }
        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
            RECT rc{0, 0, layout_.px(kMinClientW), layout_.px(kMinClientH)};
            AdjustWindowRectExForDpi(&rc, kWindowStyle, FALSE, WS_EX_CONTROLPARENT, layout_.dpi());
            mmi->ptMinTrackSize = {rc.right - rc.left, rc.bottom - rc.top};
            return 0;
        }
        case WM_SETTINGCHANGE:
            // Windows' light / dark app mode changed.
            if (lp && wcscmp(reinterpret_cast<const wchar_t*>(lp), L"ImmersiveColorSet") == 0 &&
                snapshot_.global.uiTheme == "system") {
                applyLook(false);
            }
            break;
        case WM_SYSCOLORCHANGE:
        case WM_THEMECHANGED:
            applyLook(false);  // high contrast on / off
            break;
        case WM_MM_TRAY:
            switch (LOWORD(lp)) {
                case WM_CONTEXTMENU:
                case WM_RBUTTONUP:
                    showTrayMenu();
                    break;
                case NIN_SELECT:
                case NIN_KEYSELECT:
                case WM_LBUTTONDBLCLK:
                    showWindow();
                    break;
                case NIN_BALLOONUSERCLICK:
                    if (tray_.lastBalloonTag() == Tray::kBalloonUpdate) checkForUpdates(true);
                    break;
            }
            return 0;
        case WM_MM_DEVICES_CHANGED:
            refreshList();
            updateStatusText();
            return 0;
        case WM_MM_CONFIG_CHANGED: {
            AppConfig fresh = store_.snapshot();
            bool featuresChanged = fresh.global.disabledFeatures != snapshot_.global.disabledFeatures;
            const Row* row = currentRow();
            bool reload = false;
            if (row && !row->global) {
                auto a = fresh.pointers.find(row->key);
                auto b = snapshot_.pointers.find(row->key);
                if ((a == fresh.pointers.end()) != (b == snapshot_.pointers.end())) reload = true;
            }
            refreshList();
            if (reload) loadCurrent();
            fillTagCombo();
            if (featuresChanged) applyFeatureVisibility();
            refreshHotkeysIfChanged();
            return 0;
        }
        case WM_MM_NOTIFY:
            onNotify(static_cast<NotifyCode>(wp));
            return 0;
        case WM_MM_POINTER_INFO:
            updateTargetStatus();
            return 0;
        case WM_MM_TABS_LISTED:
            onTargetListed(reinterpret_cast<TargetListing*>(lp));
            return 0;
        case WM_MM_ENGINE_STATE:
            tray_.setState(snapshot_.global.enabled, !safeMode_ && wp != 0);
            updateStatusText();
            return 0;
        case WM_MM_FEATURE_STATE:
            featureState_ = engine_.featureState();
            return 0;
        case WM_MM_UPDATE_RESULT:
            onUpdateResult(reinterpret_cast<UpdateResult*>(lp));
            return 0;
        case WM_MM_SHOW_SETTINGS:
            showWindow();
            return 0;
        case WM_MM_MACRO_STATE:
            updateMacroButtons();
            return 0;
        case WM_MM_MACRO_RECORDED:
            onMacroRecorded(reinterpret_cast<MacroRecording*>(lp));
            return 0;
        case WM_MM_EXIT_FOR_UNINSTALL:
            if (onExit) onExit();
            return 0;
        case WM_HOTKEY:
            switch (static_cast<int>(wp)) {
                case kHotkeyToggle: toggleEnabled(); break;
                case kHotkeyHighlight: engine_.highlight({}); break;
                case kHotkeyIdentify: engine_.identify(); break;
                case kHotkeyMenu: showTrayMenu(); break;
                case kHotkeyGather: engine_.gather(""); break;
                case kHotkeyAnnotate: engine_.toggleAnnotation(); break;
                case kHotkeySpotlight: engine_.toggleSpotlight(); break;
                case kHotkeyMagnifier: engine_.toggleMagnifier(); break;
                case kHotkeyLockOthers: engine_.toggleLockOthers(); break;
                case kHotkeyMacroStop: engine_.stopMacros(); break;
                default: {
                    int i = static_cast<int>(wp) - kHotkeyMacroBase;
                    if (i >= 0 && i < static_cast<int>(macroHotkeys_.size())) {
                        const MacroHotkey& h = macroHotkeys_[static_cast<size_t>(i)];
                        if (h.macro < 0) engine_.toggleAutoClick(h.pointerKey);
                        else engine_.toggleMacro(h.pointerKey, h.macro);
                    }
                    break;
                }
            }
            return 0;
        case WM_TIMER:
            if (wp == kSaveTimer) {
                KillTimer(hwnd_, kSaveTimer);
                store_.saveIfDirty();
            } else if (wp == kUpdateTimer) {
                autoCheckForUpdates();
                announceUpdate();  // one held back during a full screen program
            }
            return 0;
        case WM_DPICHANGED: {
            auto* r = reinterpret_cast<RECT*>(lp);
            const double before = layout_.px(1000);
            layout_.onDpiChanged(HIWORD(wp));
            scaleColumns(layout_, layout_.px(1000) / before);
            applyMonoFont();
            resizeSliders();
            for (HWND t : {tab_, globalTab_}) {
                TabCtrl_SetPadding(t, layout_.px(10), layout_.px(5));
                SendMessageW(t, WM_SETFONT, reinterpret_cast<WPARAM>(layout_.font()), TRUE);
            }
            SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            layoutFrame();
            return 0;
        }
        case WM_SHOWWINDOW:
            // While the settings are open every pointer can reach them (no window,
            // display or edge limit keeps a mouse away from MultiMouse).
            engine_.setSettingsOpen(wp != 0 && !IsIconic(hwnd_));
            break;
        case WM_SIZE:
            if (wp == SIZE_MINIMIZED) engine_.setSettingsOpen(false);
            else if (IsWindowVisible(hwnd_)) engine_.setSettingsOpen(true);
            if (wp != SIZE_MINIMIZED) layoutFrame();
            break;
        case WM_CLOSE:
            ShowWindow(hwnd_, SW_HIDE);
            store_.saveIfDirty();
            return 0;
        case WM_QUERYENDSESSION:
            return TRUE;
        case WM_ENDSESSION:
            if (wp && onExit) onExit();
            return 0;
        case WM_DESTROY:
            if (deviceTest_) deviceTest_->close();
            if (help_) help_->close();
            store_.removeListener(hwnd_);
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

}  // namespace mm::ui
