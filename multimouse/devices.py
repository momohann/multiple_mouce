"""Physical devices: X input devices grouped by the hardware they belong to.

The X server lists one input device per kernel event node; a gaming mouse or a
wireless receiver often has several (mouse, keyboard, consumer control). They
are grouped by the USB device (or Bluetooth / nested HID device) above their
event node in sysfs, so one mouse is one pointer, while mice paired with one
receiver stay separate (src/core/DeviceId.cpp does the same on Windows).

Device key: "linux:<bus>:<vendor>:<product>:<serial or name>" plus "#2", "#3"
for identical devices without a serial number (ordered by their port).
"""

import os
import re
from dataclasses import dataclass, field

HID_DIR = re.compile(r"^[0-9A-Fa-f]{4}:[0-9A-Fa-f]{4}:[0-9A-Fa-f]{4}\.[0-9A-Fa-f]{4}$")
BUS_NAMES = {0x03: "usb", 0x05: "bt", 0x11: "i8042", 0x18: "i2c", 0x19: "host", 0x06: "virtual",
             0x1C: "spi", 0x1D: "rmi"}

# Event nodes that are never pointers people move (power button, lid, video bus ...).
IGNORED_NAMES = ("power button", "sleep button", "video bus", "lid switch", "pc speaker",
                 "intel hid events", "intel hid 5 button", "acpi", "wmi hotkeys", "hdmi",
                 "headphone", "headset jack", "mic jack", "ir remote")


@dataclass
class Identity:
    bus: str = ""
    vendor: str = ""
    product: str = ""
    serial: str = ""
    name: str = ""
    root: str = ""   # sysfs path of the physical device (grouping)


@dataclass
class PhysicalDevice:
    key: str
    name: str
    kind: str = "mouse"
    pointers: list = field(default_factory=list)   # X slave pointer ids
    keyboards: list = field(default_factory=list)  # X slave keyboard ids
    identity: Identity = field(default_factory=Identity)

    @property
    def is_pointing(self):
        return bool(self.pointers)


def _read(path):
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            return f.read().strip()
    except OSError:
        return ""


def physical_root(input_dir):
    """The sysfs directory that stands for the physical device of an input device."""
    real = os.path.realpath(input_dir)
    parts = real.split(os.sep)
    hids = [i for i, p in enumerate(parts) if HID_DIR.match(p)]
    if len(hids) >= 2:
        # a device paired with a receiver: its own HID device under the receiver's
        return os.sep.join(parts[:hids[-1] + 1])
    p = real
    while p and p != os.sep:
        if os.path.exists(os.path.join(p, "idVendor")):
            return p
        p = os.path.dirname(p)
    if hids:
        return os.sep.join(parts[:hids[0] + 1])
    return os.path.dirname(real)


def identity_from_node(node, sys_root="/sys"):
    """Identity of /dev/input/eventN (empty when sysfs has nothing for it)."""
    if not node:
        return Identity()
    base = os.path.basename(node)
    if not base.startswith("event"):
        return Identity()
    input_dir = os.path.join(sys_root, "class", "input", base, "device")
    if not os.path.isdir(input_dir):
        return Identity()
    ident = Identity()
    bus = _read(os.path.join(input_dir, "id", "bustype"))
    try:
        busn = int(bus, 16)
    except ValueError:
        busn = -1
    ident.bus = BUS_NAMES.get(busn, bus.lower() or "unknown")
    ident.vendor = _read(os.path.join(input_dir, "id", "vendor")).lower()
    ident.product = _read(os.path.join(input_dir, "id", "product")).lower()
    ident.name = _read(os.path.join(input_dir, "name"))
    root = physical_root(input_dir)
    ident.root = root
    serial = _read(os.path.join(input_dir, "uniq"))
    if not serial:
        serial = _read(os.path.join(root, "serial"))
    ident.serial = serial
    # The physical device's own name, without " Mouse" / " Keyboard" of one interface.
    usb_product = _read(os.path.join(root, "product"))
    if usb_product:
        ident.name = usb_product
    return ident


_SAFE = re.compile(r"[^0-9A-Za-z._ -]+")


def base_key(ident, fallback_name):
    if not ident.root:
        return "linux:x11:" + _SAFE.sub("_", fallback_name).strip()
    tail = ident.serial or ident.name or fallback_name
    return "linux:%s:%s:%s:%s" % (ident.bus, ident.vendor or "0000", ident.product or "0000",
                                  _SAFE.sub("_", tail).strip())


def is_ignored(name):
    n = name.lower()
    return any(s in n for s in IGNORED_NAMES)


def classify(info, props, name):
    """Device kind from the X device info and its property names."""
    n = name.lower()
    if info.touch:
        return "touchscreen"
    if any(p.startswith("libinput Tablet Tool") for p in props) or "Wacom Tool Type" in props \
            or any(w in n for w in ("stylus", "pen", "eraser")) and info.absolute:
        return "pen"
    if "libinput Tapping Enabled" in props or any(p.startswith("Synaptics") for p in props) \
            or "touchpad" in n or "trackpad" in n:
        return "touchpad"
    if info.absolute:
        return "absolute"
    return "mouse"


KIND_RANK = {"pen": 0, "touchscreen": 1, "touchpad": 2, "absolute": 3, "mouse": 4}


def group(entries):
    """entries: [(DeviceInfo, Identity, props)] for slave devices (no XTEST).

    Returns physical devices in a stable order (by key)."""
    by_root = {}
    order = []
    for info, ident, props in entries:
        if is_ignored(info.name):
            continue
        root = ident.root or ("x11:" + info.name)
        if root not in by_root:
            by_root[root] = PhysicalDevice(key="", name=ident.name or info.name, identity=ident)
            order.append(root)
        dev = by_root[root]
        if info.is_pointer:
            dev.pointers.append(info.id)
            kind = classify(info, props, info.name)
            if len(dev.pointers) == 1 or KIND_RANK[kind] < KIND_RANK.get(dev.kind, 9):
                dev.kind = kind
        else:
            dev.keyboards.append(info.id)
    # keys: identical devices without a serial number are told apart by their port
    by_key = {}
    for root in sorted(order):
        dev = by_root[root]
        k = base_key(dev.identity, dev.name)
        by_key.setdefault(k, []).append(dev)
    out = []
    for k, devs in by_key.items():
        for i, dev in enumerate(devs):
            dev.key = k if i == 0 else "%s#%d" % (k, i + 1)
            out.append(dev)
    out.sort(key=lambda d: d.key)
    return out


def scan(display):
    """Physical devices of an X display (x11.Display)."""
    entries = []
    for info in display.devices():
        if info.is_master or info.is_xtest:
            continue
        props = display.list_props(info.id)
        node = None
        if "Device Node" in props:
            got = display.get_prop(info.id, "Device Node")
            if got and isinstance(got[2], str):
                node = got[2]
        entries.append((info, identity_from_node(node), props))
    return group(entries)
