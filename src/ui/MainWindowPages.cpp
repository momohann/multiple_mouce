// Construction of the settings pages and their control <-> settings bindings.
#include "platform/Win.h"

#include <commctrl.h>
#include <commdlg.h>
#include <mmsystem.h>
#include <shellapi.h>
#include <uxtheme.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <type_traits>

#include "core/Gesture.h"
#include "core/Lang.h"
#include "core/Wav.h"
#include "platform/AppWindows.h"
#include "platform/Monitors.h"
#include "platform/Tr.h"
#include "ui/Bindings.h"
#include "ui/MainWindow.h"

namespace mm::ui {

// ====================================================================== factories

HWND MainWindow::scoped(HWND h) {
    if (h && !scope_.empty()) scoped_.push_back({h, scope_, false});
    return h;
}

HWND MainWindow::emptyNote(HWND page, std::initializer_list<Feature> features, int y) {
    HWND h = layout_.add(page, L"STATIC",
                         tr(L"このページの機能はインストールされていないか、「全体設定」の「機能」でオフになっています。"),
                         SS_CENTER, 0, 24, y, 520, 40);
    scoped_.push_back({h, std::vector<Feature>(features), true});
    return h;
}

HWND MainWindow::label(HWND page, const wchar_t* text, int x, int y, int w, int h) {
    return scoped(layout_.add(page, L"STATIC", text, WS_VISIBLE | SS_LEFT, 0, x, y + 3, w, h));
}

HWND MainWindow::header(HWND page, const wchar_t* text, int x, int y, int w) {
    HWND h = label(page, text, x, y, w);
    markHeader(page, h);
    return h;
}

void MainWindow::markHeader(HWND page, HWND h) {
    layout_.setBold(h);
    headers_.insert(h);
    RECT r{};
    if (!layout_.designRect(h, r)) return;
    // A thin (1 px) rule under the heading text groups the settings below it.
    HWND line = scoped(layout_.add(page, L"STATIC", L"", WS_VISIBLE, 0, r.left, r.top + 21, r.right - r.left, 1));
    rules_.insert(line);
}

HWND MainWindow::note(HWND page, const wchar_t* text, int x, int y, int w, int h) {
    HWND n = label(page, text, x, y, w, h);
    notes_.insert(n);
    return n;
}

void MainWindow::themeList(HWND list) {
    SetWindowTheme(list, L"Explorer", nullptr);
    ListView_SetExtendedListViewStyleEx(list, LVS_EX_DOUBLEBUFFER, LVS_EX_DOUBLEBUFFER);
}

HWND MainWindow::edit(HWND page, int x, int y, int w, int h, DWORD extra) {
    return scoped(layout_.add(page, WC_EDITW, L"", WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | WS_BORDER | extra, 0, x, y,
                              w, h, nextId_++));
}

HWND MainWindow::check(HWND page, const wchar_t* text, int x, int y, int w, bool tri) {
    return scoped(layout_.add(page, WC_BUTTONW, text,
                              WS_VISIBLE | WS_TABSTOP | (tri ? BS_AUTO3STATE : BS_AUTOCHECKBOX) | BS_MULTILINE, 0, x, y,
                              w, 24, nextId_++));
}

HWND MainWindow::radio(HWND page, const wchar_t* text, int x, int y, int w, bool group) {
    return scoped(layout_.add(page, WC_BUTTONW, text,
                              WS_VISIBLE | WS_TABSTOP | BS_AUTORADIOBUTTON | (group ? WS_GROUP : 0), 0, x, y, w, 24,
                              nextId_++));
}

HWND MainWindow::combo(HWND page, int x, int y, int w, std::initializer_list<const wchar_t*> items) {
    HWND c = scoped(layout_.add(page, WC_COMBOBOXW, L"", WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 0, x,
                                y, w, 280, nextId_++));
    for (const wchar_t* i : items) comboAdd(c, i);
    return c;
}

HWND MainWindow::slider(HWND page, int x, int y, int w, int minV, int maxV) {
    HWND s = scoped(layout_.add(page, TRACKBAR_CLASSW, L"",
                                WS_VISIBLE | WS_TABSTOP | TBS_HORZ | TBS_NOTICKS | TBS_FIXEDLENGTH, 0, x, y, w, 26,
                                nextId_++));
    sliderSetup(s, minV, maxV);
    sliders_.push_back({s, x, y, w});  // sized by the "slider size" setting (resizeSliders)
    return s;
}

HWND MainWindow::button(HWND page, const wchar_t* text, int x, int y, int w, int h) {
    return scoped(layout_.add(page, WC_BUTTONW, text, WS_VISIBLE | WS_TABSTOP, 0, x, y, w, h, nextId_++));
}

HWND MainWindow::swatch(HWND page, int x, int y, std::function<Color()> color) {
    HWND s = scoped(layout_.add(page, L"STATIC", L"", WS_VISIBLE | WS_BORDER, 0, x, y, 40, 24));
    swatches_[s] = std::move(color);
    return s;
}

// ====================================================================== pages

void MainWindow::buildPages() {
    // The pages scroll when they do not fit; layoutFrame() places them in the tabs.
    for (int i = 0; i < PageCount; ++i) {
        pages_[i] = createPanel(hwnd_);
        layout_.makeScrollable(pages_[i]);
        SetWindowPos(pages_[i], HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    }
    for (int i = 0; i < GPageCount; ++i) {
        gpages_[i] = createPanel(hwnd_);
        layout_.makeScrollable(gpages_[i]);
        SetWindowPos(gpages_[i], HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    }

    buildGeneralPage(pages_[PageGeneral]);
    buildMovementPage(pages_[PageMovement]);
    buildButtonsPage(pages_[PageButtons]);
    buildTargetPage(pages_[PageTarget]);
    buildDisplayPage(pages_[PageDisplay]);
    buildAppearancePage(pages_[PageAppearance]);
    buildHighlightPage(pages_[PageHighlight]);
    buildAssistPage(pages_[PageAssist]);
    buildMacroPage(pages_[PageMacro]);
    buildWindowsPage(pages_[PageWindows]);

    buildGlobalBasicPage(gpages_[GPageBasic]);
    buildViewPage(gpages_[GPageView]);
    buildFeaturesPage(gpages_[GPageFeatures]);
    buildCollabPage(gpages_[GPageCollab]);
    buildDevicesPage(gpages_[GPageDevices]);
    buildProfilesPage(gpages_[GPageProfiles]);
    buildMaintenancePage(gpages_[GPageMaintenance]);
}

void MainWindow::buildGeneralPage(HWND p) {
    auto& B = pointerBindings_;
    label(p, tr(L"名前"), 12, 12, 120);
    bindText(B, edit(p, 140, 12, 300), [](auto& s) -> auto& { return s.name; });

    label(p, tr(L"タグ (カンマ区切り)"), 12, 46, 125);
    HWND tags = edit(p, 140, 46, 300);
    B.items.push_back({tags, [=](const PointerSettings& s) { setText(tags, widen(joinTags(s.tags))); },
                       [=](PointerSettings& s) { s.tags = splitTags(narrow(getText(tags))); }, nullptr});
    note(p, tr(L"例: 左手, プレイヤー2, 会議室"), 140, 72, 300);

    label(p, tr(L"メモ"), 12, 100, 120);
    bindText(B, edit(p, 140, 100, 400, 60, ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL),
             [](auto& s) -> auto& { return s.notes; });

    bindCheck(B, check(p, tr(L"このポインタを有効にする（オフ: このデバイスの入力を無視）"), 12, 172, 540),
              [](auto& s) -> auto& { return s.enabled; });
    note(p, tr(L"※ ゲーム・動画がカーソルを隠したときの表示は「ウィンドウ・タブ」タブで設定します。"), 12, 204, 540);
    note(p, tr(L"※ ロック画面・サインイン画面での表示は、「全体設定」の「メンテナンス」で設定します。"), 12, 228, 540);

    HWND hdr = label(p, tr(L"デバイス情報"), 12, 272, 200);
    markHeader(p, hdr);
    infoLabel_ = edit(p, 12, 296, 540, 120, ES_MULTILINE | ES_READONLY | WS_VSCROLL);
    kindNote_ = label(p, L"", 12, 424, 540, 40);

    HWND reset = button(p, tr(L"外観・動作を初期値に戻す"), 12, 476, 200);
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
    HWND hl = button(p, tr(L"このポインタをハイライト"), 222, 476, 200);
    actions_[hl] = [this] { highlightSelected(); };
}

void MainWindow::buildMovementPage(HWND p) {
    auto& B = pointerBindings_;
    label(p, tr(L"速度モード"), 12, 12, 120);
    HWND mode = combo(p, 140, 12, 400,
                      {tr(L"Windowsの設定に従う（ドライバ）"), tr(L"マウス本体のDPIに従う（オンボードメモリ）"), tr(L"カスタム"),
                       tr(L"加速カーブ（自分で描く）")});
    bindCombo(B, mode, [](auto& s) -> auto& { return s.movement.mode; },
              std::vector<MovementMode>{MovementMode::Windows, MovementMode::Hardware, MovementMode::Custom,
                                        MovementMode::Curve});
    HWND explain = label(p, L"", 12, 44, 540, 54);
    B.items.push_back({nullptr, nullptr, nullptr, [=, this](const PointerSettings& s) {
                           const wchar_t* t = L"";
                           switch (s.movement.mode) {
                               case MovementMode::Windows:
                                   t = tr(L"Windowsの「ポインターの速度」と「ポインターの精度を高める」で動きます。"
                                       L"値は「Windows設定」タブでポインタごとに上書きできます。");
                                   break;
                               case MovementMode::Hardware:
                                   t = tr(L"マウスが報告した移動量をそのまま1:1で使います。速度はマウス本体（オンボードメモリ/"
                                       L"メーカー製ツール）で設定したDPIで決まります。加速はかかりません。");
                                   break;
                               case MovementMode::Custom:
                                   t = tr(L"下の感度・加速で自由に調整します。");
                                   break;
                               case MovementMode::Curve:
                                   t = featureOn(snapshot_.global, Feature::CurveEditor)
                                           ? tr(L"下のグラフで、動かす速さごとの倍率を描きます。点はドラッグで移動、"
                                                L"ダブルクリックで追加、右クリックで削除できます。")
                                           : tr(L"加速カーブの編集機能がオフのため、Windowsの設定で動きます。");
                                   break;
                           }
                           setText(explain, t);
                       }});

    int y = 102;
    auto customSlider = [&](const wchar_t* name, int minV, int maxV, double scale, const wchar_t* f, auto get) {
        label(p, name, 12, y, 125);
        HWND sl = slider(p, 140, y, 320, minV, maxV);
        HWND val = label(p, L"", 468, y, 90);
        bindSlider(B, sl, val, get, scale, [f](double v) { return fmt(f, v); });
        B.items.push_back({nullptr, nullptr, nullptr, [=](const PointerSettings& s) {
                               EnableWindow(sl, s.movement.mode == MovementMode::Custom);
                           }});
        y += 32;
    };
    customSlider(tr(L"感度"), 5, 500, 100.0, L"× %.2f", [](auto& s) -> auto& { return s.movement.sensitivity; });
    customSlider(tr(L"加速"), 0, 200, 100.0, L"%.2f", [](auto& s) -> auto& { return s.movement.acceleration; });
    customSlider(tr(L"加速開始 (カウント)"), 0, 50, 1.0, L"%.0f", [](auto& s) -> auto& { return s.movement.accelOffset; });
    customSlider(tr(L"最大倍率"), 10, 100, 10.0, L"× %.1f", [](auto& s) -> auto& { return s.movement.accelCap; });
    customSlider(tr(L"横方向の倍率"), 10, 300, 100.0, L"× %.2f", [](auto& s) -> auto& { return s.movement.xScale; });
    customSlider(tr(L"縦方向の倍率"), 10, 300, 100.0, L"× %.2f", [](auto& s) -> auto& { return s.movement.yScale; });

    bindCheck(B, check(p, tr(L"左右の動きを反転する"), 12, y, 260), [](auto& s) -> auto& { return s.movement.invertX; });
    bindCheck(B, check(p, tr(L"上下の動きを反転する"), 280, y, 260), [](auto& s) -> auto& { return s.movement.invertY; });
    y += 26;
    note(p, tr(L"※ 絶対座標デバイス（ペンタブレットのマウスモード等）には速度設定は適用されません。"), 12, y, 540, 20);
    y += 26;

    // ---- acceleration curve (MovementMode::Curve)
    FeatureScope fs(*this, {Feature::CurveEditor});
    header(p, tr(L"加速カーブ"), 12, y, 200);
    y += 24;
    HWND curve = scoped(curve_.create(p, layout_, 12, y, 380, 552 - y - 8, nextId_++));
    auto curveOf = [this](auto& s) -> auto& {
        return curveEditY_ && s.movement.curveSeparateY ? s.movement.curveY : s.movement.curveX;
    };
    B.items.push_back({curve,
                       [=, this](const PointerSettings& s) {
                           curve_.setPoints(curveOf(s));
                           curve_.setColor(RGB(s.appearance.fill.r, s.appearance.fill.g, s.appearance.fill.b));
                       },
                       [=, this](PointerSettings& s) { curveOf(s) = curve_.points(); },
                       [=](const PointerSettings& s) { EnableWindow(curve, s.movement.mode == MovementMode::Curve); }});
    HWND separate = check(p, tr(L"縦方向は別のカーブにする"), 402, y, 150);
    bindCheck(B, separate, [](auto& s) -> auto& { return s.movement.curveSeparateY; });
    HWND editX = radio(p, tr(L"横(X)のカーブ"), 402, y + 28, 150, true);
    HWND editY = radio(p, tr(L"縦(Y)のカーブ"), 402, y + 52, 150, false);
    auto pick = [this, editX, editY](bool yAxis) {
        curveEditY_ = yAxis;
        setCheck(editX, yAxis ? BST_UNCHECKED : BST_CHECKED);
        setCheck(editY, yAxis ? BST_CHECKED : BST_UNCHECKED);
        curve_.setPoints(yAxis && current_.movement.curveSeparateY ? current_.movement.curveY : current_.movement.curveX);
    };
    actions_[editX] = [pick] { pick(false); };
    actions_[editY] = [pick] { pick(true); };
    B.items.push_back({nullptr, nullptr, nullptr, [=, this](const PointerSettings& s) {
                           bool on = s.movement.mode == MovementMode::Curve;
                           if (!s.movement.curveSeparateY) curveEditY_ = false;
                           setCheck(editX, curveEditY_ ? BST_UNCHECKED : BST_CHECKED);
                           setCheck(editY, curveEditY_ ? BST_CHECKED : BST_UNCHECKED);
                           EnableWindow(separate, on);
                           EnableWindow(editX, on && s.movement.curveSeparateY);
                           EnableWindow(editY, on && s.movement.curveSeparateY);
                       }});
    HWND reset = button(p, tr(L"初期値に戻す"), 402, y + 84, 150);
    actions_[reset] = [this] {
        if (curveEditY_ && current_.movement.curveSeparateY) current_.movement.curveY = defaultSpeedCurve();
        else current_.movement.curveX = defaultSpeedCurve();
        commitPointer();
        loadCurrent();
    };
    B.items.push_back({nullptr, nullptr, nullptr, [=](const PointerSettings& s) {
                           EnableWindow(reset, s.movement.mode == MovementMode::Curve);
                       }});
    note(p, tr(L"横軸: 1回の報告の移動量\n縦軸: 倍率（1 = そのまま）"), 402, y + 116, 150, 48);
}

// ---------------------------------------------------------------- buttons, wheel, gestures

namespace {
const std::vector<ButtonAction>& buttonActions() {
    static const std::vector<ButtonAction> k = {
        ButtonAction::Default, ButtonAction::Left,     ButtonAction::Right,      ButtonAction::Middle,
        ButtonAction::Back,    ButtonAction::Forward,  ButtonAction::DoubleClick, ButtonAction::Copy,
        ButtonAction::Paste,   ButtonAction::Cut,      ButtonAction::Undo,       ButtonAction::Redo,
        ButtonAction::Keys,    ButtonAction::Autoscroll, ButtonAction::Gesture,  ButtonAction::Disabled,
        ButtonAction::AutoClickHold, ButtonAction::AutoClickToggle, ButtonAction::Macro, ButtonAction::DragLock,
        ButtonAction::Precision};
    return k;
}
}  // namespace

void MainWindow::buildButtonsPage(HWND p) {
    auto& B = pointerBindings_;
    int y = 12;
    {
        FeatureScope fs(*this, {Feature::ButtonMapping, Feature::Autoscroll, Feature::Gestures, Feature::Macros});
        header(p, tr(L"ボタンの割り当て"), 12, y, 300);
        y += 24;
        const wchar_t* names[kMouseButtonCount] = {tr(L"左ボタン"), tr(L"右ボタン"), tr(L"中ボタン（ホイール）"),
                                                   tr(L"戻るボタン (X1)"), tr(L"進むボタン (X2)")};
        std::vector<HWND> keyEdits;
        for (int b = 0; b < kMouseButtonCount; ++b) {
            label(p, names[b], 12, y, 126);
            HWND cb = combo(p, 140, y, 220,
                            {tr(L"標準（そのボタンの動作）"), tr(L"左クリック"), tr(L"右クリック"), tr(L"中クリック"),
                             tr(L"戻る"), tr(L"進む"), tr(L"ダブルクリック"), tr(L"コピー (Ctrl+C)"),
                             tr(L"貼り付け (Ctrl+V)"), tr(L"切り取り (Ctrl+X)"), tr(L"元に戻す (Ctrl+Z)"),
                             tr(L"やり直し (Ctrl+Y)"), tr(L"キー操作…"), tr(L"自動スクロール"), tr(L"マウスジェスチャー"),
                             tr(L"無効（何もしない）"), tr(L"押している間オートクリック"), tr(L"オートクリックのオン/オフ"),
                             tr(L"マクロを実行…（名前を右に入力）"), tr(L"ドラッグロック（押すたびに左ボタンを押す/離す）"),
                             tr(L"押している間ゆっくり動かす（精密移動）")});
            SendMessageW(cb, CB_SETDROPPEDWIDTH, static_cast<WPARAM>(layout_.px(380)), 0);
            bindCombo(B, cb, [b](auto& s) -> auto& { return s.buttons.map[b].action; }, buttonActions());
            HWND keys = edit(p, 368, y, 184);
            SendMessageW(keys, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(tr(L"例: Ctrl+Shift+T")));
            bindText(B, keys, [b](auto& s) -> auto& { return s.buttons.map[b].keys; });
            B.items.push_back({nullptr, nullptr, nullptr, [=](const PointerSettings& s) {
                                   ButtonAction a = s.buttons.map[b].action;
                                   EnableWindow(keys, a == ButtonAction::Keys || a == ButtonAction::Macro);
                                   SendMessageW(keys, EM_SETCUEBANNER, TRUE,
                                                reinterpret_cast<LPARAM>(a == ButtonAction::Macro ? tr(L"マクロの名前")
                                                                                                  : tr(L"例: Ctrl+Shift+T")));
                               }});
            keyEdits.push_back(keys);
            y += 30;
        }
        HWND hint = label(p, L"", 140, y, 412, 20);
        B.items.push_back({nullptr, nullptr, nullptr, [=](const PointerSettings& s) {
                               std::wstring bad, missing;
                               for (int b = 0; b < kMouseButtonCount; ++b) {
                                   const ButtonBinding& bb = s.buttons.map[b];
                                   if (bb.action == ButtonAction::Keys && !parseHotkey(bb.keys).valid()) bad = widen(bb.keys);
                                   if (bb.action == ButtonAction::Macro && findMacro(s.macro, bb.keys) < 0) {
                                       missing = widen(bb.keys);
                                   }
                               }
                               if (!bad.empty()) setText(hint, trf(L"「%1」はキー操作として認識できません。", {bad}));
                               else if (!missing.empty() || std::any_of(std::begin(s.buttons.map), std::end(s.buttons.map),
                                                                        [](const ButtonBinding& x) {
                                                                            return x.action == ButtonAction::Macro &&
                                                                                   x.keys.empty();
                                                                        })) {
                                   setText(hint, trf(L"「%1」という名前のマクロがありません。「自動操作」ページで作れます。",
                                                     {missing}));
                               } else {
                                   setText(hint, tr(L"キー操作の例: Ctrl+Shift+T / Alt+Left / F5 / Win+D"));
                               }
                           }});
        y += 28;
    }
    {
        FeatureScope fs(*this, {Feature::ScrollInvert});
        header(p, tr(L"ホイール"), 12, y, 300);
        y += 24;
        bindCheck(B, check(p, tr(L"縦スクロールを反転する"), 12, y, 270),
                  [](auto& s) -> auto& { return s.buttons.invertWheel; });
        bindCheck(B, check(p, tr(L"横スクロールを反転する"), 290, y, 262),
                  [](auto& s) -> auto& { return s.buttons.invertHWheel; });
        y += 30;
    }
    {
        FeatureScope fs(*this, {Feature::Autoscroll});
        label(p, tr(L"自動スクロールの速さ"), 12, y, 126);
        HWND sp = slider(p, 140, y, 320, 25, 400);
        bindSlider(B, sp, label(p, L"", 468, y, 90), [](auto& s) -> auto& { return s.buttons.autoscrollSpeed; }, 1.0,
                   [](double v) { return fmt(L"%.0f %%", v); });
        y += 28;
        note(p, tr(L"「自動スクロール」を割り当てたボタンを押して動かすと、その方向へスクロールし続けます。"
                    L"クリックで開始してもう一度押すと止まり、押したまま動かして離しても止まります。"),
              12, y, 540, 36);
        y += 42;
    }
    {
        FeatureScope fs(*this, {Feature::Gestures});
        header(p, tr(L"マウスジェスチャー"), 12, y, 270);
        bindCheck(B, check(p, tr(L"軌跡と動作名を表示する"), 290, y - 2, 262),
                  [](auto& s) -> auto& { return s.gestures.showTrail; });
        y += 24;
        gestureList_ = scoped(layout_.add(p, WC_LISTVIEWW, L"",
                                          WS_VISIBLE | WS_BORDER | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS |
                                              LVS_NOSORTHEADER,
                                          0, 12, y, 290, 552 - y - 8, nextId_++));
        ListView_SetExtendedListViewStyle(gestureList_, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
        themeList(gestureList_);
        LVCOLUMNW c{};
        c.mask = LVCF_TEXT | LVCF_WIDTH;
        c.pszText = const_cast<wchar_t*>(tr(L"ジェスチャー"));
        c.cx = layout_.px(96);
        ListView_InsertColumn(gestureList_, 0, &c);
        c.pszText = const_cast<wchar_t*>(tr(L"動作"));
        c.cx = layout_.px(170);
        ListView_InsertColumn(gestureList_, 1, &c);
        B.items.push_back({gestureList_,
                           [this](const PointerSettings&) {
                               fillGestureList();
                               loadGestureAction();
                           },
                           nullptr, [this](const PointerSettings&) { fillGestureList(); }});

        label(p, tr(L"選んだジェスチャーの動作"), 312, y, 240);
        gestureAction_ = combo(p, 312, y + 24, 240,
                               {tr(L"なし"), tr(L"最小化"), tr(L"最大化 / 元に戻す"), tr(L"ウィンドウを閉じる"),
                                tr(L"デスクトップを表示"), tr(L"前のウィンドウへ"), tr(L"キー操作…")});
        gestureKeys_ = edit(p, 312, y + 56, 240);
        SendMessageW(gestureKeys_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(tr(L"例: Ctrl+W")));
        auto storeGesture = [this](PointerSettings& s) {
            if (selectedGesture_ < 0 || selectedGesture_ >= static_cast<int>(gesturePatterns_.size())) return;
            const std::string& pattern = gesturePatterns_[static_cast<size_t>(selectedGesture_)];
            const auto& cmds = gestureCommands();
            int i = comboSelected(gestureAction_);
            std::string action;
            if (i >= 1 && i <= static_cast<int>(cmds.size())) action = cmds[static_cast<size_t>(i - 1)];
            else if (i == static_cast<int>(cmds.size()) + 1) action = narrow(getText(gestureKeys_));
            bool found = false;
            for (auto& g : s.gestures.bindings) {
                if (g.pattern == pattern) {
                    g.action = action;
                    found = true;
                }
            }
            if (!found) s.gestures.bindings.push_back({pattern, action});
        };
        B.items.push_back({gestureAction_, nullptr, storeGesture, [this](const PointerSettings&) {
                               EnableWindow(gestureKeys_, comboSelected(gestureAction_) ==
                                                              static_cast<int>(gestureCommands().size()) + 1);
                           }});
        B.items.push_back({gestureKeys_, nullptr, storeGesture, nullptr});
        note(p, tr(L"「マウスジェスチャー」を割り当てたボタンを押したまま、形を描くように動かして離します。"), 312, y + 88,
              240, 56);
    }
    emptyNote(p, {Feature::ButtonMapping, Feature::Gestures, Feature::ScrollInvert, Feature::Autoscroll}, 220);
}

void MainWindow::fillGestureList() {
    if (!gestureList_) return;
    std::vector<std::string> patterns = standardGesturePatterns();
    for (const auto& g : current_.gestures.bindings) {
        if (!g.pattern.empty() && std::find(patterns.begin(), patterns.end(), g.pattern) == patterns.end()) {
            patterns.push_back(g.pattern);
        }
    }
    bool old = loading_;
    loading_ = true;
    if (patterns != gesturePatterns_) {
        gesturePatterns_ = patterns;
        ListView_DeleteAllItems(gestureList_);
        for (size_t i = 0; i < patterns.size(); ++i) {
            std::wstring arrows = widen(gestureArrows(patterns[i]));
            LVITEMW it{};
            it.mask = LVIF_TEXT;
            it.iItem = static_cast<int>(i);
            it.pszText = arrows.data();
            ListView_InsertItem(gestureList_, &it);
        }
    }
    for (size_t i = 0; i < patterns.size(); ++i) {
        std::string action = current_.gestures.actionFor(patterns[i]);
        std::wstring text = action.empty() ? std::wstring(tr(L"（なし）")) : widen(gestureActionName(action, lang::english()));
        ListView_SetItemText(gestureList_, static_cast<int>(i), 1, text.data());
    }
    if (selectedGesture_ < 0 || selectedGesture_ >= static_cast<int>(patterns.size())) selectedGesture_ = 0;
    ListView_SetItemState(gestureList_, selectedGesture_, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    loading_ = old;
}

void MainWindow::loadGestureAction() {
    if (!gestureAction_ || selectedGesture_ < 0 || selectedGesture_ >= static_cast<int>(gesturePatterns_.size())) return;
    bool old = loading_;
    loading_ = true;
    std::string action = current_.gestures.actionFor(gesturePatterns_[static_cast<size_t>(selectedGesture_)]);
    const auto& cmds = gestureCommands();
    int index = 0;
    std::wstring keys;
    if (!action.empty()) {
        auto it = std::find(cmds.begin(), cmds.end(), action);
        if (it != cmds.end()) {
            index = static_cast<int>(it - cmds.begin()) + 1;
        } else {
            index = static_cast<int>(cmds.size()) + 1;
            keys = widen(action);
        }
    }
    comboSelect(gestureAction_, index);
    setText(gestureKeys_, keys);
    EnableWindow(gestureKeys_, index == static_cast<int>(cmds.size()) + 1);
    loading_ = old;
}

// ---------------------------------------------------------------- assist (collaboration, accessibility, pen)

void MainWindow::buildAssistPage(HWND p) {
    auto& B = pointerBindings_;
    int y = 12;
    {
        FeatureScope fs(*this, {Feature::ViewOnly, Feature::Priority});
        header(p, tr(L"共同作業"), 12, y, 300);
        y += 24;
    }
    {
        FeatureScope fs(*this, {Feature::ViewOnly});
        bindCheck(B, check(p, tr(L"見るだけのポインタにする（クリック・スクロールをしない）"), 12, y, 540),
                  [](auto& s) -> auto& { return s.assist.viewOnly; });
        y += 26;
    }
    {
        FeatureScope fs(*this, {Feature::Priority});
        bindCheck(B, check(p, tr(L"優先ポインタにする（先生用: 使っている間はほかのポインタがクリックできない）"), 12, y, 540),
                  [](auto& s) -> auto& { return s.assist.priority; });
        y += 30;
    }
    {
        FeatureScope fs(*this, {Feature::AutoHide, Feature::DwellClick, Feature::ClickSounds});
        header(p, tr(L"アクセシビリティ"), 12, y, 300);
        y += 24;
    }
    {
        FeatureScope fs(*this, {Feature::AutoHide});
        label(p, tr(L"動かさないと隠す"), 12, y, 126);
        HWND sl = slider(p, 140, y, 320, 0, 60);
        bindSlider(B, sl, label(p, L"", 468, y, 90), [](auto& s) -> auto& { return s.assist.autoHideMs; }, 0.001,
                   [](double v) { return v < 500 ? std::wstring(tr(L"しない")) : fmt(tr(L"%.0f 秒後"), v / 1000.0); });
        y += 30;
    }
    {
        FeatureScope fs(*this, {Feature::DwellClick});
        HWND dwell = check(p, tr(L"止めるとクリックする（滞留クリック）"), 12, y, 540);
        bindCheck(B, dwell, [](auto& s) -> auto& { return s.assist.dwellClick; });
        y += 26;
        label(p, tr(L"止める時間"), 30, y, 108);
        HWND ms = slider(p, 140, y, 320, 3, 30);
        bindSlider(B, ms, label(p, L"", 468, y, 90), [](auto& s) -> auto& { return s.assist.dwellMs; }, 0.01,
                   [](double v) { return fmt(tr(L"%.1f 秒"), v / 1000.0); });
        y += 30;
        label(p, tr(L"揺れの許容範囲"), 30, y, 108);
        HWND rad = slider(p, 140, y, 320, 2, 40);
        bindSlider(B, rad, label(p, L"", 468, y, 90), [](auto& s) -> auto& { return s.assist.dwellRadius; }, 1.0,
                   [](double v) { return fmt(L"%.0f px", v); });
        B.items.push_back({nullptr, nullptr, nullptr, [=](const PointerSettings& s) {
                               EnableWindow(ms, s.assist.dwellClick);
                               EnableWindow(rad, s.assist.dwellClick);
                           }});
        y += 32;
    }
    {
        FeatureScope fs(*this, {Feature::ClickSounds});
        label(p, tr(L"クリック音"), 12, y, 126);
        HWND snd = combo(p, 140, y, 150,
                         {tr(L"なし"), tr(L"カチッ"), tr(L"ピッ"), tr(L"ポン"), tr(L"ベル"), tr(L"WAVファイル")});
        bindCombo(B, snd, [](auto& s) -> auto& { return s.assist.sound; },
                  std::vector<ClickSound>{ClickSound::Off, ClickSound::Click, ClickSound::Tick, ClickSound::Pop,
                                          ClickSound::Bell, ClickSound::File});
        HWND file = button(p, tr(L"ファイル..."), 298, y - 1, 90);
        HWND fileName = label(p, L"", 396, y, 156);
        actions_[file] = [this] {
            wchar_t path[MAX_PATH] = {};
            std::wstring cur = widen(current_.assist.soundFile);
            wcsncpy_s(path, cur.c_str(), _TRUNCATE);
            OPENFILENAMEW ofn{};
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = hwnd_;
            std::wstring filter = std::wstring(tr(L"WAVファイル (*.wav)")) + L'\0' + L"*.wav" + L'\0' + L'\0';
            ofn.lpstrFilter = filter.c_str();
            ofn.lpstrFile = path;
            ofn.nMaxFile = MAX_PATH;
            ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
            if (!GetOpenFileNameW(&ofn)) return;
            current_.assist.soundFile = narrow(std::wstring(path));
            current_.assist.sound = ClickSound::File;
            commitPointer();
            loadCurrent();
        };
        B.items.push_back({nullptr, nullptr, nullptr, [=](const PointerSettings& s) {
                               std::wstring n = widen(s.assist.soundFile);
                               size_t slash = n.find_last_of(L"\\/");
                               setText(fileName, s.assist.sound == ClickSound::File
                                                     ? (n.empty() ? std::wstring(tr(L"（未選択）")) : n.substr(slash + 1))
                                                     : std::wstring());
                               EnableWindow(file, s.assist.sound != ClickSound::Off);
                           }});
        y += 30;
        label(p, tr(L"音量"), 30, y, 108);
        HWND vol = slider(p, 140, y, 240, 0, 100);
        bindSlider(B, vol, label(p, L"", 386, y, 70), [](auto& s) -> auto& { return s.assist.soundVolume; }, 1.0,
                   [](double v) { return fmt(L"%.0f %%", v); });
        HWND test = button(p, tr(L"試聴"), 462, y - 1, 90);
        actions_[test] = [this] {
            static std::string buffer;  // PlaySound(SND_MEMORY | SND_ASYNC) reads it while playing
            const AssistSettings& a = current_.assist;
            PlaySoundW(nullptr, nullptr, 0);
            if (a.sound == ClickSound::File) {
                if (!a.soundFile.empty()) {
                    PlaySoundW(widen(a.soundFile).c_str(), nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT);
                }
                return;
            }
            buffer = makeClickWav(a.sound, a.soundVolume, static_cast<int>(std::hash<std::string>{}(selectedKey_) % 6));
            if (!buffer.empty()) {
                PlaySoundW(reinterpret_cast<LPCWSTR>(buffer.data()), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
            }
        };
        B.items.push_back({nullptr, nullptr, nullptr, [=](const PointerSettings& s) {
                               EnableWindow(vol, s.assist.sound != ClickSound::Off && s.assist.sound != ClickSound::File);
                               EnableWindow(test, s.assist.sound != ClickSound::Off);
                           }});
        y += 34;
    }
    {
        FeatureScope fs(*this, {Feature::KeyboardPairing});
        header(p, tr(L"キーボード（試験的）"), 12, y, 300);
        y += 24;
        label(p, tr(L"組にするキーボード"), 12, y, 126);
        keyboardCombo_ = combo(p, 140, y, 300, {});
        B.items.push_back({keyboardCombo_, [this](const PointerSettings&) { fillKeyboardCombo(); },
                           [this](PointerSettings& s) {
                               int i = comboSelected(keyboardCombo_);
                               s.assist.pairedKeyboard = i > 0 && i < static_cast<int>(keyboardKeys_.size())
                                                             ? keyboardKeys_[static_cast<size_t>(i)]
                                                             : std::string();
                           },
                           nullptr});
        HWND refresh = button(p, tr(L"一覧を更新"), 448, y - 1, 104);
        actions_[refresh] = [this] { fillKeyboardCombo(); };
        y += 28;
        note(p, tr(L"「全体設定」の「発表・共同作業」でキーボードの組み合わせをオンにすると、このキーボードの入力は"
                    L"このポインタが使っているウィンドウに送られます。"),
              12, y, 540, 36);
        y += 42;
    }
    {
        FeatureScope fs(*this, {Feature::PenPressure});
        header(p, tr(L"ペン"), 12, y, 300);
        y += 24;
        HWND pressure = check(p, tr(L"筆圧でポインタの大きさを変える"), 12, y, 540);
        bindCheck(B, pressure, [](auto& s) -> auto& { return s.pen.pressureSize; });
        y += 26;
        label(p, tr(L"最小"), 30, y, 48);
        HWND mn = slider(p, 80, y, 160, 20, 200);
        bindSlider(B, mn, label(p, L"", 244, y, 48), [](auto& s) -> auto& { return s.pen.pressureMin; }, 100.0,
                   [](double v) { return fmt(L"%.0f %%", v * 100); });
        label(p, tr(L"最大"), 300, y, 48);
        HWND mx = slider(p, 350, y, 150, 50, 400);
        bindSlider(B, mx, label(p, L"", 504, y, 48), [](auto& s) -> auto& { return s.pen.pressureMax; }, 100.0,
                   [](double v) { return fmt(L"%.0f %%", v * 100); });
        y += 30;
        HWND eraser = check(p, tr(L"消しゴム側は消しゴムの見た目にする"), 12, y, 300);
        bindCheck(B, eraser, [](auto& s) -> auto& { return s.pen.eraserLook; });
        HWND sw = swatch(p, 320, y, [this] { return current_.pen.eraserColor; });
        HWND colBtn = button(p, tr(L"色..."), 368, y - 1, 80);
        actions_[colBtn] = [this] {
            chooseColor(current_.pen.eraserColor);
            commitPointer();
            refreshControls();
        };
        B.items.push_back({nullptr, nullptr, nullptr, [=](const PointerSettings& s) {
                               bool pen = s.kind == DeviceKind::Pen;
                               for (HWND h : {pressure, eraser, colBtn, sw}) EnableWindow(h, pen);
                               EnableWindow(mn, pen && s.pen.pressureSize);
                               EnableWindow(mx, pen && s.pen.pressureSize);
                           }});
        y += 32;
    }
    {
        FeatureScope fs(*this, {Feature::CaptureHide});
        bindCheck(B, check(p, tr(L"このポインタを録画・画面共有に映さない（Windows 10 2004 以降）"), 12, y, 540),
                  [](auto& s) -> auto& { return s.appearance.hideInCapture; });
    }
    emptyNote(p,
              {Feature::ViewOnly, Feature::Priority, Feature::AutoHide, Feature::DwellClick, Feature::ClickSounds,
               Feature::KeyboardPairing, Feature::PenPressure, Feature::CaptureHide},
              220);
}

void MainWindow::fillKeyboardCombo() {
    if (!keyboardCombo_) return;
    bool old = loading_;
    loading_ = true;
    std::vector<KeyboardInfo> kbs = engine_.keyboards();
    keyboardKeys_.assign(1, std::string());
    SendMessageW(keyboardCombo_, CB_RESETCONTENT, 0, 0);
    comboAdd(keyboardCombo_, tr(L"なし"));
    int sel = 0;
    for (const auto& k : kbs) {
        keyboardKeys_.push_back(k.key);
        comboAdd(keyboardCombo_, widen(k.name).c_str());
        if (k.key == current_.assist.pairedKeyboard) sel = static_cast<int>(keyboardKeys_.size()) - 1;
    }
    if (!current_.assist.pairedKeyboard.empty() && sel == 0) {
        keyboardKeys_.push_back(current_.assist.pairedKeyboard);
        comboAdd(keyboardCombo_, tr(L"（未接続のキーボード）"));
        sel = static_cast<int>(keyboardKeys_.size()) - 1;
    }
    comboSelect(keyboardCombo_, sel);
    loading_ = old;
}

// ---------------------------------------------------------------- window / tab

void MainWindow::buildTargetPage(HWND p) {
    auto& B = pointerBindings_;
    auto mode = [](auto& s) -> auto& { return s.target.mode; };
    HWND hdr = label(p, tr(L"このポインタが使うウィンドウ・タブ"), 12, 12, 400);
    markHeader(p, hdr);
    HWND rStd = radio(p, tr(L"Windows標準の動作（このポインタでクリックしたウィンドウ・タブを使う）"), 12, 36, 540, true);
    HWND rFix = radio(p, tr(L"指定したウィンドウ・タブを使う"), 12, 60, 540, false);
    bindRadio(B, rStd, mode, WindowTargetMode::Standard);
    bindRadio(B, rFix, mode, WindowTargetMode::Fixed);

    label(p, tr(L"開いているウィンドウとタブ（選ぶと下の欄に入ります）"), 30, 86, 400);
    HWND refresh = button(p, tr(L"一覧を更新"), 450, 84, 100);
    actions_[refresh] = [this] { refreshTargetList(); };
    targetList_ = layout_.add(p, WC_LISTVIEWW, L"",
                              WS_VISIBLE | WS_BORDER | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
                              0, 30, 112, 520, 130, nextId_++);
    ListView_SetExtendedListViewStyle(targetList_, LVS_EX_FULLROWSELECT);
    themeList(targetList_);
    LVCOLUMNW c{};
    c.mask = LVCF_WIDTH | LVCF_TEXT;
    c.cx = layout_.px(370);
    c.pszText = const_cast<wchar_t*>(tr(L"ウィンドウ / タブ"));
    ListView_InsertColumn(targetList_, 0, &c);
    c.cx = layout_.px(124);
    c.pszText = const_cast<wchar_t*>(tr(L"アプリ"));
    ListView_InsertColumn(targetList_, 1, &c);

    label(p, tr(L"アプリ（実行ファイル名）"), 30, 252, 158);
    HWND exe = edit(p, 190, 250, 200);
    bindText(B, exe, [](auto& s) -> auto& { return s.target.process; });
    label(p, tr(L"ウィンドウ名に含む文字"), 30, 280, 158);
    HWND title = edit(p, 190, 278, 360);
    bindText(B, title, [](auto& s) -> auto& { return s.target.titleContains; });
    label(p, tr(L"タブ名に含む文字"), 30, 308, 158);
    HWND tab = edit(p, 190, 306, 360);
    bindText(B, tab, [](auto& s) -> auto& { return s.target.tabContains; });
    note(p, tr(L"空欄は「指定なし」。一部の文字だけでも構いません（例: 会議）。"), 190, 332, 360);
    HWND confine = check(p, tr(L"ポインタの移動をこのウィンドウの中に制限する"), 30, 354, 520);
    bindCheck(B, confine, [](auto& s) -> auto& { return s.target.confine; });
    // Rule fields only matter in fixed mode.
    B.items.push_back({rStd, nullptr, nullptr, [=](const PointerSettings& s) {
                           bool fixed = s.target.mode == WindowTargetMode::Fixed;
                           for (HWND h : {exe, title, tab, confine}) EnableWindow(h, fixed);
                       }});
    targetStatus_ = label(p, L"", 30, 380, 520, 40);

    HWND hdr2 = label(p, tr(L"ゲーム・動画がカーソルを隠したとき"), 12, 428, 400);
    markHeader(p, hdr2);
    auto rule = [](auto& s) -> auto& { return s.target.hiddenCursor; };
    bindRadio(B, radio(p, tr(L"別のウィンドウを使っているときだけ表示する（推奨）"), 12, 452, 540, true), rule,
              HiddenCursorRule::OtherWindow);
    bindRadio(B, radio(p, tr(L"常に表示する"), 12, 476, 540, false), rule, HiddenCursorRule::Always);
    bindRadio(B, radio(p, tr(L"表示しない（Windowsのカーソルと同じ）"), 12, 500, 540, false), rule, HiddenCursorRule::Never);
    note(p, tr(L"同じウィンドウの別のタブを使っているときは、別のウィンドウとはみなしません。"), 30, 526, 520);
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
                                          : tr(L"　　└ タブ: ") + widen(r.tab) + (r.selectedTab ? tr(L"（表示中）") : L"");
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
            text = tr(L"指定したウィンドウが見つかりません（開くと自動的に使われます）。");
        } else if (info.usingWindow.empty()) {
            text = current_.target.mode == WindowTargetMode::Fixed
                       ? tr(L"ウィンドウを探しています…")
                       : tr(L"使用中のウィンドウ: なし（このポインタでウィンドウをクリックすると決まります）");
        } else {
            text = tr(L"使用中のウィンドウ: ") + widen(info.usingWindow);
        }
        if (info.hiddenByApp) text += tr(L"\r\n（ゲーム・動画がカーソルを隠しているため、いまは表示していません）");
    }
    if (!known) text = tr(L"このポインタはまだ使われていません。");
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
        names.push_back(tr(L"(未接続) ") + widen(id));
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
    comboAdd(absMonitorCombo_, tr(L"Windowsの設定に従う"));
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
    HWND hdr = label(p, tr(L"このポインタが使うディスプレイ"), 12, 12, 400);
    markHeader(p, hdr);
    HWND all = radio(p, tr(L"すべてのディスプレイを移動できる（Windows標準の動作）"), 12, 38, 540, true);
    HWND some = radio(p, tr(L"チェックしたディスプレイの中だけを移動する"), 12, 64, 540, false);
    monitorList_ = layout_.add(p, WC_LISTVIEWW, L"",
                               WS_VISIBLE | WS_BORDER | WS_TABSTOP | LVS_REPORT | LVS_NOCOLUMNHEADER | LVS_SINGLESEL,
                               0, 30, 92, 520, 150, nextId_++);
    ListView_SetExtendedListViewStyle(monitorList_, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT);
    themeList(monitorList_);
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

    HWND hdr2 = label(p, tr(L"絶対座標デバイスの割り当て先"), 12, 258, 400);
    markHeader(p, hdr2);
    label(p, tr(L"液晶タブレット・ペン・タッチパネル・マウスモードのタブレットの入力範囲を割り当てるディスプレイ"), 12, 282, 540);
    absMonitorCombo_ = combo(p, 12, 306, 420, {});
    B.items.push_back({absMonitorCombo_, nullptr,
                       [=, this](PointerSettings& s) {
                           int i = comboSelected(absMonitorCombo_);
                           s.display.absoluteMonitor =
                               i <= 0 || i > static_cast<int>(monitorIds_.size()) ? std::string()
                                                                                  : monitorIds_[static_cast<size_t>(i - 1)];
                       },
                       nullptr});
    HWND refresh = button(p, tr(L"一覧を更新"), 440, 305, 110);
    actions_[refresh] = [this] { loadCurrent(); };
    note(p, tr(L"※ 「Windowsの設定に従う」は、コントロールパネルの「タブレットPC設定」で行った割り当てを使います。"), 12, 342,
          540, 36);

    // ---- screen edges
    FeatureScope fs(*this, {Feature::ScreenEdges});
    header(p, tr(L"画面の端"), 12, 392, 400);
    label(p, tr(L"端での動き"), 12, 418, 126);
    HWND edge = combo(p, 140, 418, 412,
                      {tr(L"端で止まる（Windows標準）"), tr(L"反対側の端から出てくる（ループ）"),
                       tr(L"ディスプレイの境目で引っかかる")});
    bindCombo(B, edge, [](auto& s) -> auto& { return s.display.edges.mode; },
              std::vector<EdgeMode>{EdgeMode::Normal, EdgeMode::Wrap, EdgeMode::Sticky});
    label(p, tr(L"引っかかりの強さ"), 12, 452, 126);
    HWND sticky = slider(p, 140, 452, 320, 10, 200);
    bindSlider(B, sticky, label(p, L"", 468, 452, 90), [](auto& s) -> auto& { return s.display.edges.stickyDistance; },
               1.0, [](double v) { return fmt(L"%.0f px", v); });
    B.items.push_back({nullptr, nullptr, nullptr, [=](const PointerSettings& s) {
                           EnableWindow(sticky, s.display.edges.mode == EdgeMode::Sticky);
                       }});
    note(p, tr(L"ループは、このポインタが使えるディスプレイ全体の外周で働きます。引っかかりは、ディスプレイの境目を"
                L"越えるときにこの距離だけ余分に押す必要があります。ウィンドウの中に制限しているときは働きません。"),
          12, 484, 540, 54);
}

namespace {
// Names as in Windows' mouse pointer settings (Mouse properties > Pointers).
const wchar_t* roleLabel(CursorRole r) {
    switch (r) {
        case CursorRole::Normal: return tr(L"通常の選択");
        case CursorRole::Help: return tr(L"ヘルプの選択");
        case CursorRole::Working: return tr(L"バックグラウンドで作業中");
        case CursorRole::Busy: return tr(L"待ち状態");
        case CursorRole::Precision: return tr(L"領域選択");
        case CursorRole::Text: return tr(L"テキスト選択");
        case CursorRole::Handwriting: return tr(L"手書き");
        case CursorRole::Unavailable: return tr(L"利用不可");
        case CursorRole::SizeNS: return tr(L"上下に拡大/縮小");
        case CursorRole::SizeWE: return tr(L"左右に拡大/縮小");
        case CursorRole::SizeNWSE: return tr(L"斜めに拡大/縮小 1");
        case CursorRole::SizeNESW: return tr(L"斜めに拡大/縮小 2");
        case CursorRole::Move: return tr(L"移動");
        case CursorRole::Alternate: return tr(L"代替選択");
        case CursorRole::Link: return tr(L"リンクの選択");
        case CursorRole::Location: return tr(L"場所の選択");
        case CursorRole::Person: return tr(L"人の選択");
        case CursorRole::Drag: return tr(L"ドラッグ中");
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
        std::wstring file = img.empty() ? std::wstring(i == static_cast<int>(CursorRole::Drag) ? tr(L"（通常の選択と同じ）")
                                                                                              : tr(L"（標準）"))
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
    label(p, tr(L"形状"), 12, 12, 120);
    bindCombo(B, combo(p, 140, 12, 220, {tr(L"Windows のポインター"), tr(L"矢印"), tr(L"円"), tr(L"十字"), tr(L"点")}),
              [](auto& s) -> auto& { return s.appearance.shape; },
              std::vector<CursorShape>{CursorShape::Windows, CursorShape::Arrow, CursorShape::Circle,
                                       CursorShape::Crosshair, CursorShape::Dot});

    label(p, tr(L"塗りの色"), 12, 46, 120);
    swatch(p, 140, 46, [this] { return current_.appearance.fill; });
    HWND fillBtn = button(p, tr(L"変更..."), 188, 45, 80);
    actions_[fillBtn] = [this] {
        chooseColor(current_.appearance.fill);
        commitPointer();
        refreshControls();
    };
    label(p, tr(L"縁取りの色"), 290, 46, 90);
    swatch(p, 380, 46, [this] { return current_.appearance.outline; });
    HWND outBtn = button(p, tr(L"変更..."), 428, 45, 80);
    actions_[outBtn] = [this] {
        chooseColor(current_.appearance.outline);
        commitPointer();
        refreshControls();
    };

    label(p, tr(L"サイズ"), 12, 80, 120);
    HWND size = slider(p, 140, 80, 320, 25, 400);
    bindSlider(B, size, label(p, L"", 468, 80, 90), [](auto& s) -> auto& { return s.appearance.size; }, 100.0,
               [](double v) { return fmt(L"%.0f %%", v * 100); });
    label(p, tr(L"不透明度"), 12, 112, 120);
    HWND op = slider(p, 140, 112, 320, 10, 100);
    bindSlider(B, op, label(p, L"", 468, 112, 90), [](auto& s) -> auto& { return s.appearance.opacity; }, 100.0,
               [](double v) { return fmt(L"%.0f %%", v * 100); });

    bindCheck(B, check(p, tr(L"このポインタの名前を常に表示する（ふだんは「識別」で表示）"), 12, 144, 540),
              [](auto& s) -> auto& { return s.appearance.showLabel; });
    bindCheck(B, check(p, tr(L"高DPIのディスプレイでは大きく表示する"), 12, 168, 300),
              [](auto& s) -> auto& { return s.appearance.scaleWithDpi; });

    HWND hdr = label(p, tr(L"状態ごとの画像"), 12, 200, 200);
    markHeader(p, hdr);
    roleList_ = layout_.add(p, WC_LISTVIEWW, L"",
                            WS_VISIBLE | WS_BORDER | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER,
                            0, 12, 224, 540, 196, nextId_++);
    ListView_SetExtendedListViewStyle(roleList_, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    themeList(roleList_);
    {
        LVCOLUMNW c{};
        c.mask = LVCF_TEXT | LVCF_WIDTH;
        c.pszText = const_cast<wchar_t*>(tr(L"状態"));
        c.cx = layout_.px(190);
        ListView_InsertColumn(roleList_, 0, &c);
        c.pszText = const_cast<wchar_t*>(tr(L"画像"));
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

    HWND browse = button(p, tr(L"画像を選択..."), 12, 428, 110);
    actions_[browse] = [this] { browseRoleImage(); };
    HWND clear = button(p, tr(L"標準に戻す"), 128, 428, 96);
    actions_[clear] = [this] {
        if (selectedRole_ < 0 || selectedRole_ >= kCursorRoleCount) return;
        current_.appearance.images[selectedRole_] = CursorImage{};
        commitPointer();
        loadCurrent();
    };
    HWND clearAll = button(p, tr(L"すべて標準に戻す"), 230, 428, 130);
    actions_[clearAll] = [this] {
        for (auto& img : current_.appearance.images) img = CursorImage{};
        commitPointer();
        loadCurrent();
    };
    label(p, tr(L"ホットスポット X"), 370, 430, 100);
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
    note(p, tr(L"画像を選んでいない状態は、上の「形状」で表示します（「Windows のポインター」なら Windows の標準の画像を"
             L"このポインタの色で表示）。対応形式: .cur / .ani(1コマ目) / .ico / .png / .bmp / .gif。.cur/.ani はファイル内の"
             L"ホットスポットを使い、PNG 等はクリック位置を画像の左上からのピクセルで指定します。"),
          12, 460, 540, 72);
}

void MainWindow::buildHighlightPage(HWND p) {
    auto& B = pointerBindings_;
    label(p, tr(L"スタイル"), 12, 12, 120);
    bindCombo(B, combo(p, 140, 12, 200, {tr(L"リング"), tr(L"ハロー（塗りつぶし）")}),
              [](auto& s) -> auto& { return s.highlight.style; },
              std::vector<HighlightStyle>{HighlightStyle::Ring, HighlightStyle::Halo});
    label(p, tr(L"色"), 12, 48, 120);
    swatch(p, 140, 48, [this] { return current_.highlight.color; });
    HWND colBtn = button(p, tr(L"変更..."), 188, 47, 80);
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
    HWND alpha = row(tr(L"濃さ"), 20, 255, 1.0, L"%.0f", [](auto& s) -> auto& { return s.highlight.color.a; });
    (void)alpha;
    row(tr(L"半径"), 8, 150, 1.0, L"%.0f px", [](auto& s) -> auto& { return s.highlight.radius; });
    row(tr(L"線の太さ"), 1, 15, 1.0, L"%.0f px", [](auto& s) -> auto& { return s.highlight.thickness; });
    row(tr(L"アニメーション時間"), 2, 30, 0.01, L"%.0f ms", [](auto& s) -> auto& { return s.highlight.durationMs; });

    HWND hdr = label(p, tr(L"ハイライトするタイミング"), 12, y + 6, 300);
    markHeader(p, hdr);
    y += 32;
    bindCheck(B, check(p, tr(L"常にハイライトする"), 12, y, 400), [](auto& s) -> auto& { return s.highlight.always; });
    y += 28;
    bindCheck(B, check(p, tr(L"クリックしたときに波紋を表示する"), 12, y, 400), [](auto& s) -> auto& { return s.highlight.onClick; });
    y += 28;
    HWND idleChk = check(p, tr(L"しばらく止まっていた後に動かしたら点滅する"), 12, y, 400);
    bindCheck(B, idleChk, [](auto& s) -> auto& { return s.highlight.onMoveAfterIdle; });
    y += 30;
    label(p, tr(L"停止とみなす時間"), 30, y, 110);
    HWND idle = slider(p, 140, y, 320, 1, 60);
    bindSlider(B, idle, label(p, L"", 468, y, 90), [](auto& s) -> auto& { return s.highlight.idleMs; }, 0.001,
               [](double v) { return fmt(tr(L"%.0f 秒"), v / 1000.0); });
    B.items.push_back({nullptr, nullptr, nullptr, [=](const PointerSettings& s) {
                           EnableWindow(idle, s.highlight.onMoveAfterIdle);
                       }});
    y += 34;
    bindTri(B, check(p, tr(L"Ctrlキーを押して離すと位置を表示する（■ = Windowsの設定に従う）"), 12, y, 540, true),
            [](auto& s) -> auto& { return s.windows.showLocationOnCtrl; });
    y += 36;
    HWND now = button(p, tr(L"今すぐハイライト"), 12, y, 160);
    actions_[now] = [this] { highlightSelected(); };
    note(p, tr(L"左のリストの「タグでハイライト」で、同じタグのポインタをまとめて強調できます。"), 180, y + 2, 380, 36);
}

void MainWindow::buildWindowsPage(HWND p) {
    auto& B = pointerBindings_;
    auto sys = [this] { return engine_.systemMouseValues(); };
    HWND hdr = label(p, tr(L"このポインタだけに適用する Windows のマウス設定"), 12, 8, 540);
    markHeader(p, hdr);
    note(p, tr(L"チェックボックスの ■ (中間状態) と「上書き」なしは、Windowsの現在の設定を使います。"), 12, 30, 540);

    int y = 60;
    auto tri = [&](const wchar_t* text, auto get) {
        bindTri(B, check(p, text, 12, y, 540, true), get);
        y += 30;
    };
    auto opt = [&](const wchar_t* name, int minV, int maxV, std::function<int()> system,
                   std::function<std::wstring(int)> format, auto get) {
        label(p, name, 12, y, 170);
        HWND chk = check(p, tr(L"上書き"), 186, y, 70);
        HWND sl = slider(p, 258, y, 210, minV, maxV);
        HWND val = label(p, L"", 474, y, 90);
        bindOptSlider(B, chk, sl, val, get, system, format);
        y += 32;
    };
    auto ms = [](int v) { return std::to_wstring(v) + L" ms"; };

    tri(tr(L"主と副のボタンを切り替える"), [](auto& s) -> auto& { return s.windows.swapButtons; });
    opt(tr(L"ダブルクリックの速度"), 200, 900, [sys] { return sys().doubleClickTime; }, ms,
        [](auto& s) -> auto& { return s.windows.doubleClickTime; });
    tri(tr(L"クリックロックを使う（ボタンを押し続けると押しっぱなしになる）"), [](auto& s) -> auto& { return s.windows.clickLock; });
    opt(tr(L"クリックロックまでの時間"), 200, 2200, [sys] { return sys().clickLockTime; }, ms,
        [](auto& s) -> auto& { return s.windows.clickLockTime; });
    opt(tr(L"ポインターの速度"), 1, 20, [sys] { return sys().pointerSpeed; }, [](int v) { return std::to_wstring(v) + L" / 20"; },
        [](auto& s) -> auto& { return s.windows.pointerSpeed; });
    tri(tr(L"ポインターの精度を高める（加速）"), [](auto& s) -> auto& { return s.windows.enhancePrecision; });

    // Vertical wheel: override + lines + "one screen at a time".
    label(p, tr(L"ホイールのスクロール行数"), 12, y, 170);
    HWND wChk = check(p, tr(L"上書き"), 186, y, 70);
    HWND wSl = slider(p, 258, y, 150, 1, 30);
    HWND wVal = label(p, L"", 412, y, 50);
    HWND wPage = check(p, tr(L"1画面ずつ"), 466, y, 96);
    auto wLoad = [=](const PointerSettings& s) {
        const auto& v = s.windows.wheelScrollLines;
        int sysLines = sys().wheelScrollLines;
        int value = v ? *v : sysLines;
        setCheck(wChk, v ? BST_CHECKED : BST_UNCHECKED);
        setCheck(wPage, value < 0 ? BST_CHECKED : BST_UNCHECKED);
        sliderSet(wSl, value < 0 ? 3 : value);
        setText(wVal, value < 0 ? tr(L"画面") : std::to_wstring(value) + tr(L" 行"));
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

    opt(tr(L"横スクロールの文字数"), 1, 30, [sys] { return sys().wheelScrollChars; },
        [](int v) { return std::to_wstring(v) + tr(L" 文字"); }, [](auto& s) -> auto& { return s.windows.wheelScrollChars; });
    opt(tr(L"ポインターの軌跡"), 0, 7, [sys] { return sys().trails; },
        [](int v) { return v <= 1 ? std::wstring(tr(L"なし")) : std::to_wstring(v); },
        [](auto& s) -> auto& { return s.windows.trails; });
    tri(tr(L"文字の入力中にポインターを非表示にする"), [](auto& s) -> auto& { return s.windows.hideWhileTyping; });
    tri(tr(L"Ctrlキーを押すとポインターの位置を表示する"), [](auto& s) -> auto& { return s.windows.showLocationOnCtrl; });
    note(p, tr(L"※ 実行中は Windows 全体のクリックロック・軌跡・Ctrlでの位置表示を一時的にオフにし、ポインタごとに再現します"
             L"（終了時に元へ戻ります）。"),
          12, y + 4, 540, 36);
}

}  // namespace mm::ui
