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
#include "core/ClickRouting.h"
#include "core/DeviceId.h"
#include "core/Dwell.h"
#include "core/Edges.h"
#include "core/Features.h"
#include "core/Gesture.h"
#include "core/Macro.h"
#include "core/Settings.h"
#include "engine/Engine.h"
#include "platform/AppTabs.h"
#include "platform/ConfigStore.h"
#include "platform/CursorWindow.h"
#include "platform/HidDigitizer.h"
#include "platform/Injector.h"
#include "platform/Monitors.h"
#include "platform/Overlay.h"
#include "platform/RawDevices.h"
#include "platform/SystemMouse.h"

namespace mm {

inline uint32_t buttonBit(MouseButton b) { return 1u << static_cast<int>(b); }

// Whether Windows holds a physical button of the real cursor down (presses that reached
// the windows: ours, the pen's, a finger's, other programs').
inline bool systemButtonDown(MouseButton physical) {
    static const int kVk[] = {VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2};
    int i = static_cast<int>(physical);
    if (i < 0 || i >= 5) return false;
    return (GetAsyncKeyState(kVk[i]) & 0x8000) != 0;
}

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
    // Pens appear only after hovering for a moment, so a quick tap shows no pointer.
    uint64_t penHoverStart = 0; // pens: since when it hovers (in range, tip up); 0 = not
    bool penRevealed = false;   // pens: hovered long enough since it came into range

    // State shown by the pointer (text, link, resize ...), see sampleCursorShape.
    CursorRole role = CursorRole::Normal;
    HWND roleWnd = nullptr;     // window the role was seen over
    PointD rolePos;             // where the role was last seen
    PointD shapeSamplePos;      // position at the previous look at the real cursor
    CursorRole pendingRole = CursorRole::Normal;  // a change not yet steady (still pointer)
    uint64_t pendingRoleTick = 0;                 // since when; 0 = none
    // Shape by Windows' own rules away from the real cursor (see queryStandardShapes).
    bool standardRole = false;  // role came from those rules, not from an estimate
    PointD shapeQueryPos;       // where the window was last asked (WM_NCHITTEST)
    uint32_t shapeQuerySeq = 0; // answer belongs to the latest question only
    uint64_t shapeQueryTick = 0;  // question still unanswered since (0 = none)
    bool shapeQueried = false;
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
    // The application under the real cursor shows its own cursor there (games, paint
    // programs): this pointer holds the real cursor, so that cursor already marks it.
    bool appCursorShown = false;
    // Its device went away (unplugged, or a wireless mouse asleep): the pointer is kept,
    // hidden, and taken up again where it was when the device comes back.
    bool detached = false;
    uint32_t swallowed = 0;      // buttons whose press switched the tab instead
    uint64_t lastTabSwitch = 0;
    std::string tabSettledTitle; // window title when the tab question was last settled

    // Button mapping: what each physical button started, applied again on release.
    uint32_t physicalDown = 0;  // physical buttons held (bit per button)
    ButtonAction heldAction[kMouseButtonCount] = {};
    MouseButton heldLogical[kMouseButtonCount] = {};
    uint64_t lastActivityTick = 0;  // movement, buttons or wheel (auto-hide)
    // Logical buttons pressed for input that has no pointer of its own (another
    // program's click, a button-only collection) and delivered by this pointer.
    uint32_t foreignDown = 0;
    int staleTicks = 0;             // slow ticks it held the real button with nothing pressed
    // Mouse gesture in progress (a button with the "gesture" action is held).
    GestureTracker gesture;
    int gestureButton = -1;
    PointD gestureStart;
    std::string gestureShown;   // strokes shown in the label
    // Middle button autoscroll.
    bool autoscroll = false;
    int autoscrollButton = -1;  // physical button still held (-1: toggled on by a click)
    PointD autoscrollOrigin;
    uint64_t autoscrollStart = 0;
    uint64_t autoscrollTick = 0;
    double autoscrollAccum = 0.0;
    double autoscrollAccumH = 0.0;
    // Wrap / sticky display edges.
    EdgeState edge;
    // Dwell click.
    DwellDetector dwell;
    double dwellShown = -1.0;
    // Hidden after idling (auto-hide).
    bool idleHidden = false;
    // Owner indicator: brief mark after a click went out as touch (1) or was dropped (2).
    int mark = 0;
    uint64_t markUntil = 0;
    // Pens: tip pressure (0..1, < 0 none) and eraser end.
    double pressure = -1.0;
    bool eraser = false;
    double pressureShown = -1.0;
    // Drawing on the screen: 1 = drawing, 2 = erasing.
    int drawing = 0;
    PointD drawLast;
    // Auto clicker / macro (Feature::Macros).
    MacroPlayer player;
    enum class Run { None, AutoClick, Macro } run = Run::None;
    int runMacro = -1;          // Run::Macro: index in settings.macro.macros
    std::string runName;        // shown next to the pointer
    int runTrigger = -1;        // physical button that started it (-1: hotkey / settings window)
    bool runHold = false;       // runs only while runTrigger is held
    PointD runStart;            // where it started ("return" step)
    double runMoved = 0.0;      // the mouse's own movement since then (stop on move)
    uint32_t runDown = 0;       // logical buttons it pressed and did not release yet
    bool dragLocked = false;    // drag lock: the left button is held for the user
    uint32_t precisionHeld = 0; // physical buttons with the "precision" action held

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
    // The touch pad that input without a device belongs to (its own reports came just
    // before), or nullptr.
    DeviceRuntime* touchpadInput(const RAWMOUSE& m, uint64_t now);
    void onTouchpadReport(DeviceRuntime& d, const std::vector<DigitizerContact>& contacts, uint64_t now);
    DeviceRuntime* nativePenDevice();
    std::string groupConfigKey(const DeviceRuntime& d) const;
    void attachSoftwareDevice(DeviceRuntime& d);
    bool ownWindowAt(PointD pos) const;
    bool allMiceDisabled() const;
    bool viewOnlyHere(const Pointer& p) const;
    // Window / display / edge limits are off: lifted from the tray menu, or while the
    // settings window is open (so that every pointer can reach it).
    bool limitsLifted() const { return confineSuspended_ || uiOpen_; }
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
    void detachPointer(Pointer& p);
    Pointer* findPointer(uint32_t id);

    void onMouse(DeviceRuntime& d, const RAWMOUSE& m);
    void onDigitizer(DeviceRuntime& d, const std::vector<DigitizerContact>& contacts);
    // Buttons / wheel of a mouse collection without a pointer (see Routing.cpp).
    void routeButtonsWithoutPointer(DeviceRuntime& d, const RAWMOUSE& m);
    void pollPenCursor();
    void updatePromotionBlock();
    bool penHoldsButton() const;
    void onNativePenTip(bool down);
    bool penPossible() const;
    void onKeyboard(const RAWKEYBOARD& k);
    void onNativePen(int x, int y);
    // One pen, one pointer: the pointer the real cursor's pen moves.
    Pointer* nativePenPointer(bool create);
    void penGone(Pointer& p);                       // out of range / left the real cursor
    void notePenHover(Pointer& p, bool tip, uint64_t now);
    void revealPens(uint64_t now);
    bool touchMovedCursor(uint64_t now) const;      // touch (ours or a finger) moved the real cursor lately
    // Mouse input without a device while a pen is around comes from the pen's driver
    // (side buttons, Windows Ink turned off for an application): it belongs to the pen.
    bool fromPenDriver(const RAWMOUSE& m, uint64_t now) const;
    // `swallowed`: the hook kept the input from the real cursor, so it is delivered here.
    void onPenDriverMouse(const RAWMOUSE& m, bool swallowed);
    // The mouse-class collection of a pen tablet / pen display (mouse mode, the pen's
    // buttons): it is the pen, not a mouse of its own.
    bool isPenMouseCollection(const DeviceRuntime& d) const { return penSibling(d) != nullptr; }
    const DeviceRuntime* penSibling(const DeviceRuntime& d) const;  // the pen of d's device, for a mouse collection
    void expireContacts();

    void setPosition(Pointer& p, PointD np);
    // Relative movement (mouse, gamepad) with the display limits / wrap / sticky edges.
    void moveRelative(Pointer& p, PointD delta);
    // Puts a pointer somewhere without touching the real cursor (gather / summon).
    void placePointer(Pointer& p, PointD pos);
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
    void queryStandardShapes();
    void stopShapeQueries();
    void onStandardShape(uint32_t pointerId, uint32_t seq, HWND hwnd, LRESULT hitTest);
    bool identifying() const { return identifyUntil_ != 0; }
    void setIdentify(bool on);

    // ---- optional features (Features.cpp)
    bool on(Feature f) const { return featureOn(config_.global, f); }
    ButtonBinding bindingFor(const Pointer& p, int physical) const;
    bool clickAllowed(Pointer& p);  // view-only, priority pointer, pen first
    bool priorityHolds(const Pointer& p, uint64_t now) const;  // another pointer has priority now
    void markPointer(Pointer& p, int mark);
    bool ownerIndicatorOn() const;
    uint32_t realCursorOwner() const;
    void refreshOwnerBadge();
    void runKeys(Pointer& p, const std::string& keys, HWND target);
    void runButtonAction(Pointer& p, ButtonAction a, const std::string& keys);
    void beginGesture(Pointer& p, int physical);
    void gestureMove(Pointer& p);
    void endGesture(Pointer& p, MouseButton fallback);
    void runGestureAction(const std::string& action, PointD at);
    void startAutoscroll(Pointer& p, int physical);
    void stopAutoscroll(Pointer& p);
    bool autoscrollTickAll(uint64_t now);
    void deliverWheel(Pointer& p, int delta, bool horizontal, PointD at);
    void playClick(const Pointer& p);
    void updateDwellTimer();
    void dwellTick();
    void idleTick(uint64_t now);
    void expireMarks(uint64_t now);
    void gatherPointers(const std::string& key);
    bool penActive(uint64_t now) const;
    void updatePenState(uint64_t now);
    bool touchFiltered(const DeviceRuntime& d, int slot, uint64_t now) const;
    // overlays
    void setAnnotating(bool on);
    bool annotateButton(Pointer& p, MouseButton logical, bool down);
    void annotateMove(Pointer& p);
    void onNativeStroke(const AnnotationOverlay::NativeStroke& s);
    void clearAnnotation();
    void setSpotlight(bool on);
    void setMagnifier(bool on);
    bool overlayTick(uint64_t now);
    void raiseOverlays();
    void dropOverlays();
    void toggleLockOthers();
    void publishFeatureState();
    // gamepads (XInput)
    void updateGamepadTimer();
    void pollGamepads();
    void dropGamepads();
    // keyboards: pairing and the device list
    void addKeyboard(const RawDeviceInfo& info);
    void onKeyboardDevice(HANDLE h, const RAWKEYBOARD& k);
    void updateKeyboardCapture();
    void publishKeyboards();
    // device test
    DeviceTestInfo& testEntry(const std::string& key, const std::string& name, DeviceKind kind, uint64_t now);
    void testMouse(const DeviceRuntime* d, const RAWMOUSE& m);
    void testDigitizer(const DeviceRuntime& d, const std::vector<DigitizerContact>& contacts);
    void testKeyboard(HANDLE h, const RAWKEYBOARD& k);
    void testGamepad(int index, const DeviceRuntime& d, double lx, double ly, uint32_t buttons);

    // ---- auto clicker and macros (Macros.cpp)
    void startRun(Pointer& p, Pointer::Run kind, int macro, int trigger, bool hold);
    void stopRun(Pointer& p, const char* why);
    void stopAllRuns(const char* why);
    void toggleAutoClickFor(const std::string& key);
    void toggleMacroFor(const std::string& key, int index);
    Pointer* mousePointerByKey(const std::string& key);
    void macroTick();
    void updateMacroTimer();
    void performMacro(Pointer& p, const MacroAction& a);
    bool macroBlocked(Pointer& p, HWND target);
    // A button with an action of the auto clicker / macro feature (true: handled).
    bool macroButtonAction(Pointer& p, const ButtonBinding& b, int physical, bool down);
    // Stops what runs when another button of its mouse is pressed (true: swallow it).
    bool macroStopByButton(Pointer& p, int physical, bool down);
    void macroMouseMoved(Pointer& p, PointD delta);
    void startRecording(const std::string& key, int macro);
    void finishRecording();
    void recordButton(Pointer& p, MouseButton plain, int physical, bool down);
    void recordMove(Pointer& p);
    void recordWheel(Pointer& p, int delta, bool horizontal);
    void publishMacroState();

    // ---- keeping every click with its pointer (Routing.cpp)
    void revealPointer(Pointer& p, uint64_t now);  // a mouse's first press before it moved
    void onForeignMouse(UINT msg, DWORD data);     // WM_MM_FOREIGN_MOUSE from the hook
    // Software / button-only input: `target` = the pointer it acts for, nullptr = at the
    // pen (or the real cursor). Releases follow their press, wherever that went.
    void foreignButton(int physical, bool down, Pointer* target, bool fromHook);
    void foreignWheel(int delta, bool horizontal, Pointer* target);
    void releaseForeign(int physical);
    void releaseForeignAll();
    Pointer* foreignTargetPointer(uint64_t now, uint64_t maxAgeMs);
    Pointer* activePenPointer(uint64_t now);       // the pen in use (present, used within 3 s)
    USHORT routeForeignRaw(const RAWMOUSE& m, uint64_t now);  // "software as a pointer": what stays with it
    void notePenIntent(PointD at, bool pressed, uint64_t now);
    void updateForeignRedirect();
    void checkHookHealth(uint64_t now);
    void sweepStaleButtons(uint64_t now);
    // Windows holds `physical` down although nothing of ours or anyone else's does: let
    // it go (at x, y) before pressing, or the press would go to the window that has it.
    void releaseStaleSystemButton(MouseButton physical, int x, int y);

    // ---- windows / tabs (WindowTargets.cpp)
    void setUsingWindow(Pointer& p, HWND w);
    void onPointerClick(Pointer& p);
    void updateWindowTargets();
    bool maybeSwitchTab(Pointer& p);
    void onTabResult(TabResult* r);
    bool sampleHiddenCursor();  // true when the set of hiding windows changed
    void setAppCursorShown(Pointer& p, bool shown);
    void releaseAppCursor(uint32_t holder);  // the real cursor moved to `holder`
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
    double systemDpi_ = 96.0;  // the DPI Windows' pointer ballistics use (display scaling)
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
    uint32_t shapeHolder_ = 0;       // the pointer the real cursor's shape was last read for
    uint64_t shapeHolderTick_ = 0;   // since when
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
    uint64_t lockCoveredSince_ = 0; // first check that found it above (0 = not covered)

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
    bool uiOpen_ = false;           // the settings window is open (limits lifted while it is)
    bool allMiceOff_ = false;       // every connected mouse is switched off in the settings

    // Keyboard.
    bool ctrlDown_ = false;
    bool ctrlTap_ = false;
    uint64_t ctrlDownTick_ = 0;
    uint64_t lastTypingTick_ = 0;   // last key pressed into a text field (caret shown)
    uint64_t lastPenTick_ = 0;      // last pen input (parsed HID pen or the native pen)
    uint64_t lastForeignTick_ = 0;  // last mouse input without a device (software, touchpad)
    HANDLE touchpad_ = nullptr;     // the touch pad that reported last
    uint64_t touchpadTick_ = 0;     // ... when
    bool touchpadTouched_ = false;  // ... a finger is on it
    uint64_t lastForeignMoveTick_ = 0;  // ... that moved the cursor ("software as a pointer")
    uint64_t lastPenIntentTick_ = 0;    // the pen moved (more than a tremble) or pressed
    PointD penIntentAt_{-1e9, -1e9};
    uint64_t lastTouchTick_ = 0;    // last finger on a touch screen we read
    POINT lastPolledCursor_{LONG_MIN, LONG_MIN};
    bool penPollRunning_ = false;
    uint64_t lastRaise_ = 0;
    bool lockLogPending_ = false;

    // Windows / tabs.
    std::map<HWND, uint64_t> hidingWindows_;  // windows seen hiding the cursor -> when
    // Last few samples of the real cursor (sampleHiddenCursor): a state counts once it
    // held for several samples in a row.
    struct HiddenSample {
        HWND wnd = nullptr;
        bool hidden = false;
        int count = 0;
    } hiddenSample_;
    app_tabs::ComWorker tabWorker_;

    bool animTimer_ = false;
    bool touchPromotionBlocked_ = false;
    bool penPromotionBlocked_ = false;
    bool penTipDown_ = false;  // native pen tip pressed (from the hook)
    uint32_t penDriverHeld_ = 0;  // physical buttons the pen's driver pressed through us
    // Input without a pointer of its own (software, button-only collections): where each
    // physical button's press went, so its release goes there too.
    enum class ForeignRoute : uint8_t { None, Pointer, Cursor, Dropped };
    struct ForeignHold {
        ForeignRoute route = ForeignRoute::None;
        uint32_t pointer = 0;  // Pointer: the pointer; Cursor: the pen pointer (0 = real cursor)
        MouseButton logical = MouseButton::Left;
        bool fromHook = false;  // handed over by the hook (its release comes the same way)
        int staleTicks = 0;
    };
    ForeignHold foreignHeld_[kMouseButtonCount];
    bool systemHasPen_ = false;  // Windows knows a pen (GetPointerDevices)
    void refreshSystemPen();

    // Optional features.
    bool othersLocked_ = false;     // only the priority pointer(s) may click
    uint32_t lockOwner_ = 0;        // ... or this pointer when none is marked priority
    uint32_t priorityPointer_ = 0;  // priority pointer that acted last
    uint64_t priorityTick_ = 0;
    bool dwellTimer_ = false;
    bool penActive_ = false;        // a pen is in use (pen first: dim / block mice)
    uint32_t drawnOwner_ = 0;       // pointer drawn with the owner badge
    std::unique_ptr<AnnotationOverlay> annotation_;
    bool annotating_ = false;       // drawing mode (the overlay catches input)
    std::map<uint32_t, PointD> nativeStrokes_;  // Windows pointer id -> last point
    std::unique_ptr<SpotlightOverlay> spotlight_;
    std::unique_ptr<Magnifier> magnifier_;
    uint64_t lastMagnifierTick_ = 0;
    struct Gamepad {
        bool connected = false;
        uint64_t lastProbe = 0;
        unsigned buttons = 0;
        double wheel = 0.0;
        double hwheel = 0.0;
        std::unique_ptr<DeviceRuntime> device;
    };
    Gamepad gamepads_[4];
    bool gamepadTimer_ = false;
    uint64_t lastGamepadTick_ = 0;
    std::map<HANDLE, RawDeviceInfo> keyboards_;
    bool keyboardCaptureOn_ = false;
    std::atomic<bool> deviceTestOn_{false};
    std::map<std::string, DeviceTestInfo> testInfo_;  // statusMutex_
    std::vector<KeyboardInfo> keyboardInfos_;          // statusMutex_
    std::atomic<unsigned> featureFlags_{0};            // FeatureState bits for other threads
    // Auto clicker / macros.
    bool macroTimer_ = false;
    uint32_t recordingPointer_ = 0;  // pointer being recorded (0 = none)
    int recordingMacro_ = -1;
    std::string recordingKey_;
    MacroRecorder recorder_;
    uint32_t recordSkip_ = 0;        // physical buttons pressed on MultiMouse's own windows (not recorded)
    uint64_t lastMacroBlockedNotify_ = 0;
    MacroState macroState_;                            // statusMutex_

    // The hook still sees the mice (see input_hook::eventsSeen).
    click_routing::HookHealth hookHealth_;
    uint64_t rawPhysicalCount_ = 0;
    uint64_t lastHookReinstall_ = 0;
    int hookTrouble_ = 0;
    bool hookBroken_ = false;
    uint64_t lastWatchdogNotify_ = 0;
    int foreignLogged_ = 0;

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
    kTimerDwell = 9,     // 50 ms while a pointer uses dwell clicking
    kTimerGamepad = 10,  // 10 ms while gamepads are used as pointers
    kTimerMacro = 11,    // 10 ms while an auto clicker / macro runs
};
inline constexpr uint64_t kIdentifyMs = 5000;
// Input without a device this soon after the touch pad's last report (the finger lifted)
// is still the pad's: a tap's click, and the scrolling that goes on after a flick.
inline constexpr uint64_t kTouchpadAfterMs = 500;
inline constexpr uint64_t kTouchpadWheelMs = 2000;

}  // namespace mm
