// Settings window: pointer list on the left, per pointer settings tabs on the right.
// Every change is applied immediately (live) and saved shortly afterwards.
#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "core/Settings.h"
#include "engine/Engine.h"
#include "platform/AppTabs.h"
#include "platform/ConfigStore.h"
#include "ui/Tray.h"
#include "ui/UiKit.h"

namespace mm::ui {

// A set of two-way bindings between controls and a settings struct T.
template <class T>
struct BindingSet {
    struct Item {
        HWND ctrl = nullptr;
        std::function<void(const T&)> load;     // settings -> control
        std::function<void(T&)> store;          // control -> settings
        std::function<void(const T&)> refresh;  // enable states / value labels
    };
    std::vector<Item> items;
    Item* find(HWND h) {
        for (auto& i : items) {
            if (i.ctrl == h) return &i;
        }
        return nullptr;
    }
};

// One row of the window / tab picker.
struct TargetRow {
    std::string exe;
    std::string title;
    std::string tab;  // empty: the window itself
    bool selectedTab = false;
};
// Result of the background tab enumeration (WM_MM_TABS_LISTED).
struct TargetListing {
    uint64_t generation = 0;
    std::vector<TargetRow> rows;
};

class MainWindow {
public:
    static constexpr const wchar_t* kClassName = L"MultiMouseMain";

    MainWindow(ConfigStore& store, Engine& engine);
    ~MainWindow();

    bool create();
    HWND hwnd() const { return hwnd_; }
    void showWindow();
    bool preTranslate(MSG* msg);

    std::function<void()> onExit;
    std::function<void()> onUninstall;  // "アンインストール" in the global settings
    std::function<void()> onHotkeysChanged;
    std::function<void()> onRestartElevated;
    std::function<void()> onRestartUiAccess;  // restart through the service with UI Access

    // Hotkey ids registered by App on this window.
    static constexpr int kHotkeyToggle = 1;
    static constexpr int kHotkeyHighlight = 2;
    static constexpr int kHotkeyIdentify = 3;
    static constexpr int kHotkeyMenu = 4;

    // Once, on the first start: offer the helper service (lock screen, administrator
    // windows, above the taskbar).
    void maybeOfferService();

private:
    enum Page {
        PageGeneral,
        PageMovement,
        PageTarget,  // window / tab ("使用するタブ")
        PageDisplay,
        PageAppearance,
        PageHighlight,
        PageWindows,
        PageCount
    };

    struct Row {
        std::string key;
        bool global = false;
        bool editable = true;
        bool configured = false;
        bool connected = false;
        int activePointers = 0;
        DeviceKind kind = DeviceKind::Unknown;
        std::string name;
        std::string product;
        std::string path;
        std::vector<std::string> tags;
        bool unused = false;  // device without a pointer of its own (shown on request)
    };

    static LRESULT CALLBACK wndProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT handle(UINT msg, WPARAM wp, LPARAM lp);

    // MainWindow.cpp
    void buildFrame();
    void refreshList();
    void fillTagCombo();
    void onSelectionChanged();
    void showPageFor(const Row* row);
    void loadCurrent();
    void refreshControls();
    void onControl(HWND ctrl);
    void commitPointer();
    void commitGlobal();
    void scheduleSave();
    void updateStatusText();
    void onNotify(NotifyCode code);
    void toggleEnabled();
    void highlightSelected();
    void highlightTag();
    void deleteSelected();
    void chooseColor(Color& c);
    void browseRoleImage();
    void fillRoleList();
    void loadRoleHotspot();
    void showTrayMenu();
    void onTrayCommand(UINT cmd);
    void openPointerPage(const std::string& key, int page);
    void modifyPointer(const std::string& key, const std::function<void(PointerSettings&)>& fn);
    static void CALLBACK foregroundProc(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);
    void refreshMonitorList();
    void refreshTargetList();
    void onTargetListed(TargetListing* listing);
    void fillTargetList();
    void onTargetPicked(int index);
    void updateTargetStatus();
    void updateSecureStatus();
    void runSecureCommand(bool enable);
    LRESULT onCtlColor(HDC dc, HWND ctrl);
    const Row* currentRow() const;

    // MainWindowPages.cpp
    void buildPages();
    void buildGeneralPage(HWND page);
    void buildMovementPage(HWND page);
    void buildTargetPage(HWND page);
    void buildDisplayPage(HWND page);
    void buildAppearancePage(HWND page);
    void buildHighlightPage(HWND page);
    void buildWindowsPage(HWND page);
    void buildGlobalPage(HWND page);

    // Control factories (design units inside a page).
    HWND label(HWND page, const wchar_t* text, int x, int y, int w, int h = 20);
    HWND edit(HWND page, int x, int y, int w, int h = 24, DWORD extraStyle = 0);
    HWND check(HWND page, const wchar_t* text, int x, int y, int w, bool triState = false);
    HWND radio(HWND page, const wchar_t* text, int x, int y, int w, bool group);
    HWND combo(HWND page, int x, int y, int w, std::initializer_list<const wchar_t*> items);
    HWND slider(HWND page, int x, int y, int w, int minV, int maxV);
    HWND button(HWND page, const wchar_t* text, int x, int y, int w, int h = 26);
    HWND swatch(HWND page, int x, int y, std::function<Color()> color);

    ConfigStore& store_;
    Engine& engine_;
    HWND hwnd_ = nullptr;
    Layout layout_;
    Tray tray_;
    UINT taskbarCreated_ = 0;
    int nextId_ = 1000;
    bool loading_ = false;

    HWND list_ = nullptr;
    HWND filter_ = nullptr;
    HWND tab_ = nullptr;
    HWND tagCombo_ = nullptr;
    HWND status_ = nullptr;
    HWND infoLabel_ = nullptr;
    HWND pages_[PageCount] = {};
    HWND globalPage_ = nullptr;
    HWND monitorList_ = nullptr;
    HWND absMonitorCombo_ = nullptr;
    HWND kindNote_ = nullptr;
    HWND targetList_ = nullptr;
    HWND targetStatus_ = nullptr;
    HWND secureStatus_ = nullptr;
    HWND secureOn_ = nullptr;
    HWND secureOff_ = nullptr;
    HWND roleList_ = nullptr;     // per state images (appearance page)
    HWND roleHotX_ = nullptr;
    HWND roleHotY_ = nullptr;
    int selectedRole_ = 0;
    HWND showUnused_ = nullptr;   // "show unused devices" check box under the list
    HWINEVENTHOOK foregroundHook_ = nullptr;
    HWND lastForeground_ = nullptr;      // last window of another program in front
    std::vector<std::string> trayKeys_;  // pointers of the last tray menu
    std::string trayFixExe_;             // window offered by the last tray menu
    std::string trayFixTitle_;

    std::vector<Row> rows_;
    std::string selectedKey_;
    PointerSettings current_;
    GlobalSettings global_;
    AppConfig snapshot_;

    BindingSet<PointerSettings> pointerBindings_;
    BindingSet<GlobalSettings> globalBindings_;
    std::map<HWND, std::function<void()>> actions_;
    std::map<HWND, std::function<Color()>> swatches_;
    std::map<COLORREF, HBRUSH> brushes_;
    std::vector<std::string> monitorIds_;  // rows of monitorList_ / absMonitorCombo_ (index 0 = Windows)
    std::vector<TargetRow> targetRows_;    // rows of targetList_
    uint64_t targetGeneration_ = 0;
    app_tabs::ComWorker worker_;           // UI Automation calls off the UI thread
};

}  // namespace mm::ui
