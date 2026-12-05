// The engine owns everything that happens per input event. It runs on its own
// thread with a hidden window that receives Raw Input, moves the pointers, draws
// them and injects the resulting actions.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "core/Settings.h"
#include "platform/Win.h"

namespace mm {

class ConfigStore;

struct DeviceStatus {
    std::string configKey;   // settings key (for digitizers: the device part of the slot keys)
    std::string group;       // physical device; collections of one device share it
    std::string groupName;   // name of the physical device
    std::string pointerKey;  // settings key the device's pointer uses ("" = none yet)
    std::string product;
    std::string path;
    DeviceKind kind = DeviceKind::Unknown;
    bool connected = false;
    int activePointers = 0;  // pointers currently shown for this physical device
};

struct PointerInfo {
    std::string key;
    std::string usingWindow;   // window / tab the pointer uses ("" = none yet)
    bool windowFound = true;   // fixed mode: the chosen window exists
    bool hiddenByApp = false;  // hidden because a game / video hid the cursor
};

struct EngineOptions {
    // Runs on the secure desktop (lock / sign-in screen, UAC) as SYSTEM: never
    // touches per-user Windows settings and only draws images from trustedImageDir.
    bool secureDesktop = false;
    std::wstring trustedImageDir;
};

class Engine {
public:
    explicit Engine(ConfigStore& store, EngineOptions options = {});
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    // `ui` (may be nullptr) receives WM_MM_DEVICES_CHANGED / WM_MM_NOTIFY /
    // WM_MM_ENGINE_STATE / WM_MM_POINTER_INFO.
    bool start(HWND ui);
    void stop();

    // ---- thread safe
    std::vector<DeviceStatus> deviceStatuses() const;
    std::vector<PointerInfo> pointerInfos() const;
    // Flash the given pointers (settings keys; a device key also matches its slots).
    // Empty = all pointers.
    void highlight(const std::vector<std::string>& keys);
    bool active() const;
    // Shows every pointer's name for a few seconds (again: hide).
    void identify();
    // Lifts the display / window limits of every pointer until called with false.
    void setConfinementSuspended(bool suspended);
    bool confinementSuspended() const;
    // The user's Windows mouse settings (without the engine's temporary changes).
    MouseValues systemMouseValues() const;

    class Impl;

private:
    std::unique_ptr<Impl> impl_;
};

}  // namespace mm
