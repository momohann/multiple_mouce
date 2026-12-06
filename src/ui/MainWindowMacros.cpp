// The "自動操作" page (auto clicker and macros, Feature::Macros) of a pointer.
#include "platform/Win.h"

#include <commctrl.h>
#include <windowsx.h>

#include <algorithm>
#include <memory>
#include <vector>

#include "core/Macro.h"
#include "platform/Tr.h"
#include "ui/Bindings.h"
#include "ui/MainWindow.h"

namespace mm::ui {

namespace {

std::wstring toEditText(const std::string& s) {
    std::wstring w = widen(s);
    std::wstring out;
    out.reserve(w.size() + w.size() / 16);
    for (wchar_t c : w) {
        if (c == L'\n') out += L"\r\n";
        else if (c != L'\r') out += c;
    }
    return out;
}

std::string fromEditText(const std::wstring& w) {
    std::wstring out;
    out.reserve(w.size());
    for (wchar_t c : w) {
        if (c != L'\r') out += c;
    }
    return narrow(out);
}

std::wstring macroErrorText(const MacroParseResult& r) {
    std::wstring d = widen(r.detail);
    std::wstring what;
    switch (r.error) {
        case MacroError::None: return {};
        case MacroError::UnknownStep: what = trf(L"「%1」という手順はありません。", {d}); break;
        case MacroError::BadButton: what = trf(L"「%1」はボタンの名前ではありません（left / right / middle / back / forward）。", {d}); break;
        case MacroError::BadNumber: what = trf(L"「%1」は使えない値です。", {d}); break;
        case MacroError::BadKeys: what = trf(L"「%1」はキー操作として認識できません。", {d}); break;
        case MacroError::MissingValue: what = tr(L"値が足りません。"); break;
        case MacroError::TooManySteps: what = tr(L"手順が多すぎます。"); break;
        case MacroError::RepeatNotClosed: what = tr(L"repeat に対応する end がありません。"); break;
        case MacroError::EndWithoutRepeat: what = tr(L"end に対応する repeat がありません。"); break;
        case MacroError::TooDeep: what = tr(L"repeat の入れ子が深すぎます（8 段まで）。"); break;
        case MacroError::EmptyRepeat: what = tr(L"repeat と end の間に手順がありません。"); break;
        case MacroError::NoAction: return tr(L"クリック・移動・キー操作などの手順を書いてください。");
    }
    return trf(L"%1 行目: %2", {std::to_wstring(r.errorLine), what});
}

struct StepTemplate {
    const wchar_t* name;
    const wchar_t* text;
};
// Shown in the "insert a step" list (names translated, steps as written in a script).
const std::vector<StepTemplate>& stepTemplates() {
    static const std::vector<StepTemplate> steps = {
        {tr(L"クリック（左）"), L"click left"},
        {tr(L"右クリック"), L"click right"},
        {tr(L"ダブルクリック"), L"double left"},
        {tr(L"ボタンを押したままにする / 離す"), L"down left\r\n\r\nup left"},
        {tr(L"画面の位置へ移動 (X Y)"), L"move 500 300"},
        {tr(L"今の位置から移動 (X Y)"), L"moveby 50 0"},
        {tr(L"画面の中央へ"), L"center"},
        {tr(L"始めた位置へ戻る"), L"return"},
        {tr(L"ホイール（上へ 3）"), L"wheel 3"},
        {tr(L"ホイール（下へ 3）"), L"wheel -3"},
        {tr(L"キー操作"), L"keys Ctrl+C"},
        {tr(L"文字を入力"), L"text Hello"},
        {tr(L"待つ（ミリ秒）"), L"wait 500"},
        {tr(L"ランダムに待つ"), L"wait 300-800"},
        {tr(L"繰り返し"), L"repeat 5\r\n  click left\r\n  wait 200\r\nend"},
    };
    return steps;
}

}  // namespace

void MainWindow::buildMacroPage(HWND p) {
    auto& B = pointerBindings_;
    FeatureScope fs(*this, {Feature::Macros});
    int y = 12;

    // ---- auto clicker
    header(p, tr(L"オートクリッカー"), 12, y, 540);
    y += 26;
    label(p, tr(L"クリックするボタン"), 12, y, 126);
    bindCombo(B,
              combo(p, 140, y, 150,
                    {tr(L"左ボタン"), tr(L"右ボタン"), tr(L"中ボタン（ホイール）"), tr(L"戻るボタン (X1)"),
                     tr(L"進むボタン (X2)")}),
              [](auto& s) -> auto& { return s.macro.autoClick.button; }, std::vector<int>{0, 1, 2, 3, 4});
    bindCombo(B, combo(p, 300, y, 252, {tr(L"1 回ずつクリック"), tr(L"ダブルクリック"), tr(L"トリプルクリック")}),
              [](auto& s) -> auto& { return s.macro.autoClick.clicks; }, std::vector<int>{1, 2, 3});
    y += 32;
    label(p, tr(L"クリックの間隔"), 12, y, 126);
    bindInt(B, edit(p, 140, y, 80, 24, ES_NUMBER), [](auto& s) -> auto& { return s.macro.autoClick.intervalMs; });
    autoClickRate_ = label(p, L"", 228, y, 324);
    B.items.push_back({nullptr, nullptr, nullptr, [this](const PointerSettings& s) {
                           int ms = std::clamp(s.macro.autoClick.intervalMs, 10, 600000);
                           setText(autoClickRate_, trf(L"ミリ秒ごと（1 秒に約 %1 回）", {fmt(L"%.1f", 1000.0 / ms)}));
                       }});
    y += 30;
    label(p, tr(L"間隔のばらつき"), 12, y, 126);
    HWND spread = slider(p, 140, y, 300, 0, 50);
    bindSlider(B, spread, label(p, L"", 448, y, 104), [](auto& s) -> auto& { return s.macro.autoClick.randomPercent; },
               1.0, [](double v) { return fmt(L"± %.0f %%", v); });
    y += 30;
    label(p, tr(L"押している長さ"), 12, y, 126);
    bindInt(B, edit(p, 140, y, 80, 24, ES_NUMBER), [](auto& s) -> auto& { return s.macro.autoClick.holdMs; });
    label(p, tr(L"ミリ秒"), 228, y, 60);
    label(p, tr(L"回数"), 300, y, 56);
    bindInt(B, edit(p, 358, y, 80, 24, ES_NUMBER), [](auto& s) -> auto& { return s.macro.autoClick.count; });
    label(p, tr(L"回（0 = 止めるまで）"), 444, y, 112);
    y += 30;
    bindCheck(B, check(p, tr(L"決まった位置をクリックする"), 12, y, 232),
              [](auto& s) -> auto& { return s.macro.autoClick.fixedPosition; });
    label(p, L"X", 252, y, 16);
    HWND fx = edit(p, 270, y, 80);
    bindInt(B, fx, [](auto& s) -> auto& { return s.macro.autoClick.x; });
    label(p, L"Y", 362, y, 16);
    HWND fy = edit(p, 380, y, 80);
    bindInt(B, fy, [](auto& s) -> auto& { return s.macro.autoClick.y; });
    B.items.push_back({nullptr, nullptr, nullptr, [=](const PointerSettings& s) {
                           EnableWindow(fx, s.macro.autoClick.fixedPosition);
                           EnableWindow(fy, s.macro.autoClick.fixedPosition);
                       }});
    y += 30;
    bindCheck(B, check(p, tr(L"マウスを動かしたら止める（オン/オフやホットキーで始めたとき）"), 12, y, 540),
              [](auto& s) -> auto& { return s.macro.autoClick.stopOnMove; });
    y += 30;
    label(p, tr(L"オン/オフのホットキー"), 12, y, 126);
    HWND acKey = edit(p, 140, y, 150);
    SendMessageW(acKey, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(tr(L"例: Ctrl+Alt+F1")));
    bindText(B, acKey, [](auto& s) -> auto& { return s.macro.autoClick.hotkey; });
    autoClickRun_ = button(p, tr(L"オートクリックを今すぐ開始"), 300, y - 1, 252);
    actions_[autoClickRun_] = [this] {
        const Row* row = currentRow();
        if (row && !row->global) engine_.toggleAutoClick(row->key);
    };
    y += 34;
    note(p,
         tr(L"使い方: 「ボタン」ページでボタンに「押している間オートクリック」か「オートクリックのオン/オフ」を割り当てるか、"
            L"ホットキーで使います。このマウスのほかのボタンを押すか、停止キー（全体設定の「基本」）でいつでも止まります。"),
         12, y, 540, 54);
    y += 62;

    // ---- macros
    header(p, tr(L"マクロ"), 12, y, 540);
    y += 26;
    const int listTop = y;
    macroList_ = scoped(layout_.add(p, WC_LISTBOXW, L"",
                                    WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
                                    WS_EX_CLIENTEDGE, 12, y, 170, 150, nextId_++));
    B.items.push_back({macroList_, [this](const PointerSettings&) { fillMacroList(); }, nullptr, nullptr});
    auto selected = [this](const PointerSettings& s) -> const MacroDef* {
        if (selectedMacro_ < 0 || selectedMacro_ >= static_cast<int>(s.macro.macros.size())) return nullptr;
        return &s.macro.macros[static_cast<size_t>(selectedMacro_)];
    };
    auto selectedMut = [this](PointerSettings& s) -> MacroDef* {
        if (selectedMacro_ < 0 || selectedMacro_ >= static_cast<int>(s.macro.macros.size())) return nullptr;
        return &s.macro.macros[static_cast<size_t>(selectedMacro_)];
    };
    const int x = 194;
    label(p, tr(L"名前"), x, y, 70);
    HWND name = edit(p, x + 72, y, 286);
    B.items.push_back({name, [=](const PointerSettings& s) {
                           const MacroDef* m = selected(s);
                           setText(name, m ? widen(m->name) : L"");
                       },
                       [=](PointerSettings& s) {
                           if (MacroDef* m = selectedMut(s)) m->name = narrow(getText(name));
                       },
                       [=, this](const PointerSettings& s) {
                           EnableWindow(name, selected(s) != nullptr);
                           // The list shows the names as they are typed.
                           if (const MacroDef* m = selected(s)) {
                               std::wstring text = m->name.empty() ? trf(L"マクロ %1", {std::to_wstring(selectedMacro_ + 1)})
                                                                   : widen(m->name);
                               wchar_t cur[256] = {};
                               int n = static_cast<int>(SendMessageW(macroList_, LB_GETTEXTLEN, selectedMacro_, 0));
                               if (n >= 0 && n < 255) SendMessageW(macroList_, LB_GETTEXT, selectedMacro_, reinterpret_cast<LPARAM>(cur));
                               if (text != cur) {
                                   SendMessageW(macroList_, LB_DELETESTRING, selectedMacro_, 0);
                                   SendMessageW(macroList_, LB_INSERTSTRING, selectedMacro_, reinterpret_cast<LPARAM>(text.c_str()));
                                   SendMessageW(macroList_, LB_SETCURSEL, selectedMacro_, 0);
                               }
                           }
                       }});
    y += 30;
    label(p, tr(L"ホットキー"), x, y, 70);
    HWND hk = edit(p, x + 72, y, 150);
    SendMessageW(hk, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(tr(L"例: Ctrl+Alt+F2")));
    B.items.push_back({hk, [=](const PointerSettings& s) {
                           const MacroDef* m = selected(s);
                           setText(hk, m ? widen(m->hotkey) : L"");
                       },
                       [=](PointerSettings& s) {
                           if (MacroDef* m = selectedMut(s)) m->hotkey = narrow(getText(hk));
                       },
                       [=](const PointerSettings& s) { EnableWindow(hk, selected(s) != nullptr); }});
    y += 30;
    label(p, tr(L"繰り返し"), x, y, 70);
    HWND rep = edit(p, x + 72, y, 70, 24, ES_NUMBER);
    B.items.push_back({rep, [=](const PointerSettings& s) {
                           const MacroDef* m = selected(s);
                           setText(rep, m ? std::to_wstring(m->repeat) : L"");
                       },
                       [=](PointerSettings& s) {
                           if (MacroDef* m = selectedMut(s)) m->repeat = std::clamp(_wtoi(getText(rep).c_str()), 0, 1000000);
                       },
                       [=](const PointerSettings& s) { EnableWindow(rep, selected(s) != nullptr); }});
    label(p, tr(L"回（0 = 止めるまで）"), x + 148, y, 210);
    y += 30;
    label(p, tr(L"速さ"), x, y, 70);
    HWND speed = slider(p, x + 72, y, 200, 25, 400);
    HWND speedLabel = label(p, L"", x + 278, y, 80);
    B.items.push_back({speed, [=](const PointerSettings& s) {
                           const MacroDef* m = selected(s);
                           int v = m ? m->speed : 100;
                           sliderSet(speed, v);
                           setText(speedLabel, fmt(L"%.0f %%", v));
                       },
                       [=](PointerSettings& s) {
                           if (MacroDef* m = selectedMut(s)) {
                               m->speed = sliderGet(speed);
                               setText(speedLabel, fmt(L"%.0f %%", m->speed));
                           }
                       },
                       [=](const PointerSettings& s) { EnableWindow(speed, selected(s) != nullptr); }});
    y += 32;
    HWND add = button(p, tr(L"追加"), x, y, 80);
    actions_[add] = [this] { macroAdd(); };
    HWND del = button(p, tr(L"削除"), x + 86, y, 80);
    actions_[del] = [this] { macroDelete(); };
    macroRun_ = button(p, tr(L"実行"), x + 172, y, 86);
    actions_[macroRun_] = [this] { macroRunSelected(); };
    macroRecord_ = button(p, tr(L"記録"), x + 264, y, 94);
    actions_[macroRecord_] = [this] { macroRecordToggle(); };
    B.items.push_back({nullptr, nullptr, nullptr, [=, this](const PointerSettings& s) {
                           bool has = selected(s) != nullptr;
                           EnableWindow(del, has);
                           EnableWindow(macroRun_, has);
                           EnableWindow(add, s.macro.macros.size() < kMaxMacros);
                           updateMacroButtons();
                       }});

    y = listTop + 160;
    label(p, tr(L"手順（1 行に 1 つ）"), 12, y, 200);
    macroError_ = label(p, L"", 216, y, 336);
    notes_.insert(macroError_);
    y += 24;
    macroScript_ = scoped(layout_.add(p, WC_EDITW, L"",
                                      WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE | ES_WANTRETURN |
                                          ES_AUTOVSCROLL | ES_AUTOHSCROLL,
                                      WS_EX_CLIENTEDGE, 12, y, 540, 150, nextId_++));
    SendMessageW(macroScript_, EM_SETLIMITTEXT, 400000, 0);
    applyMonoFont();
    B.items.push_back({macroScript_,
                       [=, this](const PointerSettings& s) {
                           const MacroDef* m = selected(s);
                           std::wstring text = m ? toEditText(m->script) : L"";
                           if (getText(macroScript_) != text) SetWindowTextW(macroScript_, text.c_str());
                       },
                       [=, this](PointerSettings& s) {
                           if (MacroDef* m = selectedMut(s)) m->script = fromEditText(getText(macroScript_));
                       },
                       [=, this](const PointerSettings& s) {
                           const MacroDef* m = selected(s);
                           EnableWindow(macroScript_, m != nullptr);
                           if (!m) {
                               setText(macroError_, tr(L"「追加」でマクロを作るか、「記録」で操作を記録します。"));
                               return;
                           }
                           MacroParseResult r = parseMacro(m->script);
                           setText(macroError_, r.ok ? trf(L"手順 %1 個 - 実行できます", {std::to_wstring(r.steps.size())})
                                                     : macroErrorText(r));
                       }});
    y += 156;
    macroInsert_ = combo(p, 12, y, 300, {});
    for (const auto& st : stepTemplates()) comboAdd(macroInsert_, st.name);
    comboSelect(macroInsert_, 0);
    HWND ins = button(p, tr(L"手順を挿入"), 320, y - 1, 120);
    actions_[ins] = [this] { macroInsertStep(); };
    y += 34;
    note(p,
         tr(L"書き方: click left / double / down left / up left / move X Y / moveby X Y / wheel 3 / keys Ctrl+C / "
            L"text 文字 / wait 500 / wait 300-800 / repeat 5 … end / return / center。# から後はメモです。"
            L"座標は画面の左上が 0, 0 のピクセルです（「記録」すると確認できます）。"),
         12, y, 540, 72);
    y += 80;

    // ---- more mouse functions
    header(p, tr(L"そのほか"), 12, y, 540);
    y += 26;
    bindCheck(B, check(p, tr(L"このマウスのほかのボタンを押したら、実行中のオートクリック・マクロを止める"), 12, y, 540),
              [](auto& s) -> auto& { return s.macro.stopOnButton; });
    y += 30;
    label(p, tr(L"精密移動の速さ"), 12, y, 126);
    HWND prec = slider(p, 140, y, 300, 5, 100);
    bindSlider(B, prec, label(p, L"", 448, y, 104), [](auto& s) -> auto& { return s.macro.precisionPercent; }, 1.0,
               [](double v) { return fmt(L"%.0f %%", v); });
    y += 30;
    note(p,
         tr(L"「ボタン」ページでは「ドラッグロック」（押すたびに左ボタンを押したまま/離す）と、"
            L"「押している間ゆっくり動かす（精密移動）」も割り当てられます。"
            L"安全のため、自動操作は管理者として実行中のウィンドウには送られません。"),
         12, y, 540, 54);
    emptyNote(p, {Feature::Macros}, 220);
}

// The steps are easier to read in a fixed-width face (again after a DPI change).
void MainWindow::applyMonoFont() {
    if (!macroScript_) return;
    LOGFONTW lf{};
    lf.lfHeight = -layout_.px(13);
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfQuality = CLEARTYPE_QUALITY;
    wcscpy_s(lf.lfFaceName, L"Consolas");
    HFONT f = CreateFontIndirectW(&lf);
    if (!f) return;
    SendMessageW(macroScript_, WM_SETFONT, reinterpret_cast<WPARAM>(f), TRUE);
    if (monoFont_) DeleteObject(monoFont_);
    monoFont_ = f;
}

void MainWindow::fillMacroList() {
    if (!macroList_) return;
    // Another mouse: start at its first macro.
    const Row* row = currentRow();
    std::string key = row && !row->global ? row->key : std::string();
    if (key != macroListKey_) {
        macroListKey_ = key;
        selectedMacro_ = 0;
    }
    SendMessageW(macroList_, WM_SETREDRAW, FALSE, 0);
    SendMessageW(macroList_, LB_RESETCONTENT, 0, 0);
    const auto& list = current_.macro.macros;
    for (size_t i = 0; i < list.size(); ++i) {
        std::wstring text = list[i].name.empty() ? trf(L"マクロ %1", {std::to_wstring(i + 1)}) : widen(list[i].name);
        SendMessageW(macroList_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str()));
    }
    if (selectedMacro_ >= static_cast<int>(list.size())) selectedMacro_ = static_cast<int>(list.size()) - 1;
    if (selectedMacro_ < 0 && !list.empty()) selectedMacro_ = 0;
    SendMessageW(macroList_, LB_SETCURSEL, static_cast<WPARAM>(selectedMacro_), 0);
    SendMessageW(macroList_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(macroList_, nullptr, TRUE);
}

void MainWindow::onMacroPicked() {
    int i = static_cast<int>(SendMessageW(macroList_, LB_GETCURSEL, 0, 0));
    if (i < 0 || i == selectedMacro_) return;
    selectedMacro_ = i;
    loadCurrent();
}

void MainWindow::macroAdd() {
    const Row* row = currentRow();
    if (!row || row->global || !row->editable || current_.macro.macros.size() >= kMaxMacros) return;
    MacroDef m;
    m.name = narrow(trf(L"マクロ %1", {std::to_wstring(current_.macro.macros.size() + 1)}));
    m.script = "click left\nwait 500\n";
    current_.macro.macros.push_back(m);
    selectedMacro_ = static_cast<int>(current_.macro.macros.size()) - 1;
    commitPointer();
    loadCurrent();
    SetFocus(macroScript_);
}

void MainWindow::macroDelete() {
    const Row* row = currentRow();
    auto& list = current_.macro.macros;
    if (!row || row->global || !row->editable || selectedMacro_ < 0 || selectedMacro_ >= static_cast<int>(list.size())) {
        return;
    }
    std::wstring name = widen(list[static_cast<size_t>(selectedMacro_)].name);
    if (MessageBoxW(hwnd_, trf(L"マクロ「%1」を削除しますか？", {name}).c_str(), L"MultiMouse",
                    MB_ICONQUESTION | MB_YESNO | MB_DEFBUTTON2) != IDYES) {
        return;
    }
    list.erase(list.begin() + selectedMacro_);
    if (selectedMacro_ >= static_cast<int>(list.size())) selectedMacro_ = static_cast<int>(list.size()) - 1;
    commitPointer();
    loadCurrent();
}

void MainWindow::macroRunSelected() {
    const Row* row = currentRow();
    if (!row || row->global) return;
    if (selectedMacro_ < 0 || selectedMacro_ >= static_cast<int>(current_.macro.macros.size())) return;
    MacroParseResult r = parseMacro(current_.macro.macros[static_cast<size_t>(selectedMacro_)].script);
    if (!r.ok) {
        MessageBoxW(hwnd_, macroErrorText(r).c_str(), L"MultiMouse", MB_ICONWARNING);
        return;
    }
    engine_.toggleMacro(row->key, selectedMacro_);
}

void MainWindow::macroRecordToggle() {
    const Row* row = currentRow();
    if (!row || row->global || !row->editable) return;
    MacroState st = engine_.macroState();
    if (!st.recording.empty()) {
        engine_.stopMacroRecording();
        return;
    }
    if (current_.macro.macros.empty()) macroAdd();
    engine_.startMacroRecording(row->key, selectedMacro_);
    tray_.balloon(tr(L"マクロの記録"),
                  tr(L"このマウスで操作すると記録されます。終わったら「記録を終了」を押すか、停止キーを押してください。"
                     L"MultiMouse の画面でのクリックは記録されません。"));
}

void MainWindow::macroInsertStep() {
    int i = comboSelected(macroInsert_);
    const auto& steps = stepTemplates();
    if (i < 0 || i >= static_cast<int>(steps.size()) || !IsWindowEnabled(macroScript_)) return;
    // Insert on a line of its own at the caret.
    DWORD start = 0, end = 0;
    SendMessageW(macroScript_, EM_GETSEL, reinterpret_cast<WPARAM>(&start), reinterpret_cast<LPARAM>(&end));
    std::wstring text = getText(macroScript_);
    std::wstring ins = steps[static_cast<size_t>(i)].text;
    if (start > 0 && start <= text.size() && text[start - 1] != L'\n') ins = L"\r\n" + ins;
    if (end >= text.size() || text[end] != L'\r') ins += L"\r\n";
    SendMessageW(macroScript_, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(ins.c_str()));
    SetFocus(macroScript_);
}

void MainWindow::updateMacroButtons() {
    if (!macroRun_) return;
    const Row* row = currentRow();
    std::string key = row && !row->global ? row->key : std::string();
    MacroState st = engine_.macroState();
    bool autoRunning = std::find(st.autoClicking.begin(), st.autoClicking.end(), key) != st.autoClicking.end();
    setText(autoClickRun_, autoRunning ? tr(L"オートクリックを止める") : tr(L"オートクリックを今すぐ開始"));
    bool macroRunning = std::find(st.macros.begin(), st.macros.end(), std::make_pair(key, selectedMacro_)) != st.macros.end();
    setText(macroRun_, macroRunning ? tr(L"停止") : tr(L"実行"));
    bool recording = !st.recording.empty();
    setText(macroRecord_, recording ? tr(L"記録を終了") : tr(L"記録"));
    EnableWindow(macroRecord_, row && !row->global && (row->editable || recording));
}

void MainWindow::onMacroRecorded(MacroRecording* raw) {
    std::unique_ptr<MacroRecording> r(raw);
    updateMacroButtons();
    if (!r) return;
    if (r->script.empty()) {
        tray_.balloon(tr(L"マクロの記録"), tr(L"何も記録されませんでした。"));
        return;
    }
    int lines = static_cast<int>(std::count(r->script.begin(), r->script.end(), '\n'));
    int index = r->macro;
    modifyPointer(r->pointerKey, [&](PointerSettings& s) {
        if (index >= 0 && index < static_cast<int>(s.macro.macros.size())) {
            s.macro.macros[static_cast<size_t>(index)].script = r->script;
        } else if (s.macro.macros.size() < kMaxMacros) {
            MacroDef m;
            m.name = narrow(trf(L"記録 %1", {std::to_wstring(s.macro.macros.size() + 1)}));
            m.script = r->script;
            s.macro.macros.push_back(m);
        }
    });
    tray_.balloon(tr(L"マクロの記録"), trf(L"記録した操作を保存しました（%1 行）。「実行」で再生できます。", {std::to_wstring(lines)}));
}

}  // namespace mm::ui
