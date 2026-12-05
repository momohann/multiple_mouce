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

enum class CursorShape { Arrow, Circle, Crosshair, Dot, Image };
const char* toString(CursorShape s);
CursorShape cursorShapeFromString(const std::string& s);

struct AppearanceSettings {
    CursorShape shape = CursorShape::Arrow;
    Color fill{255, 64, 64, 255};
    Color outline{0, 0, 0, 255};
    double size = 1.0;        // scale factor (1.0 = Windows default size)
    double opacity = 1.0;     // 0.1 .. 1.0
    std::string imagePath;    // PNG / BMP / GIF / CUR / ICO / ANI (first frame)
    int imageHotspotX = 0;    // hotspot for PNG/BMP images (CUR files carry their own)
    int imageHotspotY = 0;
    bool showLabel = true;    // draw the pointer name next to it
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
    bool onClick = true;      // ripple on button press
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
};

struct AppConfig {
    int version = 1;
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
