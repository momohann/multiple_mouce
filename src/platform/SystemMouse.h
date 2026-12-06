// Reading the global Windows mouse settings and temporarily overriding some of them
// while the engine runs. Every temporary change is runtime-only (not written to the
// user profile) and is also recorded under HKCU\Software\MultiMouse\Restore so that
// it can be undone on the next start if the app ever crashes.
#pragma once

#include "core/Acceleration.h"
#include "core/Settings.h"
#include "platform/Win.h"

namespace mm {

MouseValues readSystemMouseValues();
WindowsCurve readSystemMouseCurve();

// Crash-safe restore record.
namespace restore_record {
void setDword(const wchar_t* name, DWORD value);
bool getDword(const wchar_t* name, DWORD& value);
void remove(const wchar_t* name);
// Applies and clears whatever an earlier (crashed) run left behind. `root`: the user
// hive holding the record (another user's hive, e.g. SYSTEM's for the sign-in screen
// helper, when an administrator cleans up).
void recoverFromPreviousRun(HKEY root = HKEY_CURRENT_USER);
}  // namespace restore_record

// While active, ClickLock / pointer trails / Ctrl "show location" / hide-while-typing are disabled
// system-wide because the engine emulates them per pointer, and the double-click
// time / wheel lines are switched to the values of the pointer that is acting.
class SystemMouseGuard {
public:
    void begin();
    void end();
    bool active() const { return active_; }

    // Values the user configured in Windows (ignores our temporary changes).
    const MouseValues& original() const { return original_; }
    // Call on WM_SETTINGCHANGE: picks up changes the user made in the control panel.
    void refresh();

    void applyDoubleClickTime(int ms);
    void applyWheelScrollLines(int lines);  // -1 = page

private:
    bool active_ = false;
    MouseValues original_;
    int appliedDoubleClick_ = -1;
    int appliedWheelLines_ = -2;
};

}  // namespace mm
