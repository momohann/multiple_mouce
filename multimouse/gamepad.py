"""Gamepads as pointers, read from the standard Linux input interface (evdev, /dev/input/event*).

The same layout as the Windows version (XInput): left stick moves, right stick
scrolls, A left, B right, X middle, LB back, RB forward. The settings key of a
pad is "gamepad:<n>" on both systems.

systemd gives the logged-in user read access to game controllers ("uaccess"),
so no group or permission change is needed. Where an evdev node cannot be read
the older joystick interface (/dev/input/js*) is used for that pad instead.
Nothing is grabbed: games keep receiving the controller as before.
"""

import errno
import glob
import os
import struct

# evdev ------------------------------------------------------------------------
# struct input_event: struct timeval (two longs), __u16 type, __u16 code, __s32 value
EV_EVENT = struct.Struct("@llHHi")
EV_KEY, EV_ABS = 0x01, 0x03
ABS_X, ABS_Y, ABS_RX, ABS_RY = 0x00, 0x01, 0x03, 0x04
BTN_SOUTH = 0x130  # also BTN_GAMEPAD: the device is a gamepad
# key code -> mouse button index (0 left, 1 right, 2 middle, 3 back, 4 forward):
# A, B, X (BTN_X = 0x133 on Xbox pads), LB (BTN_TL), RB (BTN_TR)
EV_BUTTONS = {0x130: 0, 0x131: 1, 0x133: 2, 0x136: 3, 0x137: 4}
ABSINFO = struct.Struct("@6i")  # value, minimum, maximum, fuzz, flat, resolution
LONG_BITS = 8 * struct.calcsize("l")

# the older joystick interface -------------------------------------------------
JS_EVENT = struct.Struct("<IhBB")  # time, value, type, number
JS_BUTTON, JS_AXIS, JS_INIT = 0x01, 0x02, 0x80
# js numbers buttons and axes in key code order: the same layout as above
JS_BUTTONS = {0: 0, 1: 1, 2: 2, 4: 3, 5: 4}

# stick axes, as Pad.axes keys (evdev codes; js axis numbers of an Xbox pad are the same)
AXIS_LX, AXIS_LY, AXIS_RX, AXIS_RY = ABS_X, ABS_Y, ABS_RX, ABS_RY
FULL = 32767.0


def _ioc_read(kind, nr, size):
    return (2 << 30) | (size << 16) | (ord(kind) << 8) | nr


def _bits(text):
    """A sysfs capability bitmap ("1f0000 0 0 ...", most significant word first) as a set of numbers."""
    out = set()
    for i, word in enumerate(reversed(text.split())):
        try:
            v = int(word, 16)
        except ValueError:
            return set()
        n = 0
        while v:
            if v & 1:
                out.add(i * LONG_BITS + n)
            v >>= 1
            n += 1
    return out


def _read(path):
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            return f.read().strip()
    except OSError:
        return ""


def is_gamepad(sysdir):
    """True for /sys/class/input/eventN of a game controller: the gamepad buttons and a stick."""
    keys = _bits(_read(os.path.join(sysdir, "device", "capabilities", "key")))
    axes = _bits(_read(os.path.join(sysdir, "device", "capabilities", "abs")))
    return BTN_SOUTH in keys and ABS_X in axes and ABS_Y in axes


class Pad:
    def __init__(self, index, path, fd, name, evdev=True):
        self.index = index
        self.path = path
        self.fd = fd
        self.name = name
        self.evdev = evdev
        self.axes = {}
        self.ranges = {}  # evdev axis -> (center, half range)
        self.buttons = 0  # mouse button bits
        self.wheel = 0.0
        self.hwheel = 0.0

    @property
    def key(self):
        return "gamepad:%d" % (self.index + 1)

    def set_axis(self, code, raw):
        """Stores an axis as -32767..32767 (the joystick interface already reports that range)."""
        if self.evdev:
            center, half = self.ranges.get(code, (0.0, FULL))
            raw = (raw - center) / half * FULL if half > 0 else 0.0
        self.axes[code] = max(-FULL, min(FULL, raw))

    def stick(self, axis, deadzone):
        v = self.axes.get(axis, 0)
        dz = max(0, min(60, deadzone)) / 100.0 * FULL
        a = abs(v)
        if a <= dz:
            return 0.0
        n = min(1.0, (a - dz) / (FULL - dz))
        return n * n if v > 0 else -n * n


def _absinfo(fd, code):
    try:
        import fcntl
        buf = bytearray(ABSINFO.size)
        fcntl.ioctl(fd, _ioc_read("E", 0x40 + code, ABSINFO.size), buf)  # EVIOCGABS(code)
        value, lo, hi, _, _, _ = ABSINFO.unpack(buf)
        return value, lo, hi
    except OSError:
        return None


def _js_name(fd):
    try:
        import fcntl
        buf = bytearray(128)
        n = fcntl.ioctl(fd, _ioc_read("j", 0x13, len(buf)), buf)  # JSIOCGNAME
        return bytes(buf[:n]).split(b"\0")[0].decode(errors="replace")
    except OSError:
        return ""


class Gamepads:
    def __init__(self, sys_root="/sys/class/input", dev_root="/dev/input"):
        self.sys_root = sys_root
        self.dev_root = dev_root
        self.pads = {}  # path -> Pad

    def _js_node(self, sysdir):
        """The jsN node of the same controller as /sys/class/input/eventN, if the kernel made one."""
        for js in sorted(glob.glob(os.path.join(sysdir, "device", "js*"))):
            return os.path.join(self.dev_root, os.path.basename(js))
        return ""

    def _candidates(self):
        """[(evdev path, js path or "", name)] of the connected controllers, one entry per controller."""
        out = []
        for sysdir in sorted(glob.glob(os.path.join(self.sys_root, "event*"))):
            if is_gamepad(sysdir):
                out.append((os.path.join(self.dev_root, os.path.basename(sysdir)), self._js_node(sysdir),
                            _read(os.path.join(sysdir, "device", "name"))))
        return out

    @staticmethod
    def _open(path, js, name):
        try:
            return Pad(0, path, os.open(path, os.O_RDONLY | os.O_NONBLOCK), name)
        except OSError:
            pass
        if js:  # no read access to the evdev node: the joystick interface may still be readable
            try:
                fd = os.open(js, os.O_RDONLY | os.O_NONBLOCK)
            except OSError:
                return None
            return Pad(0, js, fd, _js_name(fd) or name, evdev=False)
        return None

    def probe(self):
        """Opens new pads, closes gone ones. Returns True when the list changed."""
        changed = False
        found = self._candidates()
        wanted = {p for path, js, _ in found for p in (path, js) if p}
        for path in list(self.pads):
            if path not in wanted:
                self.close_pad(path)
                changed = True
        for path, js, name in found:
            if path in self.pads or (js and js in self.pads):
                continue
            pad = self._open(path, js, name)
            if not pad:
                continue
            used = {p.index for p in self.pads.values()}
            pad.index = next(i for i in range(64) if i not in used)
            if pad.evdev:
                for code in (ABS_X, ABS_Y, ABS_RX, ABS_RY):
                    info = _absinfo(pad.fd, code)
                    if info:
                        value, lo, hi = info
                        pad.ranges[code] = ((lo + hi) / 2.0, (hi - lo) / 2.0)
                        pad.set_axis(code, value)
            self.pads[pad.path] = pad
            changed = True
        return changed

    def close_pad(self, path):
        pad = self.pads.pop(path, None)
        if pad:
            try:
                os.close(pad.fd)
            except OSError:
                pass

    def close(self):
        for path in list(self.pads):
            self.close_pad(path)

    @staticmethod
    def _button(pad, idx, down, presses, report=True):
        bit = 1 << idx
        if down == bool(pad.buttons & bit):
            return
        pad.buttons = pad.buttons | bit if down else pad.buttons & ~bit
        if report:
            presses.append((pad, idx, down))

    def read(self):
        """Reads pending events. Returns [(pad, button index, pressed)] and drops pads that went away."""
        presses = []
        for path, pad in list(self.pads.items()):
            size = EV_EVENT.size if pad.evdev else JS_EVENT.size
            while True:
                try:
                    data = os.read(pad.fd, size * 32)
                except BlockingIOError:
                    break
                except OSError as e:
                    if e.errno != errno.EAGAIN:
                        self.close_pad(path)  # unplugged (ENODEV)
                    break
                if not data:
                    break
                for off in range(0, len(data) - size + 1, size):
                    if pad.evdev:
                        _, _, typ, code, value = EV_EVENT.unpack_from(data, off)
                        if typ == EV_ABS:
                            pad.set_axis(code, value)
                        elif typ == EV_KEY and code in EV_BUTTONS and value in (0, 1):
                            self._button(pad, EV_BUTTONS[code], value == 1, presses)
                    else:
                        _, value, typ, number = JS_EVENT.unpack_from(data, off)
                        init = typ & JS_INIT
                        typ &= ~JS_INIT
                        if typ == JS_AXIS:
                            pad.set_axis(number, value)
                        elif typ == JS_BUTTON and number in JS_BUTTONS:
                            self._button(pad, JS_BUTTONS[number], value != 0, presses, report=not init)
        return presses
