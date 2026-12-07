#include "core/Features.h"

#include <algorithm>
#include <atomic>

#include "core/Json.h"

namespace mm {

namespace {

const FeatureInfo kFeatures[] = {
    {Feature::Diagnostics, "diagnostics", FeatureGroup::Maintenance, "診断レポート", "Diagnostic report",
     "ログ・設定・デバイス一覧・環境情報を1つのzipにまとめます（不具合の報告用）。",
     "Collects the log, settings, device list and system information into one zip (for bug reports).", true, false},
    {Feature::DeviceTest, "device-test", FeatureGroup::Maintenance, "デバイステスト", "Device test",
     "各デバイスのボタン・移動量・報告レート・ペンの状態をリアルタイムに表示します。",
     "Shows each device's buttons, movement, report rate and pen state live.", true, false},
    {Feature::Updates, "updates", FeatureGroup::Maintenance, "更新の確認", "Update check",
     "新しいバージョンを確認して更新します（補助サービスのコピーも更新）。ファイルからの更新にも対応。",
     "Checks for a new version and updates (including the helper service's copy). Updating from a file is supported too.",
     true, false},
    {Feature::Backup, "backup", FeatureGroup::Maintenance, "設定のバックアップと復元", "Settings backup and restore",
     "設定を自動でバックアップし、ファイルへの書き出し・読み込みや以前の状態への復元ができます。",
     "Backs up the settings automatically; export, import and restore earlier states.", true, false},

    {Feature::ButtonMapping, "button-mapping", FeatureGroup::Pointer, "ボタンの割り当て", "Button remapping",
     "デバイスごとにボタンへ別のボタン・キー操作（コピー・貼り付け・戻る等）を割り当てます。",
     "Assigns other buttons or key actions (copy, paste, back ...) to each device's buttons.", true, false},
    {Feature::Gestures, "gestures", FeatureGroup::Pointer, "マウスジェスチャー", "Mouse gestures",
     "ボタンを押したまま動かした形（←・↓→など）で戻る・タブを閉じる等を実行します。",
     "Draw a shape (left, down-right ...) while holding a button to go back, close a tab and more.", true, false},
    {Feature::ScrollInvert, "scroll-invert", FeatureGroup::Pointer, "スクロールの反転", "Scroll inversion",
     "ホイールの向きをデバイスごとに反転します（ナチュラルスクロール）。",
     "Reverses the wheel per device (natural scrolling).", true, false},
    {Feature::Autoscroll, "autoscroll", FeatureGroup::Pointer, "自動スクロール", "Autoscroll",
     "中ボタンなどを押してポインタを動かした方向へ連続スクロールします（どのアプリでも）。",
     "Press the middle (or another) button and move to scroll continuously, in any application.", true, false},
    {Feature::ScreenEdges, "screen-edges", FeatureGroup::Pointer, "画面端の動作", "Screen edge behaviour",
     "画面の端で反対側へ回り込む・モニターの境目で引っかかる動作を設定できます。",
     "Wrap around to the opposite edge, or make monitor borders sticky.", true, false},
    {Feature::CurveEditor, "curve-editor", FeatureGroup::Pointer, "加速カーブの編集", "Acceleration curve editor",
     "移動速度と倍率のカーブを自由に描けます（縦横別々も可能）。",
     "Draw your own speed-to-gain curve (separately for X and Y if you like).", true, false},
    {Feature::Gather, "gather", FeatureGroup::Pointer, "ポインタを集める・呼び出す", "Gather and summon pointers",
     "ホットキーで全ポインタを今のカーソルの画面に集めます。個別の呼び出しも可能です。",
     "A hotkey gathers every pointer on the screen with the cursor; single pointers can be summoned too.", true,
     false},

    {Feature::ViewOnly, "view-only", FeatureGroup::Collaboration, "見るだけのポインタ", "View-only pointers",
     "動かして指し示すだけで、クリックやスクロールはしないポインタにできます。",
     "Pointers that point and are seen, but never click or scroll.", true, false},
    {Feature::Annotation, "annotation", FeatureGroup::Collaboration, "画面への書き込み", "Screen annotation",
     "ホットキーで書き込みモードにし、各ポインタの色で画面に線を描けます。",
     "A hotkey starts drawing mode: every pointer draws on the screen in its own colour.", true, false},
    {Feature::Spotlight, "spotlight", FeatureGroup::Collaboration, "スポットライトと拡大鏡", "Spotlight and magnifier",
     "ポインタの周りだけを明るくしたり、ポインタの周りを拡大表示したりします。",
     "Darkens everything but the area around the pointers, or magnifies the area around a pointer.", true, false},
    {Feature::Priority, "priority", FeatureGroup::Collaboration, "優先ポインタ", "Priority pointer",
     "先生用などの優先ポインタを使っている間（またはロック中）は他のポインタのクリックを止めます。",
     "While a priority (teacher) pointer is used, or while locked, the other pointers cannot click.", true, false},
    {Feature::KeyboardPairing, "keyboard-pairing", FeatureGroup::Collaboration, "キーボードのペアリング（実験的）",
     "Keyboard pairing (experimental)",
     "キーボードとポインタを組にし、そのキーボードの入力をポインタのウィンドウへ送ります。",
     "Pairs a keyboard with a pointer: that keyboard types into the pointer's window.", false, true},
    {Feature::OwnerIndicator, "owner-indicator", FeatureGroup::Collaboration, "実カーソルの持ち主表示",
     "Real cursor owner indicator",
     "どのポインタが実際のカーソルを持っているか、タッチに変換・無視されたクリックを表示します。",
     "Shows which pointer owns the real cursor, and clicks that became touch or were dropped.", true, false},

    {Feature::PenPressure, "pen-pressure", FeatureGroup::PenTouch, "筆圧サイズ・消しゴム表示", "Pressure size and eraser look",
     "ペンの筆圧でポインタの大きさを変え、消しゴム側は消しゴムの形で表示します。",
     "The pen pointer grows with the pressure; the eraser end looks like an eraser.", true, false},
    {Feature::PenPriority, "pen-priority", FeatureGroup::PenTouch, "ペン優先", "Pen priority",
     "ペンを使っている間、マウスのポインタを薄くしたりクリックを止めたりします。",
     "While a pen is used, mouse pointers fade or cannot click.", true, false},
    {Feature::TouchOptions, "touch-options", FeatureGroup::PenTouch, "タッチの扱い", "Touch options",
     "指ごとのポインタ表示や、ペン使用中のタッチ（手のひら）を無視する設定です。",
     "A pointer per finger, and ignoring touch (palms) while a pen is used.", true, false},
    {Feature::Gamepad, "gamepad", FeatureGroup::PenTouch, "ゲームパッドをポインタに", "Gamepad as a pointer",
     "Xbox 互換のコントローラーをポインタとして使えます（スティックで移動、ボタンでクリック）。",
     "Use an Xbox compatible controller as a pointer (stick moves, buttons click).", true, false},

    {Feature::AutoHide, "auto-hide", FeatureGroup::Accessibility, "自動で隠す", "Auto-hide",
     "しばらく動かさないポインタを隠し、動かすと再び表示します。",
     "Hides a pointer that has not moved for a while; it comes back when moved.", true, false},
    {Feature::DwellClick, "dwell-click", FeatureGroup::Accessibility, "滞留クリック", "Dwell click",
     "ポインタを一定時間止めるとクリックします（ボタンを押しにくい方向け）。",
     "Clicks when the pointer rests for a moment (for people who cannot press buttons easily).", true, false},
    {Feature::ClickSounds, "click-sounds", FeatureGroup::Accessibility, "クリック音", "Click sounds",
     "ポインタごとに違う音でクリックを知らせます。",
     "Each pointer clicks with its own sound.", true, false},

    {Feature::Profiles, "profiles", FeatureGroup::Other, "プロファイル", "Profiles",
     "設定一式に名前を付けて保存し、切り替えられます（授業用・個人用など）。",
     "Save complete settings under a name and switch between them.", true, false},
    {Feature::AppProfiles, "app-profiles", FeatureGroup::Other, "アプリ別の自動切り替え", "Per application profiles",
     "前面のアプリに合わせてプロファイルを自動で切り替えます。",
     "Switches the profile automatically for the application in front.", true, false},
    {Feature::CaptureHide, "capture-hide", FeatureGroup::Other, "録画・画面共有での非表示", "Hide from screen capture",
     "選んだポインタを録画や画面共有に映らないようにします（Windows 10 2004 以降）。",
     "Keeps chosen pointers out of screen recordings and screen sharing (Windows 10 2004+).", true, false},

    {Feature::Macros, "macros", FeatureGroup::Automation, "オートクリッカーとマクロ", "Auto clicker and macros",
     "マウスごとのオートクリッカー、クリック・移動・ホイール・キー操作を記録して再生するマクロ、"
     "ドラッグロック、押している間だけゆっくり動かす精密移動ボタンをまとめて追加します。",
     "Adds a per-mouse auto clicker, macros that record and play back clicks, movement, the wheel and keys, "
     "drag lock, and a precision button that slows the pointer while held.",
     true, false},
};
static_assert(sizeof(kFeatures) / sizeof(kFeatures[0]) == static_cast<size_t>(kFeatureCount), "feature table");

std::atomic<unsigned long long> g_installed{(1ULL << kFeatureCount) - 1};

unsigned long long bit(Feature f) { return 1ULL << static_cast<int>(f); }

}  // namespace

const FeatureInfo& featureInfo(Feature f) {
    int i = static_cast<int>(f);
    if (i < 0 || i >= kFeatureCount) i = 0;
    return kFeatures[i];
}

const FeatureInfo* featureByKey(std::string_view key) {
    for (const auto& f : kFeatures) {
        if (key == f.key) return &f;
    }
    return nullptr;
}

const char* groupName(FeatureGroup g, bool en) {
    switch (g) {
        case FeatureGroup::Maintenance: return en ? "Maintenance and troubleshooting" : "メンテナンス・トラブル対策";
        case FeatureGroup::Pointer: return en ? "Pointer operation" : "ポインタ操作";
        case FeatureGroup::Collaboration: return en ? "Collaboration and presentation" : "共同作業・発表";
        case FeatureGroup::PenTouch: return en ? "Pen, touch and gamepad" : "ペン・タッチ・ゲームパッド";
        case FeatureGroup::Accessibility: return en ? "Accessibility" : "アクセシビリティ";
        case FeatureGroup::Other: return en ? "Other" : "その他";
        case FeatureGroup::Automation: return en ? "Automation (auto clicker and macros)" : "自動操作（オートクリッカー・マクロ）";
    }
    return "";
}

void setInstalledFeatures(const std::vector<Feature>& features) {
    unsigned long long mask = 0;
    for (Feature f : features) mask |= bit(f);
    g_installed = mask;
}

void setAllFeaturesInstalled() { g_installed = (1ULL << kFeatureCount) - 1; }

bool featureInstalled(Feature f) { return (g_installed.load() & bit(f)) != 0; }

bool allFeaturesInstalled() { return g_installed.load() == (1ULL << kFeatureCount) - 1; }

bool featureOn(const GlobalSettings& g, Feature f) {
    if (!featureInstalled(f)) return false;
    const char* key = featureInfo(f).key;
    return std::find(g.disabledFeatures.begin(), g.disabledFeatures.end(), key) == g.disabledFeatures.end();
}

void setFeatureDisabled(GlobalSettings& g, Feature f, bool disabled) {
    std::string key = featureInfo(f).key;
    auto it = std::find(g.disabledFeatures.begin(), g.disabledFeatures.end(), key);
    if (disabled && it == g.disabledFeatures.end()) g.disabledFeatures.push_back(key);
    if (!disabled && it != g.disabledFeatures.end()) g.disabledFeatures.erase(it);
}

bool InstallManifest::hasComponent(std::string_view c) const {
    return std::find(components.begin(), components.end(), c) != components.end();
}

std::string serializeInstallManifest(const InstallManifest& m) {
    json::Value root = json::Value::object();
    root.set("version", m.version);
    root.set("scope", m.scope);
    json::Value f = json::Value::array();
    for (Feature x : m.features) f.push(featureInfo(x).key);
    root.set("features", f);
    json::Value c = json::Value::array();
    for (const auto& x : m.components) c.push(x);
    root.set("components", c);
    json::Value o = json::Value::array();
    for (const auto& x : m.offered) o.push(x);
    root.set("offered", o);
    return json::serialize(root);
}

bool parseInstallManifest(std::string_view text, InstallManifest& out) {
    json::ParseResult r = json::parse(text);
    if (!r.ok || !r.value.isObject()) return false;
    InstallManifest m;
    m.version = r.value["version"].asString();
    m.scope = r.value["scope"].asString("machine");
    for (const auto& v : r.value["features"].asArray()) {
        if (const FeatureInfo* fi = featureByKey(v.asString())) {
            if (std::find(m.features.begin(), m.features.end(), fi->id) == m.features.end()) m.features.push_back(fi->id);
        }
    }
    for (const auto& v : r.value["components"].asArray()) {
        if (v.isString() && !v.str().empty()) m.components.push_back(v.str());
    }
    for (const auto& v : r.value["offered"].asArray()) {
        if (v.isString() && !v.str().empty()) m.offered.push_back(v.str());
    }
    out = std::move(m);
    return true;
}

std::vector<Feature> parseFeatureList(std::string_view list) {
    std::vector<Feature> out;
    size_t pos = 0;
    while (pos <= list.size()) {
        size_t comma = list.find(',', pos);
        if (comma == std::string_view::npos) comma = list.size();
        std::string_view item = list.substr(pos, comma - pos);
        while (!item.empty() && item.front() == ' ') item.remove_prefix(1);
        while (!item.empty() && item.back() == ' ') item.remove_suffix(1);
        if (item == "all") {
            for (const auto& f : kFeatures) {
                if (std::find(out.begin(), out.end(), f.id) == out.end()) out.push_back(f.id);
            }
        } else if (const FeatureInfo* fi = featureByKey(item)) {
            if (std::find(out.begin(), out.end(), fi->id) == out.end()) out.push_back(fi->id);
        }
        pos = comma + 1;
    }
    return out;
}

std::string joinFeatureList(const std::vector<Feature>& features) {
    std::string s;
    for (Feature f : features) {
        if (!s.empty()) s += ',';
        s += featureInfo(f).key;
    }
    return s;
}

std::vector<Feature> defaultFeatureSelection() {
    std::vector<Feature> out;
    for (const auto& f : kFeatures) {
        if (f.defaultOn) out.push_back(f.id);
    }
    return out;
}

std::vector<std::string> allFeatureKeys() {
    std::vector<std::string> out;
    for (const auto& f : kFeatures) out.emplace_back(f.key);
    return out;
}

std::vector<Feature> featuresAfterUpdate(const InstallManifest& previous) {
    std::vector<Feature> out = previous.features;
    // Manifests without the list were written before any feature was added.
    if (previous.offered.empty()) return out;
    for (const auto& f : kFeatures) {
        bool known = std::find(previous.offered.begin(), previous.offered.end(), f.key) != previous.offered.end();
        if (!known && f.defaultOn && std::find(out.begin(), out.end(), f.id) == out.end()) out.push_back(f.id);
    }
    return out;
}

}  // namespace mm
