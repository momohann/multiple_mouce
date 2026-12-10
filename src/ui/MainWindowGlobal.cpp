// The global settings pages ("全体設定"): basic, features, presentation and
// collaboration, devices, profiles, maintenance.
#include "platform/Win.h"

#include <commctrl.h>
#include <shellapi.h>

#include "core/Lang.h"
#include "platform/Autostart.h"
#include "platform/Maintenance.h"
#include "platform/SecureDesktop.h"
#include "platform/ShellOpen.h"
#include "platform/Tr.h"
#include "ui/Bindings.h"
#include "ui/MainWindow.h"

namespace mm::ui {

namespace {
std::wstring featureName(const FeatureInfo& f) { return widen(lang::english() ? f.nameEn : f.nameJa); }
std::wstring featureDesc(const FeatureInfo& f) { return widen(lang::english() ? f.descEn : f.descJa); }
}  // namespace

// ---------------------------------------------------------------- 基本

void MainWindow::buildGlobalBasicPage(HWND p) {
    auto& G = globalBindings_;
    int y = 12;
    auto chk = [&](const wchar_t* text, auto get) {
        bindCheck(G, check(p, text, 16, y, 540), get);
        y += 26;
    };
    chk(tr(L"マルチポインタを有効にする"), [](auto& g) -> auto& { return g.enabled; });
    chk(tr(L"Windowsの実カーソルを隠す（推奨）"), [](auto& g) -> auto& { return g.hideSystemCursor; });
    chk(tr(L"アプリ独自のカーソルが出ているときは、そこにあるポインタを隠す（ゲームなど）"),
        [](auto& g) -> auto& { return g.hideForAppCursor; });
    chk(tr(L"すべてのポインタの名前を常に表示する（オフ: 「識別」ボタン・キーで数秒表示）"),
        [](auto& g) -> auto& { return g.alwaysShowNames; });

    label(p, tr(L"同時操作"), 16, y, 140);
    bindCombo(G,
              combo(p, 160, y, 392,
                    {tr(L"ハイブリッド: 同時押しはタッチ操作として送る"), tr(L"マウスのみ: 同時押しは無視する")}),
              [](auto& g) -> auto& { return g.interaction; },
              std::vector<InteractionMode>{InteractionMode::Hybrid, InteractionMode::MouseOnly});
    y += 32;
    label(p, tr(L"ホバーの保持時間"), 16, y, 140);
    HWND hover = slider(p, 160, y, 300, 0, 100);
    bindSlider(G, hover, label(p, L"", 466, y, 90), [](auto& g) -> auto& { return g.hoverStickyMs; }, 0.1,
               [](double v) { return fmt(L"%.0f ms", v); });
    y += 26;
    note(p, tr(L"同時に動かしたとき、直前に動かしたポインタがこの時間だけホバーを保持します。"), 36, y, 520);
    y += 24;
    chk(tr(L"別のポインタ同士の素早いクリックをダブルクリックにしない"),
        [](auto& g) -> auto& { return g.crossPointerDoubleClickGuard; });
    chk(tr(L"タッチパッドとデバイスのない入力（リモート操作・他ソフト）をそれぞれ専用ポインタにする"),
        [](auto& g) -> auto& { return g.syntheticAsPointer; });
    chk(tr(L"ペン・タッチの接触ごとにポインタを表示する"), [](auto& g) -> auto& { return g.showDigitizerPointers; });

    HWND autostartChk = check(p, tr(L"Windowsの起動時に開始する"), 16, y, 540);
    G.items.push_back({autostartChk,
                       [=](const GlobalSettings& g) {
                           setCheck(autostartChk, g.startWithWindows || autostart::isEnabled() ? BST_CHECKED : BST_UNCHECKED);
                       },
                       [=](GlobalSettings& g) {
                           g.startWithWindows = getCheck(autostartChk) == BST_CHECKED;
                           autostart::setEnabled(g.startWithWindows);
                       },
                       nullptr});
    y += 26;
    chk(tr(L"起動時は設定画面を開かずにトレイに常駐する"), [](auto& g) -> auto& { return g.startMinimized; });

    y += 8;
    header(p, tr(L"ホットキー"), 16, y, 300);
    y += 24;
    auto hotkey = [&](const wchar_t* text, int x, auto get) {
        label(p, text, x, y, 130);
        bindText(G, edit(p, x + 130, y, 140), get);
    };
    hotkey(tr(L"有効/無効の切替"), 16, [](auto& g) -> auto& { return g.toggleHotkey; });
    hotkey(tr(L"全ポインタをハイライト"), 292, [](auto& g) -> auto& { return g.highlightHotkey; });
    y += 30;
    hotkey(tr(L"名前を表示 (識別)"), 16, [](auto& g) -> auto& { return g.identifyHotkey; });
    hotkey(tr(L"メニューを開く"), 292, [](auto& g) -> auto& { return g.menuHotkey; });
    y += 30;
    {
        FeatureScope fs(*this, {Feature::Macros});
        hotkey(tr(L"自動操作をすべて止める"), 16, [](auto& g) -> auto& { return g.macroStopHotkey; });
        y += 30;
    }
    note(p, tr(L"書き込み・スポットライトなどのホットキーは「発表・共同作業」ページにあります。空欄にすると使いません。"), 16,
          y, 540, 36);
    y += 44;

    header(p, tr(L"表示言語"), 16, y, 300);
    y += 24;
    HWND language = combo(p, 16, y, 260, {tr(L"自動（Windowsの表示言語）"), L"日本語", L"English"});
    bindCombo(G, language, [](auto& g) -> auto& { return g.language; }, std::vector<std::string>{"auto", "ja", "en"});
    HWND restart = button(p, tr(L"再起動して反映"), 286, y - 1, 140);
    actions_[restart] = [this] {
        store_.saveIfDirty();
        if (onRestart) onRestart(L"--show");
    };
    y += 30;
    std::wstring note = englishAvailable()
                            ? std::wstring(tr(L"言語の変更は MultiMouse の再起動後に反映されます。"))
                            : std::wstring(tr(L"英語の表示ファイル（lang\\en.txt）がありません。セットアップで「英語の表示」を"
                                              L"追加すると English を選べます。"));
    label(p, note.c_str(), 16, y, 540, 36);
    std::wstring about = L"MultiMouse " + widen(MM_VERSION);
    label(p, about.c_str(), 420, 12, 136);
}

// ---------------------------------------------------------------- 設定画面（見た目）

void MainWindow::buildViewPage(HWND p) {
    auto& G = globalBindings_;
    int y = 12;
    // A setting: its name left of the list created just before, an explanation below.
    auto row = [&](const wchar_t* text, const wchar_t* help) {
        label(p, text, 16, y, 150);
        y += 30;
        note(p, help, 36, y, 516, 40);
        y += 50;
    };
    header(p, tr(L"この設定画面の見た目"), 16, y, 536);
    y += 30;
    HWND theme = combo(p, 168, y, 300, {tr(L"明るい（標準）"), tr(L"暗い（ダークモード）"), tr(L"Windows の設定に合わせる")});
    bindCombo(G, theme, [](auto& g) -> auto& { return g.uiTheme; }, std::vector<std::string>{"light", "dark", "system"});
    row(tr(L"テーマ"),
        tr(L"設定画面の色を選びます。「Windows の設定に合わせる」は、Windows の個人用設定にある"
           L"アプリのモード（ライト / ダーク）に従います。ハイコントラストのときは Windows の配色を使います。"));
    HWND size = combo(p, 168, y, 300, {L"90 %", tr(L"100 % (標準)"), L"110 %", L"125 %", L"150 %"});
    bindCombo(G, size, [](auto& g) -> auto& { return g.uiScale; }, std::vector<int>{90, 100, 110, 125, 150});
    row(tr(L"文字と画面の大きさ"),
        tr(L"文字と、ボタン・入力欄・一覧をまとめて大きく（小さく）します。文字だけがはみ出すことはありません。"
           L"ページが画面に入りきらないときは、ホイールやスクロールバーで動かせます。"));
    HWND spacing = combo(p, 168, y, 300,
                         {tr(L"狭い"), tr(L"標準"), tr(L"広い"), tr(L"とても広い")});
    bindCombo(G, spacing, [](auto& g) -> auto& { return g.uiSpacing; }, std::vector<int>{100, 120, 140, 160});
    row(tr(L"行の間隔（余白）"),
        tr(L"設定の行と行のあいだの余白です。広くすると見やすくなり、狭くすると 1 ページに多くの設定が入ります。"));
    HWND sliders = combo(p, 168, y, 300, {tr(L"小さい"), tr(L"標準"), tr(L"大きい（つまみやすい）")});
    bindCombo(G, sliders, [](auto& g) -> auto& { return g.uiSliderSize; }, std::vector<int>{0, 1, 2});
    row(tr(L"スライダーの大きさ"),
        tr(L"速さや大きさを決めるスライダーのつまみの大きさです。タッチ操作やペンで使うときは「大きい」が便利です。"));
    label(p, tr(L"見本"), 16, y, 150);
    HWND sample = slider(p, 168, y, 300, 0, 100);
    sliderSet(sample, 60);
    y += 40;
    HWND reset = button(p, tr(L"見た目を標準に戻す"), 16, y, 200);
    actions_[reset] = [this] {
        editGlobal([](GlobalSettings& g) {
            const GlobalSettings d;
            g.uiTheme = d.uiTheme;
            g.uiScale = d.uiScale;
            g.uiSpacing = d.uiSpacing;
            g.uiSliderSize = d.uiSliderSize;
        });
        applyLook(false);
        loadCurrent();
    };
    y += 40;
    note(p,
         tr(L"変更はすぐに反映されます。ウィンドウの端をドラッグすると大きさを変えられ、Ctrl+Tab でページを切り替えられます。"),
         16, y, 536, 40);
}

// ---------------------------------------------------------------- 機能

void MainWindow::buildFeaturesPage(HWND p) {
    header(p, tr(L"使う機能"), 16, 12, 300);
    std::wstring sub = allFeaturesInstalled()
                           ? std::wstring(tr(L"チェックを外した機能は、設定画面に表示されず動作もしません。"))
                           : std::wstring(tr(L"チェックを外した機能は、設定画面に表示されず動作もしません。"
                                             L"「未インストール」の機能はセットアップで追加できます。"));
    note(p, sub.c_str(), 16, 34, 540, 36);
    featureList_ = layout_.add(p, WC_LISTVIEWW, L"",
                               WS_VISIBLE | WS_BORDER | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER,
                               0, 16, 72, 536, 330, nextId_++);
    ListView_SetExtendedListViewStyle(featureList_, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    themeList(featureList_);
    LVCOLUMNW c{};
    c.mask = LVCF_TEXT | LVCF_WIDTH;
    c.pszText = const_cast<wchar_t*>(tr(L"機能"));
    c.cx = layout_.px(250);
    ListView_InsertColumn(featureList_, 0, &c);
    c.pszText = const_cast<wchar_t*>(tr(L"分類"));
    c.cx = layout_.px(160);
    ListView_InsertColumn(featureList_, 1, &c);
    c.pszText = const_cast<wchar_t*>(tr(L"状態"));
    c.cx = layout_.px(100);
    ListView_InsertColumn(featureList_, 2, &c);
    for (int i = 0; i < kFeatureCount; ++i) {
        const FeatureInfo& f = featureInfo(static_cast<Feature>(i));
        std::wstring name = featureName(f);
        LVITEMW it{};
        it.mask = LVIF_TEXT | LVIF_PARAM;
        it.iItem = i;
        it.pszText = name.data();
        it.lParam = i;
        ListView_InsertItem(featureList_, &it);
        std::wstring group = widen(groupName(f.group, lang::english()));
        ListView_SetItemText(featureList_, i, 1, group.data());
    }
    globalBindings_.items.push_back({featureList_, [this](const GlobalSettings&) { fillFeatureList(); }, nullptr, nullptr});
    featureDesc_ = layout_.add(p, WC_EDITW, L"", WS_VISIBLE | WS_BORDER | ES_MULTILINE | ES_READONLY | WS_VSCROLL, 0,
                               16, 410, 536, 64);
    std::wstring setup = maintenance::installedSetupPath();
    HWND modify = button(p, tr(L"セットアップで機能を追加・削除..."), 16, 484, 260);
    EnableWindow(modify, !setup.empty());
    actions_[modify] = [this] {
        std::wstring s = maintenance::installedSetupPath();
        if (!s.empty()) runSetup(s, true);
    };
    HWND allOn = button(p, tr(L"すべてオン"), 286, 484, 130);
    actions_[allOn] = [this] {
        global_.disabledFeatures.clear();
        commitGlobal();
        fillFeatureList();
    };
    std::wstring kind = setup.empty() ? (allFeaturesInstalled() ? tr(L"ポータブル版: すべての機能が入っています。")
                                                                : tr(L"一部の機能だけがインストールされています。"))
                                      : tr(L"インストール版: 機能の追加・削除はセットアップで行います。");
    label(p, kind.c_str(), 16, 516, 540, 30);
}

void MainWindow::fillFeatureList() {
    if (!featureList_) return;
    bool old = loading_;
    loading_ = true;
    for (int i = 0; i < kFeatureCount; ++i) {
        Feature f = static_cast<Feature>(i);
        bool installed = featureInstalled(f);
        bool on = featureOn(global_, f);
        ListView_SetCheckState(featureList_, i, on);
        std::wstring state = !installed ? tr(L"未インストール") : on ? tr(L"オン") : tr(L"オフ");
        if (installed && featureInfo(f).experimental) state += tr(L"（試験的）");
        ListView_SetItemText(featureList_, i, 2, state.data());
    }
    loading_ = old;
}

void MainWindow::onFeatureToggled(int index) {
    if (loading_ || index < 0 || index >= kFeatureCount) return;
    Feature f = static_cast<Feature>(index);
    bool checked = ListView_GetCheckState(featureList_, index) != 0;
    if (!featureInstalled(f)) {
        if (checked) {
            MessageBoxW(hwnd_,
                        tr(L"この機能はインストールされていません。「セットアップで機能を追加・削除」から追加してください。"),
                        L"MultiMouse", MB_ICONINFORMATION);
        }
        fillFeatureList();
        return;
    }
    if (checked == featureOn(global_, f)) return;
    setFeatureDisabled(global_, f, !checked);
    commitGlobal();
    fillFeatureList();
    showFeatureDescription(index);
}

void MainWindow::showFeatureDescription(int index) {
    if (!featureDesc_ || index < 0 || index >= kFeatureCount) return;
    const FeatureInfo& f = featureInfo(static_cast<Feature>(index));
    std::wstring text = featureName(f) + L"\r\n" + featureDesc(f);
    setText(featureDesc_, text);
}

// ---------------------------------------------------------------- 発表・共同作業

void MainWindow::buildCollabPage(HWND p) {
    auto& G = globalBindings_;
    int y = 12;
    auto hotkeyRow = [&](const wchar_t* text, auto get, const wchar_t* action, std::function<void()> fn) {
        label(p, text, 16, y, 150);
        HWND e = edit(p, 168, y, 150);
        bindText(G, e, get);
        HWND b = button(p, action, 328, y - 1, 224);
        actions_[b] = std::move(fn);
        y += 30;
    };
    auto sliderRow = [&](const wchar_t* text, int minV, int maxV, double scale, const wchar_t* f, auto get) {
        label(p, text, 36, y, 130);
        HWND sl = slider(p, 168, y, 300, minV, maxV);
        bindSlider(G, sl, label(p, L"", 474, y, 80), get, scale, [f](double v) { return fmt(f, v); });
        y += 28;
    };
    {
        FeatureScope fs(*this, {Feature::Gather});
        hotkeyRow(tr(L"ポインタを集める"), [](auto& g) -> auto& { return g.gatherHotkey; }, tr(L"今すぐ集める"),
                  [this] { engine_.gather(""); });
        note(p, tr(L"すべてのマウスのポインタを、実カーソルのある画面の周りに集めます。"), 36, y - 4, 520);
        y += 22;
    }
    {
        FeatureScope fs(*this, {Feature::Annotation});
        hotkeyRow(tr(L"書き込みモード"), [](auto& g) -> auto& { return g.annotateHotkey; }, tr(L"書き込みモードの開始/終了"),
                  [this] { engine_.toggleAnnotation(); });
        sliderRow(tr(L"線の太さ"), 1, 20, 1.0, L"%.0f px", [](auto& g) -> auto& { return g.annotateWidth; });
        bindCheck(G, check(p, tr(L"書き込みモードを終えても絵を残す"), 36, y, 300),
                  [](auto& g) -> auto& { return g.annotateKeep; });
        HWND clear = button(p, tr(L"絵をすべて消す"), 352, y - 1, 200);
        actions_[clear] = [this] { engine_.clearAnnotation(); };
        y += 32;
    }
    {
        FeatureScope fs(*this, {Feature::Spotlight});
        hotkeyRow(tr(L"スポットライト"), [](auto& g) -> auto& { return g.spotlightHotkey; }, tr(L"スポットライトの表示/非表示"),
                  [this] { engine_.toggleSpotlight(); });
        sliderRow(tr(L"明るい範囲の半径"), 50, 400, 1.0, L"%.0f px", [](auto& g) -> auto& { return g.spotlightRadius; });
        sliderRow(tr(L"周りの暗さ"), 20, 90, 1.0, L"%.0f %%", [](auto& g) -> auto& { return g.spotlightDim; });
        hotkeyRow(tr(L"拡大鏡"), [](auto& g) -> auto& { return g.magnifierHotkey; }, tr(L"拡大鏡の表示/非表示"),
                  [this] { engine_.toggleMagnifier(); });
        sliderRow(tr(L"倍率"), 150, 800, 1.0, L"%.0f %%", [](auto& g) -> auto& { return g.magnifierZoom; });
        sliderRow(tr(L"大きさ"), 120, 600, 1.0, L"%.0f px", [](auto& g) -> auto& { return g.magnifierSize; });
        y += 4;
    }
    {
        FeatureScope fs(*this, {Feature::Priority});
        hotkeyRow(tr(L"優先ポインタ以外を止める"), [](auto& g) -> auto& { return g.lockOthersHotkey; },
                  tr(L"ほかのポインタのクリックを禁止/解除"), [this] { engine_.toggleLockOthers(); });
        sliderRow(tr(L"優先ポインタの保持時間"), 0, 100, 0.01, L"%.0f ms",
                  [](auto& g) -> auto& { return g.priorityHoldMs; });
    }
    {
        FeatureScope fs(*this, {Feature::OwnerIndicator});
        bindCheck(G, check(p, tr(L"実カーソルを持っているポインタと、タッチに変換・無視されたクリックを表示する"), 16, y, 540),
                  [](auto& g) -> auto& { return g.ownerIndicator; });
        y += 28;
    }
    {
        FeatureScope fs(*this, {Feature::KeyboardPairing});
        bindCheck(G, check(p, tr(L"キーボードをポインタと組にする（試験的）"), 16, y, 540),
                  [](auto& g) -> auto& { return g.keyboardPairing; });
        y += 24;
        note(p, tr(L"組にするキーボードは各ポインタの「補助」タブで選びます。組にしたキーボードの入力は、"
                    L"そのポインタが使っているウィンドウに送られます。"),
              36, y, 520, 36);
    }
    emptyNote(p,
              {Feature::Gather, Feature::Annotation, Feature::Spotlight, Feature::Priority, Feature::OwnerIndicator,
               Feature::KeyboardPairing},
              220);
}

// ---------------------------------------------------------------- デバイス

void MainWindow::buildDevicesPage(HWND p) {
    auto& G = globalBindings_;
    int y = 12;
    {
        FeatureScope fs(*this, {Feature::PenPriority});
        header(p, tr(L"ペン優先"), 16, y, 300);
        y += 24;
        HWND dim = check(p, tr(L"ペンを使っている間はマウスのポインタを薄くする"), 16, y, 540);
        bindCheck(G, dim, [](auto& g) -> auto& { return g.penDimsMice; });
        y += 26;
        label(p, tr(L"薄くしたときの不透明度"), 36, y, 150);
        HWND op = slider(p, 190, y, 280, 0, 100);
        bindSlider(G, op, label(p, L"", 476, y, 80), [](auto& g) -> auto& { return g.penDimOpacity; }, 1.0,
                   [](double v) { return fmt(L"%.0f %%", v); });
        G.items.push_back({nullptr, nullptr, nullptr, [=](const GlobalSettings& g) { EnableWindow(op, g.penDimsMice); }});
        y += 28;
        bindCheck(G, check(p, tr(L"ペンを使っている間はマウスのクリックを無視する"), 16, y, 540),
                  [](auto& g) -> auto& { return g.penBlocksMouseClicks; });
        y += 34;
    }
    {
        FeatureScope fs(*this, {Feature::TouchOptions});
        header(p, tr(L"タッチ"), 16, y, 300);
        y += 24;
        bindCheck(G, check(p, tr(L"指ごとにポインタを表示する（オフ: 最初の指だけ）"), 16, y, 540),
                  [](auto& g) -> auto& { return g.touchAllFingers; });
        y += 26;
        bindCheck(G, check(p, tr(L"ペンを使っている間はタッチを無視する（手のひらの誤操作防止）"), 16, y, 540),
                  [](auto& g) -> auto& { return g.palmRejection; });
        y += 34;
    }
    {
        FeatureScope fs(*this, {Feature::Gamepad});
        header(p, tr(L"ゲームパッド"), 16, y, 300);
        y += 24;
        HWND on = check(p, tr(L"Xbox 互換のゲームパッドをポインタとして使う"), 16, y, 540);
        bindCheck(G, on, [](auto& g) -> auto& { return g.gamepadEnabled; });
        y += 26;
        label(p, tr(L"速さ"), 36, y, 150);
        HWND sp = slider(p, 190, y, 280, 25, 400);
        bindSlider(G, sp, label(p, L"", 476, y, 80), [](auto& g) -> auto& { return g.gamepadSpeed; }, 100.0,
                   [](double v) { return fmt(L"%.0f %%", v * 100); });
        y += 28;
        label(p, tr(L"スティックの遊び"), 36, y, 150);
        HWND dz = slider(p, 190, y, 280, 5, 50);
        bindSlider(G, dz, label(p, L"", 476, y, 80), [](auto& g) -> auto& { return g.gamepadDeadzone; }, 1.0,
                   [](double v) { return fmt(L"%.0f %%", v); });
        G.items.push_back({nullptr, nullptr, nullptr, [=](const GlobalSettings& g) {
                               EnableWindow(sp, g.gamepadEnabled);
                               EnableWindow(dz, g.gamepadEnabled);
                           }});
        y += 30;
        note(p, tr(L"左スティック: 移動　右スティック: スクロール　A: 左クリック　B: 右クリック　X: 中クリック　"
                    L"LB / RB: 戻る / 進む。ポインタの見た目などは左のリストのゲームパッドで設定します。"),
              36, y, 520, 54);
        y += 60;
    }
    emptyNote(p, {Feature::PenPriority, Feature::TouchOptions, Feature::Gamepad}, 220);
}

// ---------------------------------------------------------------- プロファイル

void MainWindow::buildProfilesPage(HWND p) {
    auto& G = globalBindings_;
    {
        FeatureScope fs(*this, {Feature::Profiles});
        header(p, tr(L"プロファイル"), 16, 12, 300);
        profileStatus_ = label(p, L"", 16, 36, 540);
        profileList_ = scoped(layout_.add(p, WC_LISTBOXW, L"",
                                          WS_VISIBLE | WS_BORDER | WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
                                          0, 16, 60, 250, 150, nextId_++));
        label(p, tr(L"名前"), 280, 60, 60);
        profileName_ = edit(p, 330, 60, 222);
        HWND sw = button(p, tr(L"選んだプロファイルに切り替える"), 280, 92, 272);
        actions_[sw] = [this] { profileSwitch(selectedProfile()); };
        HWND saveNew = button(p, tr(L"今の設定を新しい名前で保存"), 280, 122, 272);
        actions_[saveNew] = [this] { profileSaveNew(); };
        HWND overwrite = button(p, tr(L"選んだプロファイルに上書き保存"), 280, 152, 272);
        actions_[overwrite] = [this] { profileOverwrite(); };
        HWND rename = button(p, tr(L"名前を変更"), 280, 182, 132);
        actions_[rename] = [this] { profileRename(); };
        HWND del = button(p, tr(L"削除"), 420, 182, 132);
        actions_[del] = [this] { profileDelete(); };
        HWND detach = button(p, tr(L"プロファイルを使わない"), 16, 216, 250);
        actions_[detach] = [this] { profileDetach(); };
        note(p, tr(L"プロファイルには全ポインタの設定と動作の設定が入ります（ホットキー・機能・言語などは共通）。"
                    L"使用中のプロファイルへの変更は自動で保存されます。"),
              16, 246, 540, 36);
    }
    {
        FeatureScope fs(*this, {Feature::AppProfiles});
        header(p, tr(L"アプリごとの自動切り替え"), 16, 290, 270);
        bindCheck(G, check(p, tr(L"前面のアプリに合わせて切り替える"), 300, 288, 252),
                  [](auto& g) -> auto& { return g.appRulesEnabled; });
        ruleList_ = scoped(layout_.add(p, WC_LISTVIEWW, L"",
                                       WS_VISIBLE | WS_BORDER | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS |
                                           LVS_NOSORTHEADER,
                                       0, 16, 316, 536, 96, nextId_++));
        ListView_SetExtendedListViewStyle(ruleList_, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
        themeList(ruleList_);
        LVCOLUMNW c{};
        c.mask = LVCF_TEXT | LVCF_WIDTH;
        c.pszText = const_cast<wchar_t*>(tr(L"アプリ"));
        c.cx = layout_.px(150);
        ListView_InsertColumn(ruleList_, 0, &c);
        c.pszText = const_cast<wchar_t*>(tr(L"ウィンドウ名に含む文字"));
        c.cx = layout_.px(210);
        ListView_InsertColumn(ruleList_, 1, &c);
        c.pszText = const_cast<wchar_t*>(tr(L"プロファイル"));
        c.cx = layout_.px(150);
        ListView_InsertColumn(ruleList_, 2, &c);
        label(p, tr(L"アプリ"), 16, 420, 70);
        ruleExe_ = edit(p, 88, 418, 150);
        SendMessageW(ruleExe_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"example.exe"));
        label(p, tr(L"ウィンドウ名"), 248, 420, 80);
        ruleTitle_ = edit(p, 330, 418, 222);
        label(p, tr(L"プロファイル"), 16, 450, 70);
        ruleProfile_ = combo(p, 88, 448, 150, {});
        HWND fg = button(p, tr(L"直前の前面アプリを入力"), 248, 447, 200);
        actions_[fg] = [this] { ruleFromForeground(); };
        HWND add = button(p, tr(L"追加"), 16, 480, 90);
        actions_[add] = [this] { ruleAdd(false); };
        HWND upd = button(p, tr(L"変更"), 112, 480, 90);
        actions_[upd] = [this] { ruleAdd(true); };
        HWND del = button(p, tr(L"削除"), 208, 480, 90);
        actions_[del] = [this] { ruleDelete(); };
        label(p, tr(L"どれにも当てはまらないとき"), 16, 516, 170);
        ruleFallback_ = combo(p, 188, 514, 200, {});
        G.items.push_back({ruleFallback_, [this](const GlobalSettings&) { refreshProfiles(); },
                           [this](GlobalSettings& g) {
                               int i = comboSelected(ruleFallback_);
                               g.ruleFallbackProfile = i > 0 && i <= static_cast<int>(profileNames_.size())
                                                           ? profileNames_[static_cast<size_t>(i - 1)]
                                                           : std::string();
                           },
                           nullptr});
    }
    emptyNote(p, {Feature::Profiles, Feature::AppProfiles}, 220);
}

// ---------------------------------------------------------------- メンテナンス

void MainWindow::buildMaintenancePage(HWND p) {
    auto& G = globalBindings_;
    int y = 12;
    {
        FeatureScope fs(*this, {Feature::Backup});
        header(p, tr(L"設定のバックアップ"), 16, y, 300);
        y += 24;
        HWND now = button(p, tr(L"今すぐバックアップ"), 16, y, 130);
        actions_[now] = [this] { backupNow(); };
        HWND restore = button(p, tr(L"バックアップから戻す..."), 152, y, 140);
        actions_[restore] = [this] { restoreBackup(); };
        HWND exp = button(p, tr(L"書き出し..."), 298, y, 124);
        actions_[exp] = [this] { exportSettings(); };
        HWND imp = button(p, tr(L"読み込み..."), 428, y, 124);
        actions_[imp] = [this] { importSettings(); };
        y += 32;
        label(p, tr(L"自動バックアップの数"), 16, y, 150);
        HWND keep = slider(p, 168, y, 240, 0, 50);
        bindSlider(G, keep, label(p, L"", 414, y, 140), [](auto& g) -> auto& { return g.backupKeep; }, 1.0,
                   [](double v) { return v < 0.5 ? std::wstring(tr(L"しない")) : fmt(tr(L"%.0f 個まで"), v); });
        y += 26;
        backupStatus_ = label(p, L"", 16, y, 540);
        y += 28;
        bindCheck(G, check(p, tr(L"（ベータ）他の OS の設定ファイルも読み込む"), 16, y, 540),
                  [](auto& g) -> auto& { return g.crossOsImport; });
        y += 24;
        note(p, tr(L"Linux 版で書き出した設定を読み込めるようにします。ポインタごとの設定は引き継がれません。"), 36, y, 520);
        y += 26;
    }
    {
        FeatureScope fs(*this, {Feature::Diagnostics, Feature::DeviceTest});
        header(p, tr(L"トラブル対策"), 16, y, 300);
        y += 24;
    }
    {
        FeatureScope fs(*this, {Feature::Diagnostics});
        HWND diag = button(p, tr(L"診断情報を保存..."), 16, y, 180);
        actions_[diag] = [this] { saveDiagnostics(); };
    }
    {
        FeatureScope fs(*this, {Feature::DeviceTest});
        HWND test = button(p, tr(L"デバイステスト..."), 204, y, 180);
        actions_[test] = [this] { openDeviceTest(); };
    }
    {
        FeatureScope fs(*this, {Feature::Diagnostics, Feature::DeviceTest});
        y += 32;
    }
    std::wstring safe = safeMode_ ? std::wstring(tr(L"いまはセーフモードです（ポインタの機能は止まっています）。"))
                                  : std::wstring(tr(L"Shift キーを押しながら起動すると、ポインタの機能を止めたセーフモードで"
                                                    L"起動します。"));
    label(p, safe.c_str(), 16, y, 380, 36);
    HWND safeBtn = button(p, safeMode_ ? tr(L"通常モードで再起動") : tr(L"セーフモードで再起動"), 402, y, 150);
    actions_[safeBtn] = [this] {
        store_.saveIfDirty();
        if (onRestart) onRestart(safeMode_ ? L"--show" : L"--safe --show");
    };
    y += 42;
    {
        FeatureScope fs(*this, {Feature::Updates});
        header(p, tr(L"アップデート"), 16, y, 300);
        y += 24;
        label(p, tr(L"更新情報の URL"), 16, y, 120);
        HWND url = edit(p, 140, y, 412);
#if defined(MM_UPDATE_REPO) && defined(MM_UPDATE_BRANCH)
        static const std::wstring cue = trf(L"空欄: GitHub の %1（%2 ブランチ）の version.json",
                                            {widen(MM_UPDATE_REPO), widen(MM_UPDATE_BRANCH)});
#else
        static const std::wstring cue = L"https://.../multimouse-update.json";
#endif
        SendMessageW(url, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(cue.c_str()));
        bindText(G, url, [](auto& g) -> auto& { return g.updateUrl; });
        y += 30;
        // A private repository needs a token (read access to its contents). It is kept
        // encrypted for this Windows user and sent to api.github.com only.
        label(p, tr(L"GitHub のトークン"), 16, y, 120);
        HWND token = edit(p, 140, y, 200, 24, ES_PASSWORD);
        SendMessageW(token, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(tr(L"非公開のときだけ")));
        G.items.push_back({token, [token](const GlobalSettings& g) { setText(token, maintenance::unprotectSecret(g.updateToken)); },
                           [token](GlobalSettings& g) {
                               std::wstring t = getText(token);
                               // Pasted with spaces or a line break around it.
                               size_t a = t.find_first_not_of(L" \t\r\n");
                               size_t b = t.find_last_not_of(L" \t\r\n");
                               t = a == std::wstring::npos ? std::wstring() : t.substr(a, b - a + 1);
                               g.updateToken = maintenance::protectSecret(t);
                           },
                           nullptr});
        note(p, tr(L"非公開のリポジトリ用（読み取り権限のトークン、暗号化して保存）"), 348, y - 2,
             204, 36);
        y += 36;
        bindCheck(G, check(p, tr(L"自動で確認する（数時間ごと）"), 16, y, 210),
                  [](auto& g) -> auto& { return g.updateAutoCheck; });
        HWND checkNow = button(p, tr(L"今すぐ確認"), 232, y - 1, 150);
        actions_[checkNow] = [this] { checkForUpdates(true); };
        HWND fromFile = button(p, tr(L"ファイルから更新..."), 388, y - 1, 164);
        actions_[fromFile] = [this] { updateFromFile(); };
        y += 28;
        updateStatus_ = label(p, L"", 16, y, 540);
        y += 26;
    }

    header(p, tr(L"補助サービス（ロック画面・管理者のウィンドウ・タスクバー）"), 16, y, 540);
    y += 24;
    secureStatus_ = label(p, L"", 16, y, 300);
    secureOn_ = button(p, tr(L"オンにする"), 322, y - 3, 130);
    actions_[secureOn_] = [this] { runSecureCommand(true); };
    secureOff_ = button(p, tr(L"オフにする"), 458, y - 3, 94);
    actions_[secureOff_] = [this] { runSecureCommand(false); };
    y += 26;
    note(p, tr(L"ロック画面・UAC、タスクマネージャーなど管理者のウィンドウ、タスクバーの上でもポインタを表示・操作"
                L"できるようにします（管理者の確認が必要）。設定を変えたら「設定を反映」を押してください。"),
          16, y, 540, 36);
    y += 42;

    std::wstring adminText = std::wstring(tr(L"権限: ")) +
                             (isProcessElevated() ? tr(L"管理者")
                              : hasUiAccess()     ? tr(L"UI Access")
                                                  : tr(L"標準（管理者のウィンドウの上では通常のマウスに戻ります）"));
    label(p, adminText.c_str(), 16, y, 300, 36);
    HWND elevate = button(p, tr(L"管理者として再起動"), 322, y - 3, 130);
    EnableWindow(elevate, !isProcessElevated());
    actions_[elevate] = [this] {
        if (onRestartElevated) onRestartElevated();
    };
    HWND uninstall = button(p, tr(L"アンインストール…"), 458, y - 3, 94);
    actions_[uninstall] = [this] {
        std::wstring setup = maintenance::installedSetupPath();
        InstallManifest m;
        if (!setup.empty() && maintenance::readInstallManifest(m)) {
            store_.saveIfDirty();
            ShellExecuteW(hwnd_, nullptr, setup.c_str(), L"--uninstall", nullptr, SW_SHOWNORMAL);
            return;
        }
        if (onUninstall) onUninstall();
    };
    y += 36;
    HWND open = button(p, tr(L"設定フォルダを開く"), 16, y, 180);
    actions_[open] = [this] { openFolder(appDataDir()); };
    HWND logs = button(p, tr(L"ログフォルダを開く"), 204, y, 180);
    actions_[logs] = [this] { openFolder(localDataDir()); };
}

}  // namespace mm::ui
