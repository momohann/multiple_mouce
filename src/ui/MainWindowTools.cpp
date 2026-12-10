// Settings window tools: profiles and per application rules, settings backups,
// the diagnostic report, the update check and the device test window.
#include "platform/Win.h"

#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <ctime>
#include <memory>

#include "core/Json.h"
#include "core/Lang.h"
#include "core/Profiles.h"
#include "core/Sha256.h"
#include "core/Version.h"
#include "core/Zip.h"
#include "platform/Autostart.h"
#include "platform/Log.h"
#include "platform/Maintenance.h"
#include "platform/Monitors.h"
#include "platform/SecureDesktop.h"
#include "platform/ShellOpen.h"
#include "platform/Tr.h"
#include "ui/Bindings.h"
#include "ui/MainWindow.h"

namespace mm::ui {

namespace {
std::string trimmed(const std::wstring& w) {
    std::string s = narrow(w);
    size_t a = s.find_first_not_of(" \t\r\n");
    size_t b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

std::wstring knownFolder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::wstring s;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p) s = p;
    CoTaskMemFree(p);
    return s;
}

// Open / save dialogs. `filter` uses '|' between parts ("名前|*.json").
bool fileDialog(HWND owner, bool save, const std::wstring& filter, const std::wstring& dir, const std::wstring& defExt,
                std::wstring& path) {
    std::wstring f = filter + L"||";
    for (auto& c : f) {
        if (c == L'|') c = L'\0';
    }
    wchar_t buf[MAX_PATH] = {};
    wcsncpy_s(buf, path.c_str(), _TRUNCATE);
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = f.c_str();
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrInitialDir = dir.empty() ? nullptr : dir.c_str();
    ofn.lpstrDefExt = defExt.empty() ? nullptr : defExt.c_str();
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    BOOL ok = save ? GetSaveFileNameW(&ofn) : GetOpenFileNameW(&ofn);
    if (!ok) return false;
    path = buf;
    return true;
}

std::string safeVersion(const std::string& v) {
    std::string out;
    for (char c : v) {
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' || c == '-') {
            out.push_back(c);
        }
    }
    return out.substr(0, 32);
}

std::string boolText(bool b) { return b ? "yes" : "no"; }

// %LOCALAPPDATA%\MultiMouse\Updates (created on demand); empty if unavailable.
std::wstring updateDownloadDir() {
    std::wstring base = knownFolder(FOLDERID_LocalAppData);
    if (base.empty()) return {};
    std::wstring dir = base + L"\\MultiMouse";
    CreateDirectoryW(dir.c_str(), nullptr);
    dir += L"\\Updates";
    CreateDirectoryW(dir.c_str(), nullptr);
    DWORD attr = GetFileAttributesW(dir.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY) || (attr & FILE_ATTRIBUTE_REPARSE_POINT)) {
        return {};
    }
    return dir;
}

void removeOldDownloads(const std::wstring& dir, const std::wstring& keep) {
    if (dir.empty()) return;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\MultiMouse-*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    // Files of the version being downloaded start with the same name as `keep`
    // ("MultiMouse-0.5.1.exe", "MultiMouse-0.5.1-lang-en.txt").
    std::wstring keepStem = keep.substr(0, keep.find_last_of(L'.'));
    do {
        std::wstring path = dir + L"\\" + fd.cFileName;
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && _wcsnicmp(path.c_str(), keepStem.c_str(), keepStem.size()) != 0) {
            DeleteFileW(path.c_str());  // fails harmlessly while a setup is still running
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

// No install.json next to the program: a portable copy, which updates itself from the
// portable branch instead of running the setup.
// Looks at the user's own copy, not at the helper service's copy this may be.
bool isPortableCopy() {
    std::wstring exe = autostart::preferredExe();
    std::wstring manifest = exe.substr(0, exe.find_last_of(L'\\')) + L"\\install.json";
    return GetFileAttributesW(manifest.c_str()) == INVALID_FILE_ATTRIBUTES;
}

// The only files besides MultiMouse.exe a portable update may replace.
bool portableUpdateFile(const std::string& path) { return path == "lang/en.txt"; }

bool readHandle(HANDLE h, std::string& out, size_t maxBytes) {
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(h, &size) || size.QuadPart < 0 || static_cast<unsigned long long>(size.QuadPart) > maxBytes) {
        return false;
    }
    out.resize(static_cast<size_t>(size.QuadPart));
    size_t done = 0;
    while (done < out.size()) {
        DWORD chunk = static_cast<DWORD>(std::min<size_t>(out.size() - done, 1u << 20));
        DWORD got = 0;
        if (!ReadFile(h, out.data() + done, chunk, &got, nullptr) || got == 0) return false;
        done += got;
    }
    return true;
}
}  // namespace

// ====================================================================== profiles

void MainWindow::refreshProfiles() {
    if (!profileList_) return;
    bool old = loading_;
    loading_ = true;
    std::string keep = selectedProfile();
    profileNames_.clear();
    for (const auto& p : snapshot_.profiles) profileNames_.push_back(p.name);
    const std::string& active = snapshot_.global.activeProfile;
    if (keep.empty()) keep = active;

    SendMessageW(profileList_, LB_RESETCONTENT, 0, 0);
    int sel = -1;
    for (size_t i = 0; i < profileNames_.size(); ++i) {
        std::wstring t = widen(profileNames_[i]);
        if (profileNames_[i] == active) t += tr(L"（使用中）");
        SendMessageW(profileList_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(t.c_str()));
        if (profileNames_[i] == keep) sel = static_cast<int>(i);
    }
    SendMessageW(profileList_, LB_SETCURSEL, static_cast<WPARAM>(sel), 0);
    setText(profileStatus_, active.empty() ? std::wstring(tr(L"使用中のプロファイル: なし"))
                                           : trf(L"使用中のプロファイル: %1", {widen(active)}));

    std::wstring ruleSel = getText(ruleProfile_);
    SendMessageW(ruleProfile_, CB_RESETCONTENT, 0, 0);
    int rs = profileNames_.empty() ? -1 : 0;
    for (size_t i = 0; i < profileNames_.size(); ++i) {
        comboAdd(ruleProfile_, widen(profileNames_[i]).c_str());
        if (widen(profileNames_[i]) == ruleSel) rs = static_cast<int>(i);
    }
    comboSelect(ruleProfile_, rs);

    SendMessageW(ruleFallback_, CB_RESETCONTENT, 0, 0);
    comboAdd(ruleFallback_, tr(L"切り替えない"));
    int fs = 0;
    for (size_t i = 0; i < profileNames_.size(); ++i) {
        comboAdd(ruleFallback_, widen(profileNames_[i]).c_str());
        if (profileNames_[i] == global_.ruleFallbackProfile) fs = static_cast<int>(i) + 1;
    }
    comboSelect(ruleFallback_, fs);
    fillRuleList();
    loading_ = old;
}

std::string MainWindow::selectedProfile() const {
    if (!profileList_) return {};
    int i = static_cast<int>(SendMessageW(profileList_, LB_GETCURSEL, 0, 0));
    return i >= 0 && i < static_cast<int>(profileNames_.size()) ? profileNames_[static_cast<size_t>(i)] : std::string();
}

namespace {
// Everything that decides which hotkeys App::registerHotkeys registers.
std::string hotkeySignature(const AppConfig& c) {
    const GlobalSettings& g = c.global;
    std::string s;
    for (const std::string* k : {&g.toggleHotkey, &g.highlightHotkey, &g.identifyHotkey, &g.menuHotkey, &g.gatherHotkey,
                                 &g.annotateHotkey, &g.spotlightHotkey, &g.magnifierHotkey, &g.lockOthersHotkey,
                                 &g.macroStopHotkey}) {
        s += *k;
        s += '\n';
    }
    for (const std::string& f : g.disabledFeatures) s += f + ',';
    s += '\n';
    for (const MacroHotkey& h : macroHotkeys(c)) s += h.pointerKey + '\t' + std::to_string(h.macro) + '\t' + h.hotkey + '\n';
    return s;
}
}  // namespace

void MainWindow::setMacroHotkeys(std::vector<MacroHotkey> list) {
    macroHotkeys_ = std::move(list);
    hotkeySig_ = hotkeySignature(store_.snapshot());
}

void MainWindow::refreshHotkeysIfChanged() {
    if (hotkeySignature(store_.snapshot()) != hotkeySig_ && onHotkeysChanged) onHotkeysChanged();
}

void MainWindow::reloadAll() {
    snapshot_ = store_.snapshot();
    global_ = snapshot_.global;
    refreshList();
    loadCurrent();
    fillTagCombo();
    refreshProfiles();
    applyFeatureVisibility();
    updateStatusText();
    refreshHotkeysIfChanged();
}

void MainWindow::profileSwitch(const std::string& name) {
    if (name.empty() || name == snapshot_.global.activeProfile) return;
    bool ok = false;
    store_.modify([&](AppConfig& c) { ok = switchProfile(c, name); }, hwnd_);
    if (!ok) return;
    logf("profile: switched to %s", name.c_str());
    reloadAll();
    scheduleSave();
}

void MainWindow::profileSaveNew() {
    std::string name = trimmed(getText(profileName_));
    if (name.empty()) {
        for (int i = static_cast<int>(snapshot_.profiles.size()) + 1;; ++i) {
            name = narrow(trf(L"プロファイル %1", {std::to_wstring(i)}));
            if (!findProfile(snapshot_, name)) break;
        }
    }
    if (findProfile(snapshot_, name) &&
        MessageBoxW(hwnd_, trf(L"「%1」はすでにあります。今の設定で上書きしますか？", {widen(name)}).c_str(), L"MultiMouse",
                    MB_OKCANCEL | MB_ICONQUESTION) != IDOK) {
        return;
    }
    store_.modify([&](AppConfig& c) { saveProfileAs(c, name); }, hwnd_);
    setText(profileName_, L"");
    reloadAll();
    scheduleSave();
}

void MainWindow::profileOverwrite() {
    std::string name = selectedProfile();
    if (name.empty()) return;
    if (MessageBoxW(hwnd_, trf(L"「%1」を今の設定で上書きしますか？", {widen(name)}).c_str(), L"MultiMouse",
                    MB_OKCANCEL | MB_ICONQUESTION) != IDOK) {
        return;
    }
    store_.modify([&](AppConfig& c) { saveProfileAs(c, name); }, hwnd_);
    reloadAll();
    scheduleSave();
}

void MainWindow::profileRename() {
    std::string from = selectedProfile();
    std::string to = trimmed(getText(profileName_));
    if (from.empty() || to.empty() || from == to) {
        MessageBoxW(hwnd_, tr(L"一覧でプロファイルを選び、「名前」に新しい名前を入力してください。"), L"MultiMouse",
                    MB_ICONINFORMATION);
        return;
    }
    bool ok = false;
    store_.modify([&](AppConfig& c) { ok = renameProfile(c, from, to); }, hwnd_);
    if (!ok) {
        MessageBoxW(hwnd_, tr(L"その名前は使えません（同じ名前のプロファイルがあります）。"), L"MultiMouse", MB_ICONWARNING);
        return;
    }
    setText(profileName_, L"");
    reloadAll();
    scheduleSave();
}

void MainWindow::profileDelete() {
    std::string name = selectedProfile();
    if (name.empty()) return;
    if (MessageBoxW(hwnd_,
                    trf(L"プロファイル「%1」を削除しますか？\n（今の設定はそのまま残ります。このプロファイルを使う自動切り替えも削除されます）",
                        {widen(name)})
                        .c_str(),
                    L"MultiMouse", MB_OKCANCEL | MB_ICONQUESTION) != IDOK) {
        return;
    }
    store_.modify([&](AppConfig& c) { deleteProfile(c, name); }, hwnd_);
    reloadAll();
    scheduleSave();
}

void MainWindow::profileDetach() {
    store_.modify([](AppConfig& c) {
        syncActiveProfile(c);
        c.global.activeProfile.clear();
    }, hwnd_);
    reloadAll();
    scheduleSave();
}

void MainWindow::fillRuleList() {
    if (!ruleList_) return;
    int sel = ListView_GetNextItem(ruleList_, -1, LVNI_SELECTED);
    ListView_DeleteAllItems(ruleList_);
    for (size_t i = 0; i < snapshot_.appRules.size(); ++i) {
        const AppRule& r = snapshot_.appRules[i];
        std::wstring exe = r.process.empty() ? std::wstring(tr(L"（すべて）")) : widen(r.process);
        std::wstring title = widen(r.titleContains);
        std::wstring prof = widen(r.profile);
        LVITEMW it{};
        it.mask = LVIF_TEXT;
        it.iItem = static_cast<int>(i);
        it.pszText = exe.data();
        ListView_InsertItem(ruleList_, &it);
        ListView_SetItemText(ruleList_, static_cast<int>(i), 1, title.data());
        ListView_SetItemText(ruleList_, static_cast<int>(i), 2, prof.data());
    }
    if (sel >= 0 && sel < static_cast<int>(snapshot_.appRules.size())) {
        ListView_SetItemState(ruleList_, sel, LVIS_SELECTED, LVIS_SELECTED);
    }
}

void MainWindow::ruleAdd(bool update) {
    AppRule r;
    r.process = trimmed(getText(ruleExe_));
    r.titleContains = trimmed(getText(ruleTitle_));
    int p = comboSelected(ruleProfile_);
    if (p >= 0 && p < static_cast<int>(profileNames_.size())) r.profile = profileNames_[static_cast<size_t>(p)];
    if (r.profile.empty()) {
        MessageBoxW(hwnd_, tr(L"先にプロファイルを作ってから選んでください。"), L"MultiMouse", MB_ICONINFORMATION);
        return;
    }
    if (r.process.empty() && r.titleContains.empty()) {
        MessageBoxW(hwnd_, tr(L"アプリ（実行ファイル名）かウィンドウ名に含む文字を入力してください。"), L"MultiMouse",
                    MB_ICONINFORMATION);
        return;
    }
    int sel = ListView_GetNextItem(ruleList_, -1, LVNI_SELECTED);
    if (update && (sel < 0 || sel >= static_cast<int>(snapshot_.appRules.size()))) return;
    store_.modify([&](AppConfig& c) {
        if (update && sel < static_cast<int>(c.appRules.size())) c.appRules[static_cast<size_t>(sel)] = r;
        else c.appRules.push_back(r);
    }, hwnd_);
    snapshot_ = store_.snapshot();
    fillRuleList();
    scheduleSave();
}

void MainWindow::ruleDelete() {
    int sel = ListView_GetNextItem(ruleList_, -1, LVNI_SELECTED);
    if (sel < 0 || sel >= static_cast<int>(snapshot_.appRules.size())) return;
    store_.modify([&](AppConfig& c) {
        if (sel < static_cast<int>(c.appRules.size())) c.appRules.erase(c.appRules.begin() + sel);
    }, hwnd_);
    snapshot_ = store_.snapshot();
    fillRuleList();
    scheduleSave();
}

void MainWindow::ruleFromForeground() {
    if (!lastForeground_ || !IsWindow(lastForeground_)) {
        MessageBoxW(hwnd_, tr(L"切り替えたいアプリを一度前面にしてから、もう一度押してください。"), L"MultiMouse",
                    MB_ICONINFORMATION);
        return;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(lastForeground_, &pid);
    setText(ruleExe_, processImageName(pid));
    setText(ruleTitle_, L"");
}

void MainWindow::onRulePicked(int index) {
    if (index < 0 || index >= static_cast<int>(snapshot_.appRules.size())) return;
    const AppRule& r = snapshot_.appRules[static_cast<size_t>(index)];
    setText(ruleExe_, widen(r.process));
    setText(ruleTitle_, widen(r.titleContains));
    for (size_t i = 0; i < profileNames_.size(); ++i) {
        if (profileNames_[i] == r.profile) comboSelect(ruleProfile_, static_cast<int>(i));
    }
}

void MainWindow::onForegroundChanged(HWND w) {
    if (safeMode_) return;
    const GlobalSettings& g = snapshot_.global;
    if (!featureOn(g, Feature::Profiles) || !featureOn(g, Feature::AppProfiles) || !g.appRulesEnabled) return;
    if (snapshot_.appRules.empty() && g.ruleFallbackProfile.empty()) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    std::string exe = narrow(processImageName(pid));
    std::string title = narrow(getText(w));
    const AppRule* rule = matchAppRule(snapshot_, exe, title);
    std::string target = rule ? rule->profile : g.ruleFallbackProfile;
    if (target.empty() || target == g.activeProfile || !findProfile(snapshot_, target)) return;
    profileSwitch(target);
}

// ====================================================================== backups

void MainWindow::backupNow() {
    store_.saveIfDirty();
    std::wstring file = maintenance::backupSettings(store_.path(), std::max(1, snapshot_.global.backupKeep), true);
    if (file.empty()) {
        MessageBoxW(hwnd_, tr(L"バックアップを作成できませんでした。"), L"MultiMouse", MB_ICONWARNING);
    }
    updateMaintenanceStatus();
}

void MainWindow::restoreBackup() {
    store_.saveIfDirty();
    std::wstring path;
    std::wstring filter = std::wstring(tr(L"設定ファイル (*.json)")) + L"|*.json";
    if (!fileDialog(hwnd_, false, filter, maintenance::backupDir(), L"json", path)) return;
    applyConfigFile(path);
}

void MainWindow::exportSettings() {
    store_.save();
    std::wstring path = knownFolder(FOLDERID_Documents) + L"\\MultiMouse-settings-" +
                        widen(maintenance::localTimeStamp()) + L".json";
    std::wstring filter = std::wstring(tr(L"設定ファイル (*.json)")) + L"|*.json";
    if (!fileDialog(hwnd_, true, filter, std::wstring(), L"json", path)) return;
    std::string data;
    if (!readWholeFile(store_.path(), data) || !maintenance::writeFile(path, data)) {
        MessageBoxW(hwnd_, tr(L"書き出せませんでした。"), L"MultiMouse", MB_ICONWARNING);
        return;
    }
    MessageBoxW(hwnd_, trf(L"設定を書き出しました。\n%1", {path}).c_str(), L"MultiMouse", MB_ICONINFORMATION);
}

void MainWindow::importSettings() {
    std::wstring path;
    std::wstring filter = std::wstring(tr(L"設定ファイル (*.json)")) + L"|*.json";
    if (!fileDialog(hwnd_, false, filter, knownFolder(FOLDERID_Documents), L"json", path)) return;
    applyConfigFile(path);
}

bool MainWindow::applyConfigFile(const std::wstring& path) {
    std::string text;
    if (!readWholeFile(path, text)) {
        MessageBoxW(hwnd_, tr(L"ファイルを読めませんでした。"), L"MultiMouse", MB_ICONWARNING);
        return false;
    }
    json::ParseResult r = json::parse(text);
    if (!r.ok || !r.value.isObject() || (!r.value.contains("global") && !r.value.contains("pointers"))) {
        MessageBoxW(hwnd_, tr(L"MultiMouse の設定ファイルではないか、壊れています。"), L"MultiMouse", MB_ICONWARNING);
        return false;
    }
    // A file of the Linux version: its devices have other names there, so its pointer
    // settings find no device here. Reading one is a beta feature (off by default).
    const bool otherOs = settingsPlatform(r.value) == "linux";
    if (otherOs && !snapshot_.global.crossOsImport) {
        MessageBoxW(hwnd_,
                    tr(L"これは Linux 版の設定ファイルです。\n他の OS の設定ファイルの読み込みはベータ機能で、今はオフです。"
                       L"使うときは「メンテナンス」ページの「（ベータ）他の OS の設定ファイルも読み込む」をオンにしてください。"),
                    L"MultiMouse", MB_ICONINFORMATION);
        return false;
    }
    AppConfig fresh = configFromJson(r.value);
    // Macros in a file from someone else can type into other programs: say so first.
    size_t macros = 0, typing = 0;
    for (const auto& [key, p] : fresh.pointers) {
        for (const MacroDef& m : p.macro.macros) {
            ++macros;
            const MacroParseResult parsed = parseMacro(m.script);
            if (std::any_of(parsed.steps.begin(), parsed.steps.end(), [](const MacroStep& st) {
                    return st.op == MacroOp::Keys || st.op == MacroOp::Text;
                })) {
                ++typing;
            }
        }
    }
    std::wstring question =
        trf(L"今の設定を次のファイルの内容に置き換えます。\n%1\n\n今の設定は先にバックアップします。続けますか？", {path});
    if (otherOs) {
        question += L"\n\n";
        question += tr(L"（ベータ）Linux 版の設定ファイルです。全体の設定は引き継がれますが、ポインタごとの設定は"
                       L"機器の名前が OS ごとに違うため、この PC のマウスには当てはまりません。");
    }
    if (macros > 0) {
        question += L"\n\n";
        question += trf(L"このファイルにはマクロが %1 個あり、そのうち %2 個はキー操作や文字の入力を送ります。"
                        L"他の人から受け取ったファイルなら、読み込んだ後に「自動操作」ページで手順を確認してください。",
                        {std::to_wstring(macros), std::to_wstring(typing)});
    }
    if (MessageBoxW(hwnd_, question.c_str(), L"MultiMouse",
                    MB_OKCANCEL | (typing > 0 ? MB_ICONWARNING : MB_ICONQUESTION)) != IDOK) {
        return false;
    }
    store_.saveIfDirty();
    maintenance::backupSettings(store_.path(), std::max(1, snapshot_.global.backupKeep), true);
    store_.modify([&](AppConfig& c) { c = fresh; }, hwnd_);
    store_.save();
    if (fresh.global.startWithWindows != autostart::isEnabled()) autostart::setEnabled(fresh.global.startWithWindows);
    reloadAll();  // registers the restored hotkeys too
    updateMaintenanceStatus();
    logf("settings restored from %s", narrow(path).c_str());
    MessageBoxW(hwnd_, tr(L"設定を読み込みました。"), L"MultiMouse", MB_ICONINFORMATION);
    return true;
}

// ====================================================================== diagnostics

std::string MainWindow::systemReport() {
    std::string s;
    auto line = [&](const std::string& t) { s += t + "\r\n"; };
    line(std::string("MultiMouse ") + MM_VERSION +
#if defined(_MSC_VER)
         " (MSVC)"
#else
         " (MinGW)"
#endif
    );
    line("Created: " + maintenance::localTimeStamp());
    line("Windows: " + maintenance::windowsVersion());
    line("Elevated: " + boolText(isProcessElevated()) + ", UI Access: " + boolText(hasUiAccess()) +
         ", Safe mode: " + boolText(safeMode_) + ", Language: " + (lang::english() ? "en" : "ja") + " (setting " +
         snapshot_.global.language + ")");
    secure_desktop::State st = secure_desktop::queryState();
    line("Helper service: " + narrow(secure_desktop::describe(st)) +
         (st != secure_desktop::State::NotInstalled
              ? ", copy matches: " + boolText(secure_desktop::installedCopyMatches())
              : std::string()));
    line("Program: " + narrow(exePath()));
    InstallManifest m;
    if (maintenance::readInstallManifest(m)) line("Install: " + serializeInstallManifest(m));
    else line("Install: portable (no install.json)");
    line("");
    line("[Features]");
    for (int i = 0; i < kFeatureCount; ++i) {
        Feature f = static_cast<Feature>(i);
        line(std::string(featureInfo(f).key) + ": " +
             (!featureInstalled(f) ? "not installed" : featureOn(snapshot_.global, f) ? "on" : "off"));
    }
    line("");
    line("[Engine]");
    FeatureState fs = engine_.featureState();
    line("active: " + boolText(engine_.active()) + ", enabled: " + boolText(snapshot_.global.enabled) +
         ", annotating: " + boolText(fs.annotating) + ", spotlight: " + boolText(fs.spotlight) +
         ", magnifier: " + boolText(fs.magnifier) + ", locked: " + boolText(fs.othersLocked));
    MouseValues mv = engine_.systemMouseValues();
    line("Windows mouse: speed " + std::to_string(mv.pointerSpeed) + ", precision " + boolText(mv.enhancePrecision) +
         ", swap " + boolText(mv.swapButtons) + ", double click " + std::to_string(mv.doubleClickTime) + " ms, wheel " +
         std::to_string(mv.wheelScrollLines));
    line("");
    line("[Monitors]");
    for (const auto& mon : enumerateMonitors()) line(narrow(describeMonitor(mon)) + "  id=" + mon.id);
    line("");
    line("[Devices]");
    for (const auto& d : engine_.deviceStatuses()) {
        line(std::string(toString(d.kind)) + " | " + d.product + " | group " + d.groupName + " | pointers " +
             std::to_string(d.activePointers) + " | key " + d.configKey + (d.connected ? "" : " | disconnected"));
    }
    line("");
    line("[Keyboards]");
    for (const auto& k : engine_.keyboards()) line(k.name + " | " + k.key);
    line("");
    line("[Pointers]");
    for (const auto& [key, p] : snapshot_.pointers) {
        line(p.name + " | " + toString(p.kind) + " | " + toString(p.movement.mode) + (p.enabled ? "" : " | disabled") +
             " | " + key);
    }
    line("");
    line("[Profiles] active: " + snapshot_.global.activeProfile);
    for (const auto& p : snapshot_.profiles) line("profile: " + p.name);
    line("app rules: " + std::to_string(snapshot_.appRules.size()));
    return s;
}

void MainWindow::saveDiagnostics() {
    store_.saveIfDirty();
    std::wstring path = knownFolder(FOLDERID_Desktop) + L"\\MultiMouse-diagnostics-" +
                        widen(maintenance::localTimeStamp()) + L".zip";
    std::wstring filter = std::wstring(tr(L"zip ファイル (*.zip)")) + L"|*.zip";
    if (!fileDialog(hwnd_, true, filter, std::wstring(), L"zip", path)) return;
    HCURSOR old = SetCursor(LoadCursorW(nullptr, IDC_WAIT));

    SYSTEMTIME t;
    GetLocalTime(&t);
    ZipTime zt{t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond};
    ZipWriter zip;
    zip.add("system.txt", "\xEF\xBB\xBF" + systemReport(), zt);
    std::string data;
    if (readWholeFile(store_.path(), data)) {
        // The GitHub token stays out of the report (encrypted, but still the user's).
        json::ParseResult pr = json::parse(data);
        const json::Value* g = pr.ok ? pr.value.find("global") : nullptr;
        if (g && g->isObject() && !(*g)["updateToken"].asString().empty()) {
            json::Value copy = *g;
            copy.set("updateToken", "(removed)");
            pr.value.set("global", copy);
            data = json::serialize(pr.value);
        }
        zip.add("config.json", data, zt);
    }
    if (maintenance::readFileShared(maintenance::programDir() + L"\\install.json", data)) zip.add("install.json", data, zt);
    auto addLogs = [&](const std::wstring& dir, const std::string& prefix) {
        WIN32_FIND_DATAW fd{};
        HANDLE h = FindFirstFileW((dir + L"\\*.log*").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) return;
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            std::string content;
            if (maintenance::readFileShared(dir + L"\\" + fd.cFileName, content, 4u << 20)) {
                zip.add(prefix + narrow(std::wstring(fd.cFileName)), content, zt);
            }
        } while (FindNextFileW(h, &fd) && zip.count() < 64);
        FindClose(h);
    };
    addLogs(localDataDir(), "logs/");
    addLogs(secure_desktop::logDir(), "secure-desktop-logs/");
    bool ok = maintenance::writeFile(path, zip.finish());
    SetCursor(old);
    if (!ok) {
        MessageBoxW(hwnd_, tr(L"診断情報を保存できませんでした。"), L"MultiMouse", MB_ICONWARNING);
        return;
    }
    if (MessageBoxW(hwnd_,
                    trf(L"診断情報を保存しました。\n%1\n\n不具合の報告に添付してください（設定とログが入っています）。"
                        L"フォルダを開きますか？",
                        {path})
                        .c_str(),
                    L"MultiMouse", MB_YESNO | MB_ICONINFORMATION) == IDYES) {
        std::wstring args = L"/select,\"" + path + L"\"";
        shellOpen(hwnd_, L"explorer.exe", args);
    }
}

// ====================================================================== updates

namespace {

constexpr int64_t kAutoCheckSeconds = 6 * 3600;  // GitHub allows 60 unauthenticated API calls an hour

GitHubBranch publishedBranch() {
#if defined(MM_UPDATE_REPO) && defined(MM_UPDATE_BRANCH)
#if defined(MM_UPDATE_PORTABLE_BRANCH)
    if (isPortableCopy()) return {MM_UPDATE_REPO, MM_UPDATE_PORTABLE_BRANCH};
#endif
    return {MM_UPDATE_REPO, MM_UPDATE_BRANCH};
#else
    return {};
#endif
}

// Where to read a file of the update: a file in the published GitHub branch is read
// through the GitHub API when a token is set (private repository), else from the
// public raw URL. The token goes to api.github.com only.
struct Fetch {
    std::wstring url;
    std::vector<std::wstring> headers;
    bool gitHub = false;
};

// `commit`: read the file at that commit of the branch (see gitHubHeadUrl), "" = the
// branch as it is.
Fetch fetchFor(const std::string& url, const std::wstring& token, const std::string& commit = {}) {
    GitHubBranch b = publishedBranch();
    Fetch f;
    std::string path = validGitHubBranch(b) ? (url.empty() ? std::string("version.json") : gitHubPathInBranch(url, b))
                                            : std::string();
    if (path.empty()) {
        f.url = widen(url);
        return f;
    }
    f.gitHub = true;
    if (!commit.empty()) b.branch = commit;
    if (token.empty()) {
        f.url = widen(gitHubRawUrl(b, path));
        return f;
    }
    f.url = widen(gitHubContentsUrl(b, path));
    f.headers = {L"Accept: application/vnd.github.raw", L"X-GitHub-Api-Version: 2022-11-28",
                 L"Authorization: Bearer " + token};
    return f;
}

// The branch's newest commit, so that version.json and the files it lists are read
// from the same moment. "" when it cannot be found out (no network, the API's limit
// for the hour reached ...): then the branch is read as it is.
std::string headCommit(const std::wstring& token) {
    GitHubBranch b = publishedBranch();
    if (!validGitHubBranch(b)) return {};
    std::vector<std::wstring> headers = {L"Accept: application/vnd.github.sha", L"X-GitHub-Api-Version: 2022-11-28"};
    if (!token.empty()) headers.push_back(L"Authorization: Bearer " + token);
    std::string body;
    std::wstring err;
    if (!maintenance::httpsGet(widen(gitHubHeadUrl(b)), body, err, 4096, headers, nullptr)) return {};
    return parseCommitId(body);
}

bool fetch(const Fetch& f, std::string& out, std::wstring& error, size_t maxBytes) {
    int status = 0;
    if (maintenance::httpsGet(f.url, out, error, maxBytes, f.headers, &status)) return true;
    if (f.gitHub && (status == 401 || status == 403 || status == 404)) {
        if (f.headers.empty()) {
            error += L"\n" + std::wstring(tr(L"GitHub のリポジトリが非公開の場合は、「GitHub のトークン」を設定してください。"));
        } else if (status == 404) {
            error += L"\n" + std::wstring(tr(L"トークンでこのリポジトリ・ブランチを読めません。トークンの対象と権限を確認してください。"));
        } else {
            error += L"\n" + std::wstring(tr(L"トークンが無効か、期限が切れています。"));
        }
    }
    return false;
}

}  // namespace

std::wstring MainWindow::updateSourceText() const {
    GitHubBranch b = publishedBranch();
    if (!snapshot_.global.updateUrl.empty() || !validGitHubBranch(b)) return widen(snapshot_.global.updateUrl);
    return trf(L"GitHub の %1（%2 ブランチ）", {widen(b.repo), widen(b.branch)});
}

void MainWindow::editGlobal(const std::function<void(GlobalSettings&)>& fn) {
    store_.modify([&](AppConfig& c) { fn(c.global); }, hwnd_);
    fn(snapshot_.global);
    fn(global_);
    scheduleSave();
}

void MainWindow::checkForUpdates(bool interactive) {
    if (updateBusy_) return;
    std::string url = snapshot_.global.updateUrl;
    if (url.empty() && !validGitHubBranch(publishedBranch())) {
        if (interactive) {
            MessageBoxW(hwnd_, tr(L"「更新情報の URL」を入力してください（https:// で始まる JSON の URL）。"), L"MultiMouse",
                        MB_ICONINFORMATION);
        }
        return;
    }
    updateBusy_ = true;
    if (updateStatus_) setText(updateStatus_, tr(L"確認しています…"));
    int64_t now = static_cast<int64_t>(std::time(nullptr));
    editGlobal([&](GlobalSettings& g) { g.updateLastCheck = now; });
    const std::wstring token = maintenance::unprotectSecret(snapshot_.global.updateToken);
    HWND ui = hwnd_;
    worker_.post([ui, url, token, interactive] {
        auto* r = new UpdateResult;
        r->stage = UpdateResult::Checked;
        r->interactive = interactive;
        // In the published branch: everything is read at its newest commit.
        if (fetchFor(url, token).gitHub) r->commit = headCommit(token);
        Fetch f = fetchFor(url, token, r->commit);
        std::string body;
        std::wstring err;
        if (fetch(f, body, err, 1u << 20)) {
            UpdateManifest m;
            if (parseUpdateManifest(body, m)) {
                r->ok = true;
                r->version = m.version;
                r->url = m.url;
                r->sha256 = m.sha256;
                r->notes = m.notes;
                r->files = m.files;
            } else {
                r->error = tr(L"更新情報の形式が正しくありません。");
            }
        } else {
            r->error = err;
        }
        if (!PostMessageW(ui, WM_MM_UPDATE_RESULT, 0, reinterpret_cast<LPARAM>(r))) delete r;
    });
}

void MainWindow::autoCheckForUpdates() {
    const GlobalSettings& g = snapshot_.global;
    if (safeMode_ || !featureOn(g, Feature::Updates) || !g.updateAutoCheck) return;
    if (g.updateUrl.empty() && !validGitHubBranch(publishedBranch())) return;
    int64_t now = static_cast<int64_t>(std::time(nullptr));
    if (now - g.updateLastCheck < kAutoCheckSeconds && now >= g.updateLastCheck) return;
    checkForUpdates(false);
}

// A newer version is known (from the last check, also after a restart): shown in the
// status bar, the maintenance page, the tray icon's tip and menu. "" = up to date.
void MainWindow::setUpdateAvailable(const std::string& version) {
    std::string v = (!version.empty() && isNewerVersion(version, MM_VERSION) && featureOn(snapshot_.global, Feature::Updates))
                        ? version
                        : std::string();
    if (v == updateAvailable_) return;
    updateAvailable_ = v;
    tray_.setNote(v.empty() ? std::wstring() : trf(L"新しいバージョン %1 があります", {widen(v)}));
    if (updateStatus_ && !updateBusy_ && !v.empty()) {
        setText(updateStatus_, trf(L"新しいバージョン %1 があります（今は %2）。「今すぐ確認」から更新できます。",
                                   {widen(v), widen(MM_VERSION)}));
    }
    updateStatusText();
}

// Once per version and run (none for a version the user chose to skip): a click on
// the notification opens the update.
void MainWindow::announceUpdate() {
    if (updateAvailable_.empty() || updateAvailable_ == updateAnnounced_) return;
    if (updateAvailable_ == snapshot_.global.updateSkipVersion) return;
    // Not in the middle of a game, a presentation or a full screen video: the
    // notification waits for a later moment (the update timer asks again).
    QUERY_USER_NOTIFICATION_STATE state{};
    if (SUCCEEDED(SHQueryUserNotificationState(&state)) && state != QUNS_ACCEPTS_NOTIFICATIONS &&
        state != QUNS_QUIET_TIME) {
        return;
    }
    updateAnnounced_ = updateAvailable_;
    tray_.balloon(trf(L"MultiMouse %1 があります", {widen(updateAvailable_)}),
                  trf(L"%1 に新しいバージョンが公開されています（今は %2）。ここをクリックすると更新します。",
                      {updateSourceText(), widen(MM_VERSION)}),
                  Tray::kBalloonUpdate);
}

void MainWindow::onUpdateResult(UpdateResult* raw) {
    std::unique_ptr<UpdateResult> r(raw);
    updateBusy_ = false;
    if (r->stage == UpdateResult::Checked) {
        if (!r->ok) {
            if (updateStatus_) setText(updateStatus_, trf(L"確認できませんでした: %1", {r->error}));
            if (!r->interactive) {
                // Offline at the start, for instance: try again in about an hour.
                int64_t retry = static_cast<int64_t>(std::time(nullptr)) - kAutoCheckSeconds + 3600;
                editGlobal([&](GlobalSettings& g) { g.updateLastCheck = retry; });
            }
            if (r->interactive) {
                MessageBoxW(hwnd_, trf(L"更新を確認できませんでした。\n%1", {r->error}).c_str(), L"MultiMouse",
                            MB_ICONWARNING | MB_SETFOREGROUND);
            }
            return;
        }
        std::string latest = r->version;
        editGlobal([&](GlobalSettings& g) { g.updateLatestVersion = latest; });
        setUpdateAvailable(latest);
        if (!isNewerVersion(r->version, MM_VERSION)) {
            if (updateStatus_) setText(updateStatus_, trf(L"最新のバージョンです（%1）。", {widen(MM_VERSION)}));
            if (r->interactive) {
                MessageBoxW(hwnd_, trf(L"最新のバージョンです（%1）。", {widen(MM_VERSION)}).c_str(), L"MultiMouse",
                            MB_ICONINFORMATION | MB_SETFOREGROUND);
            }
            return;
        }
        if (updateStatus_) {
            setText(updateStatus_, trf(L"新しいバージョン %1 があります（今は %2）。", {widen(r->version), widen(MM_VERSION)}));
        }
        // Automatic checks only announce it; the question comes when the user asks.
        if (!r->interactive) {
            announceUpdate();
            return;
        }
        std::wstring notes = widen(r->notes);
        if (notes.size() > 600) notes = notes.substr(0, 600) + L"…";
        int a = MessageBoxW(hwnd_,
                            trf(L"MultiMouse の新しいバージョン %1 があります（今は %2）。\n\n%3\n\n"
                                L"今すぐダウンロードして更新しますか？\n［いいえ］あとで　［キャンセル］このバージョンは知らせない",
                                {widen(r->version), widen(MM_VERSION), notes})
                                .c_str(),
                            L"MultiMouse", MB_YESNOCANCEL | MB_ICONINFORMATION | MB_SETFOREGROUND);
        if (a == IDCANCEL) {
            std::string v = r->version;
            editGlobal([&](GlobalSettings& g) { g.updateSkipVersion = v; });
            return;
        }
        if (a != IDYES) return;
        updateBusy_ = true;
        if (updateStatus_) setText(updateStatus_, tr(L"ダウンロードしています…"));
        UpdateResult req = *r;
        req.portable = isPortableCopy();
        const std::wstring token = maintenance::unprotectSecret(snapshot_.global.updateToken);
        Fetch f = fetchFor(req.url, token, req.commit);
        // A portable copy also takes the files next to the program (the English table).
        std::vector<std::pair<UpdateFile, Fetch>> extra;
        if (req.portable) {
            for (const UpdateFile& u : req.files) {
                if (portableUpdateFile(u.path)) extra.emplace_back(u, fetchFor(u.url, token, req.commit));
            }
        }
        HWND ui = hwnd_;
        worker_.post([ui, req, f, extra] {
            auto* d = new UpdateResult(req);
            d->stage = UpdateResult::Downloaded;
            d->ok = false;
            std::string data;
            std::wstring err;
            // Per-user folder (not the shared temp folder); older downloads are removed.
            const std::wstring dir = updateDownloadDir();
            const std::wstring stem = dir + (req.portable ? L"\\MultiMouse-" : L"\\MultiMouse-Setup-") +
                                      widen(safeVersion(req.version));
            const std::wstring file = stem + L".exe";
            if (!fetch(f, data, err, 200u << 20)) {
                d->error = err;
            } else if (sha256Hex(data) != req.sha256) {
                d->error = tr(L"ダウンロードしたファイルが壊れています（SHA-256 が一致しません）。");
            } else if (dir.empty() || (removeOldDownloads(dir, file), !maintenance::writeFile(file, data))) {
                d->error = tr(L"ダウンロードしたファイルを保存できませんでした。");
            } else {
                d->ok = true;
                d->file = file;
            }
            for (const auto& [u, uf] : extra) {
                if (!d->ok) break;
                std::string body;
                std::wstring local = stem + L"-" + widen(u.path);
                std::replace(local.begin() + static_cast<std::ptrdiff_t>(stem.size()), local.end(), L'/', L'-');
                if (!fetch(uf, body, err, 8u << 20)) {
                    d->ok = false;
                    d->error = err;
                } else if (sha256Hex(body) != u.sha256) {
                    d->ok = false;
                    d->error = tr(L"ダウンロードしたファイルが壊れています（SHA-256 が一致しません）。");
                } else if (!maintenance::writeFile(local, body)) {
                    d->ok = false;
                    d->error = tr(L"ダウンロードしたファイルを保存できませんでした。");
                } else {
                    d->extras.emplace_back(u.path, local);
                }
            }
            if (!PostMessageW(ui, WM_MM_UPDATE_RESULT, 0, reinterpret_cast<LPARAM>(d))) delete d;
        });
        return;
    }
    // Downloaded
    if (!r->ok) {
        if (updateStatus_) setText(updateStatus_, trf(L"ダウンロードできませんでした: %1", {r->error}));
        MessageBoxW(hwnd_, trf(L"更新をダウンロードできませんでした。\n%1", {r->error}).c_str(), L"MultiMouse",
                    MB_ICONWARNING | MB_SETFOREGROUND);
        return;
    }
    // Check the saved file again and keep it locked against changes until the
    // setup has started, so nothing can swap it between the check and the launch.
    HANDLE lock = CreateFileW(r->file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    std::string saved;
    if (lock == INVALID_HANDLE_VALUE || !readHandle(lock, saved, 200u << 20) || sha256Hex(saved) != r->sha256) {
        if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
        if (updateStatus_) setText(updateStatus_, tr(L"ダウンロードしたファイルが壊れています（SHA-256 が一致しません）。"));
        MessageBoxW(hwnd_, tr(L"ダウンロードしたファイルが壊れています（SHA-256 が一致しません）。"), L"MultiMouse",
                    MB_ICONWARNING | MB_SETFOREGROUND);
        return;
    }
    if (r->portable) {
        replacePortable(r->file, r->extras);  // the lock allows reading, so the copy works
        CloseHandle(lock);
        return;
    }
    if (updateStatus_) setText(updateStatus_, tr(L"セットアップを起動しました。"));
    runSetup(r->file, false);
    CloseHandle(lock);
}

void MainWindow::updateFromFile() {
    std::wstring path;
    std::wstring filter = std::wstring(tr(L"MultiMouse のプログラム (*.exe)")) + L"|*.exe";
    if (!fileDialog(hwnd_, false, filter, knownFolder(FOLDERID_Downloads), L"exe", path)) return;
    std::wstring name = path.substr(path.find_last_of(L"\\/") + 1);
    std::wstring lowerName = name;
    CharLowerBuffW(lowerName.data(), static_cast<DWORD>(lowerName.size()));
    if (lowerName.find(L"setup") != std::wstring::npos) {
        runSetup(path, false);
        return;
    }
    if (!isPortableCopy()) {
        MessageBoxW(hwnd_, tr(L"インストール版はセットアップ（MultiMouse-Setup.exe）で更新してください。"), L"MultiMouse",
                    MB_ICONINFORMATION);
        return;
    }
    // Portable copy: replace this program file.
    if (MessageBoxW(hwnd_, trf(L"このプログラムを次のファイルで置き換えて再起動します。\n%1\n\n続けますか？", {path}).c_str(),
                    L"MultiMouse", MB_OKCANCEL | MB_ICONQUESTION) != IDOK) {
        return;
    }
    replacePortable(path, {});
}

bool MainWindow::replacePortable(const std::wstring& newExe,
                                 const std::vector<std::pair<std::string, std::wstring>>& extras) {
    // The user's own copy: when this is the helper service's copy (started with UI
    // Access), the portable folder is elsewhere and the service's copy is left to the
    // "update the helper service" prompt of the new version.
    std::wstring self = autostart::preferredExe();
    const bool other = _wcsicmp(self.c_str(), exePath().c_str()) != 0;
    // A running exe can be renamed, not overwritten.
    std::wstring dir = self.substr(0, self.find_last_of(L'\\'));
    std::wstring old = self + L".old";
    DeleteFileW(old.c_str());
    if (!MoveFileExW(self.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        MessageBoxW(hwnd_, tr(L"このフォルダに書き込めないため更新できませんでした。"), L"MultiMouse", MB_ICONWARNING);
        return false;
    }
    if (!CopyFileW(newExe.c_str(), self.c_str(), FALSE)) {
        MoveFileExW(old.c_str(), self.c_str(), MOVEFILE_REPLACE_EXISTING);
        MessageBoxW(hwnd_, tr(L"ファイルをコピーできませんでした。"), L"MultiMouse", MB_ICONWARNING);
        return false;
    }
    for (const auto& [rel, file] : extras) {
        std::wstring target = dir + L"\\" + widen(rel);
        std::replace(target.begin(), target.end(), L'/', L'\\');
        CreateDirectoryW(target.substr(0, target.find_last_of(L'\\')).c_str(), nullptr);
        if (!CopyFileW(file.c_str(), target.c_str(), FALSE)) logf("update: could not replace %s (%lu)", rel.c_str(), GetLastError());
    }
    logf("updated from %s", narrow(newExe).c_str());
    store_.saveIfDirty();
    if (other && onRestartAs) {
        onRestartAs(self, L"--show");
    } else if (onRestart) {
        onRestart(L"--show");
    }
    return true;
}

void MainWindow::runSetup(const std::wstring& path, bool modify) {
    InstallManifest m;
    bool installed = maintenance::readInstallManifest(m);
    std::wstring args = modify ? L"--modify" : installed ? L"--update" : L"";
    store_.saveIfDirty();
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.hwnd = hwnd_;
    sei.lpFile = path.c_str();
    sei.lpParameters = args.empty() ? nullptr : args.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei) && GetLastError() != ERROR_CANCELLED) {
        MessageBoxW(hwnd_, tr(L"セットアップを起動できませんでした。"), L"MultiMouse", MB_ICONWARNING);
    }
}

// ====================================================================== device test / status

void MainWindow::openDeviceTest() {
    if (safeMode_) {
        MessageBoxW(hwnd_, tr(L"セーフモードでは入力を読み取らないため、デバイステストは使えません。"), L"MultiMouse",
                    MB_ICONINFORMATION);
        return;
    }
    if (!deviceTest_) deviceTest_ = std::make_unique<DeviceTestWindow>(engine_);
    deviceTest_->show(hwnd_);
}

void MainWindow::updateMaintenanceStatus() {
    if (backupStatus_) {
        std::vector<maintenance::BackupFile> all = maintenance::listBackups();
        setText(backupStatus_, all.empty() ? std::wstring(tr(L"バックアップはまだありません。"))
                                           : trf(L"最新のバックアップ: %1（全 %2 個）",
                                                 {all.front().name, std::to_wstring(all.size())}));
    }
    if (updateStatus_ && !updateBusy_ && getText(updateStatus_).empty()) {
        if (!updateAvailable_.empty()) {
            setText(updateStatus_, trf(L"新しいバージョン %1 があります（今は %2）。「今すぐ確認」から更新できます。",
                                       {widen(updateAvailable_), widen(MM_VERSION)}));
        } else {
            setText(updateStatus_, trf(L"現在のバージョン: %1", {widen(MM_VERSION)}));
        }
    }
}

void MainWindow::startupTasks() {
    const GlobalSettings& g = snapshot_.global;
    if (featureOn(g, Feature::Backup) && g.backupKeep > 0) {
        maintenance::backupSettings(store_.path(), g.backupKeep, false);
    }
    if (safeMode_) return;
    // What the last check found is shown right away (it may have been days ago); the
    // branch is read again when the last check is older than a few hours.
    setUpdateAvailable(g.updateLatestVersion);
    announceUpdate();
    autoCheckForUpdates();
    SetTimer(hwnd_, kUpdateTimer, 30 * 60 * 1000, nullptr);
}

}  // namespace mm::ui
