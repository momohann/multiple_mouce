// Private engine state shared by Engine.cpp (thread, devices, activation) and
// Pointers.cpp (pointer movement, arbitration of the real mouse, visuals).
#pragma once

#include <climits>
#include <atomic>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "core/Acceleration.h"
#include "core/DeviceId.h"
#include "core/Settings.h"
#include "engine/Engine.h"
#include "platform/AppTabs.h"
#include "platform/ConfigStore.h"
#include "platform/CursorWindow.h"
#include "platform/HidDigitizer.h"
#include "platform/Injector.h"
#include "platform/Monitors.h"
#include "platform/RawDevices.h"
#include "platform/SystemMouse.h"

namespace mm {

inline uint32_t buttonBit(MouseButton b) { return 1u << static_cast<int>(b); }

struct DeviceRuntime {
    RawDeviceInfo info;
    std::string group;      // physical device: its collections share one pointer
    std::string configKey;  // mice: settings key; digitizers: base of the slot keys
    bool absolute = false;  // mouse class device seen reporting absolute coordinates
    std::unique_ptr<HidDigitizerParser> digitizer;
    struct Contact {
        int slot = 0;
        uint64_t lastSeen = 0;
    };
    std::map<uint32_t, Contact> contacts;  // HID contact id -> pointer slot
    int reportsLogged = 0;                 // diagnostics: first reports of a digitizer
    bool targetValid = false;
    RectI windowsTarget;                   // Windows' own digitizer -> screen mapping
};

struct Pointer {
    uint32_t id = 0;
    std::string key;           // settings key
    std::string group;         // physical device (DeviceRuntime::group)
    HANDLE device = nullptr;   // a device of that group (nullptr: synthetic / native pen)
    int slot = -1;             // digitizer contact slot, -1 for mice
    DeviceKind kind = DeviceKind::Mouse;
    bool digitizer = false;    // visual only: Windows handles pen/touch natively

    PointerSettings settings;
    MouseValues mouse;         // resolved Windows mouse settings for this pointer
    MotionParams motion;
    std::vector<RectI> allowed;  // displays (and window) the pointer may move in

    PointD pos;
    bool moved = false;
    bool present = true;        // digitizers: contact currently in range
    bool digitizerTip = false;  // digitizers: touching the surface
    bool hiddenByTyping = false;
    uint64_t lastMoveTick = 0;
    uint64_t lastHidTick = 0;   // digitizers: last position from the device's own reports
    uint64_t nativeTick = 0;    // pens: last position taken from the real cursor (Windows Ink)

    // State shown by the pointer (text, link, resize ...), see sampleCursorShape.
    CursorRole role = CursorRole::Normal;
    HWND roleWnd = nullptr;     // window the role was seen over
    PointD pressPos;            // where the primary button went down
    bool dragging = false;      // primary button held and moved beyond the drag distance

    // Buttons (bit per MouseButton).
    uint32_t logicalDown = 0;   // logical buttons pressed through the real mouse
    uint32_t droppedDown = 0;   // presses that could not be delivered
    int touchContact = -1;      // synthetic touch contact while pressing concurrently
    bool clickLocked = false;
    bool releaseOnNextUp = false;
    uint64_t primaryDownTick = 0;
    double wheelAccum = 0.0;
    double hwheelAccum = 0.0;

    // Window / tab this pointer uses (see WindowTargetSettings).
    HWND usingWnd = nullptr;     // standard: app window clicked last; fixed: matched window
    std::string usingText;       // description shown in the settings window
    bool windowFound = true;     // fixed mode: a matching window exists
    uint64_t lastWindowSearch = 0;
    bool windowConfined = false; // fixed + confine: movement limited to windowRect
    RectI windowRect;
    bool hiddenByApp = false;    // a game / video hid the cursor (HiddenCursorRule)
    uint32_t swallowed = 0;      // buttons whose press switched the tab instead
    uint64_t lastTabSwitch = 0;
    std::string tabSettledTitle; // window title when the tab question was last settled

    // Visuals.
    std::unique_ptr<CursorWindow> window;
    bool visualDirty = true;
    UINT dpi = 96;
    HighlightAnim anim = HighlightAnim::None;
    uint64_t animStart = 0;
    uint64_t animDuration = 0;
    std::deque<POINT> trail;
};

// Result of a background tab switch (posted with WM_MM_TAB_RESULT).
struct TabResult {
    uint32_t pointer = 0;
    std::string title;  // window title after the attempt
};

class Engine::Impl {
public:
    Impl(ConfigStore& store, EngineOptions opts) : store_(store), opts_(std::move(opts)) {}

    // ---- lifecycle (Engine.cpp)
    bool start(HWND ui);
    void stop();
    void threadMain(HANDLE ready);
    static LRESULT CALLBACK wndProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT handle(UINT msg, WPARAM wp, LPARAM lp);
    void drainAndFlush();

    // ---- devices / config (Engine.cpp)
    void enumerateDevices();
    std::unique_ptr<DeviceRuntime> makeDevice(RawDeviceInfo info);
    DeviceRuntime* deviceFor(HANDLE h);
    DeviceRuntime* syntheticDevice();
    DeviceRuntime* nativePenDevice();
    std::string groupConfigKey(const DeviceRuntime& d) const;
    void addDevice(HANDLE h);
    void removeDevice(HANDLE h);
    void resolveConfigKey(DeviceRuntime& d);
    void refreshDigitizerTarget(DeviceRuntime& d);
    void onRawInput(HRAWINPUT h);
    void onConfigChanged();
    void onDisplayChange();
    void onSystemSettingsChanged();
    void publishStatuses();
    void publishSystemValues();
    void updateActive();
    void activate();
    void deactivate();
    bool inputDesktopIsOwn();
    void processCommands();
    bool useGuard() const { return !opts_.secureDesktop; }
    bool imageAllowed(const std::string& path) const;
    bool lockScreenCovers();
    void logTopWindows(const char* why);
    void raiseAll(bool force);

    // ---- administrator windows without UI Access (Engine.cpp)
    bool higherIntegrity(HWND w);
    void checkElevated();
    void startYield(const char* why);
    void endYield();

    // ---- pointers (Pointers.cpp)
    Pointer* pointerForDevice(DeviceRuntime& d, int slot, bool create);
    PointerSettings settingsFor(const std::string& key, DeviceKind kind, const std::string& product);
    void applySettings(Pointer& p, const PointerSettings& s);
    std::vector<RectI> allowedRects(const PointerSettings& s) const;
    void refreshAllowed(Pointer& p);
    void removePointer(uint32_t id);
    Pointer* findPointer(uint32_t id);

    void onMouse(DeviceRuntime& d, const RAWMOUSE& m);
    void onDigitizer(DeviceRuntime& d, const RAWHID& hid);
    void routeButtonsWithoutPointer(const RAWMOUSE& m);
    void pollPenCursor();
    void updatePromotionBlock();
    bool penHoldsButton() const;
    void onNativePenTip(bool down);
    bool penPossible() const;
    void onKeyboard(const RAWKEYBOARD& k);
    void onNativePen(int x, int y);
    void expireContacts();

    void setPosition(Pointer& p, PointD np);
    void onButton(Pointer& p, int physical, bool down);
    void pressLogical(Pointer& p, MouseButton b);
    void releaseLogical(Pointer& p, MouseButton b);
    void onWheel(Pointer& p, int delta, bool horizontal);
    void arbitrateMove(Pointer& p);
    void releaseAll();
    MouseButton toPhysicalInjected(MouseButton logical) const;
    bool relayBlocked(const Pointer& p, HWND target);

    void startAnim(Pointer& p, HighlightAnim a, uint64_t durationMs);
    void renderPointer(Pointer& p);
    void updateVisibility(Pointer& p);
    void flushVisuals();
    void animationTick();
    void ensureAnimTimer();
    bool shouldShow(const Pointer& p) const;
    void triggerLocate();
    CursorRole effectiveRole(const Pointer& p) const;
    void setRole(Pointer& p, CursorRole r, HWND over);
    void sampleCursorShape();
    void expireRoles();
    bool identifying() const { return identifyUntil_ != 0; }
    void setIdentify(bool on);

    // ---- windows / tabs (WindowTargets.cpp)
    void setUsingWindow(Pointer& p, HWND w);
    void onPointerClick(Pointer& p);
    void updateWindowTargets();
    bool maybeSwitchTab(Pointer& p);
    void onTabResult(TabResult* r);
    void sampleHiddenCursor();
    void refreshHiddenByApp();
    void publishPointerInfo();

    // ---- state
    ConfigStore& store_;
    EngineOptions opts_;
    HWND ui_ = nullptr;
    HWND hwnd_ = nullptr;
    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> activeFlag_{false};
    DWORD threadId_ = 0;
    HWINEVENTHOOK desktopHook_ = nullptr;

    AppConfig config_;
    std::vector<MonitorInfo> monitors_;
    RectI virtualScreen_;
    SystemMouseGuard guard_;
    WindowsCurve curve_ = WindowsCurve::defaults();
    Injector injector_;

    std::map<HANDLE, std::unique_ptr<DeviceRuntime>> devices_;
    std::unique_ptr<DeviceRuntime> synthetic_;
    std::unique_ptr<DeviceRuntime> nativePen_;  // pens seen only through the real cursor
    std::map<uint32_t, std::unique_ptr<Pointer>> pointers_;
    uint32_t nextPointerId_ = 1;

    // Arbitration of the real mouse.
    uint32_t buttonOwner_ = 0;
    uint32_t hoverOwner_ = 0;
    uint64_t hoverOwnerTick_ = 0;
    struct LastClick {
        uint32_t pointer = 0;
        MouseButton button = MouseButton::Left;
        uint64_t tick = 0;
        PointD pos;
    } lastClick_;

    // Activation.
    bool active_ = false;
    bool sessionLocked_ = false;
    bool foreignDesktop_ = false;   // the input desktop is not ours (lock screen for the user app)
    uint64_t ownDesktopSince_ = 0;
    uint64_t lastElevatedNotify_ = 0;
    bool lockCovered_ = false;      // the lock screen was found above our pointers

    // Administrator windows (UIPI) when we have neither UI Access nor elevation.
    bool canDriveElevated_ = false;
    bool yielding_ = false;         // normal Windows mouse while such a window is in use
    uint64_t lastElevatedCheck_ = 0;
    std::map<HWND, std::pair<bool, uint64_t>> integrityCache_;
    HWINEVENTHOOK foregroundHook_ = nullptr;

    // Appearance.
    int baseSize_ = 32;             // Windows pointer size (96 DPI)
    uint64_t identifyUntil_ = 0;    // names shown until then (0 = not identifying)
    bool confineSuspended_ = false; // displays / window limits lifted from the tray menu

    // Keyboard.
    bool ctrlDown_ = false;
    bool ctrlTap_ = false;
    uint64_t ctrlDownTick_ = 0;
    uint64_t lastKeyTick_ = 0;
    uint64_t lastPenTick_ = 0;
    uint64_t lastForeignTick_ = 0;  // last mouse input without a device (software, touchpad)
    POINT lastPolledCursor_{LONG_MIN, LONG_MIN};
    bool penPollRunning_ = false;
    uint64_t lastRaise_ = 0;
    bool lockLogPending_ = false;  // last pen input (parsed HID pen or the native pen)  // last non-modifier key press

    // Windows / tabs.
    std::map<HWND, uint64_t> hidingWindows_;  // windows seen hiding the cursor -> when
    app_tabs::ComWorker tabWorker_;

    bool animTimer_ = false;
    bool touchPromotionBlocked_ = false;
    bool penPromotionBlocked_ = false;
    bool penTipDown_ = false;  // native pen tip pressed (from the hook)
    bool systemHasPen_ = false;  // Windows knows a pen (GetPointerDevices)
    void refreshSystemPen();

    // Raw Input sanity check (see input_hook::blockedCount).
    uint64_t rawMouseCount_ = 0;
    uint64_t lastBlockedSample_ = 0;
    uint64_t lastRawSample_ = 0;
    int starvedSamples_ = 0;
    bool rawInputBroken_ = false;
    void checkRawInputHealth();
    std::vector<BYTE> rawBuffer_;

    // Cross-thread.
    mutable std::mutex statusMutex_;
    std::vector<DeviceStatus> statuses_;
    std::vector<PointerInfo> pointerInfos_;
    MouseValues systemValues_;  // copy of guard_.original() for other threads
    std::mutex commandMutex_;
    std::vector<std::function<void()>> commands_;  // run on the engine thread
    std::atomic<bool> confineSuspendedFlag_{false};
};

enum : UINT_PTR {
    kTimerSlow = 1,      // 250 ms: heartbeat, contact expiry, desktop checks
    kTimerTopmost = 2,   // 250 ms: keep pointer windows on top
    kTimerAnim = 3,      // 16 ms while animating / trails / touch contacts
    kTimerShape = 4,     // 50 ms while active: cursor state of the pointer at the real cursor
    kTimerYield = 5,     // 100 ms while yielding to an administrator window
    kTimerIdentify = 6,  // end of "identify" (names shown)
    kTimerLockLog = 8,   // once, shortly after locking: diagnostics
    kTimerPenPoll = 7,   // 15 ms while active and a pen exists: real cursor moved by the pen
};
inline constexpr uint64_t kIdentifyMs = 5000;

}  // namespace mm
