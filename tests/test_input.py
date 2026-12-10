"""Gestures, hotkeys, monitor geometry and the grouping of input devices into physical devices."""

import os
import tempfile
import unittest

from multimouse import devices, geometry, gesture, hotkey
from multimouse.x11 import XIFloatingSlave, XISlaveKeyboard, XISlavePointer, DeviceInfo, Monitor


class Gestures(unittest.TestCase):
    """The Windows test "gestures"."""

    def test_strokes(self):
        g = gesture.Tracker()
        g.begin(100, 100)
        for i in range(1, 11):
            g.add(100, 100 + i * 5, 20)
        for i in range(1, 11):
            g.add(100 + i * 5, 150, 20)
        self.assertEqual(g.strokes, "DR")
        self.assertAlmostEqual(g.travelled, 100, delta=1)
        g.begin(0, 0)
        g.add(5, 3, 20)
        self.assertEqual(g.strokes, "")
        g.add(-30, 2, 20)
        self.assertEqual(g.strokes, "L")
        g.add(-60, 5, 20)
        self.assertEqual(g.strokes, "L")
        g.add(-62, -40, 20)
        self.assertEqual(g.strokes, "LU")
        self.assertEqual(g.end(), "LU")
        self.assertFalse(g.active)
        self.assertEqual(gesture.arrows("DR"), "↓→")

    def test_bindings(self):
        b = [{"pattern": "L", "action": "Alt+Left"}, {"pattern": "DL", "action": "!minimize"}]
        self.assertEqual(gesture.action_for(b, "DL"), "!minimize")
        self.assertEqual(gesture.action_for(b, "UR"), "")
        self.assertNotEqual(gesture.action_name("!minimize"), "!minimize")
        self.assertEqual(gesture.action_name("Ctrl+W"), "Ctrl+W")


class Hotkeys(unittest.TestCase):
    def test_parse_and_format_like_windows(self):
        h = hotkey.parse("ctrl+alt+shift+f12")
        self.assertEqual((h.key, h.ctrl, h.alt, h.shift, h.win), ("F12", True, True, True, False))
        self.assertEqual(hotkey.format(h), "Ctrl+Alt+Shift+F12")
        self.assertEqual(hotkey.normalize("Win + pgup"), "Win+PageUp")
        self.assertEqual(hotkey.normalize("Shift+Escape"), "Shift+Esc")
        self.assertFalse(hotkey.parse("Ctrl+Alt").valid())
        self.assertFalse(hotkey.parse("F25").valid())

    def test_keysyms(self):
        self.assertEqual(hotkey.parse("Ctrl+A").keysym_name(), "a")
        self.assertEqual(hotkey.parse("Ctrl+PageDown").keysym_name(), "Next")
        self.assertEqual(hotkey.parse("Alt+F4").keysym_name(), "F4")
        self.assertEqual(hotkey.format(hotkey.from_keysym("Prior", ctrl=True)), "Ctrl+PageUp")
        self.assertEqual(hotkey.format(hotkey.from_keysym("x", alt=True)), "Alt+X")


class Geometry(unittest.TestCase):
    TWO = [Monitor("A", 0, 0, 1920, 1080, True), Monitor("B", 1920, 0, 1920, 1080)]

    def test_wrap_like_windows(self):
        rs = geometry.rects(self.TWO)
        self.assertEqual(geometry.wrap(rs, 5, 500, -25, 0), (3820, 500))
        self.assertEqual(geometry.wrap(rs, 100, 1070, 0, 30), (100, 20))
        self.assertIsNone(geometry.wrap(rs, 100, 100, 5, 5))
        self.assertTrue(geometry.at_edge(rs, 0, 10, -1, 0))
        self.assertFalse(geometry.at_edge(rs, 1919, 10, 1, 0))

    def test_barriers(self):
        self.assertEqual(geometry.confine_segments(self.TWO, []), [])
        self.assertEqual(geometry.confine_segments(self.TWO, ["A"]), [(1920, 0, 1920, 1080)])
        self.assertEqual(geometry.sticky_segments(self.TWO, []), [(1920, 0, 1920, 1080)])
        self.assertEqual(geometry.sticky_segments(self.TWO, ["A"]), [])
        self.assertEqual(len(geometry.window_segments(10, 20, 300, 200)), 4)

    def test_clamp_and_matrix(self):
        rs = geometry.allowed_rects(self.TWO, ["B"])
        self.assertEqual(geometry.clamp(rs, 100, 2000), (1920, 1079))
        self.assertEqual(geometry.monitor_at(geometry.rects(self.TWO), 2000, 5).name, "B")
        m = geometry.absolute_matrix(3840, 1080, rs[0])
        self.assertEqual(m, [0.5, 0.0, 0.5, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0])
        self.assertEqual(geometry.allowed_rects(self.TWO, ["gone"]), geometry.rects(self.TWO))

    def test_spread(self):
        pts = geometry.spread_around(0, 0, 4, 10)
        self.assertEqual(len(pts), 4)
        for x, y in pts:
            self.assertAlmostEqual((x * x + y * y) ** 0.5, 10)


class FakeSys:
    """A small /sys tree: /sys/class/input/eventN/device -> .../input/inputN."""

    def __init__(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = self.tmp.name

    def write(self, path, text):
        full = os.path.join(self.root, path)
        os.makedirs(os.path.dirname(full), exist_ok=True)
        with open(full, "w") as f:
            f.write(text + "\n")

    def event(self, n, input_path, name, bus="0003", vendor="046d", product="c077", uniq=""):
        self.write(os.path.join(input_path, "name"), name)
        self.write(os.path.join(input_path, "uniq"), uniq)
        for k, v in (("bustype", bus), ("vendor", vendor), ("product", product)):
            self.write(os.path.join(input_path, "id", k), v)
        link = os.path.join(self.root, "class", "input", "event%d" % n)
        os.makedirs(link, exist_ok=True)
        os.symlink(os.path.join(self.root, input_path), os.path.join(link, "device"))
        return "/dev/input/event%d" % n


def info(id_, name, pointer=True, absolute=False, touch=False):
    return DeviceInfo(id_, name, XISlavePointer if pointer else XISlaveKeyboard, 2 if pointer else 3, True,
                      buttons=5 if pointer else 0, absolute=absolute, touch=touch, keys=not pointer)


class Devices(unittest.TestCase):
    def setUp(self):
        self.sys = FakeSys()

    def tearDown(self):
        self.sys.tmp.cleanup()

    def test_one_usb_device_is_one_pointer(self):
        s = self.sys
        s.write("devices/usb1/1-2/idVendor", "046d")
        s.write("devices/usb1/1-2/product", "Gaming Mouse G502")
        s.write("devices/usb1/1-2/serial", "ABC123")
        m = s.event(5, "devices/usb1/1-2/1-2:1.0/0003:046D:C08B.0001/input/input5", "Logitech G502",
                    product="c08b")
        k = s.event(6, "devices/usb1/1-2/1-2:1.1/0003:046D:C08B.0002/input/input6", "Logitech G502 Keyboard",
                    product="c08b")
        other = s.event(7, "devices/usb1/1-3/1-3:1.0/0003:093A:2510.0003/input/input7", "PixArt Mouse",
                        vendor="093a", product="2510")
        s.write("devices/usb1/1-3/idVendor", "093a")
        ids = [devices.identity_from_node(n, s.root) for n in (m, k, other)]
        self.assertEqual(ids[0].root, ids[1].root)
        self.assertEqual(ids[0].name, "Gaming Mouse G502")
        self.assertEqual(ids[0].serial, "ABC123")
        self.assertEqual(ids[0].bus, "usb")
        out = devices.group([(info(10, "Logitech G502"), ids[0], []),
                             (info(11, "Logitech G502 Keyboard", pointer=False), ids[1], []),
                             (info(12, "PixArt Mouse"), ids[2], [])])
        self.assertEqual(len(out), 2)
        g502 = [d for d in out if d.name == "Gaming Mouse G502"][0]
        self.assertEqual((g502.pointers, g502.keyboards), ([10], [11]))
        self.assertEqual(g502.key, "linux:usb:046d:c08b:ABC123")

    def test_mice_on_one_receiver_stay_apart(self):
        s = self.sys
        s.write("devices/usb1/1-4/idVendor", "046d")
        base = "devices/usb1/1-4/1-4:1.2/0003:046D:C52B.0004/"
        a = s.event(8, base + "0003:046D:4082.0005/input/input8", "Logitech M585", product="4082")
        b = s.event(9, base + "0003:046D:4082.0006/input/input9", "Logitech M585", product="4082")
        ia, ib = devices.identity_from_node(a, s.root), devices.identity_from_node(b, s.root)
        self.assertNotEqual(ia.root, ib.root)
        out = devices.group([(info(20, "Logitech M585"), ia, []), (info(21, "Logitech M585"), ib, [])])
        self.assertEqual(len(out), 2)
        self.assertEqual(sorted(d.key for d in out),
                         ["linux:usb:046d:4082:Logitech M585", "linux:usb:046d:4082:Logitech M585#2"])

    def test_without_sysfs(self):
        ident = devices.identity_from_node("/dev/input/event99", self.sys.root)
        self.assertEqual(ident.root, "")
        out = devices.group([(info(6, "Xvfb mouse"), ident, []), (info(30, "Power Button", pointer=False),
                                                                  ident, [])])
        self.assertEqual([d.key for d in out], ["linux:x11:Xvfb mouse"])

    def test_classify(self):
        self.assertEqual(devices.classify(info(1, "x", absolute=True, touch=True), [], "x"), "touchscreen")
        self.assertEqual(devices.classify(info(1, "Wacom Pen stylus", absolute=True), [], "Wacom Pen stylus"), "pen")
        self.assertEqual(devices.classify(info(1, "SynPS/2"), ["libinput Tapping Enabled"], "SynPS/2"), "touchpad")
        self.assertEqual(devices.classify(info(1, "VirtualBox", absolute=True), [], "VirtualBox"), "absolute")
        self.assertEqual(devices.classify(info(1, "USB Mouse"), [], "USB Mouse"), "mouse")

    def test_floating_slave_kinds(self):
        floating_mouse = DeviceInfo(5, "m", XIFloatingSlave, 0, True, buttons=3)
        floating_kbd = DeviceInfo(6, "k", XIFloatingSlave, 0, True, keys=True)
        self.assertTrue(floating_mouse.is_pointer)
        self.assertFalse(floating_kbd.is_pointer)


if __name__ == "__main__":
    unittest.main()
