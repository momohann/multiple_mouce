// Stable identification of input devices across reconnects (platform independent).
//
// Raw Input device handles change on every reconnect / reboot, so settings are keyed
// by the device interface path instead, e.g.
//   \\?\HID#VID_046D&PID_C077#7&2f8a9b1&0&0000#{378de44c-56ef-11d1-bc8c-00a0c91405dd}
// becomes the key
//   hid#vid_046d&pid_c077#7&2f8a9b1&0&0000
// The instance part depends on the USB port, so when a device moves to another
// port we fall back to matching by VID/PID (+ interface/collection).
#pragma once

#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace mm {

// Key used for input that has no physical device (hDevice == NULL): precision
// touchpads on some systems, remote-control tools, other software's SendInput.
inline constexpr const char* kSyntheticDeviceKey = "synthetic";

struct DeviceIdentity {
    std::string key;        // normalized key (see above)
    uint16_t vid = 0;
    uint16_t pid = 0;
    std::string subFunction;  // e.g. "mi_01&col02" (empty when not present)
    bool hasVidPid() const { return vid != 0 || pid != 0; }
};

std::string toLowerAscii(std::string s);

// Normalizes a device interface path into a settings key.
std::string makeDeviceKey(const std::string& devicePath);

// Extracts VID/PID/sub-function from a path or key. Handles USB style
// ("VID_046D&PID_C077") and Bluetooth style ("_VID&0002046d_PID&b023").
DeviceIdentity parseDeviceIdentity(const std::string& pathOrKey);

// Chooses which stored settings key a device should use:
//  1. exact key match;
//  2. otherwise a stored key with the same VID/PID/sub-function that is not
//     currently used by another connected device (first in sorted order).
// Returns nullopt when the device has never been seen.
std::optional<std::string> matchStoredKey(const DeviceIdentity& device,
                                          const std::vector<std::string>& storedKeys,
                                          const std::set<std::string>& keysInUse);

// Pointer keys for multi-contact devices (touch screens / pens): "<device>@<slot>".
std::string makeSlotKey(const std::string& deviceKey, int slot);
// Splits a slot key; returns false when the key has no slot suffix.
bool splitSlotKey(const std::string& key, std::string& deviceKey, int& slot);

// One physical device often exposes several HID collections (a pen display: pen,
// mouse mode, vendor interfaces; a keyboard: keyboard + mouse for its knob). They are
// grouped so the device has one pointer and one entry in the settings window.
//  * USB: the USB device node ("usb#<instance id>") - all its interfaces and
//    collections; separate devices behind one hub stay separate.
//  * otherwise containerId: DEVPKEY_Device_ContainerId of the collection ("{...}" or
//    bare). Windows gives every function of one physical device (Bluetooth...) the
//    same container; the "local machine" container (internal / virtual devices) is
//    ignored, and the node naming the device is used instead.
//  * chain: device instance ids from the HID collection up towards the root.
struct PhysicalGroup {
    std::string key;  // "usb#<id>", "container#<guid>" or "node#<instance id>"; empty when unknown
    int node = -1;    // index into chain of the node that names the physical device
    bool software = false;  // enumerated by software (ROOT / SWD): a vendor's virtual device
};
PhysicalGroup physicalGroup(const std::string& containerId, const std::vector<std::string>& chain);

// Formats "VID_046D PID_C077" style text for UI (empty when unknown).
std::string formatVidPid(const DeviceIdentity& id);

}  // namespace mm
