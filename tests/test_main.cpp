// Unit tests for the platform independent core. No external framework so the tests
// build anywhere (MSVC, MinGW, Linux GCC/Clang).
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include "core/Acceleration.h"
#include "core/DeviceId.h"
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
    // Without a usable container the composite parent still groups them.
    PhysicalGroup c = physicalGroup("{00000000-0000-0000-FFFF-FFFFFFFFFFFF}", pen);
    PhysicalGroup d = physicalGroup("", mouse);
    CHECK(c.key == d.key);
    CHECK(c.key == "node#usb\\vid_28bd&pid_094a\\sn1");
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
    // Only the colour differs from Windows: Windows pointer shapes, no name, no ripple.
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
