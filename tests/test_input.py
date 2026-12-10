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
        self.assertAlmostEqual(g.traveled, 100, delta=1)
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


class PenPressure(unittest.TestCase):
    """The pressure valuator is found by the label the driver gives it, as Windows reads the HID pressure usage."""

    def _engine(self, axes):
        from types import SimpleNamespace
        from multimouse.engine import Engine
        eng = Engine.__new__(Engine)
        d = info(12, "Wacom Pen stylus", absolute=True)
        d.axis_max = {k: v for k, (v, _) in axes.items()}
        d.pressure_axis = next((k for k, (_, label) in axes.items() if label == "Abs Pressure"), -1)
        eng.slave_info = {12: d}
        eng.pen_until = 0
        eng.events = []
        eng._emit = lambda name, *a: eng.events.append(name)
        p = SimpleNamespace(kind="pen", dev="pen", slaves=[12], pressure=0.0, eraser=False, last_input=0,
                            last_move=0, dirty=False)
        return eng, p

    def test_labelled_axis(self):
        # a tablet whose pressure is the fifth valuator (tilt comes first)
        eng, p = self._engine({0: (100, "Abs X"), 1: (100, "Abs Y"), 2: (127, "Abs Tilt X"),
                               3: (127, "Abs Tilt Y"), 4: (2047, "Abs Pressure")})
        self.assertEqual(eng._pressure_axis(p), 4)
        eng._on_absolute(p, type("E", (), {"values": {2: 127.0, 4: 1023.5}, "device": 12})())
        self.assertAlmostEqual(p.pressure, 0.5)
        self.assertEqual(eng.events, ["pen"])

    def test_unlabelled_axis_falls_back_to_the_third(self):
        eng, p = self._engine({0: (100, ""), 1: (100, ""), 2: (1000, "")})
        self.assertEqual(eng._pressure_axis(p), 2)
        eng._on_absolute(p, type("E", (), {"values": {2: 250.0}, "device": 12})())
        self.assertAlmostEqual(p.pressure, 0.25)


class Gamepad(unittest.TestCase):
    """Controllers are read from evdev, as Windows reads XInput, and keep the Windows button layout."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.sys = os.path.join(self.tmp.name, "sys")
        self.dev = os.path.join(self.tmp.name, "dev")
        os.makedirs(self.dev)

    def tearDown(self):
        self.tmp.cleanup()

    @staticmethod
    def bitmap(bits):
        from multimouse.gamepad import LONG_BITS
        words = [0] * (max(bits) // LONG_BITS + 1)
        for b in bits:
            words[b // LONG_BITS] |= 1 << (b % LONG_BITS)
        return " ".join("%x" % w for w in reversed(words))

    def node(self, n, name, keys, axes, js=None, readable=True):
        base = os.path.join(self.sys, "event%d" % n, "device")
        os.makedirs(os.path.join(base, "capabilities"))
        for fname, text in (("name", name), ("capabilities/key", self.bitmap(keys)),
                            ("capabilities/abs", self.bitmap(axes) if axes else "0")):
            with open(os.path.join(base, fname), "w") as f:
                f.write(text + "\n")
        if js is not None:
            os.makedirs(os.path.join(base, "js%d" % js))
            open(os.path.join(self.dev, "js%d" % js), "wb").close()
        if readable:
            open(os.path.join(self.dev, "event%d" % n), "wb").close()

    def write(self, path, events):
        from multimouse import gamepad
        with open(path, "ab") as f:
            for e in events:
                f.write(gamepad.EV_EVENT.pack(0, 0, *e) if len(e) == 3 else gamepad.JS_EVENT.pack(*e))

    def test_evdev_pad_with_the_windows_layout(self):
        from multimouse import gamepad
        self.node(3, "USB Optical Mouse", {0x110, 0x111}, set())
        self.node(7, "Microsoft X-Box 360 pad", {0x130, 0x131, 0x133, 0x134, 0x136, 0x137}, {0, 1, 3, 4}, js=0)
        pads = gamepad.Gamepads(self.sys, self.dev)
        self.assertTrue(pads.probe())
        self.assertEqual([p.key for p in pads.pads.values()], ["gamepad:1"])
        pad = next(iter(pads.pads.values()))
        self.assertTrue(pad.evdev)
        self.assertEqual(pad.name, "Microsoft X-Box 360 pad")
        pad.ranges[gamepad.ABS_X] = (0.0, 32767.5)
        pad.ranges[gamepad.ABS_RY] = (128.0, 127.5)  # a pad reporting 0..255
        self.write(pad.path, [(gamepad.EV_ABS, gamepad.ABS_X, 32767), (gamepad.EV_ABS, gamepad.ABS_RY, 0),
                              (gamepad.EV_KEY, 0x130, 1), (gamepad.EV_KEY, 0x133, 1), (gamepad.EV_KEY, 0x130, 2),
                              (gamepad.EV_KEY, 0x137, 1), (gamepad.EV_KEY, 0x130, 0)])
        presses = pads.read()
        self.assertEqual([(i, d) for _, i, d in presses], [(0, True), (2, True), (4, True), (0, False)])
        self.assertAlmostEqual(pad.stick(gamepad.AXIS_LX, 20), 1.0, places=3)
        self.assertLess(pad.stick(gamepad.AXIS_RY, 20), -0.99)
        self.assertFalse(pads.probe())
        pads.close()

    def test_joystick_interface_when_evdev_cannot_be_read(self):
        from multimouse import gamepad
        self.node(4, "Generic pad", {0x130, 0x131}, {0, 1}, js=1, readable=False)
        pads = gamepad.Gamepads(self.sys, self.dev)
        self.assertTrue(pads.probe())
        pad = next(iter(pads.pads.values()))
        self.assertFalse(pad.evdev)
        self.assertEqual(pad.path, os.path.join(self.dev, "js1"))
        self.write(pad.path, [(0, 1, gamepad.JS_BUTTON | gamepad.JS_INIT, 0), (0, -32767, gamepad.JS_AXIS, 0),
                              (0, 1, gamepad.JS_BUTTON, 1)])
        presses = pads.read()
        self.assertEqual([(i, d) for _, i, d in presses], [(1, True)])  # the state at open is not a press
        self.assertAlmostEqual(pad.stick(gamepad.AXIS_LX, 0), -1.0)
        os.remove(os.path.join(self.sys, "event4", "device", "name"))
        import shutil
        shutil.rmtree(os.path.join(self.sys, "event4"))
        self.assertTrue(pads.probe())  # unplugged
        self.assertEqual(pads.pads, {})
