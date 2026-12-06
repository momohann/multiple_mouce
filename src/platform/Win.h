// Common Win32 include + small helpers shared by the Windows side of the app.
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <windows.h>

#include <cstdint>
#include <string>

namespace mm {

std::wstring widen(const std::string& utf8);
std::string narrow(const std::wstring& wide);
std::string narrow(const wchar_t* wide, size_t len);

inline uint64_t nowMs() { return GetTickCount64(); }

std::wstring exePath();
// %APPDATA%\MultiMouse (created on demand). Settings live here.
std::wstring appDataDir();
// %LOCALAPPDATA%\MultiMouse (created on demand). Logs live here.
std::wstring localDataDir();

bool isProcessElevated();
// True when the window belongs to a process with a higher integrity level than ours
// (input we inject cannot reach it because of UIPI).
bool isWindowHigherIntegrity(HWND hwnd);
// The process token carries the UI Access flag (started by the MultiMouse service):
// input reaches administrator windows and pointer windows go above the taskbar.
bool hasUiAccess();
// Executable file name of a process ("LockApp.exe"), empty when unknown.
std::wstring processImageName(DWORD pid);
// Makes `hwnd` the foreground window (keyboard focus), working around the
// foreground lock where Windows allows it. False when it could not be done.
bool bringToFront(HWND hwnd);

// Our own private window messages.
enum : UINT {
    WM_MM_CONFIG_CHANGED = WM_APP + 1,  // engine: config store changed
    WM_MM_DEVICES_CHANGED,              // ui: device list / status changed
    WM_MM_ENGINE_COMMAND,               // engine: queued command available
    WM_MM_NOTIFY,                       // ui: show a notification (wParam = NotifyCode)
    WM_MM_TRAY,                         // ui: tray icon callback
    WM_MM_SHOW_SETTINGS,                // ui: bring the settings window up (second instance)
    WM_MM_EXIT_FOR_UNINSTALL,           // ui: quit now (sent by "--uninstall")
    WM_MM_ENGINE_STATE,                 // ui: engine enabled/paused state changed
    WM_MM_TAB_RESULT,                   // engine: tab switch finished (lParam = TabResult*)
    WM_MM_TABS_LISTED,                  // ui: window / tab list ready (lParam = heap result)
    WM_MM_POINTER_INFO,                 // ui: a pointer's window / visibility info changed
    WM_MM_NATIVE_PEN,                   // engine: a pen moved the real cursor (wParam = x, lParam = y)
    WM_MM_NATIVE_PEN_TIP,               // engine: pen tip down (wParam = 1) / up (0)
    WM_MM_FEATURE_STATE,                // ui: screen tools state changed (Engine::featureState)
    WM_MM_UPDATE_RESULT,                // ui: update check / download finished (lParam = heap result)
    WM_MM_FOREIGN_MOUSE,                // engine: a button / wheel another program sent (wParam = message, lParam = mouseData)
};

enum class NotifyCode : WPARAM {
    ElevatedWindow = 1,  // tried to click an elevated window while not elevated
    HookFailed,
    WatchdogTripped,
    RawInputUnavailable,
    ElevatedYield,      // switched to the normal mouse for an administrator window
    AnnotationOn,       // drawing mode started (how to draw / leave)
    HookLost,           // Windows keeps removing the input hook: paused so no click goes astray
    AllMiceOff,         // every mouse is switched off in the settings: the normal mouse works meanwhile
};

}  // namespace mm
