// "Start with Windows" via HKCU\Software\Microsoft\Windows\CurrentVersion\Run.
#pragma once

#include <string>

namespace mm::autostart {

bool isEnabled();
bool setEnabled(bool enabled);
// Removes the Run entry (uninstall).
bool remove();

// The copy the user started (their own MultiMouse.exe), remembered before it hands
// over to the helper service's copy in Program Files. Autostart always points to
// that copy, never to the service's copy: otherwise deleting MultiMouse would leave
// the (old) service copy starting at every sign-in.
void rememberLauncher(const std::wstring& exe);
std::wstring preferredExe();
// Points an existing Run entry that targets the service's copy back to the user's
// own copy (entries written by 0.3.3 and earlier).
void repairTarget();

}  // namespace mm::autostart
