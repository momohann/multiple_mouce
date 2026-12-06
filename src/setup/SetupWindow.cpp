#include "setup/SetupWindow.h"

#include <commctrl.h>
#include <objbase.h>
#include <shobjidl.h>

#include <algorithm>
#include <cwctype>
#include <memory>

#include "core/Lang.h"
#include "platform/Log.h"
#include "platform/Tr.h"

namespace mm::setup {

using ui::getCheck;
using ui::setCheck;
using ui::setText;

namespace {
constexpr wchar_t kClass[] = L"MultiMouseSetupWindow";
constexpr int kClientW = 600;
constexpr int kClientH = 456;
constexpr int kPageX = 20;
constexpr int kPageY = 96;
constexpr int kPageW = 560;
constexpr int kPageH = 302;
constexpr UINT WM_SETUP_PROGRESS = WM_APP + 40;  // lParam = heap std::wstring
constexpr UINT WM_SETUP_DONE = WM_APP + 41;      // wParam = result

enum : int {
    IdBack = 100,
    IdNext,
    IdCancel,
    IdMachine,
    IdUser,
    IdDir,
    IdBrowse,
    IdTree,
    IdDefaults,
    IdAll,
    IdLaunch,
};

enum NodeKind { KindFeature = 0, KindComponent = 1, KindGroup = 2 };

constexpr DWORD kStatic = WS_VISIBLE | SS_LEFT | SS_NOPREFIX;

std::wstring featureName(const FeatureInfo& f) {
    std::wstring name = widen(lang::english() ? f.nameEn : f.nameJa);
    if (f.experimental) name += tr(L"（試験的）");
    return name;
}

bool absolutePath(const std::wstring& p) {
    return (p.size() >= 3 && iswalpha(p[0]) && p[1] == L':' && (p[2] == L'\\' || p[2] == L'/')) ||
           (p.size() >= 3 && p[0] == L'\\' && p[1] == L'\\');
}

std::wstring trimmed(std::wstring s) {
    while (!s.empty() && iswspace(s.back())) s.pop_back();
    while (!s.empty() && (s.back() == L'\\' || s.back() == L'/')) s.pop_back();
    size_t start = 0;
    while (start < s.size() && iswspace(s[start])) ++start;
    return s.substr(start);
}
}  // namespace

SetupWindow::SetupWindow(Mode mode, Existing existing, Plan plan, bool removeSettings)
    : mode_(mode), existing_(std::move(existing)), plan_(std::move(plan)), removeSettings_(removeSettings) {}

SetupWindow::~SetupWindow() {
    if (worker_.joinable()) worker_.join();
    if (titleFont_) DeleteObject(titleFont_);
}

DWORD SetupWindow::run() {
    if (!create()) return kFilesFailed;
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(hwnd_, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (worker_.joinable()) worker_.join();
    return result_;
}

bool SetupWindow::create() {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1));
    wc.hIconSm = static_cast<HICON>(LoadImageW(wc.hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                               GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0));
    wc.lpszClassName = kClass;
    RegisterClassExW(&wc);

    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    hwnd_ = CreateWindowExW(WS_EX_CONTROLPARENT, kClass, tr(L"MultiMouse セットアップ"), style, CW_USEDEFAULT,
                            CW_USEDEFAULT, 200, 200, nullptr, nullptr, wc.hInstance, this);
    if (!hwnd_) return false;
    layout_.init(hwnd_);
    RECT rc{0, 0, layout_.px(kClientW), layout_.px(kClientH)};
    AdjustWindowRectExForDpi(&rc, style, FALSE, WS_EX_CONTROLPARENT, layout_.dpi());
    // Centered on the monitor of the mouse.
    POINT pt;
    GetCursorPos(&pt);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), &mi);
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    int x = mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - w) / 2;
    int y = mi.rcWork.top + (mi.rcWork.bottom - mi.rcWork.top - h) / 2;
    SetWindowPos(hwnd_, nullptr, x, y, w, h, SWP_NOZORDER);

    title_ = layout_.add(hwnd_, L"STATIC", L"", kStatic, 0, 20, 14, 560, 28);
    subtitle_ = layout_.add(hwnd_, L"STATIC", L"", kStatic, 0, 20, 46, 560, 38);
    layout_.add(hwnd_, L"STATIC", L"", WS_VISIBLE | SS_ETCHEDHORZ, 0, 0, 88, kClientW, 2);
    layout_.add(hwnd_, L"STATIC", L"", WS_VISIBLE | SS_ETCHEDHORZ, 0, 0, 404, kClientW, 2);
    back_ = layout_.add(hwnd_, L"BUTTON", tr(L"< 戻る"), WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 282, 416, 96, 28,
                        IdBack);
    next_ = layout_.add(hwnd_, L"BUTTON", tr(L"次へ >"), WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 0, 384, 416, 100,
                        28, IdNext);
    cancel_ = layout_.add(hwnd_, L"BUTTON", tr(L"キャンセル"), WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 490, 416, 90,
                          28, IdCancel);

    for (int i = 0; i < PageCount; ++i) {
        pages_[i] = ui::createPanel(hwnd_);
        layout_.track(pages_[i], hwnd_, kPageX, kPageY, kPageW, kPageH);
    }
    buildWelcome();
    buildFeatures();
    buildProgress();
    buildFinish();

    // A larger title font.
    LOGFONTW lf{};
    GetObjectW(layout_.boldFont(), sizeof(lf), &lf);
    lf.lfHeight = lf.lfHeight * 4 / 3;
    titleFont_ = CreateFontIndirectW(&lf);
    SendMessageW(title_, WM_SETFONT, reinterpret_cast<WPARAM>(titleFont_), TRUE);

    switch (mode_) {
        case Mode::Install: showPage(PageWelcome); break;
        case Mode::Modify: showPage(PageFeatures); break;
        case Mode::Update:
        case Mode::Uninstall: startWork(); break;
    }
    ShowWindow(hwnd_, SW_SHOWNORMAL);
    SetForegroundWindow(hwnd_);
    return true;
}

// ------------------------------------------------------------------ pages

void SetupWindow::buildWelcome() {
    HWND p = pages_[PageWelcome];
    layout_.add(p, L"STATIC", tr(L"インストールの種類と、インストールする場所を選んでください。"), kStatic, 0, 0, 0, 560, 20);
    radioMachine_ = layout_.add(p, L"BUTTON", tr(L"すべてのユーザー（推奨・管理者の確認が必要です）"),
                                WS_VISIBLE | WS_TABSTOP | WS_GROUP | BS_AUTORADIOBUTTON, 0, 0, 30, 560, 22, IdMachine);
    layout_.add(p, L"STATIC",
                tr(L"Program Files に入れます。ロック画面や管理者のウィンドウの上でもポインタを使える補助サービスを選べます。"),
                kStatic, 0, 20, 54, 540, 34);
    radioUser_ = layout_.add(p, L"BUTTON", tr(L"自分だけ（管理者の権限は不要です）"), WS_VISIBLE | BS_AUTORADIOBUTTON, 0,
                             0, 94, 560, 22, IdUser);
    layout_.add(p, L"STATIC",
                tr(L"ユーザーのフォルダ（AppData）に入れます。補助サービスを選んだときだけ管理者の確認が表示されます。"),
                kStatic, 0, 20, 118, 540, 34);
    layout_.add(p, L"STATIC", tr(L"インストール先"), kStatic, 0, 0, 162, 560, 18);
    dirEdit_ = layout_.add(p, L"EDIT", plan_.dir.c_str(), WS_VISIBLE | WS_TABSTOP | WS_GROUP | ES_AUTOHSCROLL,
                           WS_EX_CLIENTEDGE, 0, 182, 454, 24, IdDir);
    browse_ = layout_.add(p, L"BUTTON", tr(L"参照..."), WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 462, 181, 98, 26,
                          IdBrowse);
    std::wstring note;
    if (existing_.found) {
        note = trf(L"MultiMouse %1 がインストールされています（%2）。同じ場所に上書きし、選んでいた機能を引き継ぎます。"
                   L"インストールの種類や場所を変えるには、先にアンインストールしてください。",
                   {existing_.version.empty() ? std::wstring(L"?") : existing_.version, existing_.dir});
    } else {
        note = tr(L"インストールしないで使うときは、ポータブル版（zip）を展開して MultiMouse.exe を実行してください。");
    }
    layout_.add(p, L"STATIC", note.c_str(), kStatic, 0, 0, 220, 560, 60);
    setCheck(plan_.machine ? radioMachine_ : radioUser_, BST_CHECKED);
    if (existing_.found) {
        EnableWindow(radioMachine_, FALSE);
        EnableWindow(radioUser_, FALSE);
        SendMessageW(dirEdit_, EM_SETREADONLY, TRUE, 0);
        EnableWindow(browse_, FALSE);
    }
}

void SetupWindow::buildFeatures() {
    HWND p = pages_[PageFeatures];
    layout_.add(p, L"STATIC",
                tr(L"インストールする機能と追加のコンポーネントを選んでください。機能は設定画面の「全体設定」→「機能」でも"
                   L"オン・オフでき、このセットアップでいつでも追加・削除できます。"),
                kStatic, 0, 0, 0, 560, 36);
    tree_ = layout_.add(p, WC_TREEVIEWW, L"",
                        WS_VISIBLE | WS_TABSTOP | WS_GROUP | TVS_HASBUTTONS | TVS_HASLINES | TVS_LINESATROOT |
                            TVS_SHOWSELALWAYS,
                        WS_EX_CLIENTEDGE, 0, 40, 560, 190, IdTree);
    // Check boxes must be turned on after creation (and before items are added).
    SetWindowLongPtrW(tree_, GWL_STYLE, GetWindowLongPtrW(tree_, GWL_STYLE) | TVS_CHECKBOXES);
    TreeView_SetExtendedStyle(tree_, TVS_EX_PARTIALCHECKBOXES | TVS_EX_DOUBLEBUFFER,
                              TVS_EX_PARTIALCHECKBOXES | TVS_EX_DOUBLEBUFFER);
    description_ = layout_.add(p, L"STATIC", L"", kStatic, 0, 0, 236, 560, 34);
    layout_.add(p, L"BUTTON", tr(L"標準の選択に戻す"), WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 274, 150, 26,
                IdDefaults);
    layout_.add(p, L"BUTTON", tr(L"すべて選択"), WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 156, 274, 110, 26, IdAll);
    count_ = layout_.add(p, L"STATIC", L"", WS_VISIBLE | SS_RIGHT | SS_NOPREFIX, 0, 276, 279, 284, 20);
    fillTree();
}

void SetupWindow::buildProgress() {
    HWND p = pages_[PageProgress];
    status_ = layout_.add(p, L"STATIC", L"", kStatic, 0, 0, 30, 560, 40);
    bar_ = layout_.add(p, PROGRESS_CLASSW, L"", WS_VISIBLE | PBS_MARQUEE, 0, 0, 78, 560, 18);
    uacNote_ = layout_.add(p, L"STATIC",
                           tr(L"管理者の確認（ユーザー アカウント制御）が表示されたら「はい」を選んでください。"
                              L"タスクバーで点滅していることがあります。"),
                           kStatic, 0, 0, 116, 560, 40);
}

void SetupWindow::buildFinish() {
    HWND p = pages_[PageFinish];
    resultText_ = layout_.add(p, L"STATIC", L"", kStatic, 0, 0, 0, 560, 120);
    launch_ = layout_.add(p, L"BUTTON", tr(L"MultiMouse を起動する"), WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, 0, 0,
                          130, 560, 22, IdLaunch);
    setCheck(launch_, BST_CHECKED);
    logNote_ = layout_.add(p, L"STATIC", trf(L"記録: %1", {tempDir() + L"MultiMouse-Setup.log"}).c_str(), kStatic, 0, 0,
                           262, 560, 36);
}

void SetupWindow::showPage(Page p) {
    page_ = p;
    for (int i = 0; i < PageCount; ++i) ShowWindow(pages_[i], i == p ? SW_SHOW : SW_HIDE);
    bool installLike = mode_ == Mode::Install || mode_ == Mode::Modify;
    bool canGoBack = (p == PageFeatures && mode_ == Mode::Install) ||
                     (p == PageFinish && installLike && (result_ == kElevationRefused || result_ == kAppStillRunning));
    ShowWindow(back_, canGoBack ? SW_SHOW : SW_HIDE);
    EnableWindow(back_, canGoBack);
    ShowWindow(cancel_, p == PageFinish ? SW_HIDE : SW_SHOW);
    EnableWindow(cancel_, p != PageProgress);
    EnableWindow(next_, p != PageProgress);
    const wchar_t* nextText = tr(L"次へ >");
    if (p == PageFeatures) nextText = mode_ == Mode::Modify ? tr(L"変更する") : tr(L"インストール");
    if (p == PageProgress) nextText = tr(L"お待ちください");
    if (p == PageFinish) nextText = tr(L"完了");
    SetWindowTextW(next_, nextText);
    updateHeader();
    if (p == PageWelcome) SetFocus(plan_.machine ? radioMachine_ : radioUser_);
    if (p == PageFeatures) SetFocus(tree_);
    if (p == PageFinish) SetFocus(next_);
}

void SetupWindow::updateHeader() {
    std::wstring version = widen(MM_VERSION);
    std::wstring title, sub;
    switch (mode_) {
        case Mode::Install: title = trf(L"MultiMouse %1 のセットアップ", {version}); break;
        case Mode::Modify: title = tr(L"MultiMouse の機能の追加・削除"); break;
        case Mode::Update: title = trf(L"MultiMouse を %1 に更新", {version}); break;
        case Mode::Uninstall: title = tr(L"MultiMouse のアンインストール"); break;
    }
    switch (page_) {
        case PageWelcome: sub = tr(L"マウス・ペン・タッチごとに専用のポインタを表示するアプリです。"); break;
        case PageFeatures: sub = tr(L"使う機能を選んでください。チェックを外した機能は設定画面に表示されません。"); break;
        case PageProgress:
            sub = mode_ == Mode::Uninstall ? tr(L"アンインストールしています。しばらくお待ちください。")
                                           : tr(L"インストールしています。しばらくお待ちください。");
            break;
        case PageFinish: sub = L""; break;
        default: break;
    }
    SetWindowTextW(title_, title.c_str());
    SetWindowTextW(subtitle_, sub.c_str());
    SetWindowTextW(hwnd_, title.c_str());
}

// ------------------------------------------------------------------ feature tree

void SetupWindow::fillTree() {
    updatingTree_ = true;
    nodes_.clear();
    components_ = components();
    auto insert = [&](HTREEITEM parent, const std::wstring& text, int kind, int index) {
        TVINSERTSTRUCTW is{};
        is.hParent = parent;
        is.hInsertAfter = TVI_LAST;
        is.item.mask = TVIF_TEXT | TVIF_PARAM;
        is.item.pszText = const_cast<wchar_t*>(text.c_str());
        is.item.lParam = static_cast<LPARAM>(nodes_.size());
        HTREEITEM item = TreeView_InsertItem(tree_, &is);
        nodes_.push_back({item, kind, index});
        return item;
    };
    const FeatureGroup groups[] = {FeatureGroup::Maintenance,   FeatureGroup::Pointer,    FeatureGroup::Automation,
                                   FeatureGroup::Collaboration, FeatureGroup::PenTouch,   FeatureGroup::Accessibility,
                                   FeatureGroup::Other};
    int groupIndex = 0;
    for (FeatureGroup g : groups) {
        HTREEITEM parent = insert(TVI_ROOT, widen(groupName(g, lang::english())), KindGroup, groupIndex++);
        for (int i = 0; i < kFeatureCount; ++i) {
            const FeatureInfo& f = featureInfo(static_cast<Feature>(i));
            if (f.group != g) continue;
            HTREEITEM item = insert(parent, featureName(f), KindFeature, i);
            bool on = std::find(plan_.features.begin(), plan_.features.end(), f.id) != plan_.features.end();
            setState(item, on ? 2 : 1);
        }
    }
    for (int shortcutGroup = 0; shortcutGroup < 2; ++shortcutGroup) {
        HTREEITEM parent = insert(TVI_ROOT, shortcutGroup ? tr(L"ショートカットと起動") : tr(L"追加のコンポーネント"),
                                  KindGroup, groupIndex++);
        for (size_t i = 0; i < components_.size(); ++i) {
            if (components_[i].shortcut != (shortcutGroup == 1)) continue;
            HTREEITEM item = insert(parent, components_[i].name, KindComponent, static_cast<int>(i));
            setState(item, plan_.has(components_[i].key) ? 2 : 1);
        }
    }
    for (const auto& n : nodes_) {
        if (n.kind == KindGroup) TreeView_Expand(tree_, n.item, TVE_EXPAND);
    }
    updatingTree_ = false;
    syncGroups();
    readTree();
    TreeView_SelectItem(tree_, nodes_.empty() ? nullptr : nodes_.front().item);
    TreeView_EnsureVisible(tree_, nodes_.empty() ? nullptr : nodes_.front().item);
}

int SetupWindow::stateOf(HTREEITEM item) const {
    UINT s = TreeView_GetItemState(tree_, item, TVIS_STATEIMAGEMASK);
    return static_cast<int>(s >> 12);
}

void SetupWindow::setState(HTREEITEM item, int state) {
    bool old = updatingTree_;
    updatingTree_ = true;
    TreeView_SetItemState(tree_, item, INDEXTOSTATEIMAGEMASK(state), TVIS_STATEIMAGEMASK);
    updatingTree_ = old;
}

const SetupWindow::Node* SetupWindow::nodeFor(HTREEITEM item) const {
    TVITEMW it{};
    it.mask = TVIF_PARAM;
    it.hItem = item;
    if (!item || !TreeView_GetItem(tree_, &it)) return nullptr;
    size_t i = static_cast<size_t>(it.lParam);
    return i < nodes_.size() ? &nodes_[i] : nullptr;
}

void SetupWindow::onTreeItemChanged(HTREEITEM item, int newState) {
    const Node* n = nodeFor(item);
    if (!n) return;
    if (n->kind == KindGroup) {
        // A click moves unchecked -> checked -> partly -> unchecked: checked selects the
        // whole group, anything else clears it.
        int target = newState == 2 ? 2 : 1;
        for (HTREEITEM c = TreeView_GetChild(tree_, item); c; c = TreeView_GetNextSibling(tree_, c)) setState(c, target);
    } else if (newState == 3) {
        setState(item, 1);  // single items have no "partly" state
    }
    syncGroups();
    readTree();
}

void SetupWindow::syncGroups() {
    for (const auto& n : nodes_) {
        if (n.kind != KindGroup) continue;
        int on = 0, total = 0;
        for (HTREEITEM c = TreeView_GetChild(tree_, n.item); c; c = TreeView_GetNextSibling(tree_, c)) {
            ++total;
            if (stateOf(c) == 2) ++on;
        }
        setState(n.item, on == 0 ? 1 : on == total ? 2 : 3);
    }
}

void SetupWindow::readTree() {
    plan_.features.clear();
    std::vector<std::string> keep;
    for (const auto& n : nodes_) {
        if (n.kind == KindFeature && stateOf(n.item) == 2) plan_.features.push_back(static_cast<Feature>(n.index));
        if (n.kind == KindComponent && stateOf(n.item) == 2) keep.emplace_back(components_[static_cast<size_t>(n.index)].key);
    }
    plan_.components = keep;
    setText(count_, trf(L"機能: %1 / %2", {std::to_wstring(plan_.features.size()), std::to_wstring(kFeatureCount)}));
}

void SetupWindow::selectDefaults(bool all) {
    Plan defaults = defaultPlan(plan_.machine);
    for (const auto& n : nodes_) {
        if (n.kind == KindFeature) {
            bool on = all || std::find(defaults.features.begin(), defaults.features.end(), static_cast<Feature>(n.index)) !=
                                 defaults.features.end();
            setState(n.item, on ? 2 : 1);
        } else if (n.kind == KindComponent) {
            const char* key = components_[static_cast<size_t>(n.index)].key;
            // "All" is about features and files; it does not add the desktop shortcut.
            bool on = defaults.has(key) || (all && !components_[static_cast<size_t>(n.index)].shortcut);
            setState(n.item, on ? 2 : 1);
        }
    }
    syncGroups();
    readTree();
}

void SetupWindow::showDescription(HTREEITEM item) {
    const Node* n = nodeFor(item);
    std::wstring text;
    if (n && n->kind == KindFeature) {
        const FeatureInfo& f = featureInfo(static_cast<Feature>(n->index));
        text = widen(lang::english() ? f.descEn : f.descJa);
    } else if (n && n->kind == KindComponent) {
        const ComponentInfo& c = components_[static_cast<size_t>(n->index)];
        text = c.description;
        if (std::string(c.key) == kCompService && !plan_.machine) {
            text += L" ";
            text += tr(L"（「自分だけ」でも、プログラムのコピーが Program Files に置かれます）");
        }
    } else if (n) {
        text = tr(L"グループのチェックで、その中の項目をまとめて選べます。");
    }
    setText(description_, text);
}

// ------------------------------------------------------------------ actions

void SetupWindow::onScopeChanged() {
    bool machine = getCheck(radioMachine_) == BST_CHECKED;
    if (machine == plan_.machine) return;
    std::wstring dir = trimmed(ui::getText(dirEdit_));
    if (dir.empty() || _wcsicmp(dir.c_str(), defaultDir(plan_.machine).c_str()) == 0) {
        ui::setText(dirEdit_, defaultDir(machine));
    }
    plan_.machine = machine;
    // The service is normal for all users, an extra UAC prompt for "only me".
    if (!existing_.found) {
        for (const auto& n : nodes_) {
            if (n.kind == KindComponent && std::string(components_[static_cast<size_t>(n.index)].key) == kCompService) {
                setState(n.item, machine || serviceInstalled() ? 2 : 1);
            }
        }
        syncGroups();
        readTree();
    }
}

void SetupWindow::browseFolder() {
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_IFileOpenDialog,
                                reinterpret_cast<void**>(&dlg)))) {
        return;
    }
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dlg->SetTitle(tr(L"インストール先のフォルダを選んでください"));
    if (SUCCEEDED(dlg->Show(hwnd_))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item))) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                std::wstring dir = trimmed(path);
                // Like other setups: a folder named MultiMouse inside the chosen one.
                size_t slash = dir.find_last_of(L"\\/");
                std::wstring last = slash == std::wstring::npos ? dir : dir.substr(slash + 1);
                if (_wcsicmp(last.c_str(), L"MultiMouse") != 0) dir += L"\\MultiMouse";
                ui::setText(dirEdit_, dir);
                CoTaskMemFree(path);
            }
            item->Release();
        }
    }
    dlg->Release();
}

void SetupWindow::onNext() {
    switch (page_) {
        case PageWelcome: {
            if (!existing_.found) {
                std::wstring dir = trimmed(ui::getText(dirEdit_));
                if (!absolutePath(dir)) {
                    MessageBoxW(hwnd_, tr(L"インストール先には「C:\\...」のような完全なフォルダのパスを入力してください。"),
                                tr(L"MultiMouse セットアップ"), MB_ICONWARNING);
                    SetFocus(dirEdit_);
                    return;
                }
                plan_.dir = dir;
                plan_.machine = getCheck(radioMachine_) == BST_CHECKED;
            }
            showPage(PageFeatures);
            showDescription(TreeView_GetSelection(tree_));
            break;
        }
        case PageFeatures:
            readTree();
            startWork();
            break;
        case PageFinish: finish(); break;
        default: break;
    }
}

void SetupWindow::onBack() {
    if (page_ == PageFeatures && mode_ == Mode::Install) showPage(PageWelcome);
    else if (page_ == PageFinish) showPage(PageFeatures);
}

bool SetupWindow::confirmCancel() {
    if (working_) return false;
    if (page_ == PageFinish) return true;
    return MessageBoxW(hwnd_, tr(L"セットアップを中止しますか？"), tr(L"MultiMouse セットアップ"),
                       MB_ICONQUESTION | MB_YESNO | MB_DEFBUTTON2) == IDYES;
}

void SetupWindow::startWork() {
    working_ = true;
    result_ = kOk;
    showPage(PageProgress);
    SendMessageW(bar_, PBM_SETMARQUEE, TRUE, 30);
    bool needsAdmin = mode_ == Mode::Uninstall ? (existing_.machine || serviceInstalled())
                                               : (plan_.machine || plan_.has(kCompService) || serviceInstalled());
    ShowWindow(uacNote_, needsAdmin && !isProcessElevated() ? SW_SHOW : SW_HIDE);
    ui::setText(status_, tr(L"準備しています…"));
    HWND hwnd = hwnd_;
    Mode mode = mode_;
    Plan plan = plan_;
    Existing existing = existing_;
    bool removeSettings = removeSettings_;
    if (worker_.joinable()) worker_.join();
    worker_ = std::thread([hwnd, mode, plan, existing, removeSettings] {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        Progress progress = [hwnd](const std::wstring& text) {
            PostMessageW(hwnd, WM_SETUP_PROGRESS, 0, reinterpret_cast<LPARAM>(new std::wstring(text)));
        };
        DWORD r = mode == Mode::Uninstall ? doUninstall(hwnd, existing, removeSettings, progress)
                                          : doInstall(hwnd, plan, existing, progress);
        if (SUCCEEDED(hr)) CoUninitialize();
        PostMessageW(hwnd, WM_SETUP_DONE, r, 0);
    });
}

void SetupWindow::onWorkDone(DWORD result) {
    working_ = false;
    result_ = result;
    if (worker_.joinable()) worker_.join();
    SendMessageW(bar_, PBM_SETMARQUEE, FALSE, 0);
    std::wstring text;
    bool installed = result == kOk || result == kServiceFailed;
    if (mode_ == Mode::Uninstall) {
        text = result == kOk ? std::wstring(tr(L"MultiMouse をアンインストールしました。"))
                             : std::wstring(tr(L"アンインストールは完了しましたが、一部を削除できませんでした。")) + L"\r\n" +
                                   describe(result);
        if (!removeSettings_) text += L"\r\n\r\n" + trf(L"設定とログは残しています: %1", {appDataDir()});
        text += L"\r\n\r\n";
        text += tr(L"サインアウトまたは再起動すると、Windows のマウスの設定が完全に元に戻ります。");
    } else if (installed) {
        text = mode_ == Mode::Modify ? std::wstring(tr(L"機能の変更が完了しました。"))
               : mode_ == Mode::Update ? trf(L"MultiMouse を %1 に更新しました。", {widen(MM_VERSION)})
                                       : trf(L"MultiMouse %1 をインストールしました。", {widen(MM_VERSION)});
        text += L"\r\n" + trf(L"インストール先: %1", {plan_.dir});
        if (result == kServiceFailed) {
            text += L"\r\n\r\n";
            text += tr(L"補助サービスは設定できませんでした（管理者の確認が取り消されたか、失敗しました）。"
                       L"あとから設定画面の「全体設定」→「メンテナンス」でオンにできます。");
        }
    } else {
        text = std::wstring(mode_ == Mode::Install ? tr(L"インストールできませんでした。") : tr(L"変更できませんでした。")) +
               L"\r\n" + describe(result);
        if (result == kElevationRefused || result == kAppStillRunning) {
            text += L"\r\n\r\n";
            text += tr(L"「< 戻る」で選択画面に戻り、もう一度試せます。");
        }
    }
    ui::setText(resultText_, text);
    ShowWindow(launch_, installed && mode_ != Mode::Uninstall ? SW_SHOW : SW_HIDE);
    showPage(PageFinish);
    FLASHWINFO fi{sizeof(fi), hwnd_, FLASHW_TRAY | FLASHW_TIMERNOFG, 3, 0};
    FlashWindowEx(&fi);
}

void SetupWindow::finish() {
    bool installed = result_ == kOk || result_ == kServiceFailed;
    if (mode_ != Mode::Uninstall && installed && getCheck(launch_) == BST_CHECKED) {
        if (!launchApp(plan_.dir)) logf("setup: could not start MultiMouse");
    }
    DestroyWindow(hwnd_);
}

// ------------------------------------------------------------------ window procedure

LRESULT CALLBACK SetupWindow::proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    SetupWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        self = static_cast<SetupWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<SetupWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return self ? self->handle(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT SetupWindow::handle(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_COMMAND: {
            int id = LOWORD(wp);
            int code = HIWORD(wp);
            switch (id) {
                case IdNext:
                case IDOK:
                    if (code == BN_CLICKED && IsWindowEnabled(next_)) onNext();
                    return 0;
                case IdBack:
                    if (code == BN_CLICKED) onBack();
                    return 0;
                case IdCancel:
                case IDCANCEL:
                    if (confirmCancel()) {
                        if (page_ != PageFinish) result_ = kCancelled;
                        DestroyWindow(hwnd_);
                    }
                    return 0;
                case IdMachine:
                case IdUser:
                    if (code == BN_CLICKED) onScopeChanged();
                    return 0;
                case IdBrowse:
                    if (code == BN_CLICKED) browseFolder();
                    return 0;
                case IdDefaults:
                case IdAll:
                    if (code == BN_CLICKED) selectDefaults(id == IdAll);
                    return 0;
                default: break;
            }
            break;
        }
        case WM_NOTIFY: {
            auto* hdr = reinterpret_cast<NMHDR*>(lp);
            if (hdr->hwndFrom == tree_) {
                if (hdr->code == TVN_ITEMCHANGEDW && !updatingTree_) {
                    auto* c = reinterpret_cast<NMTVITEMCHANGE*>(lp);
                    if ((c->uStateNew ^ c->uStateOld) & TVIS_STATEIMAGEMASK) {
                        onTreeItemChanged(c->hItem, static_cast<int>((c->uStateNew & TVIS_STATEIMAGEMASK) >> 12));
                    }
                } else if (hdr->code == TVN_SELCHANGEDW) {
                    showDescription(reinterpret_cast<NMTREEVIEWW*>(lp)->itemNew.hItem);
                }
            }
            break;
        }
        case WM_CTLCOLORSTATIC: {
            HDC dc = reinterpret_cast<HDC>(wp);
            SetBkColor(dc, GetSysColor(COLOR_WINDOW));
            SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
            return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
        }
        case WM_SETUP_PROGRESS: {
            std::unique_ptr<std::wstring> text(reinterpret_cast<std::wstring*>(lp));
            if (text && status_) ui::setText(status_, *text);
            return 0;
        }
        case WM_SETUP_DONE: onWorkDone(static_cast<DWORD>(wp)); return 0;
        case DM_GETDEFID: return MAKELRESULT(IdNext, DC_HASDEFID);
        case WM_DPICHANGED: {
            layout_.onDpiChanged(HIWORD(wp));
            LOGFONTW lf{};
            GetObjectW(layout_.boldFont(), sizeof(lf), &lf);
            lf.lfHeight = lf.lfHeight * 4 / 3;
            if (titleFont_) DeleteObject(titleFont_);
            titleFont_ = CreateFontIndirectW(&lf);
            SendMessageW(title_, WM_SETFONT, reinterpret_cast<WPARAM>(titleFont_), TRUE);
            const RECT* r = reinterpret_cast<const RECT*>(lp);
            SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_CLOSE:
            if (confirmCancel()) {
                if (page_ != PageFinish) result_ = kCancelled;
                DestroyWindow(hwnd_);
            }
            return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
        default: break;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

}  // namespace mm::setup
