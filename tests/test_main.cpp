// Unit tests for the platform independent core. No external framework so the tests
// build anywhere (MSVC, MinGW, Linux GCC/Clang).
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

#include "core/Acceleration.h"
#include "core/ClickRouting.h"
#include "core/DeviceId.h"
#include "core/Dwell.h"
#include "core/Edges.h"
#include "core/Features.h"
#include "core/Gesture.h"
#include "core/HelpDoc.h"
#include "core/Lang.h"
#include "core/Macro.h"
#include "core/Profiles.h"
#include "core/Sha256.h"
#include "core/Version.h"
#include "core/Wav.h"
#include "core/Zip.h"
#include "core/Geometry.h"
#include "core/Json.h"
#include "core/Settings.h"
#include "core/WindowRules.h"

namespace {

struct TestCase {
    const char* name;
    std::function<void()> fn;
};
std::vector<TestCase>& registry() {
    static std::vector<TestCase> r;
    return r;
}
int g_failures = 0;
const char* g_current = "";

struct Registrar {
    Registrar(const char* n, std::function<void()> f) { registry().push_back({n, std::move(f)}); }
};

#define TEST(name)                                     \
    static void name();                                \
    static Registrar reg_##name(#name, name);          \
    static void name()

#define CHECK(cond)                                                                   \
    do {                                                                              \
        if (!(cond)) {                                                                \
            ++g_failures;                                                             \
            std::printf("  FAIL %s:%d [%s] %s\n", __FILE__, __LINE__, g_current, #cond); \
        }                                                                             \
    } while (0)

#define CHECK_NEAR(a, b, eps) CHECK(std::fabs((a) - (b)) <= (eps))

using namespace mm;

// ------------------------------------------------------------------ JSON

TEST(json_roundtrip) {
    auto r = json::parse(R"({"a":1,"b":[true,false,null],"c":{"d":"x\"y\u3042\ud83d\ude00"},"e":-1.5e2})");
    CHECK(r.ok);
    CHECK(r.value["a"].asInt() == 1);
    CHECK(r.value["b"].asArray().size() == 3);
    CHECK(r.value["b"].asArray()[0].asBool() == true);
    CHECK(r.value["b"].asArray()[2].isNull());
    CHECK(r.value["c"]["d"].asString() == "x\"y\xE3\x81\x82\xF0\x9F\x98\x80");
    CHECK_NEAR(r.value["e"].asNumber(), -150.0, 1e-9);
    std::string s = json::serialize(r.value);
    auto r2 = json::parse(s);
    CHECK(r2.ok);
    CHECK(r2.value == r.value);
    std::string compact = json::serialize(r.value, -1);
    CHECK(compact.find('\n') == std::string::npos);
}

TEST(json_errors) {
    CHECK(!json::parse("{").ok);
    CHECK(!json::parse("[1,]").ok);
    CHECK(!json::parse("{\"a\" 1}").ok);
    CHECK(!json::parse("tru").ok);
    CHECK(!json::parse("\"\\ud800\"").ok);
    CHECK(!json::parse("1 2").ok);
    CHECK(json::parse("\xEF\xBB\xBF{}").ok);  // BOM tolerated
}

TEST(json_numbers) {
    CHECK(json::serialize(json::Value(3.0), -1) == "3");
    CHECK(json::serialize(json::Value(0.1), -1) == "0.1");
    CHECK(json::parse("0.25").value.asNumber() == 0.25);
}

// ------------------------------------------------------------------ geometry

TEST(geometry_confine_windows_like) {
    // A: 1920x1080 at origin, B: taller monitor to the right.
    std::vector<RectI> mons = {{0, 0, 1920, 1080}, {1920, 0, 3840, 1440}};
    // Entering B through the shared edge is fine.
    PointD p = confinePoint({1900, 1000}, {1950, 1200}, mons);
    CHECK_NEAR(p.x, 1950, 1e-9);
    CHECK_NEAR(p.y, 1200, 1e-9);
    // Moving left from the lower part of B into the gap below A slides along B's edge.
    p = confinePoint({1950, 1300}, {1900, 1300}, mons);
    CHECK_NEAR(p.x, 1920, 1e-9);
    CHECK_NEAR(p.y, 1300, 1e-9);
    // Leaving the desktop clamps to the last pixel.
    p = confinePoint({100, 100}, {-50, 2000}, mons);
    CHECK_NEAR(p.x, 0, 1e-9);
    CHECK_NEAR(p.y, 1079, 1e-9);
    // Pointer restricted to B only.
    std::vector<RectI> onlyB = {mons[1]};
    p = confinePoint({2000, 100}, {1000, 100}, onlyB);
    CHECK_NEAR(p.x, 1920, 1e-9);
    // From outside every rect: nearest rect to the target.
    p = confinePoint({500, 500}, {600, 600}, onlyB);
    CHECK_NEAR(p.x, 1920, 1e-9);
    CHECK_NEAR(p.y, 600, 1e-9);
    // No restriction.
    p = confinePoint({0, 0}, {-5000, -5000}, {});
    CHECK_NEAR(p.x, -5000, 1e-9);
}

TEST(geometry_absolute) {
    RectI vs{-1920, 0, 1920, 1080};
    for (int px : {-1920, -1, 0, 1, 1000, 1919}) {
        int n = toNormalizedAbsolute(px, vs.left, vs.width());
        // Windows maps back with floor(n * extent / 65536).
        long long back = vs.left + (static_cast<long long>(n) * vs.width()) / 65536;
        CHECK(back == px);
    }
    PointD p = mapAbsolute(0, 0, vs);
    CHECK_NEAR(p.x, -1920, 1e-9);
    p = mapAbsolute(65535, 65535, vs);
    CHECK(p.x <= 1919.0 && p.x > 1918.0);
    CHECK(p.y <= 1079.0);
    RectI u = unionRect({{0, 0, 10, 10}, {-5, 3, 2, 20}});
    CHECK(u == (RectI{-5, 0, 10, 20}));
}

// ------------------------------------------------------------------ device ids

TEST(device_keys) {
    std::string path =
        "\\\\?\\HID#VID_046D&PID_C077&MI_01&Col02#7&2f8a9b1&0&0000#{378de44c-56ef-11d1-bc8c-00a0c91405dd}";
    std::string key = makeDeviceKey(path);
    CHECK(key == "hid#vid_046d&pid_c077&mi_01&col02#7&2f8a9b1&0&0000");
    DeviceIdentity id = parseDeviceIdentity(path);
    CHECK(id.vid == 0x046D);
    CHECK(id.pid == 0xC077);
    CHECK(id.subFunction == "mi_01&col02");
    CHECK(formatVidPid(id) == "VID_046D PID_C077");

    DeviceIdentity bt = parseDeviceIdentity(
        "\\\\?\\HID#{00001124-0000-1000-8000-00805f9b34fb}_VID&0002046d_PID&b023&Col01#8&1234&0&0000#{378de44c-56ef-11d1-bc8c-00a0c91405dd}");
    CHECK(bt.vid == 0x046D);
    CHECK(bt.pid == 0xB023);
    CHECK(bt.subFunction == "col01");

    DeviceIdentity none = parseDeviceIdentity("\\\\?\\ACPI#PNP0F13#4&22f5829e&0#{378de44c-56ef-11d1-bc8c-00a0c91405dd}");
    CHECK(!none.hasVidPid());
}

TEST(device_matching) {
    std::vector<std::string> stored = {
        "hid#vid_046d&pid_c077#7&aaa&0&0000",
        "hid#vid_046d&pid_c077#7&bbb&0&0000",
        "hid#vid_1234&pid_0001#7&ccc&0&0000",
        "hid#vid_046d&pid_c077#7&bbb&0&0000@0",
    };
    // Exact.
    auto m = matchStoredKey(parseDeviceIdentity("hid#vid_046d&pid_c077#7&bbb&0&0000"), stored, {});
    CHECK(m && *m == "hid#vid_046d&pid_c077#7&bbb&0&0000");
    // Moved to another port: first unused VID/PID match.
    m = matchStoredKey(parseDeviceIdentity("hid#vid_046d&pid_c077#7&zzz&0&0000"), stored,
                       {"hid#vid_046d&pid_c077#7&aaa&0&0000"});
    CHECK(m && *m == "hid#vid_046d&pid_c077#7&bbb&0&0000");
    // All candidates in use.
    m = matchStoredKey(parseDeviceIdentity("hid#vid_046d&pid_c077#7&zzz&0&0000"), stored,
                       {"hid#vid_046d&pid_c077#7&aaa&0&0000", "hid#vid_046d&pid_c077#7&bbb&0&0000"});
    CHECK(!m);
    // Unknown device.
    m = matchStoredKey(parseDeviceIdentity("hid#vid_9999&pid_0001#1"), stored, {});
    CHECK(!m);
}

TEST(slot_keys) {
    std::string k = makeSlotKey("hid#vid_1&pid_2#x", 3);
    std::string dev;
    int slot = -1;
    CHECK(splitSlotKey(k, dev, slot));
    CHECK(dev == "hid#vid_1&pid_2#x");
    CHECK(slot == 3);
    CHECK(!splitSlotKey("hid#vid_1&pid_2#x", dev, slot));
    CHECK(!splitSlotKey("a@b", dev, slot));
}

TEST(physical_groups) {
    // USB composite pen display: collections of two interfaces share the container.
    std::vector<std::string> pen = {"HID\\VID_28BD&PID_094A&MI_01&COL02\\8&1&0&0001",
                                    "USB\\VID_28BD&PID_094A&MI_01\\7&2&0&0001", "USB\\VID_28BD&PID_094A\\SN1",
                                    "USB\\ROOT_HUB30\\4&3&0&0"};
    std::vector<std::string> mouse = {"HID\\VID_28BD&PID_094A&MI_00\\8&4&0&0000",
                                      "USB\\VID_28BD&PID_094A&MI_00\\7&2&0&0000", "USB\\VID_28BD&PID_094A\\SN1"};
    PhysicalGroup a = physicalGroup("{5A0B3C1D-0000-1111-2222-333344445555}", pen);
    PhysicalGroup b = physicalGroup("5a0b3c1d-0000-1111-2222-333344445555", mouse);
    CHECK(!a.key.empty() && a.key == b.key);
    CHECK(a.node == 2 && b.node == 2);
    // USB: the device node groups them, whatever the container.
    PhysicalGroup c = physicalGroup("{00000000-0000-0000-FFFF-FFFFFFFFFFFF}", pen);
    PhysicalGroup d = physicalGroup("", mouse);
    CHECK(c.key == d.key && c.key == a.key);
    CHECK(c.key == "usb#usb\\vid_28bd&pid_094a\\sn1");
    // Two mice behind one hub (that Windows put in one container) stay two devices.
    PhysicalGroup m1 = physicalGroup("{11111111-2222-3333-4444-555555555555}",
                                     {"HID\\VID_046D&PID_C077\\8&1", "USB\\VID_046D&PID_C077\\7&1&0&1",
                                      "USB\\VID_05E3&PID_0610\\6&1"});
    PhysicalGroup m2 = physicalGroup("{11111111-2222-3333-4444-555555555555}",
                                     {"HID\\VID_046D&PID_C077\\8&2", "USB\\VID_046D&PID_C077\\7&1&0&2",
                                      "USB\\VID_05E3&PID_0610\\6&1"});
    CHECK(m1.key != m2.key);
    // A gaming mouse's macro interface (keyboard / second mouse collection) is the mouse.
    PhysicalGroup g0 = physicalGroup("", {"HID\\VID_1532&PID_0084&MI_00\\8&1", "USB\\VID_1532&PID_0084&MI_00\\7&1",
                                          "USB\\VID_1532&PID_0084\\SN9"});
    PhysicalGroup g1 = physicalGroup("", {"HID\\VID_1532&PID_0084&MI_01&COL02\\8&2",
                                          "USB\\VID_1532&PID_0084&MI_01\\7&2", "USB\\VID_1532&PID_0084\\SN9"});
    CHECK(g0.key == g1.key && !g0.software);
    // A vendor's virtual mouse is marked as software.
    CHECK(physicalGroup("", {"HID\\VID_1532&PID_0F1F\\2&1", "ROOT\\RZVIRTUAL\\0000"}).software);
    // Internal devices (local machine container) stay apart.
    PhysicalGroup tp = physicalGroup("{00000000-0000-0000-ffff-ffffffffffff}",
                                     {"HID\\VEN_ELAN&DEV_0001&COL01\\5&1", "ACPI\\ELAN0001\\4&1"});
    PhysicalGroup ts = physicalGroup("{00000000-0000-0000-ffff-ffffffffffff}",
                                     {"HID\\VEN_WACF&DEV_2200&COL01\\5&2", "ACPI\\WACF2200\\4&2"});
    CHECK(tp.key != ts.key);
    // Bluetooth LE: services belong to the device node.
    PhysicalGroup le = physicalGroup("", {"HID\\{00001812-0000}_DEV_VID&02046D_PID&B023&COL01\\9&1",
                                          "BTHLEDEVICE\\{00001812-0000}_DEV_VID&02046D\\8&1", "BTHLE\\DEV_AABBCC\\7&1"});
    CHECK(le.key == "node#bthle\\dev_aabbcc\\7&1");
    CHECK(physicalGroup("", {}).key.empty());
}

// ------------------------------------------------------------------ settings

TEST(settings_roundtrip) {
    AppConfig c;
    c.global.interaction = InteractionMode::MouseOnly;
    c.global.hoverStickyMs = 250;
    c.global.hideForAppCursor = false;
    PointerSettings p = makeDefaultPointer(1, DeviceKind::Mouse, "Test Mouse");
    p.tags = {"左手", "player2"};
    p.movement.mode = MovementMode::Custom;
    p.movement.sensitivity = 1.75;
    p.display.monitors = {"\\\\?\\DISPLAY#DEL1234#1"};
    p.appearance.shape = CursorShape::Dot;
    p.appearance.images[static_cast<int>(CursorRole::Text)] = {"C:\\cursors\\beam.png", 4, 9};
    p.appearance.images[static_cast<int>(CursorRole::Drag)] = {"C:\\cursors\\drag.cur", 0, 0};
    p.highlight.always = true;
    p.windows.swapButtons = true;
    p.windows.wheelScrollLines = -1;
    c.pointers["hid#vid_046d&pid_c077#1"] = p;

    std::string text = json::serialize(toJson(c));
    auto r = json::parse(text);
    CHECK(r.ok);
    AppConfig d = configFromJson(r.value);
    CHECK(d.global.interaction == InteractionMode::MouseOnly);
    CHECK(d.global.hoverStickyMs == 250);
    CHECK(!d.global.hideForAppCursor);
    CHECK(d.pointers.size() == 1);
    const PointerSettings& q = d.pointers.begin()->second;
    CHECK(q.name == p.name);
    CHECK(q.tags == p.tags);
    CHECK(q.movement.mode == MovementMode::Custom);
    CHECK_NEAR(q.movement.sensitivity, 1.75, 1e-12);
    CHECK(q.display.monitors == p.display.monitors);
    CHECK(q.appearance.shape == CursorShape::Dot);
    for (int i = 0; i < kCursorRoleCount; ++i) CHECK(q.appearance.images[i] == p.appearance.images[i]);
    CHECK(q.appearance.images[static_cast<int>(CursorRole::Text)].hotspotY == 9);
    CHECK(q.appearance.images[static_cast<int>(CursorRole::Normal)].empty());
    CHECK(q.appearance.fill == p.appearance.fill);
    CHECK(q.highlight.always);
    CHECK(q.windows.swapButtons && *q.windows.swapButtons);
    CHECK(q.windows.wheelScrollLines && *q.windows.wheelScrollLines == -1);
    CHECK(!q.windows.doubleClickTime);
    // Same output again (stable serialization).
    CHECK(json::serialize(toJson(d)) == text);
}

TEST(settings_defaults_like_windows) {
    // Only the color differs from Windows: Windows pointer shapes, no name, no ripple.
    PointerSettings p = makeDefaultPointer(0, DeviceKind::Mouse, "m");
    CHECK(p.appearance.shape == CursorShape::Windows);
    CHECK(!p.appearance.showLabel);
    CHECK(!p.highlight.onClick);
    CHECK(!p.highlight.always);
    CHECK(!p.highlight.onMoveAfterIdle);
    CHECK(p.movement.mode == MovementMode::Windows);
    CHECK(!p.windows.trails && !p.windows.pointerSpeed && !p.windows.swapButtons);
    AppConfig c;
    CHECK(!c.global.alwaysShowNames);
    CHECK(c.global.hideForAppCursor);  // never two cursors (the game's and ours) by default
    CHECK(c.global.updateAutoCheck);   // a new version on the GitHub branch is announced
    CHECK(c.global.updateUrl.empty());  // = the GitHub branch the program came from
    CHECK(c.version == kConfigVersion);
    for (int i = 0; i < kCursorRoleCount; ++i) {
        CursorRole back;
        CHECK(cursorRoleFromString(toString(static_cast<CursorRole>(i)), back));
        CHECK(static_cast<int>(back) == i);
    }
    CHECK(std::string(registryName(CursorRole::Text)) == "IBeam");
    CHECK(std::string(registryName(CursorRole::Drag)).empty());
}

TEST(settings_migrate_v1) {
    auto r = json::parse(R"({"version":1,"pointers":{
        "a":{"appearance":{"shape":"arrow","showLabel":true},"highlight":{"onClick":true}},
        "b":{"appearance":{"shape":"image","imagePath":"C:\\x.png","imageHotspotX":3,"imageHotspotY":5}},
        "c":{"appearance":{"shape":"circle"}}}})");
    CHECK(r.ok);
    AppConfig c = configFromJson(r.value);
    CHECK(c.version == kConfigVersion);
    CHECK(c.pointers["a"].appearance.shape == CursorShape::Windows);
    CHECK(!c.pointers["a"].appearance.showLabel);
    CHECK(!c.pointers["a"].highlight.onClick);
    const CursorImage& img = c.pointers["b"].appearance.images[static_cast<int>(CursorRole::Normal)];
    CHECK(c.pointers["b"].appearance.shape == CursorShape::Windows);
    CHECK(img.path == "C:\\x.png" && img.hotspotX == 3 && img.hotspotY == 5);
    CHECK(c.pointers["c"].appearance.shape == CursorShape::Circle);
    // A current file keeps explicit choices.
    auto r2 = json::parse(R"({"version":2,"pointers":{"a":{"appearance":{"shape":"arrow","showLabel":true},
        "highlight":{"onClick":true}}}})");
    AppConfig c2 = configFromJson(r2.value);
    CHECK(c2.pointers["a"].appearance.shape == CursorShape::Arrow);
    CHECK(c2.pointers["a"].appearance.showLabel);
    CHECK(c2.pointers["a"].highlight.onClick);
}

TEST(settings_tolerant) {
    auto r = json::parse(R"({"pointers":{"k":{"movement":{"mode":"bogus","sensitivity":1e9}}, "":{}}})");
    CHECK(r.ok);
    AppConfig c = configFromJson(r.value);
    CHECK(c.pointers.size() == 1);
    CHECK(c.pointers["k"].movement.mode == MovementMode::Windows);
    CHECK(c.pointers["k"].movement.sensitivity <= 50.0);
    CHECK(c.global.enabled);
    CHECK(c.global.hideForAppCursor);
    // 0.4.0/0.4.1 settings (updateCheckAtStartup written as false): automatic checks
    // of the GitHub branch are on.
    auto old = json::parse(R"({"global":{"updateUrl":"","updateCheckAtStartup":false}})");
    CHECK(old.ok);
    CHECK(configFromJson(old.value).global.updateAutoCheck);
}

TEST(settings_resolve) {
    MouseValues sys;
    sys.swapButtons = false;
    sys.pointerSpeed = 10;
    WindowsMouseOverrides o;
    o.swapButtons = true;
    o.pointerSpeed = 99;
    MouseValues r = resolve(o, sys);
    CHECK(r.swapButtons);
    CHECK(r.pointerSpeed == 20);
    CHECK(r.doubleClickTime == sys.doubleClickTime);
}

TEST(tags_and_colors) {
    auto t = splitTags(" a, b ,,a; c\xE3\x80\x81" "d");
    CHECK((t == std::vector<std::string>{"a", "b", "c", "d"}));
    CHECK(joinTags(t) == "a, b, c, d");
    Color c;
    CHECK(colorFromHex("#ff8000", c) && c.r == 255 && c.g == 128 && c.b == 0 && c.a == 255);
    CHECK(colorFromHex("#0F08", c) == false);
    CHECK(colorFromHex("#abc", c) && c.r == 0xAA);
    CHECK(colorToHex(Color{1, 2, 3, 4}) == "#01020304");
}

TEST(hotkeys) {
    Hotkey h = parseHotkey("Ctrl+Alt+Shift+F12");
    CHECK(h.ctrl && h.alt && h.shift && !h.win);
    CHECK(h.vk == 0x7B);
    CHECK(formatHotkey(h) == "Ctrl+Alt+Shift+F12");
    h = parseHotkey("win + m");
    CHECK(h.win && h.vk == 'M');
    CHECK(!parseHotkey("Ctrl+").valid());
    CHECK(parseHotkey("Ctrl+Pause").vk == 0x13);
}

// ------------------------------------------------------------------ acceleration

TEST(accel_modes) {
    MotionParams p;
    p.movement.mode = MovementMode::Hardware;
    PointD d = computeMotion(7, -3, p);
    CHECK_NEAR(d.x, 7, 1e-12);
    CHECK_NEAR(d.y, -3, 1e-12);

    p.movement.mode = MovementMode::Windows;
    p.enhancePrecision = false;
    p.pointerSpeed = 10;
    d = computeMotion(10, 0, p);
    CHECK_NEAR(d.x, 10, 1e-12);
    p.pointerSpeed = 20;
    d = computeMotion(10, 0, p);
    CHECK_NEAR(d.x, 35, 1e-9);

    // EPP: slow movements are slowed down, fast ones accelerated.
    p.enhancePrecision = true;
    p.pointerSpeed = 10;
    double slow = computeMotion(1, 0, p).x / 1.0;
    double fast = computeMotion(30, 0, p).x / 30.0;
    CHECK(slow < 1.0);
    CHECK(fast > slow);
    // Gain grows with the slider.
    p.pointerSpeed = 20;
    CHECK(computeMotion(30, 0, p).x / 30.0 > fast);

    // The Windows 8+ formula: gain = (Y/X) * dpi / (3.5 * 120) * slider / 10.
    // MarkC's linear curve for 100 % scaling (X 12.8 -> Y 56) moves exactly 1:1.
    MotionParams mk;
    mk.movement.mode = MovementMode::Windows;
    mk.enhancePrecision = true;
    mk.pointerSpeed = 10;
    mk.curve.pts = {{{0, 0}, {12.8, 56}, {25.6, 112}, {38.4, 168}, {51.2, 224}}};
    CHECK_NEAR(computeMotion(1, 0, mk).x, 1.0, 1e-9);
    CHECK_NEAR(computeMotion(57, -20, mk).y, -20.0, 1e-9);
    mk.screenDpi = 144;  // 150 % scaling: Windows moves 1.5 times as many pixels
    CHECK_NEAR(computeMotion(10, 0, mk).x, 15.0, 1e-9);
    // Default curve, magnitude 7 (X = 2): between (1.25, 4.140625) and (3.86, 18.984375).
    WindowsCurve wc = WindowsCurve::defaults();
    double y2 = 4.140625 + (2.0 - 1.25) * (18.984375 - 4.140625) / (0x3DC29 / 65536.0 - 1.25);
    CHECK_NEAR(windowsEppGain(7, 10, wc), y2 / 2.0 * 96.0 / 420.0, 1e-9);
    CHECK_NEAR(windowsEppGain(7, 20, wc), 2.0 * windowsEppGain(7, 10, wc), 1e-12);
    CHECK_NEAR(windowsMagnitude(3, -4), 4 + 1.5, 1e-12);

    p.movement.mode = MovementMode::Custom;
    p.movement.sensitivity = 2.0;
    p.movement.acceleration = 0.0;
    p.movement.invertY = true;
    d = computeMotion(3, 4, p);
    CHECK_NEAR(d.x, 6, 1e-12);
    CHECK_NEAR(d.y, -8, 1e-12);
    p.movement.acceleration = 1.0;
    p.movement.accelCap = 3.0;
    d = computeMotion(100, 0, p);
    CHECK_NEAR(d.x, 100 * 3.0 * 2.0, 1e-9);
}

TEST(settings_platform) {
    // Written files say where they come from; older ones are told by their device keys.
    AppConfig c;
    c.pointers["usb:046d:c52b"] = PointerSettings{};
    json::Value w = toJson(c);
    CHECK(w["platform"].asString() == "windows");
    CHECK(settingsPlatform(w) == "windows");
    CHECK(!configFromJson(w).global.crossOsImport);  // beta: off by default
    json::ParseResult linux = json::parse(R"({"version":3,"platform":"linux","global":{},"pointers":{}})");
    CHECK(linux.ok && settingsPlatform(linux.value) == "linux");
    json::ParseResult old = json::parse(R"({"version":3,"global":{},"pointers":{"linux:Logitech USB Receiver":{}}})");
    CHECK(old.ok && settingsPlatform(old.value) == "linux");
    json::ParseResult none = json::parse(R"({"version":3,"global":{}})");
    CHECK(none.ok && settingsPlatform(none.value).empty());
}

TEST(hit_test_roles) {
    // DefWindowProc's WM_SETCURSOR: borders resize, other non-client parts show the arrow.
    CursorRole r = CursorRole::Text;
    CHECK(hitTestRole(10, r) && r == CursorRole::SizeWE);    // HTLEFT
    CHECK(hitTestRole(15, r) && r == CursorRole::SizeNS);    // HTBOTTOM
    CHECK(hitTestRole(17, r) && r == CursorRole::SizeNWSE);  // HTBOTTOMRIGHT
    CHECK(hitTestRole(16, r) && r == CursorRole::SizeNESW);  // HTBOTTOMLEFT
    CHECK(hitTestRole(2, r) && r == CursorRole::Normal);     // HTCAPTION
    CHECK(hitTestRole(-2, r) && r == CursorRole::Normal);    // HTERROR
    CHECK(!hitTestRole(1, r));                                // HTCLIENT: the class / application
    CHECK(!hitTestRole(-1, r));                               // HTTRANSPARENT
}

TEST(accel_curve_registry) {
    // Encode the defaults the way the registry stores them and parse back.
    WindowsCurve def = WindowsCurve::defaults();
    std::vector<unsigned char> xs(40, 0), ys(40, 0);
    for (size_t i = 0; i < 5; ++i) {
        auto put = [&](std::vector<unsigned char>& b, double v) {
            uint64_t f = static_cast<uint64_t>(std::llround(v * 65536.0));
            for (int k = 0; k < 8; ++k) b[i * 8 + static_cast<size_t>(k)] = static_cast<unsigned char>(f >> (8 * k));
        };
        put(xs, def.pts[i].x);
        put(ys, def.pts[i].y);
    }
    WindowsCurve c = WindowsCurve::fromRegistry(xs, ys);
    for (size_t i = 0; i < 5; ++i) {
        CHECK_NEAR(c.pts[i].x, def.pts[i].x, 1e-6);
        CHECK_NEAR(c.pts[i].y, def.pts[i].y, 1e-6);
    }
    // The Windows defaults, byte for byte (HKCU\Control Panel\Mouse).
    const unsigned char winX[40] = {0, 0, 0, 0, 0, 0, 0, 0, 0x15, 0x6e, 0, 0, 0, 0, 0, 0, 0, 0x40, 0x01, 0, 0, 0, 0, 0,
                                    0x29, 0xdc, 0x03, 0, 0, 0, 0, 0, 0, 0, 0x28, 0, 0, 0, 0, 0};
    const unsigned char winY[40] = {0, 0, 0, 0, 0, 0, 0, 0, 0xfd, 0x11, 0x01, 0, 0, 0, 0, 0, 0, 0x24, 0x04, 0, 0, 0, 0, 0,
                                    0, 0xfc, 0x12, 0, 0, 0, 0, 0, 0, 0xc0, 0xbb, 0x01, 0, 0, 0, 0};
    WindowsCurve reg = WindowsCurve::fromRegistry(std::vector<unsigned char>(winX, winX + 40),
                                                  std::vector<unsigned char>(winY, winY + 40));
    for (size_t i = 0; i < 5; ++i) {
        CHECK_NEAR(reg.pts[i].x, def.pts[i].x, 1e-12);
        CHECK_NEAR(reg.pts[i].y, def.pts[i].y, 1e-12);
    }
    // Malformed => defaults.
    WindowsCurve bad = WindowsCurve::fromRegistry({1, 2, 3}, ys);
    CHECK_NEAR(bad.pts[4].x, def.pts[4].x, 1e-9);
    CHECK_NEAR(def.evaluate(0.0), 0.0, 1e-12);
    CHECK(def.evaluate(100.0) > def.pts[4].y);  // extrapolates
}

TEST(window_target_roundtrip) {
    mm::PointerSettings p = mm::makeDefaultPointer(0, mm::DeviceKind::Mouse, "x");
    CHECK(p.target.mode == mm::WindowTargetMode::Standard);
    CHECK(p.target.hiddenCursor == mm::HiddenCursorRule::OtherWindow);
    p.target.mode = mm::WindowTargetMode::Fixed;
    p.target.process = "msedge.exe";
    p.target.titleContains = "YouTube";
    p.target.tabContains = "動画";
    p.target.confine = false;
    p.target.hiddenCursor = mm::HiddenCursorRule::Never;
    mm::PointerSettings q = mm::pointerFromJson(mm::toJson(p));
    CHECK(q.target.mode == mm::WindowTargetMode::Fixed);
    CHECK(q.target.process == "msedge.exe");
    CHECK(q.target.titleContains == "YouTube");
    CHECK(q.target.tabContains == "動画");
    CHECK(!q.target.confine);
    CHECK(q.target.hiddenCursor == mm::HiddenCursorRule::Never);
    // Missing section => defaults.
    mm::PointerSettings d = mm::pointerFromJson(mm::json::Value::object());
    CHECK(d.target.mode == mm::WindowTargetMode::Standard);
    CHECK(d.target.confine);
}

TEST(window_rules_matching) {
    CHECK(mm::containsNoCase("YouTube - Microsoft Edge", "youtube"));
    CHECK(mm::containsNoCase("資料.xlsx - Excel", "資料"));
    CHECK(!mm::containsNoCase("Excel", "Word"));
    CHECK(mm::containsNoCase("anything", ""));
    CHECK(mm::equalsNoCase("MSEdge.EXE", "msedge.exe"));

    mm::WindowTargetSettings r;
    CHECK(!mm::windowMatchesRule(r, "msedge.exe", "x"));  // nothing chosen
    r.process = "msedge.exe";
    CHECK(mm::windowMatchesRule(r, "MSEDGE.EXE", "whatever"));
    CHECK(!mm::windowMatchesRule(r, "chrome.exe", "whatever"));
    r.titleContains = "会議";
    CHECK(mm::windowMatchesRule(r, "msedge.exe", "週次会議 - Microsoft Edge"));
    CHECK(!mm::windowMatchesRule(r, "msedge.exe", "YouTube - Microsoft Edge"));
    r.process.clear();
    CHECK(mm::windowMatchesRule(r, "teams.exe", "会議"));

    CHECK(mm::titleShowsTab("YouTube - Personal - Microsoft Edge", "YouTube"));
    CHECK(!mm::titleShowsTab("Gmail - Microsoft Edge", "YouTube"));
    CHECK(mm::titleShowsTab("x", ""));
}

TEST(window_rules_hidden_cursor) {
    using mm::HiddenCursorRule;
    mm::HiddenCursorFacts f;
    // Uses the game itself => hidden.
    f.usingWindowVisible = true;
    f.usingWindowHides = true;
    f.underPointerHides = true;
    CHECK(!mm::visibleWhileCursorHidden(HiddenCursorRule::OtherWindow, f));
    CHECK(mm::visibleWhileCursorHidden(HiddenCursorRule::Always, f));
    CHECK(!mm::visibleWhileCursorHidden(HiddenCursorRule::Never, f));
    // Uses another visible window, even while hovering the game => shown.
    f.usingWindowHides = false;
    CHECK(mm::visibleWhileCursorHidden(HiddenCursorRule::OtherWindow, f));
    CHECK(!mm::visibleWhileCursorHidden(HiddenCursorRule::Never, f));
    // Its window is gone / covered by the game: follows the window under it.
    f.usingWindowVisible = false;
    CHECK(!mm::visibleWhileCursorHidden(HiddenCursorRule::OtherWindow, f));
    f.underPointerHides = false;
    CHECK(mm::visibleWhileCursorHidden(HiddenCursorRule::OtherWindow, f));
    CHECK(mm::visibleWhileCursorHidden(HiddenCursorRule::Never, f));
}


// ------------------------------------------------------------------ 0.4 settings

TEST(settings_roundtrip_v3) {
    AppConfig c;
    c.global.disabledFeatures = {"gestures", "annotation"};
    c.global.language = "en";
    c.global.gatherHotkey = "Ctrl+Alt+G";
    c.global.spotlightRadius = 222;
    c.global.penDimsMice = true;
    c.global.gamepadEnabled = true;
    c.global.gamepadSpeed = 2.5;
    c.global.updateUrl = "https://example.com/mm.json";
    c.global.updateLastCheck = 1764000000;
    c.global.updateToken = "01000000d08c9ddf";
    c.global.updateAutoCheck = false;
    c.global.updateLatestVersion = "0.4.3";
    c.global.backupKeep = 3;
    PointerSettings p = makeDefaultPointer(0, DeviceKind::Mouse, "M");
    p.movement.mode = MovementMode::Curve;
    p.movement.curveX = {{0, 1}, {10, 2}, {40, 4}};
    p.movement.curveSeparateY = true;
    p.display.edges.mode = EdgeMode::Wrap;
    p.display.edges.stickyDistance = 77;
    p.appearance.hideInCapture = true;
    p.buttons.map[1] = {ButtonAction::Gesture, ""};
    p.buttons.map[2] = {ButtonAction::Autoscroll, ""};
    p.buttons.map[3] = {ButtonAction::Keys, "Ctrl+C"};
    p.buttons.invertWheel = true;
    p.gestures.bindings = {{"L", "Alt+Left"}, {"DR", "!close"}};
    p.assist.viewOnly = true;
    p.assist.priority = true;
    p.assist.autoHideMs = 5000;
    p.assist.dwellClick = true;
    p.assist.sound = ClickSound::Pop;
    p.assist.pairedKeyboard = "hid#vid_1234&pid_5678#0";
    p.pen.pressureSize = true;
    p.pen.pressureMax = 2.5;
    c.pointers["dev"] = p;
    c.profiles.push_back({"授業", captureProfile(c)});
    c.appRules.push_back({"POWERPNT.EXE", "", "授業"});
    c.global.activeProfile = "授業";

    std::string text = json::serialize(toJson(c));
    auto r = json::parse(text);
    CHECK(r.ok);
    AppConfig d = configFromJson(r.value);
    CHECK(d.global.disabledFeatures == c.global.disabledFeatures);
    CHECK(d.global.language == "en");
    CHECK(d.global.gatherHotkey == "Ctrl+Alt+G");
    CHECK(d.global.spotlightRadius == 222);
    CHECK(d.global.penDimsMice);
    CHECK(d.global.gamepadEnabled);
    CHECK_NEAR(d.global.gamepadSpeed, 2.5, 1e-12);
    CHECK(d.global.updateUrl == c.global.updateUrl);
    CHECK(d.global.updateLastCheck == 1764000000);
    CHECK(d.global.updateToken == "01000000d08c9ddf");
    CHECK(!d.global.updateAutoCheck);
    CHECK(d.global.updateLatestVersion == "0.4.3");
    CHECK(d.global.backupKeep == 3);
    CHECK(d.global.activeProfile == "授業");
    const PointerSettings& q = d.pointers["dev"];
    CHECK(q.movement.mode == MovementMode::Curve);
    CHECK(q.movement.curveX == p.movement.curveX);
    CHECK(q.movement.curveSeparateY);
    CHECK(q.display.edges.mode == EdgeMode::Wrap);
    CHECK(q.display.edges.stickyDistance == 77);
    CHECK(q.appearance.hideInCapture);
    for (int i = 0; i < kMouseButtonCount; ++i) CHECK(q.buttons.map[i] == p.buttons.map[i]);
    CHECK(q.buttons.invertWheel && !q.buttons.invertHWheel);
    CHECK(q.gestures.bindings == p.gestures.bindings);
    CHECK(q.gestures.actionFor("DR") == "!close");
    CHECK(q.gestures.actionFor("U").empty());
    CHECK(q.assist.viewOnly && q.assist.priority && q.assist.dwellClick);
    CHECK(q.assist.autoHideMs == 5000);
    CHECK(q.assist.sound == ClickSound::Pop);
    CHECK(q.assist.pairedKeyboard == p.assist.pairedKeyboard);
    CHECK(q.pen.pressureSize);
    CHECK_NEAR(q.pen.pressureMax, 2.5, 1e-12);
    CHECK(d.profiles.size() == 1 && d.profiles[0].name == "授業");
    CHECK(d.appRules.size() == 1 && d.appRules[0] == c.appRules[0]);
    CHECK(json::serialize(toJson(d)) == text);
}

TEST(settings_v2_upgrade) {
    auto r = json::parse(R"({"version":2,"global":{"enabled":true,"activeProfile":"gone"},
        "pointers":{"a":{"name":"x","movement":{"mode":"custom"},"buttons":{"map":[{"action":"keys"}]}}}})");
    CHECK(r.ok);
    AppConfig c = configFromJson(r.value);
    CHECK(c.version == kConfigVersion);
    CHECK(c.global.activeProfile.empty());  // no such profile
    CHECK(c.global.gatherHotkey == "Ctrl+Alt+Shift+G");
    const PointerSettings& p = c.pointers["a"];
    CHECK(p.movement.mode == MovementMode::Custom);
    CHECK(p.movement.curveX == defaultSpeedCurve());
    CHECK(p.buttons.map[0].action == ButtonAction::Default);  // keys without a key
    CHECK(p.gestures.bindings == defaultGestureBindings());
    CHECK(p.display.edges.mode == EdgeMode::Normal);
    CHECK(!p.assist.viewOnly);
}

TEST(speed_curve) {
    std::vector<SpeedPoint> pts = normalizeSpeedCurve({{20, 3}, {0, 1}, {10, 2}, {10.001, 2.5}, {-1, 2}});
    CHECK(pts.size() == 3);
    CHECK(pts[0].in == 0 && pts[1].in > 9.9 && pts[2].in == 20);
    CHECK_NEAR(evaluateSpeedCurve(pts, 0), 1.0, 1e-9);
    CHECK_NEAR(evaluateSpeedCurve(pts, 5), 1.0 + 0.5 * (pts[1].out - 1.0), 1e-3);
    CHECK_NEAR(evaluateSpeedCurve(pts, 100), 3.0, 1e-9);
    CHECK(normalizeSpeedCurve({{1, 1}}) == defaultSpeedCurve());

    MotionParams mp;
    mp.movement.mode = MovementMode::Curve;
    mp.movement.curveX = {{0, 1}, {10, 3}};
    mp.movement.curveY = {{0, 2}, {10, 2}};
    PointD d = computeMotion(3, 4, mp);  // speed 5 -> gain 2 on both axes
    CHECK_NEAR(d.x, 6.0, 1e-9);
    CHECK_NEAR(d.y, 8.0, 1e-9);
    mp.movement.curveSeparateY = true;
    d = computeMotion(3, 4, mp);
    CHECK_NEAR(d.x, 6.0, 1e-9);
    CHECK_NEAR(d.y, 8.0, 1e-9);
    d = computeMotion(0, 20, mp);  // speed 20: X gain 3 (flat), Y gain 2
    CHECK_NEAR(d.y, 40.0, 1e-9);
}

TEST(gestures) {
    GestureTracker g;
    g.begin({100, 100});
    for (int i = 1; i <= 10; ++i) g.add({100.0, 100.0 + i * 5}, 20);  // down 50
    for (int i = 1; i <= 10; ++i) g.add({100.0 + i * 5, 150.0}, 20);  // right 50
    CHECK(g.strokes() == "DR");
    CHECK(g.traveled() > 99.0 && g.traveled() < 101.0);
    g.begin({0, 0});
    g.add({5, 3}, 20);
    CHECK(g.strokes().empty());  // too short
    g.add({-30, 2}, 20);
    CHECK(g.strokes() == "L");
    g.add({-60, 5}, 20);
    CHECK(g.strokes() == "L");  // same direction again
    g.add({-62, -40}, 20);
    CHECK(g.strokes() == "LU");
    CHECK(gestureArrows("DR") == "\xE2\x86\x93\xE2\x86\x92");
}

TEST(edges) {
    std::vector<RectI> two = {{0, 0, 1920, 1080}, {1920, 0, 3840, 1080}};
    EdgeSettings e;
    EdgeState st;
    // Normal: like confinePoint.
    PointD p = moveWithEdges({10, 10}, {-50, 10}, two, e, 1.0, st, 0);
    CHECK(p.x == 0 && p.y == 10);
    // Wrap: left edge -> right side of the layout.
    e.mode = EdgeMode::Wrap;
    p = moveWithEdges({5, 500}, {-20, 500}, two, e, 1.0, st, 0);
    CHECK_NEAR(p.x, 3820, 1e-9);
    CHECK_NEAR(p.y, 500, 1e-9);
    p = moveWithEdges({100, 1070}, {100, 1100}, two, e, 1.0, st, 0);
    CHECK_NEAR(p.y, 20, 1e-9);
    // Sticky: crossing needs 40 px of push.
    e.mode = EdgeMode::Sticky;
    e.stickyDistance = 40;
    st = {};
    p = moveWithEdges({1915, 300}, {1935, 300}, two, e, 1.0, st, 1000);
    CHECK(p.x == 1919);
    p = moveWithEdges({1919, 300}, {1930, 300}, two, e, 1.0, st, 1100);
    CHECK(p.x == 1919);
    p = moveWithEdges({1919, 300}, {1940, 300}, two, e, 1.0, st, 1200);
    CHECK(p.x == 1940);  // 16 + 11 + 21 >= 40
    // The push decays after a pause.
    st = {};
    moveWithEdges({1915, 300}, {1950, 300}, two, e, 1.0, st, 1000);
    p = moveWithEdges({1919, 300}, {1930, 300}, two, e, 1.0, st, 2000);
    CHECK(p.x == 1919);
    // Within one display nothing changes.
    p = moveWithEdges({100, 100}, {200, 120}, two, e, 1.0, st, 3000);
    CHECK(p.x == 200 && p.y == 120);
}

TEST(dwell) {
    DwellDetector d;
    CHECK(!d.update({0, 0}, 0, 1000, 8));
    CHECK(!d.update({0, 0}, 5000, 1000, 8));  // never moved: no click
    CHECK(!d.update({50, 0}, 5100, 1000, 8)); // moved: armed
    CHECK(!d.update({53, 2}, 5600, 1000, 8)); // wobble inside the radius
    CHECK(d.progress(5600, 1000) > 0.45 && d.progress(5600, 1000) < 0.55);
    CHECK(d.update({52, 1}, 6150, 1000, 8));  // rested 1 s
    CHECK(!d.update({52, 1}, 9000, 1000, 8)); // only once
    CHECK(d.progress(9000, 1000) < 0);
}

TEST(zip_and_crc) {
    const char* digits = "123456789";
    CHECK(crc32(digits, 9) == 0xCBF43926u);
    ZipWriter z;
    z.add("log/multimouse.log", "hello\nworld\n");
    z.add("設定.json", "{}");
    z.add("empty.txt", "");
    std::string zip = z.finish();
    CHECK(zip.size() > 100);
    CHECK(zip.compare(0, 4, "PK\x03\x04") == 0);
    std::vector<ZipEntry> entries;
    CHECK(readStoredZip(zip, entries));
    CHECK(entries.size() == 3);
    CHECK(entries[0].name == "log/multimouse.log" && entries[0].data == "hello\nworld\n");
    CHECK(entries[1].name == "設定.json" && entries[1].data == "{}");
    CHECK(entries[2].data.empty());
    zip[50] ^= 1;  // corrupt the first entry's data (header 30 + name 18)
    CHECK(!readStoredZip(zip, entries));
}

TEST(sha256) {
    CHECK(sha256Hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(sha256Hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    std::string million(1000000, 'a');
    CHECK(sha256Hex(million) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    Sha256 h;
    h.update("ab", 2);
    h.update("c", 1);
    CHECK(h.hexDigest() == sha256Hex("abc"));
}

TEST(versions_and_manifest) {
    Version v;
    CHECK(parseVersion("0.4.0", v) && v.major == 0 && v.minor == 4 && v.patch == 0);
    CHECK(parseVersion("v1.2", v) && v.major == 1 && v.minor == 2 && v.patch == 0);
    CHECK(parseVersion("0.4.1-beta", v) && v.patch == 1);
    CHECK(!parseVersion("abc", v));
    CHECK(isNewerVersion("0.4.1", "0.4.0"));
    CHECK(isNewerVersion("0.10.0", "0.9.9"));
    CHECK(!isNewerVersion("0.4.0", "0.4.0"));
    CHECK(!isNewerVersion("0.3.9", "0.4.0"));
    CHECK(!isNewerVersion("junk", "0.4.0"));
    UpdateManifest m;
    std::string ok = R"({"version":"0.4.1","url":"https://example.com/MultiMouse-Setup.exe","sha256":")" +
                     std::string(64, 'A') + R"(","notes":"fix"})";
    CHECK(parseUpdateManifest(ok, m));
    CHECK(m.version == "0.4.1" && m.sha256 == std::string(64, 'a') && m.notes == "fix");
    CHECK(!parseUpdateManifest(R"({"version":"0.4.1","url":"http://example.com/x.exe","sha256":")" +
                                   std::string(64, 'a') + "\"}", m));
    CHECK(!parseUpdateManifest(R"({"version":"0.4.1","url":"https://example.com/x.exe","sha256":"xyz"})", m));
    CHECK(!parseUpdateManifest("not json", m));
    // The portable branch: the program and the files next to it.
    const std::string h(64, 'b');
    std::string portable = R"({"version":"0.5.1","url":"https://example.com/MultiMouse.exe","sha256":")" + h +
                           R"(","files":[{"path":"lang/en.txt","url":"https://example.com/en.txt","sha256":")" + h + R"("}]})";
    CHECK(parseUpdateManifest(portable, m));
    CHECK(m.files.size() == 1 && m.files[0].path == "lang/en.txt" && m.files[0].sha256 == h);
    for (const char* bad : {"../x.txt", "/x.txt", "a\\b.txt", "a//b", "", "lang/"}) {
        std::string j = R"({"version":"0.5.1","url":"https://example.com/MultiMouse.exe","sha256":")" + h +
                        R"(","files":[{"path":")" + std::string(bad) + R"(","url":"https://example.com/f","sha256":")" + h + R"("}]})";
        CHECK(!parseUpdateManifest(j, m));
    }
    CHECK(!parseUpdateManifest(R"({"version":"0.5.1","url":"https://example.com/MultiMouse.exe","sha256":")" + h +
                                   R"(","files":[{"path":"lang/en.txt","url":"http://example.com/f","sha256":")" + h + R"("}]})",
                               m));
}

TEST(github_branch_urls) {
    GitHubBranch b{"momohann/multiple_mouce", "claude/win64-exe"};
    CHECK(validGitHubBranch(b));
    CHECK(gitHubContentsUrl(b, "version.json") ==
          "https://api.github.com/repos/momohann/multiple_mouce/contents/version.json?ref=claude/win64-exe");
    CHECK(gitHubRawUrl(b, "MultiMouse-Setup.exe") ==
          "https://raw.githubusercontent.com/momohann/multiple_mouce/claude/win64-exe/MultiMouse-Setup.exe");
    CHECK(gitHubContentsUrl(b, "a b.json").find("contents/a%20b.json?") != std::string::npos);
    // Reading at a commit: the branch's newest commit id first, then files at that id.
    CHECK(gitHubHeadUrl(b) == "https://api.github.com/repos/momohann/multiple_mouce/commits/claude/win64-exe");
    const std::string sha = "0123456789abcdef0123456789ABCDEF01234567";
    CHECK(parseCommitId(sha + "\n") == "0123456789abcdef0123456789abcdef01234567");
    CHECK(parseCommitId("  " + sha) == "0123456789abcdef0123456789abcdef01234567");
    CHECK(parseCommitId(sha.substr(1)).empty());
    CHECK(parseCommitId("{\"message\":\"API rate limit exceeded\"}").empty());
    CHECK(parseCommitId(sha.substr(0, 39) + "g").empty());
    GitHubBranch at{b.repo, parseCommitId(sha)};
    CHECK(validGitHubBranch(at));
    CHECK(gitHubRawUrl(at, "version.json") ==
          "https://raw.githubusercontent.com/momohann/multiple_mouce/0123456789abcdef0123456789abcdef01234567/version.json");
    // The portable version also fetches lang/en.txt: the folder separator stays.
    CHECK(gitHubContentsUrl(b, "lang/en.txt").find("contents/lang/en.txt?") != std::string::npos);
    // The manifest's download URL points into the same branch: read it through the API.
    CHECK(gitHubPathInBranch(
              "https://raw.githubusercontent.com/momohann/multiple_mouce/claude/win64-exe/MultiMouse-Setup.exe", b) ==
          "MultiMouse-Setup.exe");
    CHECK(gitHubPathInBranch(
              "https://raw.githubusercontent.com/Momohann/Multiple_Mouce/refs/heads/claude/win64-exe/dir/x.exe", b) ==
          "dir/x.exe");
    CHECK(gitHubPathInBranch("https://github.com/momohann/multiple_mouce/raw/claude/win64-exe/x.exe", b) == "x.exe");
    // Anything else gets no token.
    CHECK(gitHubPathInBranch("https://example.com/momohann/multiple_mouce/claude/win64-exe/x.exe", b).empty());
    CHECK(gitHubPathInBranch("https://raw.githubusercontent.com/other/repo/claude/win64-exe/x.exe", b).empty());
    CHECK(gitHubPathInBranch("https://raw.githubusercontent.com/momohann/multiple_mouce/main/x.exe", b).empty());
    CHECK(gitHubPathInBranch("https://raw.githubusercontent.com/momohann/multiple_mouce/claude/win64-exe2/x", b).empty());
    CHECK(gitHubPathInBranch("https://raw.githubusercontent.com/momohann/multiple_mouce/claude/win64-exe/../x", b).empty());
    CHECK(gitHubPathInBranch("https://raw.githubusercontent.com/momohann/multiple_mouce/claude/win64-exe/x?y=1", b).empty());
    CHECK(gitHubPathInBranch("http://raw.githubusercontent.com/momohann/multiple_mouce/claude/win64-exe/x", b).empty());
    CHECK(gitHubPathInBranch("https://raw.githubusercontent.com.evil.example/momohann/multiple_mouce/claude/win64-exe/x",
                             b)
              .empty());
    CHECK(!validGitHubBranch({"momohann", "main"}));
    CHECK(!validGitHubBranch({"a/b/c", "main"}));
    CHECK(!validGitHubBranch({"a b/c", "main"}));
    CHECK(!validGitHubBranch({"a/b", ""}));
    CHECK(!validGitHubBranch({"a/b", "x..y"}));
    CHECK(!validGitHubBranch({"a/b", "x y"}));
}

TEST(profiles) {
    AppConfig c;
    c.pointers["a"] = makeDefaultPointer(0, DeviceKind::Mouse, "A");
    c.pointers["a"].assist.viewOnly = false;
    c.global.alwaysShowNames = false;
    c.global.toggleHotkey = "Ctrl+F12";
    CHECK(saveProfileAs(c, "個人"));
    CHECK(c.global.activeProfile == "個人");
    // A second profile with different settings.
    CHECK(saveProfileAs(c, "授業"));
    c.pointers["a"].assist.viewOnly = true;
    c.global.alwaysShowNames = true;
    c.global.toggleHotkey = "Ctrl+F11";  // application level: shared by all profiles
    CHECK(switchProfile(c, "個人"));
    CHECK(c.global.activeProfile == "個人");
    CHECK(!c.pointers["a"].assist.viewOnly);
    CHECK(!c.global.alwaysShowNames);
    CHECK(c.global.toggleHotkey == "Ctrl+F11");
    CHECK(switchProfile(c, "授業"));  // the edits were kept in 授業
    CHECK(c.pointers["a"].assist.viewOnly);
    CHECK(c.global.alwaysShowNames);
    CHECK(!switchProfile(c, "none"));
    // Device information is never taken from a profile.
    c.pointers["a"].product = "New name";
    CHECK(switchProfile(c, "個人"));
    CHECK(c.pointers["a"].product == "New name");
    // Rules.
    c.appRules = {{"powerpnt.exe", "", "授業"}, {"", "Zoom", "個人"}, {"x.exe", "", "missing"}};
    const AppRule* r = matchAppRule(c, "POWERPNT.EXE", "Slide 1");
    CHECK(r && r->profile == "授業");
    r = matchAppRule(c, "zoom.exe", "Zoom Meeting");
    CHECK(r && r->profile == "個人");
    CHECK(matchAppRule(c, "x.exe", "anything") == nullptr);
    CHECK(matchAppRule(c, "notepad", "Untitled") == nullptr);
    CHECK(renameProfile(c, "授業", "講義"));
    CHECK(c.appRules[0].profile == "講義");
    CHECK(!renameProfile(c, "講義", "個人"));  // exists
    CHECK(deleteProfile(c, "講義"));
    CHECK(c.appRules.size() == 2);
    CHECK(findProfile(c, "講義") == nullptr);
}

TEST(features) {
    for (int i = 0; i < kFeatureCount; ++i) {
        const FeatureInfo& f = featureInfo(static_cast<Feature>(i));
        CHECK(static_cast<int>(f.id) == i);
        const FeatureInfo* byKey = featureByKey(f.key);
        CHECK(byKey && byKey->id == f.id);
    }
    GlobalSettings g;
    setAllFeaturesInstalled();
    CHECK(allFeaturesInstalled());
    CHECK(featureOn(g, Feature::Gestures));
    setFeatureDisabled(g, Feature::Gestures, true);
    CHECK(!featureOn(g, Feature::Gestures));
    setFeatureDisabled(g, Feature::Gestures, false);
    CHECK(featureOn(g, Feature::Gestures));
    setInstalledFeatures({Feature::Annotation, Feature::Profiles});
    CHECK(!allFeaturesInstalled());
    CHECK(!featureOn(g, Feature::Gestures));
    CHECK(featureOn(g, Feature::Annotation));

    std::vector<Feature> list = parseFeatureList("gestures, annotation,unknown,gestures");
    CHECK(list.size() == 2 && list[0] == Feature::Gestures && list[1] == Feature::Annotation);
    CHECK(parseFeatureList("all").size() == static_cast<size_t>(kFeatureCount));
    CHECK(joinFeatureList(list) == "gestures,annotation");
    std::vector<Feature> defaults = defaultFeatureSelection();
    CHECK(std::find(defaults.begin(), defaults.end(), Feature::KeyboardPairing) == defaults.end());

    InstallManifest m;
    m.version = "0.4.0";
    m.scope = "machine";
    m.features = list;
    m.components = {"english", "service"};
    InstallManifest n;
    CHECK(parseInstallManifest(serializeInstallManifest(m), n));
    CHECK(n.version == "0.4.0" && n.scope == "machine" && n.features == list);
    CHECK(n.hasComponent("service") && !n.hasComponent("desktop"));
    CHECK(n.offered.empty());
    CHECK(!parseInstallManifest("[", n));

    // Updating: features unknown to the old setup that are on by default get added.
    CHECK(featuresAfterUpdate(m) == list);  // written before the list existed
    m.offered = allFeatureKeys();
    CHECK(static_cast<int>(m.offered.size()) == kFeatureCount);
    m.offered.erase(std::find(m.offered.begin(), m.offered.end(), std::string(featureInfo(Feature::Gather).key)));
    m.offered.erase(
        std::find(m.offered.begin(), m.offered.end(), std::string(featureInfo(Feature::KeyboardPairing).key)));
    CHECK(parseInstallManifest(serializeInstallManifest(m), n) && n.offered == m.offered);
    std::vector<Feature> updated = featuresAfterUpdate(n);
    bool gatherDefault = featureInfo(Feature::Gather).defaultOn;
    CHECK((std::find(updated.begin(), updated.end(), Feature::Gather) != updated.end()) == gatherDefault);
    CHECK(std::find(updated.begin(), updated.end(), Feature::KeyboardPairing) == updated.end());
    CHECK(updated.size() == list.size() + (gatherDefault ? 1u : 0u));
    setAllFeaturesInstalled();
}

TEST(language_table) {
    std::vector<int> errors;
    auto t = lang::parseTable("\xEF\xBB\xBF# comment\n日本語\tJapanese\n\n改行\\nあり\tLine\\nbreak\r\nbad line\n"
                              "日本語\tJapanese 2\n\tno key\n",
                              &errors);
    CHECK(t.size() == 2);
    CHECK(t[0].first == "日本語" && t[0].second == "Japanese 2");
    CHECK(t[1].first == "改行\nあり" && t[1].second == "Line\nbreak");
    CHECK(errors.size() == 2 && errors[0] == 5 && errors[1] == 7);
    CHECK(lang::unescape("a\\\"b\\\\c\\t") == "a\"b\\c\t");
    lang::setLanguage(lang::Language::English);
    CHECK(makeDefaultPointer(0, DeviceKind::Pen, "").name == "Pen 1");
    lang::setLanguage(lang::Language::Japanese);
    CHECK(makeDefaultPointer(1, DeviceKind::Mouse, "").name == "マウス 2");
}

TEST(click_wav) {
    std::string w = makeClickWav(ClickSound::Tick, 50, 2);
    CHECK(w.size() > 44);
    CHECK(w.compare(0, 4, "RIFF") == 0 && w.compare(8, 8, "WAVEfmt ") == 0);
    CHECK(w.size() % 2 == 0);
    CHECK(makeClickWav(ClickSound::Off, 50, 0).empty());
    CHECK(makeClickWav(ClickSound::Bell, 100, 0).size() > makeClickWav(ClickSound::Click, 100, 0).size());
}

TEST(hotkeys_more) {
    Hotkey h = parseHotkey("Ctrl+Shift+T");
    CHECK(h.ctrl && h.shift && h.vk == 'T');
    CHECK(parseHotkey("Alt+Left").vk == 0x25);
    CHECK(parseHotkey("Esc").vk == 0x1B && parseHotkey("Escape").vk == 0x1B);
    CHECK(formatHotkey(parseHotkey("Escape")) == "Esc");
    CHECK(parseHotkey("VolumeUp").vk == 0xAF);
    CHECK(formatHotkey(parseHotkey("ctrl+enter")) == "Ctrl+Enter");
}


TEST(macro_parse) {
    using namespace mm;
    auto r = parseMacro("# comment\nclick\nclick right 2\ndouble\nクリック 右\ndown left\nup left\nmove 100 -20\n"
                        "moveby 5 5\ncenter\nreturn\nwheel -3\nhwheel 2\nkeys Ctrl+C\ntext Hello # world\n"
                        "wait 100\nwait 1.5s\nwait 200-100\n繰り返し 3\n  待つ 50\n終わり\n");
    CHECK(r.ok);
    CHECK(r.steps.size() == 20);
    if (r.steps.size() == 20) {
        CHECK(r.steps[0].op == MacroOp::Click && r.steps[0].button == 0 && r.steps[0].a == 1);
        CHECK(r.steps[1].button == 1 && r.steps[1].a == 2);
        CHECK(r.steps[2].op == MacroOp::Click && r.steps[2].a == 2);
        CHECK(r.steps[3].button == 1);
        CHECK(r.steps[6].op == MacroOp::Move && r.steps[6].a == 100 && r.steps[6].b == -20);
        CHECK(r.steps[10].op == MacroOp::Wheel && r.steps[10].a == -3);
        CHECK(r.steps[12].text == "Ctrl+C");
        CHECK(r.steps[13].op == MacroOp::Text && r.steps[13].text == "Hello # world");
        CHECK(r.steps[15].a == 1500 && r.steps[15].b == 1500);
        CHECK(r.steps[16].a == 100 && r.steps[16].b == 200);
        CHECK(r.steps[17].op == MacroOp::Repeat && r.steps[17].a == 3);
        CHECK(r.steps[19].op == MacroOp::End);
        CHECK(r.steps[1].line == 3);
    }
    auto bad = [](const char* s, MacroError e, int line) {
        auto x = parseMacro(s);
        return !x.ok && x.error == e && x.errorLine == line && x.steps.empty();
    };
    CHECK(bad("click\njump 3", MacroError::UnknownStep, 2));
    CHECK(bad("click sideways", MacroError::BadButton, 1));
    CHECK(bad("move 10", MacroError::MissingValue, 1));
    CHECK(bad("move 10 abc", MacroError::BadNumber, 1));
    CHECK(bad("wheel 0", MacroError::BadNumber, 1));
    CHECK(bad("wait -5\nclick", MacroError::BadNumber, 1));
    CHECK(bad("wait 0x10\nclick", MacroError::BadNumber, 1));
    CHECK(bad("keys Ctrl+NoSuchKey", MacroError::BadKeys, 1));
    CHECK(bad("repeat 2\nclick", MacroError::RepeatNotClosed, 1));
    CHECK(bad("click\nend", MacroError::EndWithoutRepeat, 2));
    CHECK(bad("repeat 0\nend\nclick", MacroError::EmptyRepeat, 2));
    CHECK(bad("wait 100\n# nothing", MacroError::NoAction, 0));
    CHECK(bad("", MacroError::NoAction, 0));
    CHECK(bad("repeat 1\nrepeat 1\nrepeat 1\nrepeat 1\nrepeat 1\nrepeat 1\nrepeat 1\nrepeat 1\nrepeat 1\nclick\n",
              MacroError::TooDeep, 9));
    // Formatting gives a script that reads back the same.
    auto again = parseMacro([&] {
        std::string s;
        for (const auto& st : r.steps) s += formatMacroStep(st) + "\n";
        return s;
    }());
    CHECK(again.ok && again.steps.size() == r.steps.size());
    for (size_t i = 0; i < again.steps.size() && i < r.steps.size(); ++i) CHECK(again.steps[i] == r.steps[i]);
}

TEST(macro_player) {
    using namespace mm;
    auto run = [](const char* script, int repeat, int speed, uint64_t until) {
        std::vector<std::pair<uint64_t, MacroAction>> out;
        MacroPlayer p;
        p.start(parseMacro(script).steps, repeat, speed, 1000, 7);
        for (uint64_t t = 1000; t <= until && p.running(); ++t) {
            MacroAction a;
            while (p.next(t, a)) out.push_back({t, a});
        }
        return out;
    };
    // Steps without waits are kStepGapMs apart; a wait replaces the gap.
    auto a = run("click\nclick right\nwait 100\nclick middle", 1, 100, 5000);
    CHECK(a.size() == 3);
    if (a.size() == 3) {
        CHECK(a[0].first == 1000 && a[0].second.button == 0);
        CHECK(a[1].first == 1000 + MacroPlayer::kStepGapMs && a[1].second.button == 1);
        CHECK(a[2].first == 1110 && a[2].second.button == 2);
    }
    // Twice as fast: waits halved.
    auto f = run("click\nwait 100\nclick", 1, 200, 5000);
    CHECK(f.size() == 2 && f[1].first == 1050);
    // Nested repeats.
    auto n = run("repeat 3\nrepeat 2\nclick\nend\nwheel 1\nend", 1, 100, 10000);
    int clicks = 0, wheels = 0;
    for (const auto& e : n) (e.second.op == MacroOp::Click ? clicks : wheels)++;
    CHECK(clicks == 6 && wheels == 3);
    // The whole script repeated; 0 = until stopped.
    CHECK(run("click\nwait 10", 4, 100, 100000).size() == 4);
    MacroPlayer forever;
    forever.start(parseMacro("click\nwait 10").steps, 0, 100, 0, 1);
    MacroAction act;
    int count = 0;
    for (uint64_t t = 0; t < 1000; ++t) {
        while (forever.next(t, act)) ++count;
    }
    CHECK(forever.running() && count == 100);
    forever.stop();
    CHECK(!forever.running() && !forever.next(2000, act));
    // A stall does not turn into a burst of clicks.
    MacroPlayer stall;
    stall.start(parseMacro("click\nwait 10").steps, 0, 100, 0, 1);
    count = 0;
    while (stall.next(0, act)) ++count;
    while (stall.next(60000, act)) ++count;
    CHECK(count == 2);
    // Random waits stay in their range.
    auto r = run("repeat 50\nclick\nwait 20-40\nend", 1, 100, 100000);
    bool inRange = r.size() == 50;
    for (size_t i = 1; i < r.size(); ++i) {
        uint64_t d = r[i].first - r[i - 1].first;
        inRange = inRange && d >= 20 && d <= 40;
    }
    CHECK(inRange);
    // Zero-length waits in an endless loop end the call instead of spinning.
    MacroPlayer zero;
    zero.start(parseMacro("click\nrepeat 0\nwait 0\nend").steps, 1, 100, 0, 1);
    count = 0;
    while (zero.next(0, act)) ++count;
    CHECK(count == 1 && zero.running());
}

TEST(macro_auto_click) {
    using namespace mm;
    AutoClickSettings s;
    s.intervalMs = 100;
    s.holdMs = 20;
    MacroPlayer p;
    p.start(autoClickSteps(s), 5, 100, 0, 3);
    std::vector<std::pair<uint64_t, MacroAction>> out;
    MacroAction a;
    for (uint64_t t = 0; t < 2000 && p.running(); ++t) {
        while (p.next(t, a)) out.push_back({t, a});
    }
    CHECK(out.size() == 10);  // 5 x (down, up)
    if (out.size() == 10) {
        CHECK(out[0].second.op == MacroOp::Down && out[1].second.op == MacroOp::Up);
        CHECK(out[1].first - out[0].first == 20);
        CHECK(out[2].first - out[0].first == 100);
        CHECK(out[8].first == 400);
    }
    s.clicks = 2;
    s.button = 1;
    s.fixedPosition = true;
    s.x = 300;
    s.y = 400;
    s.randomPercent = 20;
    auto steps = autoClickSteps(s);
    CHECK(steps.front().op == MacroOp::Move && steps.front().a == 300 && steps.front().b == 400);
    int downs = 0;
    for (const auto& st : steps) {
        if (st.op == MacroOp::Down) {
            ++downs;
            CHECK(st.button == 1);
        }
    }
    CHECK(downs == 2);
    CHECK(steps.back().op == MacroOp::Wait && steps.back().a < steps.back().b);
    CHECK(autoClickRounds(s) == 0);
    s.count = 7;
    CHECK(autoClickRounds(s) == 7);
}

TEST(macro_recorder) {
    using namespace mm;
    MacroRecorder r;
    r.start(1000, 10, 10);
    for (int i = 1; i <= 30; ++i) r.move(10 + i, 10, 1000 + static_cast<uint64_t>(i));  // 30 moves in 30 ms
    r.button(0, true, 40, 10, 1100);
    r.button(0, false, 40, 10, 1150);
    r.wheel(120, false, 40, 10, 1300);
    r.wheel(120, false, 40, 10, 1310);
    r.wheel(-60, false, 40, 10, 1400);
    r.button(1, true, 40, 10, 1500);
    r.button(1, false, 40, 10, 2000);
    std::string script = r.finish(2100);
    CHECK(!r.active());
    auto parsed = parseMacro(script);
    CHECK(parsed.ok);
    int moves = 0, clicks = 0, downs = 0, ups = 0, wheel = 0;
    for (const auto& s : parsed.steps) {
        if (s.op == MacroOp::Move) ++moves;
        if (s.op == MacroOp::Click) ++clicks;
        if (s.op == MacroOp::Down) ++downs;
        if (s.op == MacroOp::Up) ++ups;
        if (s.op == MacroOp::Wheel) wheel += s.a;
    }
    CHECK(moves >= 2 && moves <= 5);  // throttled, but the start and the last position are kept
    CHECK(clicks == 1);               // quick press + release
    CHECK(downs == 1 && ups == 1);    // the long right press stays a press and a release
    CHECK(wheel == 2);                // two notches merged, the half notch dropped
    CHECK(script.find("move 40 10") != std::string::npos);
    // Played back, the timing is the recorded one.
    MacroPlayer p;
    p.start(parsed.steps, 1, 100, 0, 1);
    MacroAction a;
    uint64_t lastUp = 0;
    for (uint64_t t = 0; t < 3000 && p.running(); ++t) {
        while (p.next(t, a)) {
            if (a.op == MacroOp::Up) lastUp = t;
        }
    }
    CHECK(lastUp >= 990 && lastUp <= 1010);
    MacroRecorder idle;
    CHECK(idle.finish(5).empty());
}

TEST(macro_settings_json) {
    using namespace mm;
    PointerSettings p;
    p.macro.autoClick.intervalMs = 250;
    p.macro.autoClick.button = 2;
    p.macro.autoClick.hotkey = "Ctrl+Alt+F1";
    p.macro.stopOnButton = false;
    p.macro.precisionPercent = 40;
    p.macro.macros.push_back({"Login", "click\nwait 100\ntext hi", 3, 150, "Ctrl+Alt+F2"});
    p.buttons.map[3] = {ButtonAction::Macro, "Login"};
    p.buttons.map[4] = {ButtonAction::AutoClickHold, ""};
    PointerSettings q = pointerFromJson(toJson(p));
    CHECK(q.macro.autoClick == p.macro.autoClick);
    CHECK(q.macro.macros.size() == 1 && q.macro.macros[0] == p.macro.macros[0]);
    CHECK(!q.macro.stopOnButton && q.macro.precisionPercent == 40);
    CHECK(q.buttons.map[3].action == ButtonAction::Macro && q.buttons.map[3].keys == "Login");
    CHECK(q.buttons.map[4].action == ButtonAction::AutoClickHold);
    // Out of range values are clamped.
    json::Value v = toJson(p);
    v.set("macro", json::parse(R"({"autoClick":{"intervalMs":1,"button":9,"clicks":7},"precisionPercent":0})").value);
    PointerSettings c = pointerFromJson(v);
    CHECK(c.macro.autoClick.intervalMs == 10 && c.macro.autoClick.button == 4 && c.macro.autoClick.clicks == 3);
    CHECK(c.macro.precisionPercent == 5 && c.macro.macros.empty());
    CHECK(findMacro(q.macro, " login ") == 0 && findMacro(q.macro, "other") == -1);
    AppConfig cfg;
    cfg.pointers["a"] = q;
    cfg.pointers["b"] = PointerSettings{};
    auto hk = macroHotkeys(cfg);
    CHECK(hk.size() == 2 && hk[0].macro == -1 && hk[1].macro == 0 && hk[1].pointerKey == "a");
    CHECK(featureByKey("macros") && featureByKey("macros")->id == Feature::Macros);
}

TEST(ui_look_settings_json) {
    using namespace mm;
    GlobalSettings g;
    CHECK(g.uiTheme == "light" && g.uiScale == 100 && g.uiSpacing == 120 && g.uiSliderSize == 1);
    g.uiTheme = "dark";
    g.uiScale = 125;
    g.uiSpacing = 140;
    g.uiSliderSize = 2;
    GlobalSettings r = globalFromJson(toJson(g));
    CHECK(r.uiTheme == "dark" && r.uiScale == 125 && r.uiSpacing == 140 && r.uiSliderSize == 2);
    // Unknown and out of range values fall back to something usable.
    auto bad = json::parse(R"({"uiTheme":"neon","uiScale":400,"uiSpacing":10,"uiSliderSize":-3})").value;
    GlobalSettings b = globalFromJson(bad);
    CHECK(b.uiTheme == "light" && b.uiScale == 150 && b.uiSpacing == 100 && b.uiSliderSize == 0);
    // The look of the window belongs to this computer, not to a profile.
    for (const auto& k : profileGlobalKeys()) CHECK(k.rfind("ui", 0) != 0);
}

TEST(help_format) {
    std::string text =
        "<!-- comment\n"
        "   on two lines -->\n"
        "# First <!-- one -->\n"
        "<!-- note -->\n"
        "Line one\n"
        "line two\n"
        "\n"
        "## Heading\n"
        "- **bold** and `code`\n"
        "  - nested\n"
        "1. step\n"
        "> note\n"
        "\n"
        "| a | b |\n"
        "|---|---|\n"
        "| `x|y` | z |\n"
        "\n"
        "    code line\n"
        "2. fenced\n"
        "   ```powershell\n"
        "   Get-Thing -A\n"
        "\n"
        "     indented\n"
        "   ```\n"
        "# \xE6\x97\xA5\xE6\x9C\xAC\n"
        "\xE6\x97\xA5\n"
        "\xE6\x9C\xAC\n";
    auto topics = parseHelp(text);
    CHECK(topics.size() == 2);
    if (topics.size() != 2) return;
    const HelpTopic& t = topics[0];
    CHECK(t.id == "one" && t.title == "First");
    CHECK(t.blocks.size() == 13);
    if (t.blocks.size() != 13) return;
    CHECK(t.blocks[0].kind == HelpBlockKind::Paragraph && t.blocks[0].spans.size() == 1 &&
          t.blocks[0].spans[0].text == "Line one line two");
    CHECK(t.blocks[1].kind == HelpBlockKind::Heading);
    CHECK(t.blocks[2].kind == HelpBlockKind::Bullet && t.blocks[2].level == 0 && t.blocks[2].spans.size() == 3 &&
          t.blocks[2].spans[0].bold && t.blocks[2].spans[2].code && t.blocks[2].spans[2].text == "code");
    CHECK(t.blocks[3].kind == HelpBlockKind::Bullet && t.blocks[3].level == 1);
    CHECK(t.blocks[4].kind == HelpBlockKind::Numbered && t.blocks[4].number == "1.");
    CHECK(t.blocks[5].kind == HelpBlockKind::Note);
    CHECK(t.blocks[6].kind == HelpBlockKind::TableRow && t.blocks[6].header);
    CHECK(t.blocks[7].kind == HelpBlockKind::TableRow && !t.blocks[7].header && t.blocks[7].cells.size() == 2 &&
          t.blocks[7].cells[0].size() == 1 && t.blocks[7].cells[0][0].text == "x|y");
    CHECK(t.blocks[8].kind == HelpBlockKind::Code && t.blocks[8].spans[0].text == "code line");
    CHECK(t.blocks[9].kind == HelpBlockKind::Numbered && t.blocks[9].number == "2.");
    CHECK(t.blocks[10].kind == HelpBlockKind::Code && t.blocks[10].spans[0].text == "Get-Thing -A");
    CHECK(t.blocks[11].kind == HelpBlockKind::Code && t.blocks[11].spans[0].text.empty());
    CHECK(t.blocks[12].kind == HelpBlockKind::Code && t.blocks[12].spans[0].text == "  indented");
    // Japanese lines join without a space; code keeps its text.
    CHECK(topics[1].blocks.size() == 1 && topics[1].blocks[0].spans[0].text == "\xE6\x97\xA5\xE6\x9C\xAC");
    CHECK(helpTopicMatches(t, "LINE TWO"));
    CHECK(!helpTopicMatches(t, "missing"));
    CHECK(helpTopicMatches(t, " "));

    HelpTopic code;
    code.title = "a{b}\\c";
    HelpBlock b;
    b.kind = HelpBlockKind::Code;
    b.spans.push_back({"\xF0\x9F\x98\x80 \xE6\x97\xA5", false, true});
    code.blocks.push_back(b);
    std::string rtf = helpToRtf(code, HelpRtfStyle{});
    CHECK(rtf.find("a\\{b\\}\\\\c") != std::string::npos);
    CHECK(rtf.find("\\u-10179?\\u-8704?") != std::string::npos);  // U+1F600 as a surrogate pair
    CHECK(rtf.find("\\u26085?") != std::string::npos);              // U+65E5
}

#ifdef MM_SOURCE_DIR
// ------------------------------------------------------------------ English UI table
// Every string the program passes to tr() / trf() needs an entry in lang/en.txt with
// the same placeholders: a missing entry shows Japanese in the English UI, and a
// wrong printf format would break the text it is used for.
bool readText(const std::filesystem::path& p, std::string& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

// Skips a "..." or '...' literal starting at s[i] (the quote); returns the index after it.
size_t skipLiteral(const std::string& s, size_t i) {
    char q = s[i++];
    while (i < s.size() && s[i] != q) i += s[i] == '\\' ? 2 : 1;
    return i + 1;
}

std::string stripComments(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) {
        if (s[i] == '"' || s[i] == '\'') {
            size_t end = std::min(skipLiteral(s, i), s.size());
            out.append(s, i, end - i);
            i = end;
        } else if (s.compare(i, 2, "//") == 0) {
            i = s.find('\n', i);
            if (i == std::string::npos) break;
        } else if (s.compare(i, 2, "/*") == 0) {
            size_t end = s.find("*/", i + 2);
            out.push_back(' ');
            i = end == std::string::npos ? s.size() : end + 2;
        } else {
            out.push_back(s[i++]);
        }
    }
    return out;
}

// Keys of tr(L"...") and trf(L"...") calls, adjacent literals joined and unescaped.
void collectTrKeys(const std::string& src, std::vector<std::string>& keys, int& nonLiteral) {
    auto isIdent = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
    auto skipSpace = [&](size_t i) {
        while (i < src.size() && std::isspace(static_cast<unsigned char>(src[i]))) ++i;
        return i;
    };
    for (size_t i = 0; i + 3 < src.size(); ++i) {
        size_t open;
        if (src.compare(i, 3, "tr(") == 0) open = i + 3;
        else if (src.compare(i, 4, "trf(") == 0) open = i + 4;
        else continue;
        if (i > 0 && isIdent(src[i - 1])) continue;
        size_t p = skipSpace(open);
        if (src.compare(p, 2, "L\"") != 0) {
            // Declarations (const wchar_t* ja) are fine; anything else cannot be checked.
            if (src.compare(p, 5, "const") != 0 && src.compare(p, 2, "ja") != 0) ++nonLiteral;
            continue;
        }
        std::string raw;
        while (src.compare(p, 2, "L\"") == 0) {
            size_t end = skipLiteral(src, p + 1);
            raw.append(src, p + 2, end - p - 3);
            p = skipSpace(end);
        }
        keys.push_back(lang::unescape(raw));
        i = p;
    }
}

// "%1".."%9" sorted, then printf conversions ("%.0f", "%%") in order.
std::string formatSignature(const std::string& s) {
    std::vector<std::string> numbered, conversions;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '%' || i + 1 >= s.size()) continue;
        if (s[i + 1] >= '1' && s[i + 1] <= '9') {
            numbered.push_back(s.substr(i, 2));
            ++i;
            continue;
        }
        size_t j = i + 1;
        while (j < s.size() && std::strchr("-+ #0123456789.l", s[j])) ++j;
        conversions.push_back(s.substr(i, j - i + 1));
        i = j;
    }
    std::sort(numbered.begin(), numbered.end());
    std::string sig;
    for (auto& n : numbered) sig += n + " ";
    sig += "|";
    for (auto& c : conversions) sig += " " + c;
    return sig;
}

// ---------------------------------------------------------------- click routing

TEST(click_routing_hook_lost) {
    using namespace mm::click_routing;
    HookHealth h;
    CHECK(!hookLost(h, 0, 0));          // first sample only starts
    CHECK(!hookLost(h, 100, 100));      // the hook sees what Raw Input sees
    CHECK(!hookLost(h, 300, 290));      // more is fine (moves split from buttons)
    CHECK(!hookLost(h, 300, 340));      // first bad sample: wait
    CHECK(hookLost(h, 300, 380));       // second in a row: gone
    CHECK(h.lastHook == 0 && h.lastRaw == 40);
    CHECK(!hookLost(h, 300, 420));      // counting starts over after a verdict
    CHECK(!hookLost(h, 340, 460));      // healthy sample resets the strikes
    CHECK(!hookLost(h, 340, 500));
    CHECK(!hookLost(h, 380, 540));
    // Too little input says nothing.
    HookHealth quiet;
    CHECK(!hookLost(quiet, 0, 0));
    for (int i = 1; i <= 10; ++i) CHECK(!hookLost(quiet, 0, static_cast<uint64_t>(i) * 5));
    // A slow hook that still sees most events is alive.
    HookHealth slow;
    CHECK(!hookLost(slow, 0, 0));
    CHECK(!hookLost(slow, 60, 100));
    CHECK(!hookLost(slow, 120, 200));
    // Counters going back (restart) start over.
    CHECK(!hookLost(slow, 5, 5));
}

TEST(click_routing_foreign) {
    using namespace mm::click_routing;
    ForeignInput in;
    in.now = 100000;
    in.lastPhysical = 99000;
    in.cursorAtOurs = true;
    CHECK(redirectForeign(in));                     // mouse software re-sending a button
    in.lastForeignMove = 99900;
    CHECK(!redirectForeign(in));                    // a program that moved and clicks
    in.lastForeignMove = 90000;
    CHECK(redirectForeign(in));
    in.lastPhysical = 80000;
    CHECK(!redirectForeign(in));                    // no mouse in use: nothing it belongs to
    in.lastPhysical = 0;
    CHECK(!redirectForeign(in));
    in.lastPhysical = 99000;
    in.cursorAtOurs = false;
    CHECK(!redirectForeign(in));                    // a program put the cursor there
    in.lastPenOrTouch = 98500;
    CHECK(redirectForeign(in));                     // ... no: the pen did
    in.lastPenOrTouch = 90000;
    CHECK(!redirectForeign(in));

    std::vector<Candidate> mice{{1, 95000}, {2, 99000}, {3, 0}};
    CHECK(foreignTarget(mice, 0, 100000) == 2);     // the mouse used last
    CHECK(foreignTarget(mice, 98000, 100000) == 2); // the pen before it
    CHECK(foreignTarget(mice, 99500, 100000) == 0); // the pen after it: the pen's
    CHECK(foreignTarget(mice, 0, 120000) == 0);     // nobody used a mouse lately
    CHECK(foreignTarget(mice, 0, 120000, UINT64_MAX) == 2);
    CHECK(foreignTarget({}, 0, 100000) == 0);
    CHECK(foreignTarget({{0, 99000}}, 0, 100000) == 0);
}

TEST(click_routing_buttons) {
    using namespace mm::click_routing;
    ButtonState s;
    CHECK(!staleSystemButton(s));
    s.systemDown = true;
    CHECK(staleSystemButton(s));                    // held by nobody: let it go first
    s.pointerHolds = true;
    CHECK(!staleSystemButton(s));
    s.pointerHolds = false;
    s.othersHold = true;
    CHECK(!staleSystemButton(s));                   // the pen / a finger / a program holds it

    PressTracker t;
    CHECK(t.press(0, true));
    CHECK(t.held(0));
    CHECK(t.release(0, false));                     // its press went through: so does the release
    CHECK(!t.held(0));
    CHECK(!t.press(1, false));
    CHECK(!t.release(1, false));                    // swallowed press, swallowed release
    CHECK(t.release(1, true));                      // a release on its own goes as decided
    CHECK(t.press(4, true) && t.heldMask() == 0x10u);
    CHECK(!t.press(4, false));                      // pressed again but swallowed: not held
    CHECK(t.heldMask() == 0);
    CHECK(!t.held(7) && t.press(7, true) && t.heldMask() == 0);
}

TEST(click_routing_reveal) {
    using namespace mm::click_routing;
    using mm::PointD;
    using mm::RectI;
    std::vector<RectI> screen{{0, 0, 1920, 1080}};
    PointD at = revealPosition({500, 500}, {}, screen, 1.0);
    CHECK(at.x != 500 || at.y != 500);              // never on the real cursor (another pointer is there)
    CHECK(std::hypot(at.x - 500, at.y - 500) >= 40);
    // Not on another pointer either.
    std::vector<PointD> others{{500, 500}, {548, 548}};
    at = revealPosition({500, 500}, others, screen, 1.0);
    for (const auto& o : others) CHECK(std::hypot(at.x - o.x, at.y - o.y) >= 32);
    // Stays on the screen in a corner.
    at = revealPosition({1915, 1075}, {}, screen, 1.0);
    CHECK(at.x >= 0 && at.x < 1920 && at.y >= 0 && at.y < 1080);
    CHECK(std::hypot(at.x - 1915, at.y - 1075) >= 40);
    // Scaled with the display.
    at = revealPosition({500, 500}, {}, screen, 2.0);
    CHECK(std::hypot(at.x - 500, at.y - 500) >= 80);
}

TEST(help_files) {
    namespace fs = std::filesystem;
    const fs::path root = MM_SOURCE_DIR;
    std::string ja, en;
    CHECK(readText(root / "help" / "help-ja.md", ja));
    CHECK(readText(root / "help" / "help-en.md", en));
    auto tj = parseHelp(ja);
    auto te = parseHelp(en);
    CHECK(tj.size() >= 10);
    CHECK(tj.size() == te.size());
    for (size_t i = 0; i < tj.size() && i < te.size(); ++i) {
        // Same topics with the same ids and headings in both languages (the settings
        // window opens a topic by its id).
        CHECK(!tj[i].id.empty() && tj[i].id == te[i].id);
        auto headings = [](const HelpTopic& t) {
            int n = 0;
            for (const auto& b : t.blocks) n += b.kind == HelpBlockKind::Heading;
            return n;
        };
        CHECK(headings(tj[i]) == headings(te[i]));
        if (tj[i].id != te[i].id || headings(tj[i]) != headings(te[i])) {
            std::printf("  help topic %zu differs: %s / %s\n", i, tj[i].id.c_str(), te[i].id.c_str());
        }
        for (const auto* t : {&tj[i], &te[i]}) {
            std::string rtf = helpToRtf(*t, HelpRtfStyle{});
            int depth = 0;
            bool ascii = true;
            for (size_t k = 0; k < rtf.size(); ++k) {
                unsigned char c = static_cast<unsigned char>(rtf[k]);
                if (c >= 0x80) ascii = false;
                if (c == '\\') {
                    ++k;
                    continue;
                }
                if (c == '{') ++depth;
                if (c == '}') --depth;
            }
            CHECK(ascii);
            CHECK(depth == 0);
        }
    }
    for (const char* id : {"start", "first", "window", "pointer", "macro", "global", "look", "tray", "trouble"}) {
        bool found = false;
        for (const auto& t : tj) found = found || t.id == id;
        CHECK(found);
    }
}

TEST(english_table_covers_sources) {
    namespace fs = std::filesystem;
    const fs::path root = MM_SOURCE_DIR;
    std::string text;
    CHECK(readText(root / "lang" / "en.txt", text));
    std::vector<int> errors;
    auto table = lang::parseTable(text, &errors);
    CHECK(errors.empty());
    for (int e : errors) std::printf("  lang/en.txt:%d is malformed\n", e);
    CHECK(table.size() > 400);

    std::vector<std::string> keys;
    int nonLiteral = 0;
    std::vector<fs::path> files;
    for (const auto& entry : fs::recursive_directory_iterator(root / "src")) {
        auto ext = entry.path().extension();
        if (entry.is_regular_file() && (ext == ".cpp" || ext == ".h")) files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());
    CHECK(files.size() > 40);
    for (const auto& f : files) {
        std::string src;
        CHECK(readText(f, src));
        collectTrKeys(stripComments(src), keys, nonLiteral);
    }
    CHECK(nonLiteral == 0);
    CHECK(keys.size() > 400);

    int missing = 0, mismatched = 0;
    std::vector<bool> used(table.size(), false);
    for (const auto& k : keys) {
        auto it = std::find_if(table.begin(), table.end(), [&](const auto& kv) { return kv.first == k; });
        if (it == table.end()) {
            if (++missing <= 20) std::printf("  no English for: %s\n", k.c_str());
            continue;
        }
        used[static_cast<size_t>(it - table.begin())] = true;
        if (formatSignature(it->first) != formatSignature(it->second)) {
            ++mismatched;
            std::printf("  placeholders differ: %s\n", k.c_str());
        }
    }
    CHECK(missing == 0);
    CHECK(mismatched == 0);
    int unused = 0;
    for (size_t i = 0; i < table.size(); ++i) {
        if (!used[i] && ++unused <= 20) std::printf("  unused entry in lang/en.txt: %s\n", table[i].first.c_str());
    }
    CHECK(unused == 0);
}
#endif
}  // namespace

int main() {
    for (const auto& t : registry()) {
        g_current = t.name;
        int before = g_failures;
        t.fn();
        std::printf("%s %s\n", g_failures == before ? "[ OK ]" : "[FAIL]", t.name);
    }
    std::printf("%zu tests, %d failed checks\n", registry().size(), g_failures);
    return g_failures == 0 ? 0 : 1;
}
