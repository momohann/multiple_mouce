// Pointers on the secure desktop: the lock screen, the sign-in screen (also when
// nobody is signed in) and UAC prompts.
//
// Those screens live on the "Winlogon" desktop, which only SYSTEM may draw on. A
// small Windows service (LocalSystem, auto start) therefore launches a helper
// process ("MultiMouse.exe --secure-desktop") on winsta0\Winlogon of the active
// console session. The helper runs the same engine in secure-desktop mode and is
// active only while that desktop receives input; the user's own MultiMouse handles
// the normal desktop.
//
// The same service also starts the user's own MultiMouse with "UI Access" (the right
// Windows gives screen readers and on-screen keyboards): only then may it draw above
// the taskbar / Start / the lock screen and work on administrator windows such as
// Task Manager. It only ever starts the copy in %ProgramFiles%\MultiMouse, as the
// signed-in user (never elevated), when MultiMouse asks for it through a named pipe.
//
// Security: the service binary, its settings and the cursor images it draws are
// kept in %ProgramFiles%\MultiMouse, which only administrators can change. The
// settings are copied there by an elevated "--secure-install / --secure-apply"
// run, so a standard user can never make the SYSTEM process read files they control.
#pragma once

#include <string>

#include "platform/Win.h"

namespace mm::secure_desktop {

inline constexpr wchar_t kServiceName[] = L"MultiMouseSecureDesktop";

std::wstring installDir();     // %ProgramFiles%\MultiMouse
std::wstring installedExe();   // installDir\MultiMouse.exe
std::wstring configPath();     // installDir\secure-desktop.json
std::wstring imageDir();       // installDir\images
std::wstring logDir();         // installDir\logs

enum class State { NotInstalled, Stopped, Starting, Running, Unknown };
State queryState();
const wchar_t* describe(State s);

// Exit codes of the elevated commands.
enum ExitCode : DWORD {
    kOk = 0,
    kNotElevated = 2,
    kCopyFailed = 3,
    kExportFailed = 4,
    kServiceFailed = 5,
    kBadArguments = 6,
};
const wchar_t* describeExitCode(DWORD code);

// ---- elevated commands (MultiMouse.exe --secure-install <config> ...)
DWORD install(const std::wstring& sourceConfig);    // copy exe, export settings, (re)create + start service
DWORD apply(const std::wstring& sourceConfig);      // export settings only (the helper reloads them)
DWORD uninstall();

// Starts "MultiMouse.exe <args>" elevated (UAC prompt) and waits for it.
// Returns false when the user cancelled; exitCode receives the command's result.
bool runElevated(HWND owner, const std::wstring& args, DWORD& exitCode);

// ---- UI Access ("--ui-access-child" is the copy the service started)
// True when the installed copy is this very program (same path or same bytes), so
// starting it instead of ourselves changes nothing but the rights.
bool installedCopyMatches();
// Asks the service to start the installed copy with UI Access in our session.
// `mode` is "show", "autostart" or "" (passed on to the new process). Returns true
// when it was started; the caller then exits.
bool requestUiAccessLaunch(const std::wstring& mode);

// ---- service process ("--service")
int runService();

// Name of the event the service sets to stop the helper of `session`.
std::wstring stopEventName(DWORD session);

}  // namespace mm::secure_desktop
