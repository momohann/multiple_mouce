// Construction of the settings pages and their control <-> settings bindings.
#include "platform/Win.h"

#include <commctrl.h>
#include <shellapi.h>

#include <cmath>
#include <cstdio>
#include <type_traits>

#include "platform/AppWindows.h"
#include "platform/Autostart.h"
#include "platform/Monitors.h"
#include "platform/SecureDesktop.h"
#include "ui/MainWindow.h"

namespace mm::ui {

namespace {

// Page area inside the tab control and the global page area (design units).
constexpr int kPageX = 350, kPageY = 42, kPageW = 568, kPageH = 552;
constexpr int kGlobalX = 340, kGlobalY = 10, kGlobalW = 588, kGlobalH = 592;

std::wstring fmt(const wchar_t* f, double v) {
    wchar_t buf[64];
    swprintf(buf, 64, f, v);
    return buf;
}

// ---- generic binding helpers. `get` is a generic lambda returning a reference
// into the settings struct, e.g. [](auto& s) -> auto& { return s.name; }.

template <class T, class Get>
void bindText(BindingSet<T>& set, HWND e, Get get) {
    set.items.push_back({e, [=](const T& s) { setText(e, widen(get(s))); },
                         [=](T& s) { get(s) = narrow(getText(e)); }, nullptr});
}

template <class T, class Get>
void bindInt(BindingSet<T>& set, HWND e, Get get) {
    set.items.push_back({e, [=](const T& s) { setText(e, std::to_wstring(get(s))); },
                         [=](T& s) { get(s) = _wtoi(getText(e).c_str()); }, nullptr});
}

template <class T, class Get>
void bindCheck(BindingSet<T>& set, HWND c, Get get) {
    set.items.push_back({c, [=](const T& s) { setCheck(c, get(s) ? BST_CHECKED : BST_UNCHECKED); },
                         [=](T& s) { get(s) = getCheck(c) == BST_CHECKED; }, nullptr});
}

// Three-state check box: indeterminate = "use the Windows setting".
// The same option can appear on two pages, so refresh keeps every copy in sync.
template <class T, class Get>
void bindTri(BindingSet<T>& set, HWND c, Get get) {
    auto load = [=](const T& s) {
        const auto& v = get(s);
        setCheck(c, !v ? BST_INDETERMINATE : (*v ? BST_CHECKED : BST_UNCHECKED));
    };
    set.items.push_back({c, load,
                         [=](T& s) {
                             int st = getCheck(c);
                             if (st == BST_INDETERMINATE) get(s).reset();
                             else get(s) = st == BST_CHECKED;
                         },
                         load});
}

template <class T, class Get, class E>
void bindCombo(BindingSet<T>& set, HWND cb, Get get, std::vector<E> values) {
    set.items.push_back({cb,
                         [=](const T& s) {
                             for (size_t i = 0; i < values.size(); ++i) {
                                 if (values[i] == get(s)) comboSelect(cb, static_cast<int>(i));
                             }
                         },
                         [=](T& s) {
                             int i = comboSelected(cb);
                             if (i >= 0 && i < static_cast<int>(values.size())) get(s) = values[static_cast<size_t>(i)];
                         },
                         nullptr});
}

// Radio button that stands for one value of an enum field.
template <class T, class Get, class V>
void bindRadio(BindingSet<T>& set, HWND r, Get get, V value) {
    set.items.push_back({r, [=](const T& s) { setCheck(r, get(s) == value ? BST_CHECKED : BST_UNCHECKED); },
                         [=](T& s) {
                             if (getCheck(r) == BST_CHECKED) get(s) = value;
                         },
                         nullptr});
}

// Slider bound to a numeric field: slider position = value * scale.
template <class T, class Get>
void bindSlider(BindingSet<T>& set, HWND sl, HWND valueLabel, Get get, double scale,
                std::function<std::wstring(double)> format) {
    auto show = [=](double v) {
        if (valueLabel) setText(valueLabel, format(v));
    };
    set.items.push_back({sl,
                         [=](const T& s) {
                             double v = static_cast<double>(get(s));
                             sliderSet(sl, static_cast<int>(std::lround(v * scale)));
                             show(v);
                         },
                         [=](T& s) {
                             double v = sliderGet(sl) / scale;
                             using V = std::decay_t<decltype(get(s))>;
                             get(s) = static_cast<V>(std::is_integral_v<V> ? std::lround(v) : v);
                             show(v);
                         },
                         nullptr});
}

// "Override" check box + slider bound to std::optional<int>; when not overridden
// the slider shows the current Windows value and is disabled.
template <class T, class Get>
void bindOptSlider(BindingSet<T>& set, HWND chk, HWND sl, HWND valueLabel, Get get, std::function<int()> system,
                   std::function<std::wstring(int)> format) {
    auto load = [=](const T& s) {
        const auto& v = get(s);
        setCheck(chk, v ? BST_CHECKED : BST_UNCHECKED);
        int value = v ? *v : system();
        sliderSet(sl, value);
        setText(valueLabel, format(value) + (v ? L"" : L" (Windows)"));
        EnableWindow(sl, v.has_value());
    };
    auto store = [=](T& s) {
        if (getCheck(chk) == BST_CHECKED) get(s) = sliderGet(sl);
        else get(s).reset();
    };
    set.items.push_back({chk, load, store, nullptr});
    set.items.push_back({sl, nullptr, store, load});
}

}  // namespace

// ====================================================================== factories

HWND MainWindow::label(HWND page, const wchar_t* text, int x, int y, int w, int h) {
    return layout_.add(page, L"STATIC", text, WS_VISIBLE | SS_LEFT, 0, x, y + 3, w, h);
}

HWND MainWindow::edit(HWND page, int x, int y, int w, int h, DWORD extra) {
    return layout_.add(page, WC_EDITW, L"", WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | extra, WS_EX_CLIENTEDGE, x, y, w,
                       h, nextId_++);
}

HWND MainWindow::check(HWND page, const wchar_t* text, int x, int y, int w, bool tri) {
    return layout_.add(page, WC_BUTTONW, text, WS_VISIBLE | WS_TABSTOP | (tri ? BS_AUTO3STATE : BS_AUTOCHECKBOX), 0,
                       x, y, w, 24, nextId_++);
}

HWND MainWindow::radio(HWND page, const wchar_t* text, int x, int y, int w, bool group) {
    return layout_.add(page, WC_BUTTONW, text, WS_VISIBLE | WS_TABSTOP | BS_AUTORADIOBUTTON | (group ? WS_GROUP : 0),
                       0, x, y, w, 24, nextId_++);
}

HWND MainWindow::combo(HWND page, int x, int y, int w, std::initializer_list<const wchar_t*> items) {
    HWND c = layout_.add(page, WC_COMBOBOXW, L"", WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 0, x, y, w,
                         240, nextId_++);
    for (const wchar_t* i : items) comboAdd(c, i);
    return c;
}

HWND MainWindow::slider(HWND page, int x, int y, int w, int minV, int maxV) {
    HWND s = layout_.add(page, TRACKBAR_CLASSW, L"", WS_VISIBLE | WS_TABSTOP | TBS_HORZ | TBS_NOTICKS, 0, x, y, w, 26,
                         nextId_++);
    sliderSetup(s, minV, maxV);
    return s;
}

HWND MainWindow::button(HWND page, const wchar_t* text, int x, int y, int w, int h) {
    return layout_.add(page, WC_BUTTONW, text, WS_VISIBLE | WS_TABSTOP, 0, x, y, w, h, nextId_++);
}

HWND MainWindow::swatch(HWND page, int x, int y, std::function<Color()> color) {
    HWND s = layout_.add(page, L"STATIC", L"", WS_VISIBLE | SS_SUNKEN, 0, x, y, 40, 24);
    swatches_[s] = std::move(color);
    return s;
}

// ====================================================================== pages

void MainWindow::buildPages() {
    for (int i = 0; i < PageCount; ++i) {
        pages_[i] = createPanel(hwnd_);
        layout_.track(pages_[i], hwnd_, kPageX, kPageY, kPageW, kPageH);
        SetWindowPos(pages_[i], HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    }
    globalPage_ = createPanel(hwnd_);
    layout_.track(globalPage_, hwnd_, kGlobalX, kGlobalY, kGlobalW, kGlobalH);

    buildGeneralPage(pages_[PageGeneral]);
    buildMovementPage(pages_[PageMovement]);
    buildTargetPage(pages_[PageTarget]);
    buildDisplayPage(pages_[PageDisplay]);
    buildAppearancePage(pages_[PageAppearance]);
    buildHighlightPage(pages_[PageHighlight]);
    buildWindowsPage(pages_[PageWindows]);
    buildGlobalPage(globalPage_);
}

void MainWindow::buildGeneralPage(HWND p) {
    auto& B = pointerBindings_;
    label(p, L"名前", 12, 12, 120);
    bindText(B, edit(p, 140, 12, 300), [](auto& s) -> auto& { return s.name; });

    label(p, L"タグ (カンマ区切り)", 12, 46, 125);
    HWND tags = edit(p, 140, 46, 300);
    B.items.push_back({tags, [=](const PointerSettings& s) { setText(tags, widen(joinTags(s.tags))); },
                       [=](PointerSettings& s) { s.tags = splitTags(narrow(getText(tags))); }, nullptr});
    label(p, L"例: 左手, プレイヤー2, 会議室", 140, 72, 300);

    label(p, L"メモ", 12, 100, 120);
    bindText(B, edit(p, 140, 100, 400, 60, ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL),
             [](auto& s) -> auto& { return s.notes; });

    bindCheck(B, check(p, L"このポインタを有効にする（オフ: このデバイスの入力を無視）", 12, 172, 540),
              [](auto& s) -> auto& { return s.enabled; });
    label(p, L"※ ゲーム・動画がカーソルを隠したときの表示は「ウィンドウ・タブ」タブで設定します。", 12, 204, 540);
    label(p, L"※ ロック画面・サインイン画面での表示は、左のリストの「全体設定」で設定します。", 12, 228, 540);

    HWND hdr = label(p, L"デバイス情報", 12, 272, 200);
    layout_.setBold(hdr);
    infoLabel_ = edit(p, 12, 296, 540, 120, ES_MULTILINE | ES_READONLY | WS_VSCROLL);
    kindNote_ = label(p, L"", 12, 424, 540, 40);

    HWND reset = button(p, L"外観・動作を初期値に戻す", 12, 476, 200);
    actions_[reset] = [this] {
        PointerSettings d = makeDefaultPointer(0, current_.kind, current_.product);
        d.name = current_.name;
        d.tags = current_.tags;
        d.notes = current_.notes;
        d.appearance.fill = current_.appearance.fill;
        current_ = d;
        commitPointer();
        loadCurrent();
    };
    HWND hl = button(p, L"このポインタをハイライト", 222, 476, 200);
    actions_[hl] = [this] { highlightSelected(); };
}

void MainWindow::buildMovementPage(HWND p) {
    auto& B = pointerBindings_;
    label(p, L"速度モード", 12, 12, 120);
    HWND mode = combo(p, 140, 12, 400,
                      {L"Windowsの設定に従う（ドライバ）", L"マウス本体のDPIに従う（オンボードメモリ）", L"カスタム"});
    bindCombo(B, mode, [](auto& s) -> auto& { return s.movement.mode; },
              std::vector<MovementMode>{MovementMode::Windows, MovementMode::Hardware, MovementMode::Custom});
    HWND explain = label(p, L"", 12, 44, 540, 54);
    B.items.push_back({nullptr, nullptr, nullptr, [=](const PointerSettings& s) {
                           const wchar_t* t = L"";
                           switch (s.movement.mode) {
                               case MovementMode::Windows:
                                   t = L"Windowsの「ポインターの速度」と「ポインターの精度を高める」で動きます。"
                                       L"値は「Windows設定」タブでポインタごとに上書きできます。";
                                   break;
                               case MovementMode::Hardware:
                                   t = L"マウスが報告した移動量をそのまま1:1で使います。速度はマウス本体（オンボードメモリ/"
                                       L"メーカー製ツール）で設定したDPIで決まります。加速はかかりません。";
                                   break;
                               case MovementMode::Custom:
                                   t = L"下の感度・加速で自由に調整します。";
                                   break;
                           }
                           setText(explain, t);
                       }});

    int y = 106;
    auto customSlider = [&](const wchar_t* name, int minV, int maxV, double scale, const wchar_t* f, auto get) {
        label(p, name, 12, y, 125);
        HWND sl = slider(p, 140, y, 320, minV, maxV);
        HWND val = label(p, L"", 468, y, 90);
        bindSlider(B, sl, val, get, scale, [f](double v) { return fmt(f, v); });
        B.items.push_back({nullptr, nullptr, nullptr, [=](const PointerSettings& s) {
                               EnableWindow(sl, s.movement.mode == MovementMode::Custom);
                           }});
        y += 34;
    };
    customSlider(L"感度", 5, 500, 100.0, L"× %.2f", [](auto& s) -> auto& { return s.movement.sensitivity; });
    customSlider(L"加速", 0, 200, 100.0, L"%.2f", [](auto& s) -> auto& { return s.movement.acceleration; });
    customSlider(L"加速開始 (カウント)", 0, 50, 1.0, L"%.0f", [](auto& s) -> auto& { return s.movement.accelOffset; });
    customSlider(L"最大倍率", 10, 100, 10.0, L"× %.1f", [](auto& s) -> auto& { return s.movement.accelCap; });
    customSlider(L"横方向の倍率", 10, 300, 100.0, L"× %.2f", [](auto& s) -> auto& { return s.movement.xScale; });
    customSlider(L"縦方向の倍率", 10, 300, 100.0, L"× %.2f", [](auto& s) -> auto& { return s.movement.yScale; });

    y += 6;
    bindCheck(B, check(p, L"左右の動きを反転する", 12, y, 260), [](auto& s) -> auto& { return s.movement.invertX; });
    bindCheck(B, check(p, L"上下の動きを反転する", 280, y, 260), [](auto& s) -> auto& { return s.movement.invertY; });
    label(p, L"※ 絶対座標デバイス（ペンタブレットのマウスモード等）には速度設定は適用されません。", 12, y + 40, 540, 36);
}

// ---------------------------------------------------------------- window / tab

void MainWindow::buildTargetPage(HWND p) {
    auto& B = pointerBindings_;
    auto mode = [](auto& s) -> auto& { return s.target.mode; };
    HWND hdr = label(p, L"このポインタが使うウィンドウ・タブ", 12, 12, 400);
    layout_.setBold(hdr);
    HWND rStd = radio(p, L"Windows標準の動作（このポインタでクリックしたウィンドウ・タブを使う）", 12, 36, 540, true);
    HWND rFix = radio(p, L"指定したウィンドウ・タブを使う", 12, 60, 540, false);
    bindRadio(B, rStd, mode, WindowTargetMode::Standard);
    bindRadio(B, rFix, mode, WindowTargetMode::Fixed);

    label(p, L"開いているウィンドウとタブ（選ぶと下の欄に入ります）", 30, 86, 400);
    HWND refresh = button(p, L"一覧を更新", 450, 84, 100);
    actions_[refresh] = [this] { refreshTargetList(); };
    targetList_ = layout_.add(p, WC_LISTVIEWW, L"",
                              WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
                              WS_EX_CLIENTEDGE, 30, 112, 520, 130, nextId_++);
    ListView_SetExtendedListViewStyle(targetList_, LVS_EX_FULLROWSELECT);
    LVCOLUMNW c{};
    c.mask = LVCF_WIDTH | LVCF_TEXT;
    c.cx = layout_.px(370);
    c.pszText = const_cast<wchar_t*>(L"ウィンドウ / タブ");
    ListView_InsertColumn(targetList_, 0, &c);
    c.cx = layout_.px(124);
    c.pszText = const_cast<wchar_t*>(L"アプリ");
    ListView_InsertColumn(targetList_, 1, &c);

    label(p, L"アプリ（実行ファイル名）", 30, 252, 158);
    HWND exe = edit(p, 190, 250, 200);
    bindText(B, exe, [](auto& s) -> auto& { return s.target.process; });
    label(p, L"ウィンドウ名に含む文字", 30, 280, 158);
    HWND title = edit(p, 190, 278, 360);
    bindText(B, title, [](auto& s) -> auto& { return s.target.titleContains; });
    label(p, L"タブ名に含む文字", 30, 308, 158);
    HWND tab = edit(p, 190, 306, 360);
    bindText(B, tab, [](auto& s) -> auto& { return s.target.tabContains; });
    label(p, L"空欄は「指定なし」。一部の文字だけでも構いません（例: 会議）。", 190, 332, 360);
    HWND confine = check(p, L"ポインタの移動をこのウィンドウの中に制限する", 30, 354, 520);
    bindCheck(B, confine, [](auto& s) -> auto& { return s.target.confine; });
    // Rule fields only matter in fixed mode.
    B.items.push_back({rStd, nullptr, nullptr, [=](const PointerSettings& s) {
                           bool fixed = s.target.mode == WindowTargetMode::Fixed;
                           for (HWND h : {exe, title, tab, confine}) EnableWindow(h, fixed);
                       }});
    targetStatus_ = label(p, L"", 30, 380, 520, 40);

    HWND hdr2 = label(p, L"ゲーム・動画がカーソルを隠したとき", 12, 428, 400);
    layout_.setBold(hdr2);
    auto rule = [](auto& s) -> auto& { return s.target.hiddenCursor; };
    bindRadio(B, radio(p, L"別のウィンドウを使っているときだけ表示する（推奨）", 12, 452, 540, true), rule,
              HiddenCursorRule::OtherWindow);
    bindRadio(B, radio(p, L"常に表示する", 12, 476, 540, false), rule, HiddenCursorRule::Always);
    bindRadio(B, radio(p, L"表示しない（Windowsのカーソルと同じ）", 12, 500, 540, false), rule, HiddenCursorRule::Never);
    label(p, L"同じウィンドウの別のタブを使っているときは、別のウィンドウとはみなしません。", 30, 526, 520);
}

void MainWindow::refreshTargetList() {
    // Windows right away; their tabs (UI Automation, may be slow) in the background.
    std::vector<app_windows::WindowInfo> wins = app_windows::enumerate();
    targetRows_.clear();
    for (const auto& w : wins) targetRows_.push_back({w.exe, w.title, std::string(), false});
    fillTargetList();
    uint64_t gen = ++targetGeneration_;
    HWND ui = hwnd_;
    worker_.post([ui, wins, gen] {
        auto* res = new TargetListing;
        res->generation = gen;
        for (const auto& w : wins) {
            res->rows.push_back({w.exe, w.title, std::string(), false});
            std::vector<app_tabs::TabInfo> tabs;
            if (!app_tabs::listTabs(w.hwnd, tabs)) continue;
            for (const auto& t : tabs) res->rows.push_back({w.exe, w.title, narrow(t.name), t.selected});
        }
        if (!PostMessageW(ui, WM_MM_TABS_LISTED, 0, reinterpret_cast<LPARAM>(res))) delete res;
    });
}

void MainWindow::onTargetListed(TargetListing* listing) {
    if (!listing) return;
    if (listing->generation == targetGeneration_) {
        targetRows_ = std::move(listing->rows);
        fillTargetList();
    }
    delete listing;
}

void MainWindow::fillTargetList() {
    bool old = loading_;
    loading_ = true;
    ListView_DeleteAllItems(targetList_);
    for (size_t i = 0; i < targetRows_.size(); ++i) {
        const TargetRow& r = targetRows_[i];
        std::wstring text = r.tab.empty() ? widen(r.title)
                                          : L"　　└ タブ: " + widen(r.tab) + (r.selectedTab ? L"（表示中）" : L"");
        std::wstring app = widen(r.exe);
        LVITEMW it{};
        it.mask = LVIF_TEXT;
        it.iItem = static_cast<int>(i);
        it.pszText = text.data();
        ListView_InsertItem(targetList_, &it);
        ListView_SetItemText(targetList_, static_cast<int>(i), 1, app.data());
    }
    loading_ = old;
}

void MainWindow::onTargetPicked(int index) {
    if (index < 0 || index >= static_cast<int>(targetRows_.size())) return;
    const Row* row = currentRow();
    if (!row || row->global || !row->editable) return;
    const TargetRow& r = targetRows_[static_cast<size_t>(index)];
    current_.target.mode = WindowTargetMode::Fixed;
    current_.target.process = r.exe;
    // A tab is found through its name; the window title changes with the active tab.
    current_.target.titleContains = r.tab.empty() ? r.title : std::string();
    current_.target.tabContains = r.tab;
    commitPointer();
    bool old = loading_;
    loading_ = true;
    for (auto& b : pointerBindings_.items) {
        if (b.load) b.load(current_);
    }
    loading_ = old;
    refreshControls();
}

void MainWindow::updateTargetStatus() {
    if (!targetStatus_) return;
    const Row* row = currentRow();
    if (!row || row->global) return;
    std::wstring text;
    bool known = false;
    for (const auto& info : engine_.pointerInfos()) {
        if (info.key != row->key) continue;
        known = true;
        if (current_.target.mode == WindowTargetMode::Fixed && !info.windowFound) {
            text = L"指定したウィンドウが見つかりません（開くと自動的に使われます）。";
        } else if (info.usingWindow.empty()) {
            text = current_.target.mode == WindowTargetMode::Fixed
                       ? L"ウィンドウを探しています…"
                       : L"使用中のウィンドウ: なし（このポインタでウィンドウをクリックすると決まります）";
        } else {
            text = L"使用中のウィンドウ: " + widen(info.usingWindow);
        }
        if (info.hiddenByApp) text += L"\r\n（ゲーム・動画がカーソルを隠しているため、いまは表示していません）";
    }
    if (!known) text = L"このポインタはまだ使われていません。";
    setText(targetStatus_, text);
}

void MainWindow::refreshMonitorList() {
    // Rebuilt on every load so ids of disconnected monitors are preserved.
    std::vector<MonitorInfo> mons = enumerateMonitors();
    std::vector<std::string> ids;
    std::vector<std::wstring> names;
    for (const auto& m : mons) {
        ids.push_back(m.id);
        names.push_back(describeMonitor(m));
    }
    auto addMissing = [&](const std::string& id) {
        if (id.empty() || std::find(ids.begin(), ids.end(), id) != ids.end()) return;
        ids.push_back(id);
        names.push_back(L"(未接続) " + widen(id));
    };
    for (const auto& id : current_.display.monitors) addMissing(id);
    addMissing(current_.display.absoluteMonitor);
    monitorIds_ = ids;

    bool old = loading_;
    loading_ = true;
    ListView_DeleteAllItems(monitorList_);
    for (size_t i = 0; i < names.size(); ++i) {
        LVITEMW it{};
        it.mask = LVIF_TEXT;
        it.iItem = static_cast<int>(i);
        it.pszText = names[i].data();
        ListView_InsertItem(monitorList_, &it);
        bool on = std::find(current_.display.monitors.begin(), current_.display.monitors.end(), ids[i]) !=
                  current_.display.monitors.end();
        ListView_SetCheckState(monitorList_, static_cast<int>(i), on);
    }
    SendMessageW(absMonitorCombo_, CB_RESETCONTENT, 0, 0);
    comboAdd(absMonitorCombo_, L"Windowsの設定に従う");
    int sel = 0;
    for (size_t i = 0; i < names.size(); ++i) {
        comboAdd(absMonitorCombo_, names[i].c_str());
        if (ids[i] == current_.display.absoluteMonitor) sel = static_cast<int>(i) + 1;
    }
    comboSelect(absMonitorCombo_, sel);
    loading_ = old;
}

void MainWindow::buildDisplayPage(HWND p) {
    auto& B = pointerBindings_;
    HWND hdr = label(p, L"このポインタが使うディスプレイ", 12, 12, 400);
    layout_.setBold(hdr);
    HWND all = radio(p, L"すべてのディスプレイを移動できる（Windows標準の動作）", 12, 38, 540, true);
    HWND some = radio(p, L"チェックしたディスプレイの中だけを移動する", 12, 64, 540, false);
    monitorList_ = layout_.add(p, WC_LISTVIEWW, L"",
                               WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_NOCOLUMNHEADER | LVS_SINGLESEL,
                               WS_EX_CLIENTEDGE, 30, 92, 520, 150, nextId_++);
    ListView_SetExtendedListViewStyle(monitorList_, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT);
    LVCOLUMNW c{};
    c.mask = LVCF_WIDTH;
    c.cx = layout_.px(490);
    ListView_InsertColumn(monitorList_, 0, &c);

    auto collectChecked = [this](PointerSettings& s) {
        s.display.monitors.clear();
        for (size_t i = 0; i < monitorIds_.size(); ++i) {
            if (ListView_GetCheckState(monitorList_, static_cast<int>(i))) s.display.monitors.push_back(monitorIds_[i]);
        }
    };
    B.items.push_back({all,
                       [=, this](const PointerSettings& s) {
                           refreshMonitorList();
                           setCheck(all, s.display.monitors.empty() ? BST_CHECKED : BST_UNCHECKED);
                           setCheck(some, s.display.monitors.empty() ? BST_UNCHECKED : BST_CHECKED);
                       },
                       [=, this](PointerSettings& s) {
                           if (getCheck(all) == BST_CHECKED) {
                               s.display.monitors.clear();
                               refreshMonitorList();
                           }
                       },
                       nullptr});
    B.items.push_back({some, nullptr,
                       [=, this](PointerSettings& s) {
                           if (getCheck(some) != BST_CHECKED) return;
                           collectChecked(s);
                           if (s.display.monitors.empty()) {
                               // Nothing ticked yet: start with the primary monitor.
                               for (const auto& m : enumerateMonitors()) {
                                   if (m.primary) s.display.monitors.push_back(m.id);
                               }
                               refreshMonitorList();
                           }
                       },
                       nullptr});
    B.items.push_back({monitorList_, nullptr,
                       [=, this](PointerSettings& s) {
                           collectChecked(s);
                           setCheck(all, s.display.monitors.empty() ? BST_CHECKED : BST_UNCHECKED);
                           setCheck(some, s.display.monitors.empty() ? BST_UNCHECKED : BST_CHECKED);
                       },
                       nullptr});

    HWND hdr2 = label(p, L"絶対座標デバイスの割り当て先", 12, 258, 400);
    layout_.setBold(hdr2);
    label(p, L"液晶タブレット・ペン・タッチパネル・マウスモードのタブレットの入力範囲を割り当てるディスプレイ", 12, 282, 540);
    absMonitorCombo_ = combo(p, 12, 306, 420, {});
    B.items.push_back({absMonitorCombo_, nullptr,
                       [=, this](PointerSettings& s) {
                           int i = comboSelected(absMonitorCombo_);
                           s.display.absoluteMonitor =
                               i <= 0 || i > static_cast<int>(monitorIds_.size()) ? std::string()
                                                                                  : monitorIds_[static_cast<size_t>(i - 1)];
                       },
                       nullptr});
    HWND refresh = button(p, L"一覧を更新", 440, 305, 110);
    actions_[refresh] = [this] { loadCurrent(); };
    label(p, L"※ 「Windowsの設定に従う」は、コントロールパネルの「タブレットPC設定」で行った割り当てを使います。", 12, 342,
          540, 36);
}

namespace {
// Names as in Windows' mouse pointer settings (Mouse properties > Pointers).
const wchar_t* roleLabel(CursorRole r) {
    switch (r) {
        case CursorRole::Normal: return L"通常の選択";
        case CursorRole::Help: return L"ヘルプの選択";
        case CursorRole::Working: return L"バックグラウンドで作業中";
        case CursorRole::Busy: return L"待ち状態";
        case CursorRole::Precision: return L"領域選択";
        case CursorRole::Text: return L"テキスト選択";
        case CursorRole::Handwriting: return L"手書き";
        case CursorRole::Unavailable: return L"利用不可";
        case CursorRole::SizeNS: return L"上下に拡大/縮小";
        case CursorRole::SizeWE: return L"左右に拡大/縮小";
        case CursorRole::SizeNWSE: return L"斜めに拡大/縮小 1";
        case CursorRole::SizeNESW: return L"斜めに拡大/縮小 2";
        case CursorRole::Move: return L"移動";
        case CursorRole::Alternate: return L"代替選択";
        case CursorRole::Link: return L"リンクの選択";
        case CursorRole::Location: return L"場所の選択";
        case CursorRole::Person: return L"人の選択";
        case CursorRole::Drag: return L"ドラッグ中";
        default: return L"";
    }
}

std::wstring fileName(const std::string& path) {
    std::wstring w = widen(path);
    size_t slash = w.find_last_of(L"\\/");
    return slash == std::wstring::npos ? w : w.substr(slash + 1);
}
}  // namespace

void MainWindow::fillRoleList() {
    if (!roleList_) return;
    for (int i = 0; i < kCursorRoleCount; ++i) {
        const CursorImage& img = current_.appearance.images[i];
        std::wstring file = img.empty() ? std::wstring(i == static_cast<int>(CursorRole::Drag) ? L"（通常の選択と同じ）"
                                                                                              : L"（標準）")
                                        : fileName(img.path);
        ListView_SetItemText(roleList_, i, 1, file.data());
    }
}

void MainWindow::loadRoleHotspot() {
    if (selectedRole_ < 0 || selectedRole_ >= kCursorRoleCount) return;
    bool old = loading_;
    loading_ = true;
    const CursorImage& img = current_.appearance.images[selectedRole_];
    setText(roleHotX_, std::to_wstring(img.hotspotX));
    setText(roleHotY_, std::to_wstring(img.hotspotY));
    loading_ = old;
}

void MainWindow::buildAppearancePage(HWND p) {
    auto& B = pointerBindings_;
    label(p, L"形状", 12, 12, 120);
    bindCombo(B, combo(p, 140, 12, 220, {L"Windows のポインター", L"矢印", L"円", L"十字", L"点"}),
              [](auto& s) -> auto& { return s.appearance.shape; },
              std::vector<CursorShape>{CursorShape::Windows, CursorShape::Arrow, CursorShape::Circle,
                                       CursorShape::Crosshair, CursorShape::Dot});

    label(p, L"塗りの色", 12, 46, 120);
    swatch(p, 140, 46, [this] { return current_.appearance.fill; });
    HWND fillBtn = button(p, L"変更...", 188, 45, 80);
    actions_[fillBtn] = [this] {
        chooseColor(current_.appearance.fill);
        commitPointer();
        refreshControls();
    };
    label(p, L"縁取りの色", 290, 46, 90);
    swatch(p, 380, 46, [this] { return current_.appearance.outline; });
    HWND outBtn = button(p, L"変更...", 428, 45, 80);
    actions_[outBtn] = [this] {
        chooseColor(current_.appearance.outline);
        commitPointer();
        refreshControls();
    };

    label(p, L"サイズ", 12, 80, 120);
    HWND size = slider(p, 140, 80, 320, 25, 400);
    bindSlider(B, size, label(p, L"", 468, 80, 90), [](auto& s) -> auto& { return s.appearance.size; }, 100.0,
               [](double v) { return fmt(L"%.0f %%", v * 100); });
    label(p, L"不透明度", 12, 112, 120);
    HWND op = slider(p, 140, 112, 320, 10, 100);
    bindSlider(B, op, label(p, L"", 468, 112, 90), [](auto& s) -> auto& { return s.appearance.opacity; }, 100.0,
               [](double v) { return fmt(L"%.0f %%", v * 100); });

    bindCheck(B, check(p, L"このポインタの名前を常に表示する（ふだんは「識別」で表示）", 12, 144, 540),
              [](auto& s) -> auto& { return s.appearance.showLabel; });
    bindCheck(B, check(p, L"高DPIのディスプレイでは大きく表示する", 12, 168, 300),
              [](auto& s) -> auto& { return s.appearance.scaleWithDpi; });

    HWND hdr = label(p, L"状態ごとの画像", 12, 200, 200);
    layout_.setBold(hdr);
    roleList_ = layout_.add(p, WC_LISTVIEWW, L"",
                            WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER,
                            WS_EX_CLIENTEDGE, 12, 224, 540, 196, nextId_++);
    ListView_SetExtendedListViewStyle(roleList_, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    {
        LVCOLUMNW c{};
        c.mask = LVCF_TEXT | LVCF_WIDTH;
        c.pszText = const_cast<wchar_t*>(L"状態");
        c.cx = layout_.px(190);
        ListView_InsertColumn(roleList_, 0, &c);
        c.pszText = const_cast<wchar_t*>(L"画像");
        c.cx = layout_.px(320);
        ListView_InsertColumn(roleList_, 1, &c);
        for (int i = 0; i < kCursorRoleCount; ++i) {
            LVITEMW it{};
            it.mask = LVIF_TEXT | LVIF_PARAM;
            it.iItem = i;
            it.pszText = const_cast<wchar_t*>(roleLabel(static_cast<CursorRole>(i)));
            it.lParam = i;
            ListView_InsertItem(roleList_, &it);
        }
        ListView_SetItemState(roleList_, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    }
    B.items.push_back({roleList_, [this](const PointerSettings&) {
                           fillRoleList();
                           loadRoleHotspot();
                       },
                       nullptr, nullptr});

    HWND browse = button(p, L"画像を選択...", 12, 428, 110);
    actions_[browse] = [this] { browseRoleImage(); };
    HWND clear = button(p, L"標準に戻す", 128, 428, 96);
    actions_[clear] = [this] {
        if (selectedRole_ < 0 || selectedRole_ >= kCursorRoleCount) return;
        current_.appearance.images[selectedRole_] = CursorImage{};
        commitPointer();
        loadCurrent();
    };
    HWND clearAll = button(p, L"すべて標準に戻す", 230, 428, 130);
    actions_[clearAll] = [this] {
        for (auto& img : current_.appearance.images) img = CursorImage{};
        commitPointer();
        loadCurrent();
    };
    label(p, L"ホットスポット X", 370, 430, 100);
    roleHotX_ = edit(p, 470, 428, 36, 24, ES_NUMBER);
    label(p, L"Y", 510, 430, 12);
    roleHotY_ = edit(p, 522, 428, 30, 24, ES_NUMBER);
    B.items.push_back({roleHotX_, nullptr,
                       [this](PointerSettings& s) {
                           if (selectedRole_ >= 0 && selectedRole_ < kCursorRoleCount) {
                               s.appearance.images[selectedRole_].hotspotX = _wtoi(getText(roleHotX_).c_str());
                           }
                       },
                       nullptr});
    B.items.push_back({roleHotY_, nullptr,
                       [this](PointerSettings& s) {
                           if (selectedRole_ >= 0 && selectedRole_ < kCursorRoleCount) {
                               s.appearance.images[selectedRole_].hotspotY = _wtoi(getText(roleHotY_).c_str());
                           }
                       },
                       nullptr});
    label(p, L"画像を選んでいない状態は、上の「形状」で表示します（「Windows のポインター」なら Windows の標準の画像を"
             L"このポインタの色で表示）。対応形式: .cur / .ani(1コマ目) / .ico / .png / .bmp / .gif。.cur/.ani はファイル内の"
             L"ホットスポットを使い、PNG 等はクリック位置を画像の左上からのピクセルで指定します。",
          12, 460, 540, 72);
}

void MainWindow::buildHighlightPage(HWND p) {
    auto& B = pointerBindings_;
    label(p, L"スタイル", 12, 12, 120);
    bindCombo(B, combo(p, 140, 12, 200, {L"リング", L"ハロー（塗りつぶし）"}),
              [](auto& s) -> auto& { return s.highlight.style; },
              std::vector<HighlightStyle>{HighlightStyle::Ring, HighlightStyle::Halo});
    label(p, L"色", 12, 48, 120);
    swatch(p, 140, 48, [this] { return current_.highlight.color; });
    HWND colBtn = button(p, L"変更...", 188, 47, 80);
    actions_[colBtn] = [this] {
        chooseColor(current_.highlight.color);
        commitPointer();
        refreshControls();
    };

    int y = 84;
    auto row = [&](const wchar_t* name, int minV, int maxV, double scale, const wchar_t* f, auto get) {
        label(p, name, 12, y, 125);
        HWND sl = slider(p, 140, y, 320, minV, maxV);
        bindSlider(B, sl, label(p, L"", 468, y, 90), get, scale, [f](double v) { return fmt(f, v); });
        y += 34;
        return sl;
    };
    HWND alpha = row(L"濃さ", 20, 255, 1.0, L"%.0f", [](auto& s) -> auto& { return s.highlight.color.a; });
    (void)alpha;
    row(L"半径", 8, 150, 1.0, L"%.0f px", [](auto& s) -> auto& { return s.highlight.radius; });
    row(L"線の太さ", 1, 15, 1.0, L"%.0f px", [](auto& s) -> auto& { return s.highlight.thickness; });
    row(L"アニメーション時間", 2, 30, 0.01, L"%.0f ms", [](auto& s) -> auto& { return s.highlight.durationMs; });

    HWND hdr = label(p, L"ハイライトするタイミング", 12, y + 6, 300);
    layout_.setBold(hdr);
    y += 32;
    bindCheck(B, check(p, L"常にハイライトする", 12, y, 400), [](auto& s) -> auto& { return s.highlight.always; });
    y += 28;
    bindCheck(B, check(p, L"クリックしたときに波紋を表示する", 12, y, 400), [](auto& s) -> auto& { return s.highlight.onClick; });
    y += 28;
    HWND idleChk = check(p, L"しばらく止まっていた後に動かしたら点滅する", 12, y, 400);
    bindCheck(B, idleChk, [](auto& s) -> auto& { return s.highlight.onMoveAfterIdle; });
    y += 30;
    label(p, L"停止とみなす時間", 30, y, 110);
    HWND idle = slider(p, 140, y, 320, 1, 60);
    bindSlider(B, idle, label(p, L"", 468, y, 90), [](auto& s) -> auto& { return s.highlight.idleMs; }, 0.001,
               [](double v) { return fmt(L"%.0f 秒", v / 1000.0); });
    B.items.push_back({nullptr, nullptr, nullptr, [=](const PointerSettings& s) {
                           EnableWindow(idle, s.highlight.onMoveAfterIdle);
                       }});
    y += 34;
    bindTri(B, check(p, L"Ctrlキーを押して離すと位置を表示する（■ = Windowsの設定に従う）", 12, y, 540, true),
            [](auto& s) -> auto& { return s.windows.showLocationOnCtrl; });
    y += 36;
    HWND now = button(p, L"今すぐハイライト", 12, y, 160);
    actions_[now] = [this] { highlightSelected(); };
    label(p, L"左のリストの「タグでハイライト」で、同じタグのポインタをまとめて強調できます。", 180, y + 2, 380, 36);
}

void MainWindow::buildWindowsPage(HWND p) {
    auto& B = pointerBindings_;
    auto sys = [this] { return engine_.systemMouseValues(); };
    HWND hdr = label(p, L"このポインタだけに適用する Windows のマウス設定", 12, 8, 540);
    layout_.setBold(hdr);
    label(p, L"チェックボックスの ■ (中間状態) と「上書き」なしは、Windowsの現在の設定を使います。", 12, 30, 540);

    int y = 60;
    auto tri = [&](const wchar_t* text, auto get) {
        bindTri(B, check(p, text, 12, y, 540, true), get);
        y += 30;
    };
    auto opt = [&](const wchar_t* name, int minV, int maxV, std::function<int()> system,
                   std::function<std::wstring(int)> format, auto get) {
        label(p, name, 12, y, 170);
        HWND chk = check(p, L"上書き", 186, y, 70);
        HWND sl = slider(p, 258, y, 210, minV, maxV);
        HWND val = label(p, L"", 474, y, 90);
        bindOptSlider(B, chk, sl, val, get, system, format);
        y += 32;
    };
    auto ms = [](int v) { return std::to_wstring(v) + L" ms"; };

    tri(L"主と副のボタンを切り替える", [](auto& s) -> auto& { return s.windows.swapButtons; });
    opt(L"ダブルクリックの速度", 200, 900, [sys] { return sys().doubleClickTime; }, ms,
        [](auto& s) -> auto& { return s.windows.doubleClickTime; });
    tri(L"クリックロックを使う（ボタンを押し続けると押しっぱなしになる）", [](auto& s) -> auto& { return s.windows.clickLock; });
    opt(L"クリックロックまでの時間", 200, 2200, [sys] { return sys().clickLockTime; }, ms,
        [](auto& s) -> auto& { return s.windows.clickLockTime; });
    opt(L"ポインターの速度", 1, 20, [sys] { return sys().pointerSpeed; }, [](int v) { return std::to_wstring(v) + L" / 20"; },
        [](auto& s) -> auto& { return s.windows.pointerSpeed; });
    tri(L"ポインターの精度を高める（加速）", [](auto& s) -> auto& { return s.windows.enhancePrecision; });

    // Vertical wheel: override + lines + "one screen at a time".
    label(p, L"ホイールのスクロール行数", 12, y, 170);
    HWND wChk = check(p, L"上書き", 186, y, 70);
    HWND wSl = slider(p, 258, y, 150, 1, 30);
    HWND wVal = label(p, L"", 412, y, 50);
    HWND wPage = check(p, L"1画面ずつ", 466, y, 96);
    auto wLoad = [=](const PointerSettings& s) {
        const auto& v = s.windows.wheelScrollLines;
        int sysLines = sys().wheelScrollLines;
        int value = v ? *v : sysLines;
        setCheck(wChk, v ? BST_CHECKED : BST_UNCHECKED);
        setCheck(wPage, value < 0 ? BST_CHECKED : BST_UNCHECKED);
        sliderSet(wSl, value < 0 ? 3 : value);
        setText(wVal, value < 0 ? L"画面" : std::to_wstring(value) + L" 行");
        EnableWindow(wSl, v.has_value() && value >= 0);
        EnableWindow(wPage, v.has_value());
    };
    auto wStore = [=](PointerSettings& s) {
        if (getCheck(wChk) != BST_CHECKED) {
            s.windows.wheelScrollLines.reset();
            return;
        }
        s.windows.wheelScrollLines = getCheck(wPage) == BST_CHECKED ? -1 : sliderGet(wSl);
    };
    B.items.push_back({wChk, wLoad, wStore, nullptr});
    B.items.push_back({wSl, nullptr, wStore, wLoad});
    B.items.push_back({wPage, nullptr, wStore, wLoad});
    y += 32;

    opt(L"横スクロールの文字数", 1, 30, [sys] { return sys().wheelScrollChars; },
        [](int v) { return std::to_wstring(v) + L" 文字"; }, [](auto& s) -> auto& { return s.windows.wheelScrollChars; });
    opt(L"ポインターの軌跡", 0, 7, [sys] { return sys().trails; },
        [](int v) { return v <= 1 ? std::wstring(L"なし") : std::to_wstring(v); },
        [](auto& s) -> auto& { return s.windows.trails; });
    tri(L"文字の入力中にポインターを非表示にする", [](auto& s) -> auto& { return s.windows.hideWhileTyping; });
    tri(L"Ctrlキーを押すとポインターの位置を表示する", [](auto& s) -> auto& { return s.windows.showLocationOnCtrl; });
    label(p, L"※ 実行中は Windows 全体のクリックロック・軌跡・Ctrlでの位置表示を一時的にオフにし、ポインタごとに再現します"
             L"（終了時に元へ戻ります）。",
          12, y + 4, 540, 36);
}

void MainWindow::buildGlobalPage(HWND p) {
    auto& G = globalBindings_;
    HWND hdr = label(p, L"全体設定", 16, 12, 300);
    layout_.setBold(hdr);
    int y = 40;
    auto chk = [&](const wchar_t* text, auto get) {
        bindCheck(G, check(p, text, 16, y, 560), get);
        y += 28;
    };
    chk(L"マルチポインタを有効にする", [](auto& g) -> auto& { return g.enabled; });
    chk(L"Windowsの実カーソルを隠す（推奨）", [](auto& g) -> auto& { return g.hideSystemCursor; });
    chk(L"すべてのポインタの名前を常に表示する（オフ: 「識別」ボタン・キーで数秒表示）",
        [](auto& g) -> auto& { return g.alwaysShowNames; });

    label(p, L"同時操作", 16, y, 140);
    bindCombo(G,
              combo(p, 160, y, 410,
                    {L"ハイブリッド: 同時押しはタッチ操作として送る", L"マウスのみ: 同時押しは無視する"}),
              [](auto& g) -> auto& { return g.interaction; },
              std::vector<InteractionMode>{InteractionMode::Hybrid, InteractionMode::MouseOnly});
    y += 34;
    label(p, L"ホバーの保持時間", 16, y, 140);
    HWND hover = slider(p, 160, y, 320, 0, 100);
    bindSlider(G, hover, label(p, L"", 486, y, 90), [](auto& g) -> auto& { return g.hoverStickyMs; }, 0.1,
               [](double v) { return fmt(L"%.0f ms", v); });
    y += 28;
    label(p, L"同時に動かしたとき、直前に動かしたポインタがこの時間だけホバーを保持します。", 36, y, 540);
    y += 22;
    chk(L"別のポインタ同士の素早いクリックをダブルクリックにしない",
        [](auto& g) -> auto& { return g.crossPointerDoubleClickGuard; });
    chk(L"デバイスのない入力（タッチパッド・リモート操作・他ソフト）を専用ポインタにする",
        [](auto& g) -> auto& { return g.syntheticAsPointer; });
    chk(L"ペン・タッチの接触ごとにポインタを表示する", [](auto& g) -> auto& { return g.showDigitizerPointers; });

    HWND autostartChk = check(p, L"Windowsの起動時に開始する", 16, y, 560);
    G.items.push_back({autostartChk,
                       [=](const GlobalSettings& g) {
                           setCheck(autostartChk, g.startWithWindows || autostart::isEnabled() ? BST_CHECKED : BST_UNCHECKED);
                       },
                       [=](GlobalSettings& g) {
                           g.startWithWindows = getCheck(autostartChk) == BST_CHECKED;
                           autostart::setEnabled(g.startWithWindows);
                       },
                       nullptr});
    y += 28;
    chk(L"起動時は設定画面を開かずにトレイに常駐する", [](auto& g) -> auto& { return g.startMinimized; });

    y += 4;
    // Hotkeys, two per row.
    auto hotkey = [&](const wchar_t* text, int x, auto get) {
        label(p, text, x, y, 132);
        bindText(G, edit(p, x + 132, y, 150), get);
    };
    hotkey(L"有効/無効の切替", 16, [](auto& g) -> auto& { return g.toggleHotkey; });
    hotkey(L"全ポインタをハイライト", 300, [](auto& g) -> auto& { return g.highlightHotkey; });
    y += 30;
    hotkey(L"名前を表示 (識別)", 16, [](auto& g) -> auto& { return g.identifyHotkey; });
    hotkey(L"メニューを開く", 300, [](auto& g) -> auto& { return g.menuHotkey; });
    y += 32;

    HWND shdr = label(p, L"補助サービス（ロック画面・管理者のウィンドウ・タスクバー）", 16, y, 560);
    layout_.setBold(shdr);
    y += 24;
    secureStatus_ = label(p, L"", 16, y, 300);
    secureOn_ = button(p, L"オンにする", 322, y - 3, 150);
    actions_[secureOn_] = [this] { runSecureCommand(true); };
    secureOff_ = button(p, L"オフにする", 478, y - 3, 98);
    actions_[secureOff_] = [this] { runSecureCommand(false); };
    y += 28;
    label(p, L"ロック画面・サインイン画面・UAC、タスクマネージャーなど管理者のウィンドウ、タスクバーの上でもポインタを"
             L"表示・操作できるようにします（管理者の確認が必要）。設定を変えたら「設定を反映」を押してください。",
          16, y, 560, 36);
    y += 40;

    std::wstring adminText = std::wstring(L"権限: ") +
                             (isProcessElevated() ? L"管理者（管理者のウィンドウも操作できます）"
                              : hasUiAccess()     ? L"UI Access（管理者のウィンドウも操作できます）"
                                                  : L"標準（管理者のウィンドウの上では通常のマウスに戻ります）");
    label(p, adminText.c_str(), 16, y, 300, 36);
    HWND elevate = button(p, L"管理者として再起動", 322, y - 3, 136);
    EnableWindow(elevate, !isProcessElevated());
    actions_[elevate] = [this] {
        if (onRestartElevated) onRestartElevated();
    };
    HWND uninstall = button(p, L"アンインストール…", 462, y - 3, 114);
    actions_[uninstall] = [this] {
        if (onUninstall) onUninstall();
    };
    y += 40;
    std::wstring cfg = L"設定ファイル: " + store_.path();
    label(p, cfg.c_str(), 16, y, 300, 36);
    HWND open = button(p, L"フォルダを開く", 322, y - 3, 125);
    actions_[open] = [] { ShellExecuteW(nullptr, L"open", appDataDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL); };
    HWND logs = button(p, L"ログフォルダを開く", 451, y - 3, 125);
    actions_[logs] = [] { ShellExecuteW(nullptr, L"open", localDataDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL); };
    std::wstring about = L"MultiMouse " + widen(MM_VERSION);
    label(p, about.c_str(), 440, 12, 136);
}

}  // namespace mm::ui
