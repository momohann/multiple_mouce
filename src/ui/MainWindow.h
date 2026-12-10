// Settings window: pointer list on the left, per pointer settings tabs on the right,
// and the global settings (pages of their own) on the "全体設定" row.
// Every change is applied immediately (live) and saved shortly afterwards.
#pragma once

#include <functional>
#include <map>
#include <set>
#include <memory>
#include <string>
#include <vector>

#include "core/Features.h"
#include "core/Macro.h"
#include "core/Settings.h"
#include "core/Version.h"
#include "engine/Engine.h"
#include "platform/AppTabs.h"
#include "platform/ConfigStore.h"
#include "ui/CurveEditor.h"
#include "ui/DeviceTestWindow.h"
#include "ui/HelpWindow.h"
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

// Result of the background update check / download (WM_MM_UPDATE_RESULT).
struct UpdateResult {
    enum Stage { Checked, Downloaded } stage = Checked;
    bool interactive = false;
    bool ok = false;
    std::wstring error;
    std::string version, url, sha256, notes;
    std::string commit;             // the branch's commit everything is read at ("" = the branch)
    std::vector<UpdateFile> files;  // Checked: other files of a portable copy
    bool portable = false;          // this copy has no installation: it replaces its own files
    std::wstring file;              // Downloaded: the verified setup program (portable: MultiMouse.exe)
    std::vector<std::pair<std::string, std::wstring>> extras;  // Downloaded (portable): path -> verified file
};

class MainWindow {
public:
    static constexpr const wchar_t* kClassName = L"MultiMouseMain";

    MainWindow(ConfigStore& store, Engine& engine);
    ~MainWindow();

    // Safe mode: the engine is not running; the window offers recovery tools.
    void setSafeMode(bool safe) { safeMode_ = safe; }
    bool create();
    HWND hwnd() const { return hwnd_; }
    void showWindow();
    void clearAllLimits();
    bool preTranslate(MSG* msg);
    // After the start: automatic update check (if configured).
    void startupTasks();

    std::function<void()> onExit;
    std::function<void()> onUninstall;  // "アンインストール" in the global settings
    std::function<void()> onHotkeysChanged;
    std::function<void()> onRestartElevated;
    std::function<void()> onRestartUiAccess;  // restart through the service with UI Access
    std::function<void(const std::wstring& args)> onRestart;  // restart this program (safe mode <-> normal, language)
    // Quit and start another program file (a portable copy after its update).
    std::function<void(const std::wstring& exe, const std::wstring& args)> onRestartAs;

    // Hotkey ids registered by App on this window.
    static constexpr int kHotkeyToggle = 1;
    static constexpr int kHotkeyHighlight = 2;
    static constexpr int kHotkeyIdentify = 3;
    static constexpr int kHotkeyMenu = 4;
    static constexpr int kHotkeyGather = 5;
    static constexpr int kHotkeyAnnotate = 6;
    static constexpr int kHotkeySpotlight = 7;
    static constexpr int kHotkeyMagnifier = 8;
    static constexpr int kHotkeyLockOthers = 9;
    static constexpr int kHotkeyMacroStop = 10;
    // Auto clicker / macro hotkeys of the pointers: kHotkeyMacroBase + index in the
    // list given to setMacroHotkeys (at most kMaxMacroHotkeys).
    static constexpr int kHotkeyMacroBase = 100;
    static constexpr int kMaxMacroHotkeys = 64;
    void setMacroHotkeys(std::vector<MacroHotkey> list);

    // Once, on the first start: offer the helper service (lock screen, administrator
    // windows, above the taskbar).
    void maybeOfferService();

private:
    enum Page {
        PageGeneral,
        PageMovement,
        PageButtons,
        PageTarget,  // window / tab ("使用するタブ")
        PageDisplay,
        PageAppearance,
        PageHighlight,
        PageAssist,
        PageMacro,  // auto clicker and macros ("自動操作")
        PageWindows,
        PageCount
    };
    enum GlobalPage {
        GPageBasic,
        GPageView,  // the look of this window ("設定画面")
        GPageFeatures,
        GPageCollab,
        GPageDevices,
        GPageProfiles,
        GPageMaintenance,
        GPageCount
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

    // Controls created while a scope is active belong to its features: they are
    // hidden when none of them is installed and turned on.
    struct FeatureScope {
        FeatureScope(MainWindow& w, std::initializer_list<Feature> f) : w_(w), saved_(w.scope_) { w.scope_ = f; }
        ~FeatureScope() { w_.scope_ = saved_; }
        MainWindow& w_;
        std::vector<Feature> saved_;
    };
    struct ScopedControl {
        HWND hwnd;
        std::vector<Feature> features;
        bool inverse;  // shown only when none of the features is on (notes)
    };

    static LRESULT CALLBACK wndProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT handle(UINT msg, WPARAM wp, LPARAM lp);

    // MainWindow.cpp
    void buildFrame();
    void layoutFrame();            // positions for the window's size (it can be resized)
    void applyLook(bool initial);  // theme, size, spacing and sliders from the global settings
    void resizeSliders();
    void selectTab(int delta);     // Ctrl+Tab / Ctrl+Shift+Tab
    // The built-in help (F1); with `forPage`, at the part about the page shown.
    void openHelp(bool forPage = true);
    void openFolder(const std::wstring& dir);  // in Explorer; tells the path when that fails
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
    LRESULT onListCustomDraw(LPARAM lp);  // device list: gray for absent devices, green "in use"
    const Row* currentRow() const;
    void applyFeatureVisibility();
    HWND scoped(HWND h);
    HWND emptyNote(HWND page, std::initializer_list<Feature> features, int y);
    void reloadAll();  // the whole configuration changed (profile, restore)
    // Registers the hotkeys again when the settings now hold other ones than those
    // registered (profile switch, restored or deleted settings).
    void refreshHotkeysIfChanged();

    // MainWindowPages.cpp (pointer pages)
    void buildPages();
    void buildGeneralPage(HWND page);
    void buildMovementPage(HWND page);
    void buildButtonsPage(HWND page);
    void buildTargetPage(HWND page);
    void buildDisplayPage(HWND page);
    void buildAppearancePage(HWND page);
    void buildHighlightPage(HWND page);
    void buildAssistPage(HWND page);
    void buildWindowsPage(HWND page);
    void buildMacroPage(HWND page);
    void fillMacroList();
    void onMacroPicked();
    void macroAdd();
    void macroDelete();
    void macroRunSelected();
    void macroRecordToggle();
    void macroInsertStep();
    void updateMacroButtons();
    void onMacroRecorded(MacroRecording* r);
    void applyMonoFont();
    void fillGestureList();
    void loadGestureAction();
    void fillKeyboardCombo();

    // MainWindowGlobal.cpp (global pages)
    void buildGlobalBasicPage(HWND page);
    void buildViewPage(HWND page);
    void buildFeaturesPage(HWND page);
    void buildCollabPage(HWND page);
    void buildDevicesPage(HWND page);
    void buildProfilesPage(HWND page);
    void buildMaintenancePage(HWND page);
    void fillFeatureList();
    void onFeatureToggled(int index);
    void showFeatureDescription(int index);

    // MainWindowTools.cpp (profiles, backups, diagnostics, updates)
    void refreshProfiles();
    std::string selectedProfile() const;
    void profileSwitch(const std::string& name);
    void profileSaveNew();
    void profileOverwrite();
    void profileRename();
    void profileDelete();
    void profileDetach();
    void fillRuleList();
    void ruleAdd(bool update);
    void ruleDelete();
    void ruleFromForeground();
    void onRulePicked(int index);
    void onForegroundChanged(HWND w);
    void backupNow();
    void restoreBackup();
    void exportSettings();
    void importSettings();
    bool applyConfigFile(const std::wstring& path);
    void saveDiagnostics();
    std::string systemReport();
    void checkForUpdates(bool interactive);
    void autoCheckForUpdates();  // when on and the last check is a few hours old
    void onUpdateResult(UpdateResult* r);
    void setUpdateAvailable(const std::string& version);
    void announceUpdate();
    std::wstring updateSourceText() const;
    // Changes the global settings everywhere they are kept (store, snapshot, page copy).
    void editGlobal(const std::function<void(GlobalSettings&)>& fn);
    void updateFromFile();
    void runSetup(const std::wstring& path, bool modify);
    // Portable copy: this program file (and `extras`, paths relative to it) replaced by
    // the given files, then a restart. False (with a message) when it could not.
    bool replacePortable(const std::wstring& newExe, const std::vector<std::pair<std::string, std::wstring>>& extras);
    void openDeviceTest();
    void updateMaintenanceStatus();

    // Control factories (design units inside a page).
    HWND label(HWND page, const wchar_t* text, int x, int y, int w, int h = 20);
    HWND edit(HWND page, int x, int y, int w, int h = 24, DWORD extraStyle = 0);
    HWND check(HWND page, const wchar_t* text, int x, int y, int w, bool triState = false);
    HWND radio(HWND page, const wchar_t* text, int x, int y, int w, bool group);
    HWND combo(HWND page, int x, int y, int w, std::initializer_list<const wchar_t*> items);
    HWND slider(HWND page, int x, int y, int w, int minV, int maxV);
    HWND button(HWND page, const wchar_t* text, int x, int y, int w, int h = 26);
    HWND swatch(HWND page, int x, int y, std::function<Color()> color);
    HWND header(HWND page, const wchar_t* text, int x, int y, int w);
    // Explanations and hints: gray, so the settings themselves stand out.
    HWND note(HWND page, const wchar_t* text, int x, int y, int w, int h = 20);
    // Section heading look: bold, accent color, a rule underneath.
    void markHeader(HWND page, HWND label);
    void themeList(HWND list);  // Explorer look (clear selection and hover)

    ConfigStore& store_;
    Engine& engine_;
    HWND hwnd_ = nullptr;
    Layout layout_;
    Tray tray_;
    UINT taskbarCreated_ = 0;
    int nextId_ = 1000;
    bool loading_ = false;
    bool safeMode_ = false;

    HWND list_ = nullptr;
    HWND filter_ = nullptr;
    HWND tagButton_ = nullptr;
    HWND frameButtons_[4] = {};  // identify, highlight, delete, close (under the list)
    HWND tab_ = nullptr;
    HWND globalTab_ = nullptr;
    HWND tagCombo_ = nullptr;
    HWND status_ = nullptr;
    HWND infoLabel_ = nullptr;
    HWND pages_[PageCount] = {};
    HWND gpages_[GPageCount] = {};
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
    // buttons page
    HWND gestureList_ = nullptr;
    HWND gestureAction_ = nullptr;
    HWND gestureKeys_ = nullptr;
    int selectedGesture_ = 0;
    std::vector<std::string> gesturePatterns_;  // rows of gestureList_
    // movement page
    CurveEditor curve_;
    bool curveEditY_ = false;
    // assist page
    HWND keyboardCombo_ = nullptr;
    std::vector<std::string> keyboardKeys_;  // rows of keyboardCombo_ (0 = none)
    // features page
    HWND featureList_ = nullptr;
    HWND featureDesc_ = nullptr;
    // profiles page
    HWND profileList_ = nullptr;
    HWND profileName_ = nullptr;
    HWND profileStatus_ = nullptr;
    HWND ruleList_ = nullptr;
    HWND ruleExe_ = nullptr;
    HWND ruleTitle_ = nullptr;
    HWND ruleProfile_ = nullptr;
    HWND ruleFallback_ = nullptr;
    std::vector<std::string> profileNames_;  // rows of profileList_
    // auto clicker / macro page
    std::vector<MacroHotkey> macroHotkeys_;  // registered macro hotkeys (see kHotkeyMacroBase)
    std::string hotkeySig_;                  // every hotkey of the settings last registered
    HWND macroList_ = nullptr;
    HWND macroScript_ = nullptr;
    HWND macroError_ = nullptr;
    HWND macroRun_ = nullptr;
    HWND macroRecord_ = nullptr;
    HWND macroInsert_ = nullptr;
    HWND autoClickRun_ = nullptr;
    HWND autoClickRate_ = nullptr;
    HFONT monoFont_ = nullptr;
    int selectedMacro_ = 0;
    std::string macroListKey_;  // the pointer the macro list was filled for
    // maintenance page
    HWND backupStatus_ = nullptr;
    HWND updateStatus_ = nullptr;
    bool updateBusy_ = false;
    std::string updateAvailable_;  // newer version known from the last check ("" = none)
    std::string updateAnnounced_;  // version the notification was shown for in this run
    static constexpr UINT_PTR kUpdateTimer = 2;

    HWINEVENTHOOK foregroundHook_ = nullptr;
    HWND lastForeground_ = nullptr;      // last window of another program in front
    std::vector<std::string> trayKeys_;  // pointers of the last tray menu
    std::vector<std::string> trayProfiles_;
    std::string trayFixExe_;             // window offered by the last tray menu
    std::string trayFixTitle_;
    FeatureState featureState_;

    std::vector<Row> rows_;
    std::string selectedKey_;
    PointerSettings current_;
    GlobalSettings global_;
    AppConfig snapshot_;

    std::vector<Feature> scope_;
    std::vector<ScopedControl> scoped_;
    BindingSet<PointerSettings> pointerBindings_;
    BindingSet<GlobalSettings> globalBindings_;
    std::map<HWND, std::function<void()>> actions_;
    std::map<HWND, std::function<Color()>> swatches_;
    std::map<COLORREF, HBRUSH> brushes_;
    std::set<HWND> headers_;  // section headings (accent color)
    std::set<HWND> notes_;    // explanations (gray)
    std::set<HWND> rules_;    // thin lines under headings
    struct SliderItem {
        HWND hwnd;
        int x, y, w;  // design units of the row it was created for
    };
    std::vector<SliderItem> sliders_;
    int sliderSize_ = 1;      // GlobalSettings::uiSliderSize the sliders have
    std::vector<std::string> monitorIds_;  // rows of monitorList_ / absMonitorCombo_ (index 0 = Windows)
    std::vector<TargetRow> targetRows_;    // rows of targetList_
    uint64_t targetGeneration_ = 0;
    app_tabs::ComWorker worker_;           // UI Automation / network calls off the UI thread
    std::unique_ptr<DeviceTestWindow> deviceTest_;
    std::unique_ptr<HelpWindow> help_;
};

}  // namespace mm::ui
