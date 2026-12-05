// "Start with Windows" via HKCU\Software\Microsoft\Windows\CurrentVersion\Run.
#pragma once

namespace mm::autostart {

bool isEnabled();
bool setEnabled(bool enabled);

}  // namespace mm::autostart
