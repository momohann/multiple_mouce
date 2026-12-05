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
    Unknown,
};

const char* toString(DeviceKind k);
DeviceKind deviceKindFromString(const std::string& s);
// Digitizer kinds are tracked per contact and are interacted with natively by Windows;
// the app only draws their pointers.
inline bool isDigitizer(DeviceKind k) {
    return k == DeviceKind::Touchscreen || k == DeviceKind::Pen || k == DeviceKind::Touchpad;
}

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
    Windows,   // Windows pointer speed / "enhance pointer precision" (driver behaviour)
    Hardware,  // 1 device count = 1 pixel: follows the mouse's own (onboard memory) DPI
    Custom,    // custom sensitivity + acceleration
};
const char* toString(MovementMode m);
MovementMode movementModeFromString(const std::string& s);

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
};

// Which displays (monitors) a pointer may use.
struct DisplaySettings {
    // Monitor ids (see platform/Monitors). Empty = every monitor, i.e. the standard
    // Windows behaviour of moving across the whole desktop.
    std::vector<std::string> monitors;
    // For absolute devices (pen tablets, touch screens, absolute mice): monitor the
    // device area is mapped to. Empty = Windows' own mapping.
    std::string absoluteMonitor;
};

// What a pointer looks like.
//  * Windows: the Windows pointer scheme (the user's current one), drawn in the
//    pointer's colour; it follows the state (text, link, resize, busy ...) like the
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
    Standard,  // Windows behaviour: the window / tab this pointer clicked last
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
};

inline constexpr int kConfigVersion = 2;

struct AppConfig {
    int version = kConfigVersion;
    GlobalSettings global;
    std::map<std::string, PointerSettings> pointers;  // key: device key or slot key
};

json::Value toJson(const AppConfig& c);
AppConfig configFromJson(const json::Value& v);  // tolerant: unknown/missing => defaults

json::Value toJson(const PointerSettings& p);
PointerSettings pointerFromJson(const json::Value& v);

// Default settings for a newly seen pointer. `index` picks a distinct colour.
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
