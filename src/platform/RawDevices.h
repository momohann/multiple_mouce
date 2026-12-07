// Raw Input device enumeration / registration.
#pragma once

#include <string>
#include <vector>

#include "core/DeviceId.h"
#include "core/Settings.h"
#include "platform/Win.h"

namespace mm {

struct RawDeviceInfo {
    HANDLE handle = nullptr;
    std::string path;          // device interface path (UTF-8)
    DeviceIdentity identity;   // identity.key is the settings key
    DeviceKind kind = DeviceKind::Unknown;
    std::string product;       // human readable name (of this collection)
    std::string group;         // physical device (see core/DeviceId physicalGroup); never empty
    std::string groupName;     // name of the physical device
    bool keyboard = false;
    USHORT usagePage = 0;
    USHORT usage = 0;
    // Mouse collections: 1 = reports a position (X / Y), 0 = only buttons / a wheel
    // (extra buttons of a pen tablet, a keyboard, a foot switch), -1 = unknown.
    int motion = -1;
    // Enumerated by software (ROOT / SWD): a vendor's virtual device that sends the
    // macros of a mouse; it is attached to that vendor's physical mouse.
    bool software = false;
};

// Mice, HID digitizers (pen / touch screen / touch pad) and keyboards.
std::vector<RawDeviceInfo> enumerateRawDevices();
bool queryRawDevice(HANDLE handle, RawDeviceInfo& out);

// Registers mouse, keyboard and digitizer raw input for `hwnd` in the background
// (RIDEV_INPUTSINK) with arrival/removal notifications (RIDEV_DEVNOTIFY).
bool registerRawInput(HWND hwnd);
void unregisterRawInput();

}  // namespace mm
