// Configuration model (platform independent) and its JSON (de)serialization.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "core/Json.h"

namespace mm {

enum class DeviceKind {
    Mouse,          // relative pointing device (mouse, trackball, trackpoint...)
    AbsoluteMouse,  // mouse class device reporting absolute coordinates
    Touchpad,       // HID digitizer: touch pad
    Touchscreen,    // HID digitizer: touch screen (one pointer per contact)
    Pen,            // HID digitizer: pen / pen display (LCD tablet)
    Synthetic,      // input without a physical device (see kSyntheticDeviceKey)
    Gamepad,        // XInput (Xbox compatible) controller used as a pointer
    Unknown,
};

const char* toString(DeviceKind k);
DeviceKind deviceKindFromString(const std::string& s);
// Digitizer kinds are tracked per contact and are interacted with natively by Windows;
// the app only draws their pointers. A touch pad is not one: it moves a pointer of its
// own, like a mouse (its contacts are not screen positions).
inline bool isDigitizer(DeviceKind k) { return k == DeviceKind::Touchscreen || k == DeviceKind::Pen; }

struct Color {
    uint8_t r = 255, g = 255, b = 255, a = 255;
    bool operator==(const Color& o) const { return r == o.r && g == o.g && b == o.b && a == o.a; }
    uint32_t argb() const {
        return (uint32_t(a) << 24) | (uint32_t(r) << 16) | (uint32_t(g) << 8) | uint32_t(b);
    }
};
std::string colorToHex(const Color& c);                       // "#RRGGBBAA"
bool colorFromHex(const std::string& s, Color& out);          // accepts #RGB, #RRGGBB, #RRGGBBAA

// ---------------------------------------------------------------- per pointer

enum class MovementMode {
    Windows,   // Windows pointer speed / "enhance pointer precision" (driver behavior)
    Hardware,  // 1 device count = 1 pixel: follows the mouse's own (onboard memory) DPI
    Custom,    // custom sensitivity + acceleration
    Curve,     // acceleration curve drawn by the user (separate X / Y possible)
};
const char* toString(MovementMode m);
MovementMode movementModeFromString(const std::string& s);

// One point of a user acceleration curve: movement per report (device counts) ->
// gain (pixels per count). Points are kept sorted by `in`.
struct SpeedPoint {
    double in = 0.0;
    double out = 1.0;
    bool operator==(const SpeedPoint& o) const { return in == o.in && out == o.out; }
};
std::vector<SpeedPoint> defaultSpeedCurve();
// Sorts, drops duplicates / invalid values and keeps 2..12 points.
std::vector<SpeedPoint> normalizeSpeedCurve(std::vector<SpeedPoint> pts);

struct MovementSettings {
    MovementMode mode = MovementMode::Windows;
    double sensitivity = 1.0;   // Custom: base multiplier
    double acceleration = 0.0;  // Custom: gain added per count/report above offset
    double accelOffset = 0.0;   // Custom: counts/report below which no acceleration applies
    double accelCap = 4.0;      // Custom: maximum total gain (<=0: unlimited)
    double xScale = 1.0;        // Custom: per axis multipliers
    double yScale = 1.0;
    bool invertX = false;       // all modes
    bool invertY = false;
    // Curve mode.
    std::vector<SpeedPoint> curveX = defaultSpeedCurve();
    std::vector<SpeedPoint> curveY = defaultSpeedCurve();
    bool curveSeparateY = false;  // false: curveX is used for both axes
};

// What happens at the outer edges of the allowed displays.
enum class EdgeMode {
    Normal,  // stop at the edge (Windows behavior)
    Wrap,    // leave on one side, come back on the opposite side
    Sticky,  // displays "hold" the pointer: crossing to another display needs a push
};
const char* toString(EdgeMode m);
EdgeMode edgeModeFromString(const std::string& s);

struct EdgeSettings {
    EdgeMode mode = EdgeMode::Normal;
    int stickyDistance = 40;  // px (96 DPI) of extra movement needed to cross
};

// Which displays (monitors) a pointer may use.
struct DisplaySettings {
    // Monitor ids (see platform/Monitors). Empty = every monitor, i.e. the standard
    // Windows behavior of moving across the whole desktop.
    std::vector<std::string> monitors;
    // For absolute devices (pen tablets, touch screens, absolute mice): monitor the
    // device area is mapped to. Empty = Windows' own mapping.
    std::string absoluteMonitor;
    EdgeSettings edges;
};

// What a pointer looks like.
//  * Windows: the Windows pointer scheme (the user's current one), drawn in the
//    pointer's color; it follows the state (text, link, resize, busy ...) like the
//    real Windows cursor.
//  * Arrow / Circle / Crosshair / Dot: simple shapes that do not change with state.
// Images chosen per state (AppearanceSettings::images) replace either.
enum class CursorShape { Windows, Arrow, Circle, Crosshair, Dot };
const char* toString(CursorShape s);
CursorShape cursorShapeFromString(const std::string& s);

// Pointer states. The first 17 are the roles of the Windows pointer scheme
// (Mouse properties > Pointers), Drag is MultiMouse's own (button held while moving).
enum class CursorRole : int {
    Normal,       // 通常の選択 (Arrow)
    Help,         // ヘルプの選択
    Working,      // バックグラウンドで作業中 (AppStarting)
    Busy,         // 待ち状態 (Wait)
    Precision,    // 領域選択 (Crosshair)
    Text,         // テキスト選択 (IBeam)
    Handwriting,  // 手書き (NWPen)
    Unavailable,  // 利用不可 (No)
    SizeNS,       // 上下に拡大/縮小
    SizeWE,       // 左右に拡大/縮小
    SizeNWSE,     // 斜めに拡大/縮小 1
    SizeNESW,     // 斜めに拡大/縮小 2
    Move,         // 移動 (SizeAll)
    Alternate,    // 代替選択 (UpArrow)
    Link,         // リンクの選択 (Hand)
    Location,     // 場所の選択 (Pin)
    Person,       // 人の選択 (Person)
    Drag,         // ドラッグ中 (MultiMouse)
    Count
};
inline constexpr int kCursorRoleCount = static_cast<int>(CursorRole::Count);
const char* toString(CursorRole r);
// Returns false when the name is unknown.
bool cursorRoleFromString(const std::string& s, CursorRole& out);
// Value name under HKCU\Control Panel\Cursors ("" for Drag).
const char* registryName(CursorRole r);
// The cursor Windows' default handling (DefWindowProc, WM_SETCURSOR) shows for a
// WM_NCHITTEST result: resize arrows on the borders, the arrow elsewhere outside the
// client area. False for the client area (the window class's cursor, or the
// application's own choice) and for HTTRANSPARENT.
bool hitTestRole(int hitTest, CursorRole& out);

struct CursorImage {
    std::string path;      // PNG / BMP / GIF / CUR / ICO / ANI (first frame); empty = standard
    int hotspotX = 0;      // hotspot for PNG/BMP/GIF images (CUR/ANI carry their own)
    int hotspotY = 0;
    bool empty() const { return path.empty(); }
    bool operator==(const CursorImage& o) const {
        return path == o.path && hotspotX == o.hotspotX && hotspotY == o.hotspotY;
    }
};

struct AppearanceSettings {
    CursorShape shape = CursorShape::Windows;
    Color fill{255, 64, 64, 255};   // Windows shape: replaces the white parts of the cursor
    Color outline{0, 0, 0, 255};    // Windows shape: replaces the black parts of the cursor
    double size = 1.0;        // scale factor (1.0 = the Windows pointer size)
    double opacity = 1.0;     // 0.1 .. 1.0
    // Image per state; an empty entry uses the standard look (the shape above).
    CursorImage images[kCursorRoleCount];
    bool showLabel = false;   // always draw the pointer name (otherwise only when identifying)
    bool scaleWithDpi = true; // grow on high-DPI monitors like the system cursor
    bool hideInCapture = false;  // invisible in screen recordings / screen sharing (Windows 10 2004+)
};

enum class HighlightStyle { Ring, Halo };
const char* toString(HighlightStyle s);
HighlightStyle highlightStyleFromString(const std::string& s);

struct HighlightSettings {
    HighlightStyle style = HighlightStyle::Ring;
    Color color{255, 220, 0, 200};
    int radius = 26;          // px at 96 DPI
    int thickness = 3;        // ring thickness px at 96 DPI
    bool always = false;      // permanent highlight
    bool onClick = false;     // ripple on button press (Windows has none: off by default)
    bool onMoveAfterIdle = false;  // flash when the pointer starts moving after being idle
    int idleMs = 3000;
    int durationMs = 700;     // animation length
};

// Per pointer overrides of the standard Windows mouse settings (main.cpl).
// std::nullopt means "use the current Windows setting".
struct WindowsMouseOverrides {
    std::optional<bool> swapButtons;
    std::optional<int> doubleClickTime;    // ms (200..900 in the control panel)
    std::optional<bool> clickLock;
    std::optional<int> clickLockTime;      // ms
    std::optional<int> pointerSpeed;       // 1..20 (10 = default)
    std::optional<bool> enhancePrecision;
    std::optional<int> wheelScrollLines;   // -1 = one screen (page) at a time
    std::optional<int> wheelScrollChars;
    std::optional<int> trails;             // 0/1 = off, 2..7
    std::optional<bool> hideWhileTyping;
    std::optional<bool> showLocationOnCtrl;
};

// Resolved (concrete) values of the settings above.
struct MouseValues {
    bool swapButtons = false;
    int doubleClickTime = 500;
    bool clickLock = false;
    int clickLockTime = 1200;
    int pointerSpeed = 10;
    bool enhancePrecision = true;
    int wheelScrollLines = 3;
    int wheelScrollChars = 3;
    int trails = 0;
    bool hideWhileTyping = true;
    bool showLocationOnCtrl = false;
};

MouseValues resolve(const WindowsMouseOverrides& o, const MouseValues& system);

// Which application window / tab a pointer uses ("使用するタブ").
// Terms follow Windows: a window is an application window (as listed by Alt+Tab),
// a tab is an application tab inside it (Settings > System > Multitasking calls
// them "アプリのタブ"). Displays (monitors) are configured in DisplaySettings.
enum class WindowTargetMode {
    Standard,  // Windows behavior: the window / tab this pointer clicked last
    Fixed,     // a window / tab chosen in the settings (matched by the rule below)
};
const char* toString(WindowTargetMode m);
WindowTargetMode windowTargetModeFromString(const std::string& s);

// What happens to the pointer when a game / video hides the cursor.
enum class HiddenCursorRule {
    OtherWindow,  // show only while this pointer uses a different, visible window
    Always,       // always show
    Never,        // hide like the Windows cursor
};
const char* toString(HiddenCursorRule r);
HiddenCursorRule hiddenCursorRuleFromString(const std::string& s);

struct WindowTargetSettings {
    WindowTargetMode mode = WindowTargetMode::Standard;
    // Fixed mode rule. Empty fields match anything; comparisons are case-insensitive
    // and "contains" based so they survive title changes.
    std::string process;        // executable file name, e.g. "msedge.exe"
    std::string titleContains;  // part of the window title
    std::string tabContains;    // part of the tab name (empty: no particular tab)
    bool confine = true;        // keep the pointer inside the window
    HiddenCursorRule hiddenCursor = HiddenCursorRule::OtherWindow;
};

// ---- buttons and wheel (button remapping, natural scrolling, autoscroll, gestures)

enum class ButtonAction {
    Default,      // the button's own meaning
    Left,
    Right,
    Middle,
    Back,         // X1
    Forward,      // X2
    DoubleClick,  // left double click
    Copy,
    Paste,
    Cut,
    Undo,
    Redo,
    Keys,         // the key combination in ButtonBinding::keys
    Autoscroll,   // middle-button style autoscroll (click or hold, then move)
    Gesture,      // hold and move: mouse gesture (GestureSettings)
    Disabled,     // does nothing
    // Feature::Macros
    AutoClickHold,    // the auto clicker runs while the button is held
    AutoClickToggle,  // each press turns the auto clicker on / off
    Macro,            // runs the macro named in ButtonBinding::keys (again: stops it)
    DragLock,         // each press holds / lets go of the left button
    Precision,        // slow, precise movement while the button is held
};
const char* toString(ButtonAction a);
ButtonAction buttonActionFromString(const std::string& s);

inline constexpr int kMouseButtonCount = 5;  // left, right, middle, X1 (back), X2 (forward)

struct ButtonBinding {
    ButtonAction action = ButtonAction::Default;
    std::string keys;  // ButtonAction::Keys, e.g. "Ctrl+C"; ButtonAction::Macro: the macro's name
    bool operator==(const ButtonBinding& o) const { return action == o.action && keys == o.keys; }
};

struct ButtonSettings {
    ButtonBinding map[kMouseButtonCount];  // indexed by the physical button
    bool invertWheel = false;              // natural scrolling
    bool invertHWheel = false;
    int autoscrollSpeed = 100;             // percent
};

// A gesture is a sequence of strokes: L (left), R (right), U (up), D (down), e.g. "DR".
struct GestureBinding {
    std::string pattern;
    // Key combination ("Ctrl+W") or a command: "!minimize", "!maximize", "!close",
    // "!desktop", "!switch" (Alt+Tab). Empty = nothing.
    std::string action;
    bool operator==(const GestureBinding& o) const { return pattern == o.pattern && action == o.action; }
};
std::vector<GestureBinding> defaultGestureBindings();
// The gestures offered in the settings window (others can still be added in the file).
const std::vector<std::string>& standardGesturePatterns();

struct GestureSettings {
    std::vector<GestureBinding> bindings = defaultGestureBindings();
    bool showTrail = true;
    int minStroke = 24;  // px (96 DPI) of movement that makes one stroke
    std::string actionFor(const std::string& pattern) const;
};

// ---- auto clicker and macros (Feature::Macros, see core/Macro.h)

struct AutoClickSettings {
    int button = 0;           // 0 left, 1 right, 2 middle, 3 back, 4 forward
    int clicks = 1;           // clicks each time: 1 single, 2 double, 3 triple
    int intervalMs = 100;     // from one click to the next (10 .. 600000)
    int randomPercent = 0;    // the interval varies by up to this much (0 .. 50)
    int holdMs = 20;          // how long the button stays down per click
    int count = 0;            // stop after this many clicks (0 = until stopped)
    bool fixedPosition = false;  // click at x, y instead of where the pointer is
    int x = 0, y = 0;         // screen position (pixels)
    bool stopOnMove = true;   // moving the mouse stops an auto clicker turned on
    std::string hotkey;       // turns it on / off ("" = none)
    bool operator==(const AutoClickSettings&) const = default;
};

struct MacroDef {
    std::string name;
    std::string script;       // see core/Macro.h
    int repeat = 1;           // how often it runs (0 = until stopped)
    int speed = 100;          // percent: 200 = waits are halved
    std::string hotkey;       // runs / stops it ("" = none)
    bool operator==(const MacroDef&) const = default;
};
inline constexpr size_t kMaxMacros = 32;

struct MacroSettings {
    AutoClickSettings autoClick;
    std::vector<MacroDef> macros;
    bool stopOnButton = true;    // another button of this mouse stops what runs
    int precisionPercent = 30;   // speed while a "precision" button is held
};

// ---- accessibility and roles

enum class ClickSound { Off, Click, Tick, Pop, Bell, File };
const char* toString(ClickSound s);
ClickSound clickSoundFromString(const std::string& s);

struct AssistSettings {
    bool viewOnly = false;      // moves and is shown, never clicks / scrolls
    bool priority = false;      // "teacher" pointer: the others cannot click while it is used
    int autoHideMs = 0;         // hide after this long without movement (0 = never)
    bool dwellClick = false;    // click by resting the pointer
    int dwellMs = 1000;
    int dwellRadius = 8;        // px (96 DPI) the pointer may wobble while resting
    ClickSound sound = ClickSound::Off;
    std::string soundFile;      // ClickSound::File: a .wav file
    int soundVolume = 60;       // percent
    std::string pairedKeyboard; // keyboard device key typing into this pointer's window ("" = none)
};

// ---- pen

struct PenSettings {
    bool pressureSize = false;  // pointer grows with the pen pressure (pens MultiMouse reads itself)
    double pressureMin = 0.6;   // size factor at the lightest touch
    double pressureMax = 1.8;   // size factor at full pressure
    bool eraserLook = true;     // eraser end: drawn as an eraser
    Color eraserColor{250, 250, 250, 255};
};

struct PointerSettings {
    std::string name;
    std::vector<std::string> tags;
    std::string notes;
    bool enabled = true;
    WindowTargetSettings target;
    MovementSettings movement;
    DisplaySettings display;
    AppearanceSettings appearance;
    HighlightSettings highlight;
    WindowsMouseOverrides windows;
    ButtonSettings buttons;
    GestureSettings gestures;
    AssistSettings assist;
    PenSettings pen;
    MacroSettings macro;
    // Informational, refreshed whenever the device is seen.
    std::string product;
    DeviceKind kind = DeviceKind::Unknown;
};

// ---------------------------------------------------------------- global

enum class InteractionMode {
    Hybrid,     // one pointer drives the real mouse; concurrent presses become touch contacts
    MouseOnly,  // only one pointer can press at a time, other presses are ignored
};
const char* toString(InteractionMode m);
InteractionMode interactionModeFromString(const std::string& s);

struct GlobalSettings {
    bool enabled = true;
    bool hideSystemCursor = true;
    // The pointer at the real cursor is not drawn while the application under it shows
    // a cursor of its own (games, paint programs), so there are never two cursors.
    bool hideForAppCursor = true;
    InteractionMode interaction = InteractionMode::Hybrid;
    int hoverStickyMs = 120;             // keep hover on the pointer that moved last for this long
    bool crossPointerDoubleClickGuard = true;  // two pointers clicking close together != double click
    bool syntheticAsPointer = true;      // device-less input gets its own pointer
    bool showDigitizerPointers = true;   // draw pointers for pen / touch contacts
    bool startWithWindows = false;
    bool startMinimized = true;
    std::string toggleHotkey = "Ctrl+Alt+Shift+F12";
    std::string highlightHotkey = "Ctrl+Alt+Shift+F11";
    // Pointer names are shown only while identifying (hotkey / button in the settings
    // window) unless this is on or the pointer's own showLabel is set.
    bool alwaysShowNames = false;
    std::string identifyHotkey = "Ctrl+Alt+Shift+F10";
    // Opens the notification area menu at the cursor (keyboard navigable), for when no
    // pointer can reach the taskbar.
    std::string menuHotkey = "Ctrl+Alt+Shift+M";
    bool showUnusedDevices = false;      // list devices that never produced input
    bool servicePrompted = false;        // asked once whether to enable the service

    // ---- optional features (see core/Features.h)
    std::vector<std::string> disabledFeatures;  // feature keys turned off on the features page
    std::string language = "auto";              // "auto" | "ja" | "en"

    // ---- presentation / collaboration
    std::string gatherHotkey = "Ctrl+Alt+Shift+G";      // all pointers to the screen with the cursor
    std::string annotateHotkey = "Ctrl+Alt+Shift+D";    // drawing on the screen on / off
    std::string spotlightHotkey = "Ctrl+Alt+Shift+S";
    std::string magnifierHotkey = "Ctrl+Alt+Shift+Z";
    std::string lockOthersHotkey = "Ctrl+Alt+Shift+L";  // only priority pointers may click
    std::string macroStopHotkey = "Ctrl+Alt+Shift+X";   // stops every auto clicker, macro and recording
    int annotateWidth = 4;        // px (96 DPI)
    bool annotateKeep = false;    // drawings stay visible after leaving the drawing mode
    int spotlightRadius = 150;    // px (96 DPI)
    int spotlightDim = 65;        // percent darkness outside the spotlight
    int magnifierZoom = 200;      // percent
    int magnifierSize = 260;      // px (96 DPI)
    int priorityHoldMs = 2000;    // others cannot click while a priority pointer was used this recently
    bool ownerIndicator = false;  // mark the pointer that owns the real cursor; show converted / dropped clicks

    // ---- pen / touch / gamepad / keyboard
    bool penDimsMice = false;           // mouse pointers fade while a pen is in use
    int penDimOpacity = 30;             // percent
    bool penBlocksMouseClicks = false;  // mouse clicks are ignored while a pen is in use
    bool palmRejection = false;         // touch pointers are not shown while a pen is in use
    bool touchAllFingers = true;        // a pointer per finger (off: only the first finger)
    bool gamepadEnabled = false;        // Xbox compatible controllers become pointers
    double gamepadSpeed = 1.0;
    int gamepadDeadzone = 20;           // percent of the stick range
    bool keyboardPairing = false;       // keyboards type into the window of their paired pointer

    // ---- maintenance
    std::string updateUrl;              // update manifest (JSON); empty = the GitHub branch the
                                        // program is published on (MM_UPDATE_REPO / _BRANCH)
    std::string updateToken;            // GitHub token for a private repository, encrypted for
                                        // this Windows user (DPAPI, hex); "" = none
    bool updateAutoCheck = true;        // check at the start and every few hours
    int64_t updateLastCheck = 0;        // unix time of the last check
    std::string updateLatestVersion;    // version the last check found (shown until updated)
    std::string updateSkipVersion;      // no notification for this version
    int backupKeep = 10;                // automatic backups kept (0 = none)
    bool crossOsImport = false;         // beta: read settings files of the Linux version

    // ---- the look of the settings window
    std::string uiTheme = "light";      // "light" | "dark" | "system" (Windows' app mode)
    int uiScale = 100;                  // percent: text and controls together (90..150)
    int uiSpacing = 120;                // percent: room between the rows of a page (100..160)
    int uiSliderSize = 1;               // 0 small, 1 standard, 2 large

    // ---- profiles
    std::string activeProfile;          // "" = none
    bool appRulesEnabled = true;
    std::string ruleFallbackProfile;    // profile when no rule matches ("" = stay)
};

// A named set of settings (pointers + behavior). data: {"global": {...}, "pointers": {...}}
struct ProfileEntry {
    std::string name;
    json::Value data;
};

// Switches to `profile` while a window of `process` (and title) is in front.
struct AppRule {
    std::string process;
    std::string titleContains;
    std::string profile;
    bool operator==(const AppRule& o) const {
        return process == o.process && titleContains == o.titleContains && profile == o.profile;
    }
};

inline constexpr int kConfigVersion = 3;

struct AppConfig {
    int version = kConfigVersion;
    GlobalSettings global;
    std::map<std::string, PointerSettings> pointers;  // key: device key or slot key
    std::vector<ProfileEntry> profiles;
    std::vector<AppRule> appRules;
};

json::Value toJson(const AppConfig& c);
AppConfig configFromJson(const json::Value& v);  // tolerant: unknown/missing => defaults
// The system a settings file was written on: "windows", "linux", or "" when it
// cannot be told (no "platform" and no devices). Files without "platform" (before
// 0.6.0) are told by their device keys: the Linux version's start with "linux:".
std::string settingsPlatform(const json::Value& root);
inline constexpr const char* kSettingsPlatform = "windows";  // what this version writes

json::Value toJson(const GlobalSettings& g);
GlobalSettings globalFromJson(const json::Value& v);

json::Value toJson(const PointerSettings& p);
PointerSettings pointerFromJson(const json::Value& v);

// Default settings for a newly seen pointer. `index` picks a distinct color.
PointerSettings makeDefaultPointer(int index, DeviceKind kind, const std::string& product);
Color paletteColor(int index);

// "a, b ,c" <-> {"a","b","c"}; empty items dropped, duplicates removed (order kept).
std::vector<std::string> splitTags(const std::string& s);
std::string joinTags(const std::vector<std::string>& tags);

// Hotkey strings such as "Ctrl+Alt+Shift+F12".
struct Hotkey {
    bool ctrl = false, alt = false, shift = false, win = false;
    unsigned vk = 0;  // Win32 virtual key code
    bool valid() const { return vk != 0; }
};
Hotkey parseHotkey(const std::string& s);
std::string formatHotkey(const Hotkey& h);

}  // namespace mm
