"""Gamepads as pointers, read from the Linux joystick interface (/dev/input/js*).

The same layout as the Windows version (XInput): left stick moves, right stick
scrolls, A left, B right, X middle, LB back, RB forward. The settings key of a
pad is "gamepad:<n>" on both systems.
"""

import errno
import glob
import os
import struct

JS_EVENT = struct.Struct("<IhBB")  # time, value, type, number
JS_BUTTON, JS_AXIS, JS_INIT = 0x01, 0x02, 0x80
# js button number -> mouse button index (0 left, 1 right, 2 middle, 3 back, 4 forward)
PAD_BUTTONS = {0: 0, 1: 1, 2: 2, 4: 3, 5: 4}
AXIS_LX, AXIS_LY, AXIS_RX, AXIS_RY = 0, 1, 3, 4


class Pad:
    def __init__(self, index, path, fd, name):
        self.index = index
        self.path = path
        self.fd = fd
        self.name = name
        self.axes = {}
        self.buttons = 0  # mouse button bits
        self.wheel = 0.0
        self.hwheel = 0.0

    @property
    def key(self):
        return "gamepad:%d" % (self.index + 1)

    def stick(self, axis, deadzone):
        v = self.axes.get(axis, 0)
        dz = max(0, min(60, deadzone)) / 100.0 * 32767.0
        a = abs(v)
        if a <= dz:
            return 0.0
        n = min(1.0, (a - dz) / (32767.0 - dz))
        return n * n if v > 0 else -n * n


def _name(fd):
    try:
        import fcntl
        buf = bytearray(128)
        # JSIOCGNAME(len) = _IOC(_IOC_READ, 'j', 0x13, len)
        req = (2 << 30) | (len(buf) << 16) | (ord("j") << 8) | 0x13
        n = fcntl.ioctl(fd, req, buf)
        return bytes(buf[:n]).split(b"\0")[0].decode(errors="replace")
    except OSError:
        return ""


class Gamepads:
    def __init__(self):
        self.pads = {}  # path -> Pad

    def probe(self):
        """Opens new pads, closes gone ones. Returns True when the list changed."""
        changed = False
        paths = sorted(glob.glob("/dev/input/js*"))
        for path in list(self.pads):
            if path not in paths:
                self.close_pad(path)
                changed = True
        for path in paths:
            if path in self.pads:
                continue
            try:
                fd = os.open(path, os.O_RDONLY | os.O_NONBLOCK)
            except OSError:
                continue
            used = {p.index for p in self.pads.values()}
            index = next(i for i in range(64) if i not in used)
            self.pads[path] = Pad(index, path, fd, _name(fd))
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

    def read(self):
        """Reads pending events. Returns [(pad, button index, pressed)] and drops pads that went away."""
        presses = []
        for path, pad in list(self.pads.items()):
            while True:
                try:
                    data = os.read(pad.fd, JS_EVENT.size * 32)
                except BlockingIOError:
                    break
                except OSError as e:
                    if e.errno in (errno.EAGAIN,):
                        break
                    self.close_pad(path)
                    break
                if not data:
                    break
                for off in range(0, len(data) - JS_EVENT.size + 1, JS_EVENT.size):
                    _, value, typ, number = JS_EVENT.unpack_from(data, off)
                    init = typ & JS_INIT
                    typ &= ~JS_INIT
                    if typ == JS_AXIS:
                        pad.axes[number] = value
                    elif typ == JS_BUTTON and number in PAD_BUTTONS:
                        bit = 1 << PAD_BUTTONS[number]
                        down = value != 0
                        if down == bool(pad.buttons & bit):
                            continue
                        pad.buttons = pad.buttons | bit if down else pad.buttons & ~bit
                        if not init:
                            presses.append((pad, PAD_BUTTONS[number], down))
        return presses
