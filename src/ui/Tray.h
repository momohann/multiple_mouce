// Notification area icon + context menu.
#pragma once

#include <string>
#include <vector>

#include "platform/Win.h"

namespace mm::ui {

enum : UINT {
    IDM_TRAY_SETTINGS = 40001,
    IDM_TRAY_TOGGLE,
    IDM_TRAY_HIGHLIGHT,
    IDM_TRAY_EXIT,
    IDM_TRAY_IDENTIFY,
    IDM_TRAY_UNCONFINE,
    IDM_TRAY_GATHER,
    IDM_TRAY_ANNOTATE,
    IDM_TRAY_ANNOTATE_CLEAR,
    IDM_TRAY_SPOTLIGHT,
    IDM_TRAY_MAGNIFIER,
    IDM_TRAY_LOCK_OTHERS,
    IDM_TRAY_DEVICE_TEST,
    IDM_TRAY_PROFILE_NONE,
    IDM_TRAY_UPDATE,
    IDM_TRAY_CLEAR_LIMITS,
    IDM_TRAY_MACRO_STOP,
    IDM_TRAY_HELP,
    // Profiles: IDM_TRAY_PROFILE + index.
    IDM_TRAY_PROFILE = 40500,
    // Per pointer: IDM_TRAY_POINTER + index * kTrayPointerStride + TrayPointerAction.
    IDM_TRAY_POINTER = 41000,
};
inline constexpr UINT kTrayPointerStride = 16;
enum TrayPointerAction : UINT {
    TrayStandard = 0,    // no fixed window / tab
    TrayFixPrevious,     // fix to the window that was in front before the menu opened
    TrayConfine,         // toggle "keep inside the window"
    TrayAllDisplays,     // remove the display limit
    TrayEnable,          // toggle shown / hidden
    TraySettings,        // open the settings at this pointer's window / tab page
};

// One pointer in the tray menu (window / tab limits must be changeable even when
// no pointer can reach the settings window).
struct TrayPointerItem {
    std::wstring name;
    bool enabled = true;
    bool connected = false;
    bool fixed = false;          // window / tab fixed
    std::wstring fixedText;      // what it is fixed to
    bool confine = false;
    bool displaysLimited = false;
};

struct TrayMenuModel {
    bool enabled = true;
    bool safeMode = false;
    bool confineSuspended = false;
    std::wstring toggleHotkey;
    std::wstring identifyHotkey;
    std::wstring previousWindow;  // title of the window in front before the menu ("" = none)
    std::vector<TrayPointerItem> pointers;
    // Screen tools (shown only when their feature is on).
    bool gather = false;
    std::wstring gatherHotkey;
    bool annotation = false;
    bool annotating = false;
    bool annotationShown = false;
    std::wstring annotateHotkey;
    bool spotlight = false;  // spotlight and magnifier
    bool spotlightOn = false;
    bool magnifierOn = false;
    std::wstring spotlightHotkey;
    std::wstring magnifierHotkey;
    bool priority = false;
    bool othersLocked = false;
    std::wstring lockHotkey;
    bool macros = false;         // auto clicker / macros installed and on
    bool macrosRunning = false;  // one runs (or a recording)
    std::wstring macroStopHotkey;
    bool deviceTest = false;
    bool profiles = false;
    std::vector<std::wstring> profileNames;
    int activeProfile = -1;
    std::wstring updateVersion;  // a newer version is published ("" = none)
};

// Generated at runtime (no binary resources needed). `active` selects the colour.
HICON makeAppIcon(bool active, int size);

class Tray {
public:
    ~Tray();
    bool create(HWND owner, UINT callbackMsg);
    void destroy();
    void recreate();  // after Explorer restarts ("TaskbarCreated")
    void setState(bool enabled, bool active);
    // Second line of the icon's tip ("" = none), e.g. that an update is available.
    void setNote(const std::wstring& note);
    // `tag` tells what a click on the notification is about (lastBalloonTag()).
    static constexpr int kBalloonUpdate = 1;
    void balloon(const std::wstring& title, const std::wstring& text, int tag = 0);
    int lastBalloonTag() const { return balloonTag_; }
    // Shows the menu at the cursor (or at the icon) and returns the command (0 = none).
    UINT showMenu(const TrayMenuModel& m);

private:
    HWND owner_ = nullptr;
    UINT msg_ = 0;
    bool created_ = false;
    bool enabled_ = true;
    bool active_ = true;
    HICON iconOn_ = nullptr;
    HICON iconOff_ = nullptr;
    std::wstring note_;
    int balloonTag_ = 0;
    std::wstring tipText() const;
};

}  // namespace mm::ui
