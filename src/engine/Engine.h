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

// A keyboard (for pairing a keyboard with a pointer).
struct KeyboardInfo {
    std::string key;   // stable device key
    std::string name;
};

// Live input of one device for the device test window.
struct DeviceTestInfo {
    std::string key;
    std::string name;
    DeviceKind kind = DeviceKind::Unknown;
    bool keyboard = false;
    uint64_t events = 0;
    int rate = 0;                 // events per second
    int lastDx = 0, lastDy = 0;   // last relative movement (mice)
    long long sumX = 0, sumY = 0; // movement since the test started
    unsigned buttons = 0;         // buttons held (bit per button)
    unsigned pressedEver = 0;     // buttons pressed at least once
    int wheel = 0, hwheel = 0;    // wheel since the test started
    double x = -1, y = -1;        // digitizers / absolute devices: 0..1
    double pressure = -1;
    bool tip = false, inRange = false, eraser = false, barrel = false;
    int contacts = 0;
    unsigned lastKey = 0;         // keyboards: last virtual key
    uint64_t lastTick = 0;
    // internal
    uint64_t secondStart = 0;
    int secondCount = 0;
};

// Screen tools state (for the tray menu).
struct FeatureState {
    bool annotating = false;       // drawing mode
    bool annotationShown = false;  // drawings visible
    bool spotlight = false;
    bool magnifier = false;
    bool othersLocked = false;
};

// Auto clickers / macros running and the recording (for the settings window and tray).
struct MacroState {
    std::vector<std::string> autoClicking;  // pointer keys whose auto clicker runs
    std::vector<std::pair<std::string, int>> macros;  // pointer key, macro index running
    std::string recording;  // pointer key being recorded ("" = none)
    bool any() const { return !autoClicking.empty() || !macros.empty() || !recording.empty(); }
};

// The end of a recording (WM_MM_MACRO_RECORDED, lParam: delete it after use).
struct MacroRecording {
    std::string pointerKey;
    int macro = -1;      // the macro it was started for (-1: a new one)
    std::string script;  // empty: nothing was recorded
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
    // The settings window is shown: while it is, every pointer can reach it (window,
    // display and edge limits are off).
    void setSettingsOpen(bool open);
    // The user's Windows mouse settings (without the engine's temporary changes).
    MouseValues systemMouseValues() const;

    // ---- optional features (queued to the engine thread)
    // Brings pointers to the real cursor ("" = every mouse pointer).
    void gather(const std::string& key);
    void toggleAnnotation();
    void clearAnnotation();
    void toggleSpotlight();
    void toggleMagnifier();
    void toggleLockOthers();
    FeatureState featureState() const;
    std::vector<KeyboardInfo> keyboards() const;
    // ---- auto clicker and macros (Feature::Macros; queued to the engine thread)
    // The auto clicker of the pointer `key` on / off.
    void toggleAutoClick(const std::string& key);
    // Runs the macro `index` of the pointer `key`, or stops it when it runs.
    void toggleMacro(const std::string& key, int index);
    // Stops every auto clicker and macro, and ends a recording.
    void stopMacros();
    // Records what the pointer `key` does until stopMacroRecording / stopMacros, for its
    // macro `macro` (-1: a new one). The script arrives as WM_MM_MACRO_RECORDED.
    void startMacroRecording(const std::string& key, int macro);
    void stopMacroRecording();
    MacroState macroState() const;
    // Device test window: collects live input while on.
    void setDeviceTest(bool on);
    std::vector<DeviceTestInfo> deviceTest() const;

    class Impl;

private:
    std::unique_ptr<Impl> impl_;
};

}  // namespace mm
