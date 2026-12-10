#include "core/Settings.h"

#include <algorithm>
#include <cstdio>

#include "core/DeviceId.h"
#include "core/Lang.h"

namespace mm {

// ---------------------------------------------------------------- enums

namespace {

template <typename E, size_t N>
const char* enumToString(E v, const std::pair<E, const char*> (&table)[N]) {
    for (const auto& p : table) {
        if (p.first == v) return p.second;
    }
    return table[0].second;
}

template <typename E, size_t N>
E enumFromString(const std::string& s, const std::pair<E, const char*> (&table)[N], E def) {
    for (const auto& p : table) {
        if (s == p.second) return p.first;
    }
    return def;
}

const std::pair<DeviceKind, const char*> kDeviceKinds[] = {
    {DeviceKind::Unknown, "unknown"},       {DeviceKind::Mouse, "mouse"},
    {DeviceKind::AbsoluteMouse, "absolute"}, {DeviceKind::Touchpad, "touchpad"},
    {DeviceKind::Touchscreen, "touchscreen"}, {DeviceKind::Pen, "pen"},
    {DeviceKind::Synthetic, "synthetic"},   {DeviceKind::Gamepad, "gamepad"},
};
const std::pair<MovementMode, const char*> kMovementModes[] = {
    {MovementMode::Windows, "windows"},
    {MovementMode::Hardware, "hardware"},
    {MovementMode::Custom, "custom"},
    {MovementMode::Curve, "curve"},
};
const std::pair<EdgeMode, const char*> kEdgeModes[] = {
    {EdgeMode::Normal, "normal"},
    {EdgeMode::Wrap, "wrap"},
    {EdgeMode::Sticky, "sticky"},
};
const std::pair<ButtonAction, const char*> kButtonActions[] = {
    {ButtonAction::Default, "default"},     {ButtonAction::Left, "left"},
    {ButtonAction::Right, "right"},         {ButtonAction::Middle, "middle"},
    {ButtonAction::Back, "back"},           {ButtonAction::Forward, "forward"},
    {ButtonAction::DoubleClick, "double-click"}, {ButtonAction::Copy, "copy"},
    {ButtonAction::Paste, "paste"},         {ButtonAction::Cut, "cut"},
    {ButtonAction::Undo, "undo"},           {ButtonAction::Redo, "redo"},
    {ButtonAction::Keys, "keys"},           {ButtonAction::Autoscroll, "autoscroll"},
    {ButtonAction::Gesture, "gesture"},     {ButtonAction::Disabled, "disabled"},
    {ButtonAction::AutoClickHold, "auto-click-hold"}, {ButtonAction::AutoClickToggle, "auto-click-toggle"},
    {ButtonAction::Macro, "macro"},         {ButtonAction::DragLock, "drag-lock"},
    {ButtonAction::Precision, "precision"},
};
const std::pair<ClickSound, const char*> kClickSounds[] = {
    {ClickSound::Off, "off"},   {ClickSound::Click, "click"}, {ClickSound::Tick, "tick"},
    {ClickSound::Pop, "pop"},   {ClickSound::Bell, "bell"},   {ClickSound::File, "file"},
};
const std::pair<CursorShape, const char*> kShapes[] = {
    {CursorShape::Windows, "windows"},     {CursorShape::Arrow, "arrow"},
    {CursorShape::Circle, "circle"},       {CursorShape::Crosshair, "crosshair"},
    {CursorShape::Dot, "dot"},
};
struct RoleName {
    CursorRole role;
    const char* json;
    const char* registry;
};
const RoleName kRoles[] = {
    {CursorRole::Normal, "normal", "Arrow"},
    {CursorRole::Help, "help", "Help"},
    {CursorRole::Working, "working", "AppStarting"},
    {CursorRole::Busy, "busy", "Wait"},
    {CursorRole::Precision, "precision", "Crosshair"},
    {CursorRole::Text, "text", "IBeam"},
    {CursorRole::Handwriting, "handwriting", "NWPen"},
    {CursorRole::Unavailable, "unavailable", "No"},
    {CursorRole::SizeNS, "size-ns", "SizeNS"},
    {CursorRole::SizeWE, "size-we", "SizeWE"},
    {CursorRole::SizeNWSE, "size-nwse", "SizeNWSE"},
    {CursorRole::SizeNESW, "size-nesw", "SizeNESW"},
    {CursorRole::Move, "move", "SizeAll"},
    {CursorRole::Alternate, "alternate", "UpArrow"},
    {CursorRole::Link, "link", "Hand"},
    {CursorRole::Location, "location", "Pin"},
    {CursorRole::Person, "person", "Person"},
    {CursorRole::Drag, "drag", ""},
};
static_assert(sizeof(kRoles) / sizeof(kRoles[0]) == static_cast<size_t>(kCursorRoleCount), "role table");
const std::pair<HighlightStyle, const char*> kHighlightStyles[] = {
    {HighlightStyle::Ring, "ring"},
    {HighlightStyle::Halo, "halo"},
};
const std::pair<WindowTargetMode, const char*> kWindowTargetModes[] = {
    {WindowTargetMode::Standard, "standard"},
    {WindowTargetMode::Fixed, "fixed"},
};
const std::pair<HiddenCursorRule, const char*> kHiddenCursorRules[] = {
    {HiddenCursorRule::OtherWindow, "other-window"},
    {HiddenCursorRule::Always, "always"},
    {HiddenCursorRule::Never, "never"},
};
const std::pair<InteractionMode, const char*> kInteractionModes[] = {
    {InteractionMode::Hybrid, "hybrid"},
    {InteractionMode::MouseOnly, "mouse-only"},
};

}  // namespace

const char* toString(DeviceKind k) { return enumToString(k, kDeviceKinds); }
DeviceKind deviceKindFromString(const std::string& s) {
    return enumFromString(s, kDeviceKinds, DeviceKind::Unknown);
}
const char* toString(MovementMode m) { return enumToString(m, kMovementModes); }
MovementMode movementModeFromString(const std::string& s) {
    return enumFromString(s, kMovementModes, MovementMode::Windows);
}
const char* toString(EdgeMode m) { return enumToString(m, kEdgeModes); }
EdgeMode edgeModeFromString(const std::string& s) { return enumFromString(s, kEdgeModes, EdgeMode::Normal); }
const char* toString(ButtonAction a) { return enumToString(a, kButtonActions); }
ButtonAction buttonActionFromString(const std::string& s) {
    return enumFromString(s, kButtonActions, ButtonAction::Default);
}
const char* toString(ClickSound c) { return enumToString(c, kClickSounds); }
ClickSound clickSoundFromString(const std::string& s) { return enumFromString(s, kClickSounds, ClickSound::Off); }
const char* toString(CursorShape s) { return enumToString(s, kShapes); }
CursorShape cursorShapeFromString(const std::string& s) {
    return enumFromString(s, kShapes, CursorShape::Windows);
}
const char* toString(CursorRole r) {
    int i = static_cast<int>(r);
    return i >= 0 && i < kCursorRoleCount ? kRoles[i].json : "normal";
}
bool hitTestRole(int hitTest, CursorRole& out) {
    switch (hitTest) {
        case 1:   // HTCLIENT
        case -1:  // HTTRANSPARENT: a window below answers
            return false;
        case 10:  // HTLEFT
        case 11:  // HTRIGHT
            out = CursorRole::SizeWE;
            return true;
        case 12:  // HTTOP
        case 15:  // HTBOTTOM
            out = CursorRole::SizeNS;
            return true;
        case 13:  // HTTOPLEFT
        case 17:  // HTBOTTOMRIGHT
        case 4:   // HTGROWBOX (HTSIZE)
            out = CursorRole::SizeNWSE;
            return true;
        case 14:  // HTTOPRIGHT
        case 16:  // HTBOTTOMLEFT
            out = CursorRole::SizeNESW;
            return true;
        default:  // caption, menus, buttons, scroll bars, border, HTERROR, HTNOWHERE
            out = CursorRole::Normal;
            return true;
    }
}

bool cursorRoleFromString(const std::string& s, CursorRole& out) {
    for (const auto& r : kRoles) {
        if (s == r.json) {
            out = r.role;
            return true;
        }
    }
    return false;
}
const char* registryName(CursorRole r) {
    int i = static_cast<int>(r);
    return i >= 0 && i < kCursorRoleCount ? kRoles[i].registry : "";
}
const char* toString(HighlightStyle s) { return enumToString(s, kHighlightStyles); }
HighlightStyle highlightStyleFromString(const std::string& s) {
    return enumFromString(s, kHighlightStyles, HighlightStyle::Ring);
}
const char* toString(WindowTargetMode m) { return enumToString(m, kWindowTargetModes); }
WindowTargetMode windowTargetModeFromString(const std::string& s) {
    return enumFromString(s, kWindowTargetModes, WindowTargetMode::Standard);
}
const char* toString(HiddenCursorRule r) { return enumToString(r, kHiddenCursorRules); }
HiddenCursorRule hiddenCursorRuleFromString(const std::string& s) {
    return enumFromString(s, kHiddenCursorRules, HiddenCursorRule::OtherWindow);
}
const char* toString(InteractionMode m) { return enumToString(m, kInteractionModes); }
InteractionMode interactionModeFromString(const std::string& s) {
    return enumFromString(s, kInteractionModes, InteractionMode::Hybrid);
}

// ---------------------------------------------------------------- colors

std::string colorToHex(const Color& c) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "#%02X%02X%02X%02X", c.r, c.g, c.b, c.a);
    return buf;
}

bool colorFromHex(const std::string& s, Color& out) {
    if (s.empty() || s[0] != '#') return false;
    auto hexv = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    std::string h = s.substr(1);
    for (char c : h) {
        if (hexv(c) < 0) return false;
    }
    auto byteAt = [&](size_t i) { return static_cast<uint8_t>(hexv(h[i]) * 16 + hexv(h[i + 1])); };
    Color c;
    if (h.size() == 3) {
        c.r = static_cast<uint8_t>(hexv(h[0]) * 17);
        c.g = static_cast<uint8_t>(hexv(h[1]) * 17);
        c.b = static_cast<uint8_t>(hexv(h[2]) * 17);
        c.a = 255;
    } else if (h.size() == 6 || h.size() == 8) {
        c.r = byteAt(0);
        c.g = byteAt(2);
        c.b = byteAt(4);
        c.a = h.size() == 8 ? byteAt(6) : 255;
    } else {
        return false;
    }
    out = c;
    return true;
}

Color paletteColor(int index) {
    static const Color kPalette[] = {
        {255, 64, 64, 255},   // red
        {48, 128, 255, 255},  // blue
        {40, 190, 90, 255},   // green
        {255, 176, 0, 255},   // amber
        {176, 80, 255, 255},  // purple
        {0, 200, 200, 255},   // cyan
        {255, 96, 176, 255},  // pink
        {140, 100, 60, 255},  // brown
        {120, 120, 120, 255}, // gray
        {160, 220, 40, 255},  // lime
    };
    constexpr int n = static_cast<int>(sizeof(kPalette) / sizeof(kPalette[0]));
    if (index < 0) index = 0;
    return kPalette[index % n];
}

// ---------------------------------------------------------------- curves / gestures

std::vector<SpeedPoint> defaultSpeedCurve() {
    // Gentle acceleration: 1:1 for slow, precise moves, up to 3x for fast flicks.
    return {{0.0, 1.0}, {4.0, 1.0}, {12.0, 1.8}, {30.0, 2.6}, {60.0, 3.0}};
}

std::vector<SpeedPoint> normalizeSpeedCurve(std::vector<SpeedPoint> pts) {
    std::vector<SpeedPoint> out;
    for (auto p : pts) {
        if (!(p.in >= 0.0) || !(p.out >= 0.0)) continue;  // also drops NaN
        p.in = std::min(p.in, 1000.0);
        p.out = std::min(p.out, 50.0);
        out.push_back(p);
    }
    std::sort(out.begin(), out.end(), [](const SpeedPoint& a, const SpeedPoint& b) { return a.in < b.in; });
    std::vector<SpeedPoint> unique;
    for (const auto& p : out) {
        if (!unique.empty() && p.in - unique.back().in < 0.01) {
            unique.back() = p;  // same speed: the later point wins
        } else {
            unique.push_back(p);
        }
    }
    if (unique.size() > 12) unique.resize(12);
    if (unique.size() < 2) return defaultSpeedCurve();
    return unique;
}

std::vector<GestureBinding> defaultGestureBindings() {
    return {
        {"L", "Alt+Left"},      // back
        {"R", "Alt+Right"},     // forward
        {"U", "Ctrl+Home"},     // to the top
        {"D", "Ctrl+End"},      // to the end
        {"DR", "Ctrl+W"},       // close the tab
        {"DL", "!minimize"},
        {"UR", "Ctrl+T"},       // new tab
        {"UL", "Ctrl+Shift+T"}, // reopen the closed tab
        {"UD", "F5"},           // reload
    };
}

const std::vector<std::string>& standardGesturePatterns() {
    static const std::vector<std::string> kPatterns = {"L", "R", "U", "D", "DR", "DL", "UR", "UL", "UD"};
    return kPatterns;
}

std::string GestureSettings::actionFor(const std::string& pattern) const {
    for (const auto& b : bindings) {
        if (b.pattern == pattern) return b.action;
    }
    return {};
}

// ---------------------------------------------------------------- resolve

MouseValues resolve(const WindowsMouseOverrides& o, const MouseValues& s) {
    MouseValues r = s;
    if (o.swapButtons) r.swapButtons = *o.swapButtons;
    if (o.doubleClickTime) r.doubleClickTime = std::clamp(*o.doubleClickTime, 1, 5000);
    if (o.clickLock) r.clickLock = *o.clickLock;
    if (o.clickLockTime) r.clickLockTime = std::clamp(*o.clickLockTime, 200, 5000);
    if (o.pointerSpeed) r.pointerSpeed = std::clamp(*o.pointerSpeed, 1, 20);
    if (o.enhancePrecision) r.enhancePrecision = *o.enhancePrecision;
    if (o.wheelScrollLines) r.wheelScrollLines = std::clamp(*o.wheelScrollLines, -1, 100);
    if (o.wheelScrollChars) r.wheelScrollChars = std::clamp(*o.wheelScrollChars, 0, 100);
    if (o.trails) r.trails = std::clamp(*o.trails, 0, 7);
    if (o.hideWhileTyping) r.hideWhileTyping = *o.hideWhileTyping;
    if (o.showLocationOnCtrl) r.showLocationOnCtrl = *o.showLocationOnCtrl;
    return r;
}

// ---------------------------------------------------------------- tags

std::vector<std::string> splitTags(const std::string& s) {
    std::vector<std::string> out;
    std::string cur;
    auto flush = [&] {
        size_t b = cur.find_first_not_of(" \t");
        size_t e = cur.find_last_not_of(" \t");
        if (b != std::string::npos) {
            std::string t = cur.substr(b, e - b + 1);
            if (std::find(out.begin(), out.end(), t) == out.end()) out.push_back(t);
        }
        cur.clear();
    };
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        // ASCII comma, semicolon and the Japanese 読点 / 全角カンマ (UTF-8) separate tags.
        if (c == ',' || c == ';') {
            flush();
        } else if (i + 2 < s.size() && static_cast<unsigned char>(c) == 0xE3 &&
                   static_cast<unsigned char>(s[i + 1]) == 0x80 &&
                   static_cast<unsigned char>(s[i + 2]) == 0x81) {  // 、
            flush();
            i += 2;
        } else if (i + 2 < s.size() && static_cast<unsigned char>(c) == 0xEF &&
                   static_cast<unsigned char>(s[i + 1]) == 0xBC &&
                   static_cast<unsigned char>(s[i + 2]) == 0x8C) {  // ，
            flush();
            i += 2;
        } else {
            cur.push_back(c);
        }
    }
    flush();
    return out;
}

std::string joinTags(const std::vector<std::string>& tags) {
    std::string s;
    for (size_t i = 0; i < tags.size(); ++i) {
        if (i) s += ", ";
        s += tags[i];
    }
    return s;
}

// ---------------------------------------------------------------- hotkeys

namespace {
struct NamedKey {
    const char* name;
    unsigned vk;
};
const NamedKey kNamedKeys[] = {
    {"Pause", 0x13},  {"Space", 0x20},     {"PageUp", 0x21}, {"PageDown", 0x22},
    {"End", 0x23},    {"Home", 0x24},      {"Left", 0x25},   {"Up", 0x26},
    {"Right", 0x27},  {"Down", 0x28},      {"Insert", 0x2D}, {"Delete", 0x2E},
    {"ScrollLock", 0x91}, {"Enter", 0x0D},  {"Esc", 0x1B},  {"Tab", 0x09},
    {"Backspace", 0x08}, {"PrintScreen", 0x2C}, {"Apps", 0x5D},
    {"VolumeMute", 0xAD}, {"VolumeDown", 0xAE}, {"VolumeUp", 0xAF},
    {"NextTrack", 0xB0}, {"PrevTrack", 0xB1}, {"MediaStop", 0xB2}, {"PlayPause", 0xB3},
    {"BrowserBack", 0xA6}, {"BrowserForward", 0xA7}, {"BrowserRefresh", 0xA8},
    {"Plus", 0xBB}, {"Comma", 0xBC}, {"Minus", 0xBD}, {"Period", 0xBE},
};
// Accepted when parsing only.
const NamedKey kKeyAliases[] = {{"Escape", 0x1B}, {"Return", 0x0D}, {"Del", 0x2E}, {"Ins", 0x2D},
                                {"PgUp", 0x21}, {"PgDn", 0x22}};

std::string trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t");
    size_t e = s.find_last_not_of(" \t");
    return b == std::string::npos ? std::string() : s.substr(b, e - b + 1);
}

bool ieq(const std::string& a, const std::string& b) {
    return toLowerAscii(a) == toLowerAscii(b);
}
}  // namespace

Hotkey parseHotkey(const std::string& s) {
    Hotkey h;
    size_t start = 0;
    std::vector<std::string> parts;
    while (start <= s.size()) {
        size_t p = s.find('+', start);
        if (p == std::string::npos) p = s.size();
        parts.push_back(trim(s.substr(start, p - start)));
        start = p + 1;
    }
    for (const auto& part : parts) {
        if (part.empty()) continue;
        if (ieq(part, "ctrl") || ieq(part, "control")) h.ctrl = true;
        else if (ieq(part, "alt")) h.alt = true;
        else if (ieq(part, "shift")) h.shift = true;
        else if (ieq(part, "win")) h.win = true;
        else {
            std::string up = part;
            for (char& c : up) {
                if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
            }
            if (up.size() == 1 && ((up[0] >= 'A' && up[0] <= 'Z') || (up[0] >= '0' && up[0] <= '9'))) {
                h.vk = static_cast<unsigned>(up[0]);
            } else if (up.size() >= 2 && up[0] == 'F') {
                int n = 0;
                bool ok = true;
                for (size_t i = 1; i < up.size(); ++i) {
                    if (up[i] < '0' || up[i] > '9') { ok = false; break; }
                    n = n * 10 + (up[i] - '0');
                }
                if (ok && n >= 1 && n <= 24) h.vk = 0x70u + static_cast<unsigned>(n - 1);
            } else {
                for (const auto& k : kNamedKeys) {
                    if (ieq(part, k.name)) h.vk = k.vk;
                }
                for (const auto& k : kKeyAliases) {
                    if (ieq(part, k.name)) h.vk = k.vk;
                }
            }
        }
    }
    return h;
}

std::string formatHotkey(const Hotkey& h) {
    if (!h.valid()) return {};
    std::string s;
    if (h.ctrl) s += "Ctrl+";
    if (h.alt) s += "Alt+";
    if (h.shift) s += "Shift+";
    if (h.win) s += "Win+";
    if ((h.vk >= 'A' && h.vk <= 'Z') || (h.vk >= '0' && h.vk <= '9')) {
        s.push_back(static_cast<char>(h.vk));
    } else if (h.vk >= 0x70 && h.vk <= 0x87) {
        s += "F" + std::to_string(h.vk - 0x70 + 1);
    } else {
        bool found = false;
        for (const auto& k : kNamedKeys) {
            if (k.vk == h.vk) {
                s += k.name;
                found = true;
                break;
            }
        }
        if (!found) s += "VK" + std::to_string(h.vk);
    }
    return s;
}

// ---------------------------------------------------------------- JSON

namespace {

json::Value colorJson(const Color& c) { return json::Value(colorToHex(c)); }
Color colorFrom(const json::Value& v, Color def) {
    Color c;
    return colorFromHex(v.asString(), c) ? c : def;
}

template <typename T>
void putOpt(json::Value& o, const char* key, const std::optional<T>& v) {
    if (v) o.set(key, json::Value(*v));
}
std::optional<bool> optBool(const json::Value& o, const char* key) {
    const json::Value* v = o.find(key);
    if (v && v->isBool()) return v->asBool();
    return std::nullopt;
}
std::optional<int> optInt(const json::Value& o, const char* key) {
    const json::Value* v = o.find(key);
    if (v && v->isNumber()) return v->asInt();
    return std::nullopt;
}
double num(const json::Value& o, const char* key, double def) { return o[key].asNumber(def); }
int inum(const json::Value& o, const char* key, int def) { return o[key].asInt(def); }
bool boolean(const json::Value& o, const char* key, bool def) { return o[key].asBool(def); }

json::Value curveJson(const std::vector<SpeedPoint>& pts) {
    json::Value a = json::Value::array();
    for (const auto& p : pts) {
        json::Value e = json::Value::array();
        e.push(p.in);
        e.push(p.out);
        a.push(e);
    }
    return a;
}
std::vector<SpeedPoint> curveFrom(const json::Value& v) {
    if (!v.isArray()) return defaultSpeedCurve();
    std::vector<SpeedPoint> pts;
    for (const auto& e : v.asArray()) {
        if (!e.isArray() || e.asArray().size() != 2) continue;
        pts.push_back({e.asArray()[0].asNumber(-1.0), e.asArray()[1].asNumber(-1.0)});
    }
    return normalizeSpeedCurve(std::move(pts));
}

}  // namespace

json::Value toJson(const PointerSettings& p) {
    json::Value o = json::Value::object();
    o.set("name", p.name);
    json::Value tags = json::Value::array();
    for (const auto& t : p.tags) tags.push(t);
    o.set("tags", tags);
    if (!p.notes.empty()) o.set("notes", p.notes);
    o.set("enabled", p.enabled);
    o.set("product", p.product);
    o.set("kind", toString(p.kind));

    const auto& t = p.target;
    json::Value tv = json::Value::object();
    tv.set("mode", toString(t.mode));
    tv.set("process", t.process);
    tv.set("titleContains", t.titleContains);
    tv.set("tabContains", t.tabContains);
    tv.set("confine", t.confine);
    tv.set("hiddenCursor", toString(t.hiddenCursor));
    o.set("target", tv);

    const auto& m = p.movement;
    json::Value mv = json::Value::object();
    mv.set("mode", toString(m.mode));
    mv.set("sensitivity", m.sensitivity);
    mv.set("acceleration", m.acceleration);
    mv.set("accelOffset", m.accelOffset);
    mv.set("accelCap", m.accelCap);
    mv.set("xScale", m.xScale);
    mv.set("yScale", m.yScale);
    mv.set("invertX", m.invertX);
    mv.set("invertY", m.invertY);
    mv.set("curveX", curveJson(m.curveX));
    mv.set("curveY", curveJson(m.curveY));
    mv.set("curveSeparateY", m.curveSeparateY);
    o.set("movement", mv);

    json::Value dv = json::Value::object();
    json::Value mons = json::Value::array();
    for (const auto& id : p.display.monitors) mons.push(id);
    dv.set("monitors", mons);
    dv.set("absoluteMonitor", p.display.absoluteMonitor);
    dv.set("edgeMode", toString(p.display.edges.mode));
    dv.set("stickyDistance", p.display.edges.stickyDistance);
    o.set("display", dv);

    const auto& a = p.appearance;
    json::Value av = json::Value::object();
    av.set("shape", toString(a.shape));
    av.set("fill", colorJson(a.fill));
    av.set("outline", colorJson(a.outline));
    av.set("size", a.size);
    av.set("opacity", a.opacity);
    json::Value images = json::Value::object();
    for (int i = 0; i < kCursorRoleCount; ++i) {
        const CursorImage& img = a.images[i];
        if (img.empty()) continue;
        json::Value iv = json::Value::object();
        iv.set("path", img.path);
        iv.set("hotspotX", img.hotspotX);
        iv.set("hotspotY", img.hotspotY);
        images.set(toString(static_cast<CursorRole>(i)), iv);
    }
    av.set("images", images);
    av.set("showLabel", a.showLabel);
    av.set("scaleWithDpi", a.scaleWithDpi);
    av.set("hideInCapture", a.hideInCapture);
    o.set("appearance", av);

    const auto& h = p.highlight;
    json::Value hv = json::Value::object();
    hv.set("style", toString(h.style));
    hv.set("color", colorJson(h.color));
    hv.set("radius", h.radius);
    hv.set("thickness", h.thickness);
    hv.set("always", h.always);
    hv.set("onClick", h.onClick);
    hv.set("onMoveAfterIdle", h.onMoveAfterIdle);
    hv.set("idleMs", h.idleMs);
    hv.set("durationMs", h.durationMs);
    o.set("highlight", hv);

    const auto& w = p.windows;
    json::Value wv = json::Value::object();
    putOpt(wv, "swapButtons", w.swapButtons);
    putOpt(wv, "doubleClickTime", w.doubleClickTime);
    putOpt(wv, "clickLock", w.clickLock);
    putOpt(wv, "clickLockTime", w.clickLockTime);
    putOpt(wv, "pointerSpeed", w.pointerSpeed);
    putOpt(wv, "enhancePrecision", w.enhancePrecision);
    putOpt(wv, "wheelScrollLines", w.wheelScrollLines);
    putOpt(wv, "wheelScrollChars", w.wheelScrollChars);
    putOpt(wv, "trails", w.trails);
    putOpt(wv, "hideWhileTyping", w.hideWhileTyping);
    putOpt(wv, "showLocationOnCtrl", w.showLocationOnCtrl);
    o.set("windows", wv);

    const auto& b = p.buttons;
    json::Value bv = json::Value::object();
    json::Value map = json::Value::array();
    for (const auto& m2 : b.map) {
        json::Value e = json::Value::object();
        e.set("action", toString(m2.action));
        if (!m2.keys.empty()) e.set("keys", m2.keys);
        map.push(e);
    }
    bv.set("map", map);
    bv.set("invertWheel", b.invertWheel);
    bv.set("invertHWheel", b.invertHWheel);
    bv.set("autoscrollSpeed", b.autoscrollSpeed);
    o.set("buttons", bv);

    const auto& g = p.gestures;
    json::Value gv = json::Value::object();
    json::Value gb = json::Value::array();
    for (const auto& e : g.bindings) {
        json::Value ev = json::Value::object();
        ev.set("pattern", e.pattern);
        ev.set("action", e.action);
        gb.push(ev);
    }
    gv.set("bindings", gb);
    gv.set("showTrail", g.showTrail);
    gv.set("minStroke", g.minStroke);
    o.set("gestures", gv);

    const auto& s = p.assist;
    json::Value sv = json::Value::object();
    sv.set("viewOnly", s.viewOnly);
    sv.set("priority", s.priority);
    sv.set("autoHideMs", s.autoHideMs);
    sv.set("dwellClick", s.dwellClick);
    sv.set("dwellMs", s.dwellMs);
    sv.set("dwellRadius", s.dwellRadius);
    sv.set("sound", toString(s.sound));
    sv.set("soundFile", s.soundFile);
    sv.set("soundVolume", s.soundVolume);
    sv.set("pairedKeyboard", s.pairedKeyboard);
    o.set("assist", sv);

    const auto& pen = p.pen;
    json::Value pv = json::Value::object();
    pv.set("pressureSize", pen.pressureSize);
    pv.set("pressureMin", pen.pressureMin);
    pv.set("pressureMax", pen.pressureMax);
    pv.set("eraserLook", pen.eraserLook);
    pv.set("eraserColor", colorJson(pen.eraserColor));
    o.set("pen", pv);

    const auto& mc = p.macro;
    json::Value macroV = json::Value::object();
    const auto& ac = mc.autoClick;
    json::Value autoV = json::Value::object();
    autoV.set("button", ac.button);
    autoV.set("clicks", ac.clicks);
    autoV.set("intervalMs", ac.intervalMs);
    autoV.set("randomPercent", ac.randomPercent);
    autoV.set("holdMs", ac.holdMs);
    autoV.set("count", ac.count);
    autoV.set("fixedPosition", ac.fixedPosition);
    autoV.set("x", ac.x);
    autoV.set("y", ac.y);
    autoV.set("stopOnMove", ac.stopOnMove);
    autoV.set("hotkey", ac.hotkey);
    macroV.set("autoClick", autoV);
    json::Value list = json::Value::array();
    for (const auto& m : mc.macros) {
        json::Value e = json::Value::object();
        e.set("name", m.name);
        e.set("script", m.script);
        e.set("repeat", m.repeat);
        e.set("speed", m.speed);
        e.set("hotkey", m.hotkey);
        list.push(e);
    }
    macroV.set("macros", list);
    macroV.set("stopOnButton", mc.stopOnButton);
    macroV.set("precisionPercent", mc.precisionPercent);
    o.set("macro", macroV);
    return o;
}

namespace {
// `version` is the settings file version; older files get the old defaults mapped
// onto the current ones (see configFromJson).
PointerSettings pointerFromJsonV(const json::Value& o, int version) {
    PointerSettings p;
    p.name = o["name"].asString();
    for (const auto& t : o["tags"].asArray()) {
        if (t.isString() && !t.str().empty()) p.tags.push_back(t.str());
    }
    p.notes = o["notes"].asString();
    p.enabled = boolean(o, "enabled", true);
    p.product = o["product"].asString();
    p.kind = deviceKindFromString(o["kind"].asString());

    const json::Value& tv = o["target"];
    auto& t = p.target;
    t.mode = windowTargetModeFromString(tv["mode"].asString("standard"));
    t.process = tv["process"].asString();
    t.titleContains = tv["titleContains"].asString();
    t.tabContains = tv["tabContains"].asString();
    t.confine = boolean(tv, "confine", true);
    t.hiddenCursor = hiddenCursorRuleFromString(tv["hiddenCursor"].asString("other-window"));

    const json::Value& mv = o["movement"];
    auto& m = p.movement;
    m.mode = movementModeFromString(mv["mode"].asString("windows"));
    m.sensitivity = std::clamp(num(mv, "sensitivity", 1.0), 0.01, 50.0);
    m.acceleration = std::clamp(num(mv, "acceleration", 0.0), 0.0, 10.0);
    m.accelOffset = std::clamp(num(mv, "accelOffset", 0.0), 0.0, 1000.0);
    m.accelCap = std::clamp(num(mv, "accelCap", 4.0), 0.0, 100.0);
    m.xScale = std::clamp(num(mv, "xScale", 1.0), 0.01, 50.0);
    m.yScale = std::clamp(num(mv, "yScale", 1.0), 0.01, 50.0);
    m.invertX = boolean(mv, "invertX", false);
    m.invertY = boolean(mv, "invertY", false);
    m.curveX = curveFrom(mv["curveX"]);
    m.curveY = curveFrom(mv["curveY"]);
    m.curveSeparateY = boolean(mv, "curveSeparateY", false);

    const json::Value& dv = o["display"];
    for (const auto& id : dv["monitors"].asArray()) {
        if (id.isString() && !id.str().empty()) p.display.monitors.push_back(id.str());
    }
    p.display.absoluteMonitor = dv["absoluteMonitor"].asString();
    p.display.edges.mode = edgeModeFromString(dv["edgeMode"].asString("normal"));
    p.display.edges.stickyDistance = std::clamp(inum(dv, "stickyDistance", 40), 5, 2000);

    const json::Value& av = o["appearance"];
    auto& a = p.appearance;
    std::string shape = av["shape"].asString("windows");
    a.shape = cursorShapeFromString(shape);
    a.fill = colorFrom(av["fill"], a.fill);
    a.outline = colorFrom(av["outline"], a.outline);
    a.size = std::clamp(num(av, "size", 1.0), 0.25, 8.0);
    a.opacity = std::clamp(num(av, "opacity", 1.0), 0.1, 1.0);
    for (const auto& [name, iv] : av["images"].asObject()) {
        CursorRole role;
        if (!cursorRoleFromString(name, role) || !iv.isObject()) continue;
        CursorImage& img = a.images[static_cast<int>(role)];
        img.path = iv["path"].asString();
        img.hotspotX = std::clamp(inum(iv, "hotspotX", 0), 0, 1024);
        img.hotspotY = std::clamp(inum(iv, "hotspotY", 0), 0, 1024);
    }
    a.showLabel = boolean(av, "showLabel", false);
    a.scaleWithDpi = boolean(av, "scaleWithDpi", true);
    a.hideInCapture = boolean(av, "hideInCapture", false);
    if (version < 2) {
        // Version 1: one image for every state, a vector arrow and the name always
        // shown by default, ripple on click. The defaults now look like Windows.
        std::string legacy = av["imagePath"].asString();
        if (shape == "image" && !legacy.empty()) {
            CursorImage& img = a.images[static_cast<int>(CursorRole::Normal)];
            img.path = legacy;
            img.hotspotX = std::clamp(inum(av, "imageHotspotX", 0), 0, 1024);
            img.hotspotY = std::clamp(inum(av, "imageHotspotY", 0), 0, 1024);
        }
        if (shape == "image" || shape == "arrow") a.shape = CursorShape::Windows;
        a.showLabel = false;
    }

    const json::Value& hv = o["highlight"];
    auto& h = p.highlight;
    h.style = highlightStyleFromString(hv["style"].asString("ring"));
    h.color = colorFrom(hv["color"], h.color);
    h.radius = std::clamp(inum(hv, "radius", 26), 4, 300);
    h.thickness = std::clamp(inum(hv, "thickness", 3), 1, 50);
    h.always = boolean(hv, "always", false);
    h.onClick = version < 2 ? false : boolean(hv, "onClick", false);
    h.onMoveAfterIdle = boolean(hv, "onMoveAfterIdle", false);
    h.idleMs = std::clamp(inum(hv, "idleMs", 3000), 200, 600000);
    h.durationMs = std::clamp(inum(hv, "durationMs", 700), 100, 10000);

    const json::Value& wv = o["windows"];
    auto& w = p.windows;
    w.swapButtons = optBool(wv, "swapButtons");
    w.doubleClickTime = optInt(wv, "doubleClickTime");
    w.clickLock = optBool(wv, "clickLock");
    w.clickLockTime = optInt(wv, "clickLockTime");
    w.pointerSpeed = optInt(wv, "pointerSpeed");
    w.enhancePrecision = optBool(wv, "enhancePrecision");
    w.wheelScrollLines = optInt(wv, "wheelScrollLines");
    w.wheelScrollChars = optInt(wv, "wheelScrollChars");
    w.trails = optInt(wv, "trails");
    w.hideWhileTyping = optBool(wv, "hideWhileTyping");
    w.showLocationOnCtrl = optBool(wv, "showLocationOnCtrl");

    const json::Value& bv = o["buttons"];
    auto& b = p.buttons;
    const auto& map = bv["map"].asArray();
    for (size_t i = 0; i < map.size() && i < static_cast<size_t>(kMouseButtonCount); ++i) {
        b.map[i].action = buttonActionFromString(map[i]["action"].asString("default"));
        b.map[i].keys = map[i]["keys"].asString();
        if (b.map[i].action == ButtonAction::Keys && b.map[i].keys.empty()) b.map[i].action = ButtonAction::Default;
    }
    b.invertWheel = boolean(bv, "invertWheel", false);
    b.invertHWheel = boolean(bv, "invertHWheel", false);
    b.autoscrollSpeed = std::clamp(inum(bv, "autoscrollSpeed", 100), 10, 500);

    const json::Value& gv = o["gestures"];
    auto& g = p.gestures;
    if (const json::Value* list = gv.find("bindings"); list && list->isArray()) {
        g.bindings.clear();
        for (const auto& e : list->asArray()) {
            std::string pattern = e["pattern"].asString();
            bool valid = !pattern.empty() && pattern.size() <= 6 &&
                         pattern.find_first_not_of("LRUD") == std::string::npos;
            if (!valid) continue;
            bool dup = false;
            for (const auto& x : g.bindings) dup = dup || x.pattern == pattern;
            if (!dup) g.bindings.push_back({pattern, e["action"].asString()});
        }
    }
    g.showTrail = boolean(gv, "showTrail", true);
    g.minStroke = std::clamp(inum(gv, "minStroke", 24), 6, 400);

    const json::Value& sv = o["assist"];
    auto& s = p.assist;
    s.viewOnly = boolean(sv, "viewOnly", false);
    s.priority = boolean(sv, "priority", false);
    s.autoHideMs = std::clamp(inum(sv, "autoHideMs", 0), 0, 3600000);
    s.dwellClick = boolean(sv, "dwellClick", false);
    s.dwellMs = std::clamp(inum(sv, "dwellMs", 1000), 200, 10000);
    s.dwellRadius = std::clamp(inum(sv, "dwellRadius", 8), 1, 200);
    s.sound = clickSoundFromString(sv["sound"].asString("off"));
    s.soundFile = sv["soundFile"].asString();
    s.soundVolume = std::clamp(inum(sv, "soundVolume", 60), 0, 100);
    s.pairedKeyboard = sv["pairedKeyboard"].asString();

    const json::Value& pv = o["pen"];
    auto& pen = p.pen;
    pen.pressureSize = boolean(pv, "pressureSize", false);
    pen.pressureMin = std::clamp(num(pv, "pressureMin", 0.6), 0.1, 8.0);
    pen.pressureMax = std::clamp(num(pv, "pressureMax", 1.8), 0.1, 8.0);
    pen.eraserLook = boolean(pv, "eraserLook", true);
    pen.eraserColor = colorFrom(pv["eraserColor"], pen.eraserColor);

    const json::Value& macroV = o["macro"];
    auto& mc = p.macro;
    const json::Value& autoV = macroV["autoClick"];
    auto& ac = mc.autoClick;
    ac.button = std::clamp(inum(autoV, "button", 0), 0, kMouseButtonCount - 1);
    ac.clicks = std::clamp(inum(autoV, "clicks", 1), 1, 3);
    ac.intervalMs = std::clamp(inum(autoV, "intervalMs", 100), 10, 600000);
    ac.randomPercent = std::clamp(inum(autoV, "randomPercent", 0), 0, 50);
    ac.holdMs = std::clamp(inum(autoV, "holdMs", 20), 1, 2000);
    ac.count = std::clamp(inum(autoV, "count", 0), 0, 1000000);
    ac.fixedPosition = boolean(autoV, "fixedPosition", false);
    ac.x = std::clamp(inum(autoV, "x", 0), -100000, 100000);
    ac.y = std::clamp(inum(autoV, "y", 0), -100000, 100000);
    ac.stopOnMove = boolean(autoV, "stopOnMove", true);
    ac.hotkey = autoV["hotkey"].asString();
    for (const auto& e : macroV["macros"].asArray()) {
        if (mc.macros.size() >= kMaxMacros) break;
        MacroDef m;
        m.name = e["name"].asString().substr(0, 80);
        m.script = e["script"].asString().substr(0, 400000);
        m.repeat = std::clamp(inum(e, "repeat", 1), 0, 1000000);
        m.speed = std::clamp(inum(e, "speed", 100), 10, 1000);
        m.hotkey = e["hotkey"].asString();
        mc.macros.push_back(std::move(m));
    }
    mc.stopOnButton = boolean(macroV, "stopOnButton", true);
    mc.precisionPercent = std::clamp(inum(macroV, "precisionPercent", 30), 5, 100);
    return p;
}
}  // namespace

PointerSettings pointerFromJson(const json::Value& o) { return pointerFromJsonV(o, kConfigVersion); }

json::Value toJson(const GlobalSettings& g) {
    json::Value gv = json::Value::object();
    gv.set("enabled", g.enabled);
    gv.set("hideSystemCursor", g.hideSystemCursor);
    gv.set("hideForAppCursor", g.hideForAppCursor);
    gv.set("interaction", toString(g.interaction));
    gv.set("hoverStickyMs", g.hoverStickyMs);
    gv.set("crossPointerDoubleClickGuard", g.crossPointerDoubleClickGuard);
    gv.set("syntheticAsPointer", g.syntheticAsPointer);
    gv.set("showDigitizerPointers", g.showDigitizerPointers);
    gv.set("startWithWindows", g.startWithWindows);
    gv.set("startMinimized", g.startMinimized);
    gv.set("toggleHotkey", g.toggleHotkey);
    gv.set("highlightHotkey", g.highlightHotkey);
    gv.set("alwaysShowNames", g.alwaysShowNames);
    gv.set("identifyHotkey", g.identifyHotkey);
    gv.set("menuHotkey", g.menuHotkey);
    gv.set("showUnusedDevices", g.showUnusedDevices);
    gv.set("servicePrompted", g.servicePrompted);

    json::Value disabled = json::Value::array();
    for (const auto& f : g.disabledFeatures) disabled.push(f);
    gv.set("disabledFeatures", disabled);
    gv.set("language", g.language);

    gv.set("gatherHotkey", g.gatherHotkey);
    gv.set("annotateHotkey", g.annotateHotkey);
    gv.set("spotlightHotkey", g.spotlightHotkey);
    gv.set("magnifierHotkey", g.magnifierHotkey);
    gv.set("lockOthersHotkey", g.lockOthersHotkey);
    gv.set("macroStopHotkey", g.macroStopHotkey);
    gv.set("annotateWidth", g.annotateWidth);
    gv.set("annotateKeep", g.annotateKeep);
    gv.set("spotlightRadius", g.spotlightRadius);
    gv.set("spotlightDim", g.spotlightDim);
    gv.set("magnifierZoom", g.magnifierZoom);
    gv.set("magnifierSize", g.magnifierSize);
    gv.set("priorityHoldMs", g.priorityHoldMs);
    gv.set("ownerIndicator", g.ownerIndicator);

    gv.set("penDimsMice", g.penDimsMice);
    gv.set("penDimOpacity", g.penDimOpacity);
    gv.set("penBlocksMouseClicks", g.penBlocksMouseClicks);
    gv.set("palmRejection", g.palmRejection);
    gv.set("touchAllFingers", g.touchAllFingers);
    gv.set("gamepadEnabled", g.gamepadEnabled);
    gv.set("gamepadSpeed", g.gamepadSpeed);
    gv.set("gamepadDeadzone", g.gamepadDeadzone);
    gv.set("keyboardPairing", g.keyboardPairing);

    gv.set("updateUrl", g.updateUrl);
    gv.set("updateToken", g.updateToken);
    gv.set("updateAutoCheck", g.updateAutoCheck);
    gv.set("updateLastCheck", g.updateLastCheck);
    gv.set("updateLatestVersion", g.updateLatestVersion);
    gv.set("updateSkipVersion", g.updateSkipVersion);
    gv.set("backupKeep", g.backupKeep);
    gv.set("crossOsImport", g.crossOsImport);

    gv.set("uiTheme", g.uiTheme);
    gv.set("uiScale", g.uiScale);
    gv.set("uiSpacing", g.uiSpacing);
    gv.set("uiSliderSize", g.uiSliderSize);

    gv.set("activeProfile", g.activeProfile);
    gv.set("appRulesEnabled", g.appRulesEnabled);
    gv.set("ruleFallbackProfile", g.ruleFallbackProfile);
    return gv;
}

GlobalSettings globalFromJson(const json::Value& gv) {
    GlobalSettings g;
    g.enabled = boolean(gv, "enabled", true);
    g.hideSystemCursor = boolean(gv, "hideSystemCursor", true);
    g.hideForAppCursor = boolean(gv, "hideForAppCursor", true);
    g.interaction = interactionModeFromString(gv["interaction"].asString("hybrid"));
    g.hoverStickyMs = std::clamp(inum(gv, "hoverStickyMs", 120), 0, 5000);
    g.crossPointerDoubleClickGuard = boolean(gv, "crossPointerDoubleClickGuard", true);
    g.syntheticAsPointer = boolean(gv, "syntheticAsPointer", true);
    g.showDigitizerPointers = boolean(gv, "showDigitizerPointers", true);
    g.startWithWindows = boolean(gv, "startWithWindows", false);
    g.startMinimized = boolean(gv, "startMinimized", true);
    g.toggleHotkey = gv["toggleHotkey"].asString(g.toggleHotkey);
    g.highlightHotkey = gv["highlightHotkey"].asString(g.highlightHotkey);
    g.alwaysShowNames = boolean(gv, "alwaysShowNames", false);
    g.identifyHotkey = gv["identifyHotkey"].asString(g.identifyHotkey);
    g.menuHotkey = gv["menuHotkey"].asString(g.menuHotkey);
    g.showUnusedDevices = boolean(gv, "showUnusedDevices", false);
    g.servicePrompted = boolean(gv, "servicePrompted", false);

    for (const auto& f : gv["disabledFeatures"].asArray()) {
        if (f.isString() && !f.str().empty() &&
            std::find(g.disabledFeatures.begin(), g.disabledFeatures.end(), f.str()) == g.disabledFeatures.end()) {
            g.disabledFeatures.push_back(f.str());
        }
    }
    std::string lang = gv["language"].asString("auto");
    g.language = (lang == "ja" || lang == "en") ? lang : "auto";

    g.gatherHotkey = gv["gatherHotkey"].asString(g.gatherHotkey);
    g.annotateHotkey = gv["annotateHotkey"].asString(g.annotateHotkey);
    g.spotlightHotkey = gv["spotlightHotkey"].asString(g.spotlightHotkey);
    g.magnifierHotkey = gv["magnifierHotkey"].asString(g.magnifierHotkey);
    g.lockOthersHotkey = gv["lockOthersHotkey"].asString(g.lockOthersHotkey);
    g.macroStopHotkey = gv["macroStopHotkey"].asString(g.macroStopHotkey);
    g.annotateWidth = std::clamp(inum(gv, "annotateWidth", 4), 1, 40);
    g.annotateKeep = boolean(gv, "annotateKeep", false);
    g.spotlightRadius = std::clamp(inum(gv, "spotlightRadius", 150), 30, 1000);
    g.spotlightDim = std::clamp(inum(gv, "spotlightDim", 65), 10, 95);
    g.magnifierZoom = std::clamp(inum(gv, "magnifierZoom", 200), 120, 800);
    g.magnifierSize = std::clamp(inum(gv, "magnifierSize", 260), 100, 800);
    g.priorityHoldMs = std::clamp(inum(gv, "priorityHoldMs", 2000), 0, 60000);
    g.ownerIndicator = boolean(gv, "ownerIndicator", false);

    g.penDimsMice = boolean(gv, "penDimsMice", false);
    g.penDimOpacity = std::clamp(inum(gv, "penDimOpacity", 30), 5, 100);
    g.penBlocksMouseClicks = boolean(gv, "penBlocksMouseClicks", false);
    g.palmRejection = boolean(gv, "palmRejection", false);
    g.touchAllFingers = boolean(gv, "touchAllFingers", true);
    g.gamepadEnabled = boolean(gv, "gamepadEnabled", false);
    g.gamepadSpeed = std::clamp(num(gv, "gamepadSpeed", 1.0), 0.1, 10.0);
    g.gamepadDeadzone = std::clamp(inum(gv, "gamepadDeadzone", 20), 0, 90);
    g.keyboardPairing = boolean(gv, "keyboardPairing", false);

    g.updateUrl = gv["updateUrl"].asString();
    g.updateToken = gv["updateToken"].asString();
    // 0.4.0/0.4.1 wrote "updateCheckAtStartup" (off unless chosen, and only with a URL).
    // Automatic checks of the GitHub branch are on by default since 0.4.2.
    g.updateAutoCheck = boolean(gv, "updateAutoCheck", true);
    g.updateLastCheck = static_cast<int64_t>(std::max(0.0, num(gv, "updateLastCheck", 0.0)));
    g.updateLatestVersion = gv["updateLatestVersion"].asString();
    g.updateSkipVersion = gv["updateSkipVersion"].asString();
    g.backupKeep = std::clamp(inum(gv, "backupKeep", 10), 0, 100);
    g.crossOsImport = boolean(gv, "crossOsImport", false);

    std::string theme = gv["uiTheme"].asString("light");
    g.uiTheme = (theme == "dark" || theme == "system") ? theme : "light";
    g.uiScale = std::clamp(inum(gv, "uiScale", 100), 90, 150);
    g.uiSpacing = std::clamp(inum(gv, "uiSpacing", 120), 100, 160);
    g.uiSliderSize = std::clamp(inum(gv, "uiSliderSize", 1), 0, 2);

    g.activeProfile = gv["activeProfile"].asString();
    g.appRulesEnabled = boolean(gv, "appRulesEnabled", true);
    g.ruleFallbackProfile = gv["ruleFallbackProfile"].asString();
    return g;
}

std::string settingsPlatform(const json::Value& root) {
    std::string p = root["platform"].asString();
    if (p == "windows" || p == "linux") return p;
    bool any = false;
    for (const auto& [key, v] : root["pointers"].asObject()) {
        if (key.rfind("linux:", 0) == 0) return "linux";
        any = true;
    }
    return any ? "windows" : "";
}

json::Value toJson(const AppConfig& c) {
    json::Value root = json::Value::object();
    root.set("version", c.version);
    root.set("platform", kSettingsPlatform);
    root.set("global", toJson(c.global));

    json::Value pv = json::Value::object();
    for (const auto& [key, p] : c.pointers) pv.set(key, toJson(p));
    root.set("pointers", pv);

    json::Value profiles = json::Value::array();
    for (const auto& pr : c.profiles) {
        json::Value e = json::Value::object();
        e.set("name", pr.name);
        e.set("data", pr.data);
        profiles.push(e);
    }
    root.set("profiles", profiles);

    json::Value rules = json::Value::array();
    for (const auto& r : c.appRules) {
        json::Value e = json::Value::object();
        e.set("process", r.process);
        e.set("titleContains", r.titleContains);
        e.set("profile", r.profile);
        rules.push(e);
    }
    root.set("appRules", rules);
    return root;
}

AppConfig configFromJson(const json::Value& root) {
    AppConfig c;
    int version = root["version"].asInt(1);
    c.version = kConfigVersion;
    c.global = globalFromJson(root["global"]);

    for (const auto& [key, v] : root["pointers"].asObject()) {
        if (key.empty() || !v.isObject()) continue;
        c.pointers[key] = pointerFromJsonV(v, version);
    }
    for (const auto& e : root["profiles"].asArray()) {
        std::string name = e["name"].asString();
        if (name.empty() || !e["data"].isObject()) continue;
        bool dup = false;
        for (const auto& pr : c.profiles) dup = dup || pr.name == name;
        if (!dup) c.profiles.push_back({name, e["data"]});
    }
    for (const auto& e : root["appRules"].asArray()) {
        AppRule r{e["process"].asString(), e["titleContains"].asString(), e["profile"].asString()};
        if ((r.process.empty() && r.titleContains.empty()) || r.profile.empty()) continue;
        c.appRules.push_back(r);
    }
    bool activeExists = false;
    for (const auto& pr : c.profiles) activeExists = activeExists || pr.name == c.global.activeProfile;
    if (!activeExists) c.global.activeProfile.clear();
    return c;
}

PointerSettings makeDefaultPointer(int index, DeviceKind kind, const std::string& product) {
    PointerSettings p;
    p.kind = kind;
    p.product = product;
    std::string base;
    bool en = lang::english();
    switch (kind) {
        case DeviceKind::Touchscreen: base = en ? "Touch" : "タッチ"; break;
        case DeviceKind::Pen: base = en ? "Pen" : "ペン"; break;
        case DeviceKind::Touchpad: base = en ? "Touchpad" : "タッチパッド"; break;
        case DeviceKind::Synthetic: base = en ? "Software input" : "合成入力"; break;
        case DeviceKind::Gamepad: base = en ? "Gamepad" : "ゲームパッド"; break;
        default: base = en ? "Mouse" : "マウス"; break;
    }
    p.name = base + " " + std::to_string(index + 1);
    p.appearance.fill = paletteColor(index);
    if (kind == DeviceKind::Touchscreen) {
        p.appearance.shape = CursorShape::Circle;
        p.appearance.showLabel = false;
    } else if (kind == DeviceKind::Pen) {
        p.appearance.shape = CursorShape::Dot;
    }
    return p;
}

}  // namespace mm
