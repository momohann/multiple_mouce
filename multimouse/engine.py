"""The engine: one X master pointer per mouse (MPX) and the per-pointer features.

Each mouse other than the main one gets a master pointer of its own, so it has
a real cursor that clicks, drags and hovers by itself. Settings are applied to
the mouse's X devices (libinput properties, transformation matrix, button map);
actions MultiMouse performs itself (gestures, autoscroll, macros ...) take the
buttons out of the button map and act on the raw events instead.
"""

import os
import time

from . import config, devices, gamepad, geometry, gesture, hotkey, macro, sound, x11
from .i18n import T
from .restore import Record

# mouse button index (0 left, 1 right, 2 middle, 3 back, 4 forward) <-> X button number
X_BUTTON = [1, 3, 2, 8, 9]
INDEX_OF_X = {1: 0, 3: 1, 2: 2, 8: 3, 9: 4}
ACTION_BUTTON = {"left": 1, "right": 3, "middle": 2, "back": 8, "forward": 9}
WHEEL_UP, WHEEL_DOWN, WHEEL_LEFT, WHEEL_RIGHT = 4, 5, 6, 7
# Stay with the system pointer, like on Windows. A touch pad moves a pointer of its own,
# like a mouse (as on Windows since 0.6.0).
NATIVE_KINDS = ("touchscreen", "pen")
MASTER_PREFIX = "MultiMouse:"
MASTER_GRACE_MS = 10 * 60 * 1000  # a master outlives its unplugged mouse this long
PEN_ACTIVE_MS = 1000

P_ACCEL = "libinput Accel Speed"
P_PROFILE = "libinput Accel Profile Enabled"
P_NATURAL = "libinput Natural Scrolling Enabled"
P_CTM = "Coordinate Transformation Matrix"
P_ENABLED = "Device Enabled"

MOD_SHIFT, MOD_CTRL, MOD_ALT, MOD_SUPER = 1, 4, 8, 64

GLOBAL_HOTKEYS = [
    ("toggleHotkey", "toggle", None), ("highlightHotkey", "highlight", None),
    ("identifyHotkey", "identify", None), ("menuHotkey", "menu", None),
    ("gatherHotkey", "gather", "gather"), ("annotateHotkey", "annotate", "annotation"),
    ("spotlightHotkey", "spotlight", "spotlight"), ("magnifierHotkey", "magnifier", "spotlight"),
    ("lockOthersHotkey", "lock-others", "priority"), ("macroStopHotkey", "macro-stop", "macros"),
]


def now_ms():
    return time.monotonic() * 1000.0


class Pointer:
    """A pointer: a physical mouse (or gamepad) and the master pointer that it moves."""

    def __init__(self, key, cfg, dev=None):
        self.key = key
        self.cfg = cfg
        self.dev = dev            # devices.PhysicalDevice (None for gamepads)
        self.pad = None           # gamepad.Pad
        self.master = 0           # master pointer id (0: none yet)
        self.master_kbd = 0
        self.xtest = 0            # XTEST slave pointer of the master
        self.own = False          # the master is MultiMouse's own
        self.master_name = ""
        self.present = True
        self.gone_since = 0.0
        self.x = self.y = 0.0
        self.dirty = False
        self.last_move = 0.0
        self.last_input = 0.0
        self.frac = [0.0, 0.0]
        self.buttons = set()      # button indexes held (physical)
        self.applied = {}         # (slave id, what) -> value set last
        self.floating = False
        self.blocked = False
        self.precision = False
        self.drag_lock = False
        self.autoscroll = None
        self.gesture = None       # (button index, gesture.Tracker)
        self.player = None        # macro.Player
        self.player_kind = ""     # "auto" | "macro"
        self.player_macro = -1
        self.player_origin = (0, 0)
        self.player_started = 0.0
        self.player_moved = 0.0
        self.player_held = -1     # button index holding an auto-clicker on
        self.dwell = None         # [x, y, since, done]
        self.hidden_window = 0
        self.pressure = 0.0
        self.eraser = False
        self.idle_flash_due = False

    @property
    def name(self):
        return self.cfg.get("name") or self.key

    @property
    def kind(self):
        return self.cfg.get("kind", "mouse")

    @property
    def slaves(self):
        return list(self.dev.pointers) if self.dev else []

    @property
    def active(self):
        return self.master != 0


class Engine:
    def __init__(self, cfg, host=None, display_name=None):
        self.cfg = cfg
        self.host = host
        self.display_name = display_name
        self.x = None
        self.enabled = False
        self.pointers = {}        # key -> Pointer
        self.by_slave = {}        # slave device id -> Pointer
        self.slave_info = {}      # slave device id -> x11.DeviceInfo, refreshed by rescan
        self.keyboard_devices = []  # devices.PhysicalDevice with keyboards
        self.physical = []
        self.monitors = []
        self.core_ptr = 2
        self.core_kbd = 3
        self.core_xtest = 4
        self.main_key = ""
        self.record = Record()
        self.hotkeys = {}         # (keycode, mods) -> action
        self.hotkey_errors = []
        self.locked = False       # lock-others
        self.lock_owner = ""      # with nobody marked as priority, the pointer in use keeps clicking
        self.priority_until = 0.0
        self.pen_until = 0.0
        self.pen_blocking = False
        self.palm_off = False
        self.rescan_due = True
        self.next_master = 1
        self.recording = ""       # pointer key being recorded
        self.recorder = macro.Recorder()
        self.pads = gamepad.Gamepads()
        self.pad_probe = 0.0
        self.last_tick = now_ms()
        self.confine_check = 0.0
        self.test_listener = None  # device test window: callable(event dict)
        self.sticky = {}          # (master, barrier) -> [eventid, pushed]
        self.barriers = {}        # pointer key -> [(barrier id, kind)]
        self.barrier_kind = {}    # barrier id -> (pointer key, "confine" | "sticky" | "window")
        self.typing_spare = 0
        self.extra_hotkeys = []   # [(combo, (action, arg))] while a mode wants a key (Esc ends drawing)

    # ------------------------------------------------------------------ helpers
    def _emit(self, name, *args):
        f = getattr(self.host, name, None)
        if f:
            f(*args)

    @property
    def g(self):
        return self.cfg["global"]

    def feature(self, key):
        return config.feature_on(self.g, key)

    # ------------------------------------------------------------------ lifecycle
    def open(self):
        self.x = x11.Display(self.display_name)
        if self.x.xi_version < (2, 2):
            raise RuntimeError(T("X サーバーが XInput 2.2 以降に対応していません。"))
        self.x.select_root([x11.XI_RawMotion, x11.XI_RawButtonPress, x11.XI_RawButtonRelease, x11.XI_RawKeyPress,
                            x11.XI_RawKeyRelease, x11.XI_HierarchyChanged]
                           + ([x11.XI_RawTouchBegin, x11.XI_RawTouchUpdate, x11.XI_RawTouchEnd]
                              if self.x.xi_version >= (2, 2) else []))
        if self.x.has_barriers:
            self.x.select_root([x11.XI_BarrierHit], x11.XIAllMasterDevices)
        # Leftovers of a run that did not end cleanly.
        if self.record.load():
            self.record.apply(self.x)
        self._find_core()
        self.monitors = self.x.monitors()
        return self

    def fileno(self):
        return self.x.fileno()

    def start(self):
        if self.x is None:
            self.open()
        self.set_enabled(self.g["enabled"])
        self.grab_hotkeys()

    def stop(self):
        if not self.x:
            return
        self.stop_all_automation()
        self.ungrab_hotkeys()
        self._teardown()
        self.pads.close()
        self.x.close()
        self.x = None

    def set_enabled(self, on):
        self.enabled = bool(on)
        if not self.enabled:
            self.stop_all_automation()
            self._teardown()
        self.rescan_due = True
        self.rescan()
        if self.x:
            self.grab_hotkeys()
        self._emit("pointers_changed")

    def set_config(self, cfg):
        """New settings (the settings window saved, a profile was switched)."""
        self.cfg = cfg
        for p in self.pointers.values():
            if p.key in cfg["pointers"]:
                p.cfg = cfg["pointers"][p.key]
        self.monitors = self.x.monitors() if self.x else self.monitors
        if self.x:
            if bool(self.g["enabled"]) != self.enabled:
                self.set_enabled(self.g["enabled"])
            else:
                self.rescan_due = True
                self.rescan()
            self.grab_hotkeys()
        self._emit("pointers_changed")

    def _teardown(self):
        """Everything back as it was: masters removed, device settings restored."""
        for key in list(self.barriers):
            self._clear_barriers(key)
        for p in self.pointers.values():
            if p.hidden_window:
                self._show_cursor(p)
            if p.drag_lock:
                self._fake(p, 1, False)
                p.drag_lock = False
            p.own = False
            p.floating = False
            p.applied = {}
        if self.x:
            self.record.apply(self.x)
            self._find_core()
            for p in self.pointers.values():
                p.master = 0
        self.palm_off = False
        self.pen_blocking = False

    def _find_core(self):
        for d in self.x.devices():
            if d.use == x11.XIMasterPointer and d.name == "Virtual core pointer":
                self.core_ptr = d.id
            elif d.use == x11.XIMasterKeyboard and d.name == "Virtual core keyboard":
                self.core_kbd = d.id
            elif d.name == "Virtual core XTEST pointer":
                self.core_xtest = d.id

    # ------------------------------------------------------------------ devices
    def rescan(self):
        if not self.x:
            return
        self.rescan_due = False
        self.monitors = self.x.monitors()
        self.physical = devices.scan(self.x)
        self.keyboard_devices = [d for d in self.physical if d.keyboards]
        seen = set()
        added = False
        pointing = [d for d in self.physical if d.pointers]
        for i, dev in enumerate(pointing):
            seen.add(dev.key)
            if dev.key not in self.cfg["pointers"]:
                self.cfg["pointers"][dev.key] = config.make_default_pointer(
                    len(self.cfg["pointers"]), dev.kind, dev.name)
                added = True
            p = self.pointers.get(dev.key)
            if p is None:
                p = self.pointers[dev.key] = Pointer(dev.key, self.cfg["pointers"][dev.key], dev)
            p.dev = dev
            p.cfg = self.cfg["pointers"][dev.key]
            if p.cfg["kind"] != dev.kind and dev.kind != "mouse":
                p.cfg["kind"] = dev.kind
            p.present = True
            p.gone_since = 0.0
        for key, p in self.pointers.items():
            if key not in seen and not key.startswith("gamepad:") and p.present:
                p.present = False
                p.gone_since = now_ms()
                p.dev = None if p.dev is None else devices.PhysicalDevice(p.dev.key, p.dev.name, p.dev.kind)
        self.by_slave = {}
        self.slave_info = {d.id: d for d in self.x.devices()}
        for p in self.pointers.values():
            for s in p.slaves:
                self.by_slave[s] = p
        if not self.main_key or self.main_key not in self.pointers:
            want = self.g.get("mainDevice", "")
            self.main_key = want if want in self.pointers else ""
        self._sync_all()
        if added:
            self._emit("config_changed")
        self._emit("pointers_changed")

    def _is_native(self, p):
        return p.kind in NATIVE_KINDS

    def _wants_own_master(self, p):
        return (self.enabled and p.cfg["enabled"] and p.present and not self._is_native(p)
                and p.key != self.main_key and p.last_input > 0)

    def _sync_all(self):
        devs = {d.id: d for d in self.x.devices()}
        for p in list(self.pointers.values()):
            self._sync_pointer(p, devs)
        self.record.save()

    def _sync_pointer(self, p, devs=None):
        """Attachment, master and device settings of a pointer as its settings want them."""
        devs = devs or {d.id: d for d in self.x.devices()}
        if self._wants_own_master(p) and not p.own:
            self._create_master(p)
            devs = {d.id: d for d in self.x.devices()}
        if p.own and p.master not in devs:
            p.own = False
            p.master = 0
        if not p.own:
            in_use = self.enabled and p.cfg["enabled"] and p.present
            p.master = self.core_ptr if in_use else 0
            p.master_kbd = self.core_kbd
            p.xtest = self.core_xtest
        want_float = (self.enabled and p.cfg["enabled"] and p.present and not self._is_native(p)
                      and p.kind != "absolute" and self.feature("view-only") and p.cfg["assist"]["viewOnly"])
        target = p.master if p.own else self.core_ptr
        for s in p.slaves:
            d = devs.get(s)
            if not d:
                continue
            if want_float:
                if d.use != x11.XIFloatingSlave:
                    self.record.set_floating(d.name, True)
                    self.x.detach(s)
            elif d.use == x11.XIFloatingSlave or d.attachment != target:
                self.x.attach(s, target)
                self.record.set_floating(d.name, False)
        p.floating = want_float and bool(p.slaves)
        if p.master and self.enabled and p.cfg["enabled"]:
            self._apply_device_settings(p, devs)
            self._apply_barriers(p)
            self._apply_pairing(p, devs)
        else:
            self._clear_barriers(p.key)

    def _create_master(self, p):
        n = self.next_master
        self.next_master += 1
        name = "%s%d" % (MASTER_PREFIX, n)
        if not self.x.add_master(name):
            return
        self.x.sync()
        ids = {d.name: d.id for d in self.x.devices()}
        mp = ids.get(name + " pointer")
        if not mp:
            return
        p.master = mp
        p.master_kbd = ids.get(name + " keyboard", self.core_kbd)
        p.xtest = ids.get(name + " XTEST pointer", 0)
        p.own = True
        p.master_name = name
        # The new pointer starts next to the system pointer, so it is easy to find.
        q = self.x.query_pointer(self.core_ptr)
        if q:
            k = len([o for o in self.pointers.values() if o.own])
            x, y = geometry.clamp(geometry.rects(self.monitors), q[0] + 40 * k, q[1] + 30 * k)
            self.x.warp(mp, x, y)
            p.x, p.y = x, y
        self.x.set_focus(p.master_kbd)

    def _remove_master(self, p):
        if p.own and p.master:
            self.x.remove_master(p.master, self.core_ptr, self.core_kbd)
            self.x.sync()
        p.own = False
        p.master = 0

    # ------------------------------------------------------------------ device settings
    def _set_prop(self, p, slave, name, values, devs):
        key = (slave, name)
        if p.applied.get(key) == values:
            return
        cur = self.x.get_prop(slave, name)
        if cur is None:
            p.applied[key] = values
            return
        d = devs.get(slave)
        if d:
            self.record.note_prop(d.name, name, cur[2])
        if cur[2] != values:
            self.x.set_prop(slave, name, values)
        p.applied[key] = values

    def _restore_prop(self, p, slave, name, devs):
        d = devs.get(slave)
        if not d:
            return
        orig = self.record.props.get(d.name, {}).get(name)
        if orig is not None:
            self._set_prop(p, slave, name, orig, devs)

    def software_moved(self, p):
        """True when MultiMouse moves this pointer itself (from the raw movement)."""
        if p.kind == "absolute":
            return False
        if p.floating:
            return True
        mode = p.cfg["movement"]["mode"]
        if mode == "curve" and not self.feature("curve-editor"):
            return False
        return mode in ("custom", "curve")

    # Actions that need a feature: without it the button keeps its own meaning.
    ACTION_FEATURE = {"gesture": "gestures", "autoscroll": "autoscroll", "auto-click-hold": "macros",
                      "auto-click-toggle": "macros", "macro": "macros", "drag-lock": "macros",
                      "precision": "macros"}

    def action_of(self, p, idx):
        if not self.feature("button-mapping"):
            return "default", ""
        e = p.cfg["buttons"]["map"][idx]
        act = e["action"]
        need = self.ACTION_FEATURE.get(act)
        if need and not self.feature(need):
            return "default", ""
        return act, e.get("keys", "")

    def _apply_device_settings(self, p, devs):
        m = p.cfg["movement"]
        mode = m["mode"]
        if mode == "curve" and not self.feature("curve-editor"):
            mode = "windows"
        software = self.software_moved(p)
        for s in p.slaves:
            d = devs.get(s)
            if not d:
                continue
            props = self.x.list_props(s)
            absolute = d.absolute
            # acceleration of the driver
            if P_PROFILE in props:
                if mode == "windows" and not p.floating:
                    self._restore_prop(p, s, P_PROFILE, devs)
                else:
                    cur = self.x.get_prop(s, P_PROFILE)
                    if cur:
                        flat = [0] * len(cur[2])
                        if len(flat) >= 2:
                            flat[1] = 1
                            self._set_prop(p, s, P_PROFILE, flat, devs)
            if P_ACCEL in props:
                if mode == "windows" and not p.floating:
                    self._restore_prop(p, s, P_ACCEL, devs)
                else:
                    self._set_prop(p, s, P_ACCEL, [0.0], devs)
            # transformation matrix: scale / invert / precision, or monitor mapping
            if P_CTM in props:
                if absolute:
                    mon = p.cfg["display"]["absoluteMonitor"]
                    rs = [r for r in geometry.rects(self.monitors) if r.name == mon]
                    if rs:
                        w, h = self.x.screen_size()
                        self._set_prop(p, s, P_CTM, geometry.absolute_matrix(w, h, rs[0]), devs)
                    else:
                        self._restore_prop(p, s, P_CTM, devs)
                else:
                    if software:
                        sx = sy = 0.0
                    else:
                        scale = p.cfg["macro"]["precisionPercent"] / 100.0 if p.precision else 1.0
                        sx = -scale if m["invertX"] else scale
                        sy = -scale if m["invertY"] else scale
                    self._set_prop(p, s, P_CTM, geometry.relative_matrix(sx, sy), devs)
            # natural scrolling
            if P_NATURAL in props:
                if self.feature("scroll-invert") and p.cfg["buttons"]["invertWheel"]:
                    self._set_prop(p, s, P_NATURAL, [1], devs)
                else:
                    self._restore_prop(p, s, P_NATURAL, devs)
            self._apply_button_map(p, s, props, devs)

    def _button_map_for(self, p, original, natural_prop):
        mapping = list(original)
        n = len(mapping)
        b = p.cfg["buttons"]
        for i in range(5):
            xb = X_BUTTON[i]
            if xb > n:
                continue
            act = self.action_of(p, i)[0]
            if act == "default":
                logical = original[xb - 1]
            elif act in ACTION_BUTTON:
                logical = ACTION_BUTTON[act]
            else:
                logical = 0  # MultiMouse acts on it
            if p.blocked:
                logical = 0
            mapping[xb - 1] = logical
        if self.feature("scroll-invert"):
            if b["invertWheel"] and not natural_prop and n >= 5:
                mapping[3], mapping[4] = original[4], original[3]
            if b["invertHWheel"] and n >= 7:
                mapping[5], mapping[6] = original[6], original[5]
        return mapping

    def _apply_button_map(self, p, s, props, devs):
        d = devs.get(s)
        key = (s, "map")
        if not d or d.buttons <= 0:
            p.applied[key] = None
            return
        orig = self.record.maps.get(d.name)
        if orig is None:
            cur = self.x.button_map(s)
            if not cur:
                p.applied[key] = None
                return
            orig = cur
        want = self._button_map_for(p, orig, P_NATURAL in props)
        if p.applied.get(key) == want:
            return
        if want != orig:
            self.record.note_map(d.name, orig)
        if self.x.set_button_map(s, want):
            p.applied[key] = want
        # MappingBusy while a button is held: tried again on the next tick

    def set_precision(self, p, on):
        if p.precision == on:
            return
        p.precision = on
        if not self.software_moved(p) and p.master:
            devs = {d.id: d for d in self.x.devices()}
            self._apply_device_settings(p, devs)

    # ------------------------------------------------------------------ barriers
    def _clear_barriers(self, key):
        for b, _kind in self.barriers.pop(key, []):
            self.x.destroy_barrier(b) if self.x else None
            self.barrier_kind.pop(b, None)

    def _apply_barriers(self, p, window_rect=None):
        if not self.x or not self.x.has_barriers or not p.master:
            return
        want = []
        d = p.cfg["display"]
        if p.kind != "absolute":
            for seg in geometry.confine_segments(self.monitors, d["monitors"]):
                want.append((seg, "confine"))
            if self.feature("screen-edges") and d["edgeMode"] == "sticky":
                for seg in geometry.sticky_segments(self.monitors, d["monitors"]):
                    want.append((seg, "sticky"))
            t = p.cfg["target"]
            if t["mode"] == "fixed" and t["confine"]:
                rect = window_rect if window_rect is not None else self._target_rect(p)
                if rect:
                    for seg in geometry.window_segments(*rect):
                        want.append((seg, "window"))
        sig = [(s, k) for s, k in want]
        if getattr(p, "_barrier_sig", None) == (p.master, sig) and p.key in self.barriers:
            return
        self._clear_barriers(p.key)
        made = []
        for (x1, y1, x2, y2), kind in want:
            bid = self.x.create_barrier(int(x1), int(y1), int(x2), int(y2), 0, [p.master])
            if bid:
                made.append((bid, kind))
                self.barrier_kind[bid] = (p.key, kind)
        self.barriers[p.key] = made
        p._barrier_sig = (p.master, sig)
        if want:
            # a pointer outside the area it may use is brought in
            q = self.x.query_pointer(p.master)
            if q:
                rs = geometry.allowed_rects(self.monitors, d["monitors"])
                if not geometry.monitor_at(rs, q[0], q[1]):
                    self.x.warp(p.master, *geometry.clamp(rs, q[0], q[1]))

    def _target_rect(self, p):
        t = p.cfg["target"]
        for w in self.x.client_windows():
            title = self.x.window_title(w)
            proc = self.process_name(w)
            if config.rule_matches({"process": t["process"], "titleContains": t["titleContains"]}, proc, title):
                return self.x.window_rect(w)
        return None

    def process_name(self, window):
        pid = self.x.window_pid(window)
        if pid:
            try:
                with open("/proc/%d/comm" % pid, encoding="utf-8", errors="replace") as f:
                    return f.read().strip()
            except OSError:
                pass
        return self.x.window_class(window).lower()

    def _on_barrier(self, ev):
        info = self.barrier_kind.get(ev.barrier)
        if not info:
            return
        key, kind = info
        p = self.pointers.get(key)
        if not p or kind != "sticky":
            return
        st = self.sticky.setdefault((p.master, ev.barrier), [ev.eventid, 0.0])
        if st[0] != ev.eventid:
            st[0], st[1] = ev.eventid, 0.0
        st[1] += abs(ev.dx) + abs(ev.dy)
        if st[1] >= p.cfg["display"]["stickyDistance"]:
            self.x.release_barrier(p.master, ev.barrier, ev.eventid)
            st[1] = 0.0

    # ------------------------------------------------------------------ keyboard pairing
    def _apply_pairing(self, p, devs):
        if not p.own:
            return
        want = (self.feature("keyboard-pairing") and self.g["keyboardPairing"] and p.cfg["assist"]["pairedKeyboard"])
        for kd in self.keyboard_devices:
            paired = want and kd.key == p.cfg["assist"]["pairedKeyboard"]
            for s in kd.keyboards:
                d = devs.get(s)
                if not d:
                    continue
                if paired and d.attachment != p.master_kbd:
                    self.x.attach(s, p.master_kbd)
                elif not paired and d.attachment == p.master_kbd:
                    self.x.attach(s, self.core_kbd)

    # ------------------------------------------------------------------ events
    def dispatch(self):
        """Handles every pending X event. Returns False when the connection broke."""
        if not self.x:
            return False
        motion = {}
        try:
            while self.x.pending():
                ev = self.x.next_event()
                if ev is None:
                    continue
                self.last_event = now_ms()
                k = ev.kind
                if k == "raw_motion":
                    p = self.by_slave.get(ev.device)
                    if p is None:
                        continue
                    if self.test_listener:
                        self._test_event(p, ev)
                    if p.kind in ("pen", "touchscreen"):
                        self._on_absolute(p, ev)
                        continue
                    if p.kind == "absolute":  # moves itself (no deltas)
                        self._on_motion(p, 0.0, 0.0)
                        continue
                    acc = motion.setdefault(p.key, [p, 0.0, 0.0])
                    acc[1] += ev.dx
                    acc[2] += ev.dy
                elif k == "raw_button":
                    p = self.by_slave.get(ev.device)
                    if p is None:
                        continue
                    if p.key in motion:  # movement before the click comes first
                        mp, dx, dy = motion.pop(p.key)
                        self._on_motion(mp, dx, dy)
                    if self.test_listener:
                        self._test_event(p, ev)
                    self._on_raw_button(p, ev.detail, ev.press)
                elif k == "raw_key":
                    if self.test_listener:
                        self._test_key(ev)
                elif k == "raw_touch":
                    p = self.by_slave.get(ev.device)
                    if p:
                        self._on_absolute(p, ev)
                elif k == "hierarchy":
                    self.rescan_due = True
                elif k == "barrier_hit":
                    self._on_barrier(ev)
                elif k == "key":
                    if ev.press:
                        self._on_hotkey(ev.detail, ev.state)
                elif k == "property":
                    if ev.window == self.x.root and ev.atom == self.x.atom("_NET_ACTIVE_WINDOW"):
                        w = self.x.active_window()
                        if w:
                            self._emit("active_window", self.process_name(w), self.x.window_title(w))
        except x11.XError:
            return False
        for p, dx, dy in motion.values():
            self._on_motion(p, dx, dy)
        self.record.save()
        return True

    def _first_input(self, p):
        if p.last_input == 0 and not p.key.startswith("gamepad:"):
            if not self.main_key and not self._is_native(p):
                self.main_key = p.key
        p.last_input = now_ms()
        if self._wants_own_master(p) and not p.own:
            self._sync_pointer(p)
            self._emit("pointers_changed")

    def _on_motion(self, p, dx, dy):
        if not self.enabled or not p.cfg["enabled"]:
            return
        if p.last_input == 0 or not p.master:
            self._first_input(p)
            if not p.master:
                return
        t = now_ms()
        p.last_input = t
        was_idle = p.last_move and t - p.last_move > p.cfg["highlight"]["idleMs"]
        p.last_move = t
        if was_idle and p.cfg["highlight"]["onMoveAfterIdle"]:
            self._emit("flash", p)
        if p.hidden_window:
            self._show_cursor(p)
        self._note_priority(p)
        # stop an auto clicker turned on when the mouse moves
        if p.player and p.player_kind == "auto" and p.player_held < 0 \
                and p.cfg["macro"]["autoClick"]["stopOnMove"] and t - p.player_started > 300:
            p.player_moved += abs(dx) + abs(dy)
            if p.player_moved > 12:
                self.stop_player(p)
        if self.software_moved(p):
            self._move_software(p, dx, dy)
        else:
            if self.feature("screen-edges") and p.cfg["display"]["edgeMode"] == "wrap":
                q = self.x.query_pointer(p.master)
                if q:
                    rs = geometry.allowed_rects(self.monitors, p.cfg["display"]["monitors"])
                    if geometry.at_edge(rs, q[0], q[1], dx, dy):
                        w = geometry.wrap(rs, q[0], q[1], dx, dy)
                        if w:
                            self.x.warp(p.master, *w)
        p.dirty = True

    def _move_software(self, p, dx, dy):
        m = p.cfg["movement"]
        mode = m["mode"]
        if mode == "curve" and not self.feature("curve-editor"):
            mode = "windows"
        if mode in ("custom", "curve"):
            ox, oy = config.compute_motion(dx, dy, dict(m, mode=mode))
        else:
            ox = -dx if m["invertX"] else dx
            oy = -dy if m["invertY"] else dy
        if p.precision:
            f = p.cfg["macro"]["precisionPercent"] / 100.0
            ox, oy = ox * f, oy * f
        p.frac[0] += ox
        p.frac[1] += oy
        ix, iy = int(p.frac[0]), int(p.frac[1])
        if ix == 0 and iy == 0:
            return
        p.frac[0] -= ix
        p.frac[1] -= iy
        q = self.x.query_pointer(p.master)
        if not q:
            return
        rs = geometry.allowed_rects(self.monitors, p.cfg["display"]["monitors"])
        tx, ty = q[0] + ix, q[1] + iy
        if self.feature("screen-edges") and p.cfg["display"]["edgeMode"] == "wrap":
            w = geometry.wrap(rs, q[0], q[1], ix, iy)
            if w:
                tx, ty = w
        if not geometry.monitor_at(rs, tx, ty):
            tx, ty = geometry.clamp(rs, tx, ty)
        if (tx, ty) != (q[0], q[1]):
            self.x.warp(p.master, tx, ty)

    def _on_absolute(self, p, ev):
        """Pens and touch screens move the system pointer themselves; only their look is followed."""
        t = now_ms()
        if p.kind == "pen":
            self.pen_until = t + PEN_ACTIVE_MS
            axis = self._pressure_axis(p)
            mx = (p.dev and self._axis_max(p, axis)) or 65535.0
            if axis in ev.values and mx > 0:
                p.pressure = max(0.0, min(1.0, ev.values[axis] / mx))
            p.eraser = "eraser" in self._slave_name(ev.device).lower()
            self._emit("pen", p)
        if p.last_input == 0:
            p.last_input = t
        p.last_move = t
        p.dirty = True

    def _pressure_axis(self, p):
        # the valuator the driver labels "Abs Pressure"; the third valuator when none is labelled
        for s in p.slaves:
            d = self.slave_info.get(s)
            if d and getattr(d, "pressure_axis", -1) >= 0:
                return d.pressure_axis
        return 2

    def _axis_max(self, p, axis):
        # from the list kept by rescan: a pen sends hundreds of events a second
        for s in p.slaves:
            d = self.slave_info.get(s)
            if d and axis in d.axis_max:
                return d.axis_max[axis]
        return 0.0

    def _slave_name(self, sid):
        d = self.slave_info.get(sid)
        return d.name if d else ""

    def _note_priority(self, p):
        if self.feature("priority") and p.cfg["assist"]["priority"]:
            self.priority_until = now_ms() + self.g["priorityHoldMs"]

    # ------------------------------------------------------------------ buttons
    def _on_raw_button(self, p, xbutton, press):
        if not self.enabled or not p.cfg["enabled"]:
            return
        if p.last_input == 0 or not p.master:
            self._first_input(p)
            if not p.master:
                return
        p.last_input = now_ms()
        if xbutton in (WHEEL_UP, WHEEL_DOWN, WHEEL_LEFT, WHEEL_RIGHT):
            if press:
                self._on_wheel(p, xbutton)
            return
        idx = INDEX_OF_X.get(xbutton)
        if idx is None:
            return
        self.on_button(p, idx, press, inject=False)

    def on_button(self, p, idx, press, inject):
        """A mouse button of pointer p. inject: MultiMouse sends the click itself (gamepads)."""
        t = now_ms()
        if press:
            p.buttons.add(idx)
        else:
            p.buttons.discard(idx)
        self._note_priority(p)
        if self.recording == p.key:
            q = self.x.query_pointer(p.master)
            if q:
                self.recorder.button(idx, press, int(q[0]), int(q[1]), int(t))
        # an autoscroll started with a click ends with the next press of any button
        if press and p.autoscroll and not p.autoscroll["held"]:
            self._end_autoscroll(p)
            p.autoscroll_swallow = idx
            return
        if not press and getattr(p, "autoscroll_swallow", -1) == idx:
            p.autoscroll_swallow = -1
            return
        action, keys = self.action_of(p, idx)
        if press and p.player and p.cfg["macro"]["stopOnButton"] and action not in (
                "auto-click-hold", "auto-click-toggle", "macro"):
            self.stop_player(p)
        if press:
            if p.blocked:
                return
            if p.cfg["assist"]["sound"] != "off" and self.feature("click-sounds"):
                sound.play(p.cfg)
            if p.cfg["highlight"]["onClick"]:
                self._emit("ripple", p, idx)
            if p.dwell:
                p.dwell[3] = True
        self._emit("button", p, idx, press)
        handler = getattr(self, "_act_" + action.replace("-", "_"), None)
        if action == "default" or action in ACTION_BUTTON or handler is None:
            if inject and not p.blocked:
                xb = X_BUTTON[idx] if action == "default" or action not in ACTION_BUTTON else ACTION_BUTTON[action]
                self._fake(p, xb, press)
            return
        handler(p, idx, press, keys)

    def _on_wheel(self, p, xbutton):
        t = now_ms()
        self._note_priority(p)
        if p.autoscroll:
            self._end_autoscroll(p)
        if self.recording == p.key:
            q = self.x.query_pointer(p.master)
            if q:
                up = xbutton in (WHEEL_UP, WHEEL_RIGHT)
                horizontal = xbutton in (WHEEL_LEFT, WHEEL_RIGHT)
                self.recorder.wheel(120 if up else -120, horizontal, int(q[0]), int(q[1]), int(t))

    # ---- actions (ButtonAction)
    def _act_double_click(self, p, idx, press, keys):
        if press:
            for _ in range(2):
                self._fake(p, 1, True)
                self._fake(p, 1, False)

    def _act_copy(self, p, idx, press, keys):
        if press:
            self.send_keys("Ctrl+C")

    def _act_paste(self, p, idx, press, keys):
        if press:
            self.send_keys("Ctrl+V")

    def _act_cut(self, p, idx, press, keys):
        if press:
            self.send_keys("Ctrl+X")

    def _act_undo(self, p, idx, press, keys):
        if press:
            self.send_keys("Ctrl+Z")

    def _act_redo(self, p, idx, press, keys):
        if press:
            self.send_keys("Ctrl+Y")

    def _act_keys(self, p, idx, press, keys):
        if press and keys:
            self.send_keys(keys)

    def _act_disabled(self, p, idx, press, keys):
        pass

    def _act_drag_lock(self, p, idx, press, keys):
        if press:
            p.drag_lock = not p.drag_lock
            self._fake(p, 1, p.drag_lock)
            self._emit("drag_lock", p, p.drag_lock)

    def _act_precision(self, p, idx, press, keys):
        self.set_precision(p, press)

    def _act_autoscroll(self, p, idx, press, keys):
        q = self.x.query_pointer(p.master)
        if press:
            if not q:
                return
            p.autoscroll = {"x": q[0], "y": q[1], "start": now_ms(), "held": True, "moved": False,
                            "acc": [0.0, 0.0], "button": idx}
            self._emit("autoscroll", p, (q[0], q[1]))
        elif p.autoscroll and p.autoscroll["button"] == idx:
            a = p.autoscroll
            if a["moved"] or now_ms() - a["start"] > 400:
                self._end_autoscroll(p)
            else:
                a["held"] = False  # a click: scrolls until the next click

    def _end_autoscroll(self, p):
        p.autoscroll = None
        self._emit("autoscroll", p, None)

    def _act_gesture(self, p, idx, press, keys):
        q = self.x.query_pointer(p.master)
        if press:
            if not q:
                return
            tr = gesture.Tracker()
            tr.begin(q[0], q[1])
            p.gesture = (idx, tr)
            return
        if not p.gesture or p.gesture[0] != idx:
            return
        tr = p.gesture[1]
        if q:
            tr.add(q[0], q[1], p.cfg["gestures"]["minStroke"])
        strokes = tr.end()
        p.gesture = None
        self._emit("gesture", p, None, strokes)
        if not strokes:
            if tr.traveled < 8:
                # no gesture: the button's own click
                self._fake(p, X_BUTTON[idx], True)
                self._fake(p, X_BUTTON[idx], False)
            return
        action = gesture.action_for(p.cfg["gestures"]["bindings"], strokes)
        if action:
            self.run_command(p, action)

    def _act_auto_click_hold(self, p, idx, press, keys):
        if press:
            self.start_auto_click(p, held=idx)
        elif p.player_held == idx:
            self.stop_player(p)

    def _act_auto_click_toggle(self, p, idx, press, keys):
        if press:
            self.toggle_auto_click(p)

    def _act_macro(self, p, idx, press, keys):
        if press:
            i = macro.find_macro(p.cfg["macro"]["macros"], keys)
            if i >= 0:
                self.toggle_macro(p, i)

    # ------------------------------------------------------------------ output
    def _fake(self, p, xbutton, press):
        dev = p.xtest if p.xtest else self.core_xtest
        self.x.fake_button(dev, xbutton, press)

    def send_keys(self, combo):
        h = hotkey.parse(combo)
        if not h.valid():
            return
        codes = []
        for on, sym in ((h.ctrl, "Control_L"), (h.alt, "Alt_L"), (h.shift, "Shift_L"), (h.win, "Super_L")):
            if on:
                c = self.x.keycode(sym)
                if c:
                    codes.append(c)
        kc = self.x.keycode(h.keysym_name())
        if not kc:
            return
        for c in codes:
            self.x.fake_key(c, True)
        self.x.fake_key(kc, True)
        self.x.fake_key(kc, False)
        for c in reversed(codes):
            self.x.fake_key(c, False)

    def type_text(self, text):
        shift = self.x.keycode("Shift_L")
        for ch in text[:2000]:
            got, ks = self.x.keycode_for_char(ch)
            if got:
                kc, shifted = got
            else:
                if not self.typing_spare:
                    self.typing_spare = self.x.spare_keycode()
                if not self.typing_spare:
                    continue
                kc, shifted = self.typing_spare, False
                self.x.set_keysym(kc, ks)
            if shifted:
                self.x.fake_key(shift, True)
            self.x.fake_key(kc, True)
            self.x.fake_key(kc, False)
            if shifted:
                self.x.fake_key(shift, False)
            if not got:
                self.x.sync()
        if self.typing_spare:
            self.x.set_keysym(self.typing_spare, 0)

    def run_command(self, p, action):
        """A gesture action: a key combination or one of the "!" commands."""
        if not action.startswith("!"):
            self.send_keys(action)
            return
        w = self.x.toplevel_of(self.x.window_under(p.master)) if p.master else 0
        w = w or self.x.active_window()
        if action == "!minimize" and w:
            self.x.iconify(w)
        elif action == "!maximize" and w:
            add_toggle = 2
            self.x.send_wm_message(w, "_NET_WM_STATE", [add_toggle, self.x.atom("_NET_WM_STATE_MAXIMIZED_VERT"),
                                                        self.x.atom("_NET_WM_STATE_MAXIMIZED_HORZ"), 1, 0])
        elif action == "!close" and w:
            self.x.send_wm_message(w, "_NET_CLOSE_WINDOW", [0, 1, 0, 0, 0])
        elif action == "!desktop":
            cur = self.x.window_prop(self.x.root, "_NET_SHOWING_DESKTOP")
            self.x.send_wm_message(self.x.root, "_NET_SHOWING_DESKTOP", [0 if cur and cur[0] else 1, 0, 0, 0, 0])
        elif action == "!switch":
            self.send_keys("Alt+Tab")

    # ------------------------------------------------------------------ automation
    def start_auto_click(self, p, held=-1):
        if not p.master:
            return
        ac = p.cfg["macro"]["autoClick"]
        self.stop_player(p)
        pl = macro.Player()
        pl.start(macro.auto_click_steps(ac), ac["count"], 100, int(now_ms()), seed=int(time.time()) & 0xFFFFFFFF)
        self._start_player(p, pl, "auto", -1)
        p.player_held = held

    def toggle_auto_click(self, p):
        if p.player and p.player_kind == "auto":
            self.stop_player(p)
        else:
            self.start_auto_click(p)

    def toggle_macro(self, p, index):
        if p.player and p.player_kind == "macro" and p.player_macro == index:
            self.stop_player(p)
            return
        m = p.cfg["macro"]["macros"][index]
        r = macro.parse(m["script"])
        if not r.ok:
            self._emit("warning", macro.error_text(r))
            return
        self.stop_player(p)
        pl = macro.Player()
        pl.start(r.steps, m["repeat"], m["speed"], int(now_ms()), seed=int(time.time()) & 0xFFFFFFFF)
        self._start_player(p, pl, "macro", index)

    def _start_player(self, p, pl, kind, index):
        p.player = pl
        p.player_kind = kind
        p.player_macro = index
        p.player_started = now_ms()
        p.player_moved = 0.0
        p.player_held = -1
        p.player_down = set()
        q = self.x.query_pointer(p.master)
        p.player_origin = (q[0], q[1]) if q else (0, 0)
        self._emit("automation", p)

    def stop_player(self, p):
        if not p.player:
            return
        for b in list(getattr(p, "player_down", ())):
            self._fake(p, X_BUTTON[b], False)
        p.player_down = set()
        p.player = None
        p.player_kind = ""
        p.player_macro = -1
        p.player_held = -1
        self._emit("automation", p)

    def stop_all_automation(self):
        for p in self.pointers.values():
            self.stop_player(p)
            if p.autoscroll:
                self._end_autoscroll(p)
            if p.drag_lock and self.x:
                self._fake(p, 1, False)
                p.drag_lock = False
        if self.recording:
            self.stop_recording()

    def _run_players(self, t):
        for p in list(self.pointers.values()):
            pl = p.player
            if not pl or not p.master:
                continue
            for _ in range(64):
                s = pl.next(int(t))
                if s is None:
                    break
                self._do_step(p, s)
            if not pl.running and p.player is pl:
                self.stop_player(p)

    def _do_step(self, p, s):
        op = s.op
        if op in ("click", "down", "up"):
            xb = X_BUTTON[s.button]
            if op == "click":
                for _ in range(max(1, s.a)):
                    self._fake(p, xb, True)
                    self._fake(p, xb, False)
            else:
                self._fake(p, xb, op == "down")
                (p.player_down.add if op == "down" else p.player_down.discard)(s.button)
        elif op == "move":
            self.x.warp(p.master, *geometry.clamp(geometry.rects(self.monitors), s.a, s.b))
        elif op == "moveby":
            q = self.x.query_pointer(p.master)
            if q:
                self.x.warp(p.master, *geometry.clamp(geometry.rects(self.monitors), q[0] + s.a, q[1] + s.b))
        elif op == "center":
            q = self.x.query_pointer(p.master)
            rs = geometry.rects(self.monitors)
            r = (q and geometry.monitor_at(rs, q[0], q[1])) or (rs[0] if rs else None)
            if r:
                self.x.warp(p.master, r.x + r.w // 2, r.y + r.h // 2)
        elif op == "back":
            self.x.warp(p.master, *p.player_origin)
        elif op in ("wheel", "hwheel"):
            if op == "wheel":
                xb = WHEEL_UP if s.a > 0 else WHEEL_DOWN
            else:
                xb = WHEEL_RIGHT if s.a > 0 else WHEEL_LEFT
            for _ in range(min(100, abs(s.a))):
                self._fake(p, xb, True)
                self._fake(p, xb, False)
        elif op == "keys":
            self.send_keys(s.text)
        elif op == "text":
            self.type_text(s.text)
        p.dirty = True

    # ---- recording
    def start_recording(self, key):
        p = self.pointers.get(key)
        if not p or not p.master:
            return False
        self.stop_recording()
        q = self.x.query_pointer(p.master)
        self.recording = key
        self.recorder.start(int(now_ms()), int(q[0]) if q else 0, int(q[1]) if q else 0)
        self._emit("recording", key, True)
        return True

    def stop_recording(self):
        if not self.recording:
            return ""
        key = self.recording
        self.recording = ""
        script = self.recorder.finish(int(now_ms()))
        self._emit("recording", key, False)
        self._emit("recorded", key, script)
        return script

    # ------------------------------------------------------------------ hotkeys
    def grab_hotkeys(self):
        self.ungrab_hotkeys()
        if not self.x:
            return
        g = self.g
        wanted = []
        for field, action, feature in GLOBAL_HOTKEYS:
            if feature and not self.feature(feature):
                continue
            if action != "toggle" and not self.enabled:
                continue
            wanted.append((g.get(field, ""), (action, None)))
        if self.enabled and self.feature("macros"):
            for key, index, combo in macro.macro_hotkeys(self.cfg):
                wanted.append((combo, ("macro", (key, index))))
        wanted.extend(self.extra_hotkeys)
        self.hotkey_errors = []
        for combo, act in wanted:
            h = hotkey.parse(combo)
            if not h.valid():
                continue
            kc = self.x.keycode(h.keysym_name())
            if not kc:
                continue
            mods = (MOD_CTRL if h.ctrl else 0) | (MOD_ALT if h.alt else 0) | (MOD_SHIFT if h.shift else 0) \
                | (MOD_SUPER if h.win else 0)
            if (kc, mods) in self.hotkeys:
                continue
            self.x.errors.clear()
            self.x.grab_key(kc, mods)
            if self.x.sync():
                self.hotkey_errors.append(hotkey.format(h))
                self.x.ungrab_key(kc, mods)
                continue
            self.hotkeys[(kc, mods)] = act
        if self.hotkey_errors:
            self._emit("warning", T("次のホットキーは他のアプリが使っているため登録できませんでした: %1",
                                    ", ".join(self.hotkey_errors)))

    def ungrab_hotkeys(self):
        if self.x:
            for kc, mods in self.hotkeys:
                self.x.ungrab_key(kc, mods)
            self.x.flush()
        self.hotkeys = {}

    def _on_hotkey(self, keycode, state):
        mods = state & (MOD_CTRL | MOD_ALT | MOD_SHIFT | MOD_SUPER)
        act = self.hotkeys.get((keycode, mods))
        if not act:
            return
        name, arg = act
        if name == "macro":
            key, index = arg
            p = self.pointers.get(key)
            if p and p.master:
                if index < 0:
                    self.toggle_auto_click(p)
                elif index < len(p.cfg["macro"]["macros"]):
                    self.toggle_macro(p, index)
            return
        if name == "macro-stop":
            self.stop_all_automation()
            return
        if name == "gather":
            self.gather()
            return
        if name == "lock-others":
            self.toggle_lock_others()
            return
        self._emit("hotkey", name)

    def toggle_lock_others(self):
        """Stops the clicks of every pointer but the priority ones (as on Windows)."""
        if not self.feature("priority"):
            return
        self.locked = not self.locked
        self.lock_owner = ""
        if self.locked and not any(p.cfg["assist"]["priority"] for p in self.pointers.values()):
            used = [p for p in self.pointers.values() if p.master and not self._is_native(p)]
            if used:
                self.lock_owner = max(used, key=lambda p: p.last_input).key
        self._blocking(now_ms())
        self._emit("lock", self.locked)

    # ------------------------------------------------------------------ gather / summon
    def gather(self):
        q = self.x.query_pointer(self.core_ptr)
        if not q:
            return
        others = [p for p in self.pointers.values() if p.own and p.master]
        rs = geometry.rects(self.monitors)
        for p, (x, y) in zip(others, geometry.spread_around(q[0], q[1], len(others), 70)):
            self.x.warp(p.master, *geometry.clamp(rs, x, y))
            p.dirty = True

    def summon(self, key):
        p = self.pointers.get(key)
        q = self.x.query_pointer(self.core_ptr) if self.x else None
        if p and p.master and q and p.master != self.core_ptr:
            self.x.warp(p.master, *geometry.clamp(geometry.rects(self.monitors), q[0] + 40, q[1] + 40))
            p.dirty = True
            self._emit("flash", p)

    def position(self, p):
        if not p.master or not self.x:
            return None
        q = self.x.query_pointer(p.master)
        return (q[0], q[1]) if q else None

    # ------------------------------------------------------------------ cursor hiding (auto-hide)
    def _hide_cursor(self, p):
        w = self.x.window_under(p.master) or self.x.root
        if self.x.define_cursor(p.master, w, self.x.invisible_cursor()):
            p.hidden_window = w
            self._emit("hidden", p, True)

    def _show_cursor(self, p):
        if p.hidden_window and self.x:
            self.x.undefine_cursor(p.master, p.hidden_window)
        p.hidden_window = 0
        self._emit("hidden", p, False)

    # ------------------------------------------------------------------ timer
    IDLE_AFTER_MS = 1000

    def idle(self):
        """Nothing for tick() to do often: no input for a second, no automation, no
        gamepad, no button held, no autoscroll, gesture or dwell. The application then
        calls tick() rarely, as the Windows version stops its timers when idle."""
        t = now_ms()
        if self.rescan_due or self.recording or t - getattr(self, "last_event", 0) < self.IDLE_AFTER_MS:
            return False
        if self.enabled and self.feature("gamepad") and self.g["gamepadEnabled"]:
            return False
        for p in self.pointers.values():
            if p.player or p.dirty or p.buttons or p.autoscroll or p.gesture or (p.dwell and not p.dwell[3]):
                return False
        return True

    def tick(self):
        """Called about every 15 ms (every half second when idle): positions, timers, automation."""
        if not self.x:
            return
        t = now_ms()
        dt = min(0.05, max(0.0, (t - self.last_tick) / 1000.0))
        self.last_tick = t
        if self.rescan_due:
            self.rescan()
        self._run_players(t)
        self._blocking(t)
        self._gamepads(t, dt)
        for p in list(self.pointers.values()):
            if not p.master:
                continue
            if p.dirty or p.autoscroll or p.gesture or (p.dwell and not p.dwell[3]):
                q = self.x.query_pointer(p.master)
                if q:
                    p.x, p.y = q[0], q[1]
                    if self.recording == p.key:
                        self.recorder.move(int(q[0]), int(q[1]), int(t))
                if p.dirty:
                    self._emit("moved", p)
                p.dirty = False
            if p.autoscroll:
                self._autoscroll_tick(p, dt)
            if p.gesture:
                idx, tr = p.gesture
                tr.add(p.x, p.y, p.cfg["gestures"]["minStroke"])
                if p.cfg["gestures"]["showTrail"]:
                    self._emit("gesture", p, tr.path, tr.strokes)
            self._dwell_tick(p, t)
            a = p.cfg["assist"]["autoHideMs"]
            if a > 0 and self.feature("auto-hide") and not p.hidden_window and p.last_move \
                    and t - p.last_move > a and not p.buttons and not self._is_native(p):
                self._hide_cursor(p)
        # unplugged mice: their master goes after a while
        for key, p in list(self.pointers.items()):
            if not p.present and p.own and p.gone_since and t - p.gone_since > MASTER_GRACE_MS:
                self._remove_master(p)
                self._emit("pointers_changed")
        if t - self.confine_check > 500:
            self.confine_check = t
            mons = self.x.monitors()
            if [(m.name, m.x, m.y, m.width, m.height) for m in mons] != \
                    [(m.name, m.x, m.y, m.width, m.height) for m in self.monitors]:
                self.rescan_due = True
            for p in self.pointers.values():
                if p.master and p.cfg["target"]["mode"] == "fixed" and p.cfg["target"]["confine"]:
                    self._apply_barriers(p)
        self.record.save()

    def _autoscroll_tick(self, p, dt):
        a = p.autoscroll
        dx, dy = p.x - a["x"], p.y - a["y"]
        dead = 10.0
        if abs(dx) > dead or abs(dy) > dead:
            a["moved"] = True
        speed = p.cfg["buttons"]["autoscrollSpeed"] / 100.0
        for axis, d, neg, pos in ((1, dy, WHEEL_UP, WHEEL_DOWN), (0, dx, WHEEL_LEFT, WHEEL_RIGHT)):
            mag = max(0.0, abs(d) - dead)
            a["acc"][axis] += mag * 0.12 * speed * dt * (1 if d > 0 else -1)
            while abs(a["acc"][axis]) >= 1.0:
                step = 1 if a["acc"][axis] > 0 else -1
                a["acc"][axis] -= step
                self._fake(p, pos if step > 0 else neg, True)
                self._fake(p, pos if step > 0 else neg, False)

    def _dwell_tick(self, p, t):
        if not (self.feature("dwell-click") and p.cfg["assist"]["dwellClick"]) or p.blocked:
            if p.dwell:
                p.dwell = None
                self._emit("dwell", p, None)
            return
        r = p.cfg["assist"]["dwellRadius"]
        d = p.dwell
        if d is None or (p.x - d[0]) ** 2 + (p.y - d[1]) ** 2 > r * r:
            moved = d is not None
            p.dwell = [p.x, p.y, t, not moved]
            self._emit("dwell", p, None)
            return
        if d[3]:
            return
        frac = (t - d[2]) / p.cfg["assist"]["dwellMs"]
        if frac >= 1.0:
            d[3] = True
            self._emit("dwell", p, None)
            self._fake(p, 1, True)
            self._fake(p, 1, False)
            if p.cfg["assist"]["sound"] != "off" and self.feature("click-sounds"):
                sound.play(p.cfg)
            if p.cfg["highlight"]["onClick"]:
                self._emit("ripple", p, 0)
        else:
            self._emit("dwell", p, frac)

    def _blocking(self, t):
        """Who may click right now (priority pointer, lock, pen priority)."""
        g = self.g
        prio_active = self.feature("priority") and (self.locked or t < self.priority_until)
        pen_active = t < self.pen_until
        pen_block = self.feature("pen-priority") and g["penBlocksMouseClicks"] and pen_active
        changed = []
        for p in self.pointers.values():
            if not p.master or self._is_native(p):
                want = False
            else:
                is_prio = self.feature("priority") and (p.cfg["assist"]["priority"] or p.key == self.lock_owner)
                want = (prio_active and not is_prio) or pen_block
            if want != p.blocked:
                p.blocked = want
                changed.append(p)
        for p in changed:
            devs = {d.id: d for d in self.x.devices()}
            for s in p.slaves:
                self._apply_button_map(p, s, self.x.list_props(s), devs)
        # MappingBusy: maps not applied yet are retried
        for p in self.pointers.values():
            if p.master and p.slaves and any((s, "map") not in p.applied for s in p.slaves) and not p.buttons:
                devs = {d.id: d for d in self.x.devices()}
                for s in p.slaves:
                    if (s, "map") not in p.applied:
                        self._apply_button_map(p, s, self.x.list_props(s), devs)
        # palm rejection: touch screens are off while a pen is used
        want_off = self.feature("touch-options") and g["palmRejection"] and pen_active
        if want_off != self.palm_off:
            self.palm_off = want_off
            devs = {d.id: d for d in self.x.devices()}
            for p in self.pointers.values():
                if p.kind != "touchscreen":
                    continue
                for s in p.slaves:
                    d = devs.get(s)
                    if d:
                        self.record.set_disabled(d.name, want_off)
                        self.x.set_prop(s, P_ENABLED, [0 if want_off else 1])
        self.pen_blocking = pen_active

    # ------------------------------------------------------------------ gamepads
    def _gamepads(self, t, dt):
        g = self.g
        if not (self.enabled and self.feature("gamepad") and g["gamepadEnabled"]):
            if self.pads.pads:
                self.pads.close()
                for key in [k for k in self.pointers if k.startswith("gamepad:")]:
                    self._drop_pad_pointer(key)
            return
        if t - self.pad_probe > 2000:
            self.pad_probe = t
            if self.pads.probe():
                live = {pad.key for pad in self.pads.pads.values()}
                for key in [k for k in self.pointers if k.startswith("gamepad:") and k not in live]:
                    self._drop_pad_pointer(key)
        presses = self.pads.read()
        for pad in self.pads.pads.values():
            lx, ly = pad.stick(gamepad.AXIS_LX, g["gamepadDeadzone"]), pad.stick(gamepad.AXIS_LY, g["gamepadDeadzone"])
            rx, ry = pad.stick(gamepad.AXIS_RX, g["gamepadDeadzone"]), pad.stick(gamepad.AXIS_RY, g["gamepadDeadzone"])
            mine = [pr for pr in presses if pr[0] is pad]
            if not (lx or ly or rx or ry or mine) and pad.key not in self.pointers:
                continue
            p = self._pad_pointer(pad)
            if not p or not p.master or not p.cfg["enabled"]:
                continue
            if lx or ly:
                speed = 1500.0 * g["gamepadSpeed"]
                self._move_software_raw(p, lx * speed * dt, ly * speed * dt)
                p.last_move = t
                p.dirty = True
                if p.hidden_window:
                    self._show_cursor(p)
            pad.wheel += -ry * 1500.0 * dt
            pad.hwheel += rx * 1500.0 * dt
            for attr, up, down in (("wheel", WHEEL_UP, WHEEL_DOWN), ("hwheel", WHEEL_RIGHT, WHEEL_LEFT)):
                v = getattr(pad, attr)
                while abs(v) >= 120.0:
                    xb = up if v > 0 else down
                    self._fake(p, xb, True)
                    self._fake(p, xb, False)
                    v -= 120.0 if v > 0 else -120.0
                setattr(pad, attr, v)
            for _, idx, down in mine:
                self.on_button(p, idx, down, inject=True)

    def _pad_pointer(self, pad):
        p = self.pointers.get(pad.key)
        if p is None:
            if pad.key not in self.cfg["pointers"]:
                n = len([k for k in self.cfg["pointers"] if k.startswith("gamepad:")])
                self.cfg["pointers"][pad.key] = config.make_default_pointer(len(self.cfg["pointers"]), "gamepad",
                                                                            pad.name or T("ゲームパッド"))
                self.cfg["pointers"][pad.key]["name"] = "%s %d" % (T("ゲームパッド"), n + 1)
                self._emit("config_changed")
            p = self.pointers[pad.key] = Pointer(pad.key, self.cfg["pointers"][pad.key])
        p.pad = pad
        p.present = True
        if not p.own and self.enabled and p.cfg["enabled"]:
            p.last_input = now_ms()
            self._create_master(p)
            if p.master:
                self._apply_barriers(p)
            self._emit("pointers_changed")
        return p

    def _drop_pad_pointer(self, key):
        p = self.pointers.pop(key, None)
        if p:
            self.stop_player(p)
            self._clear_barriers(key)
            self._remove_master(p)
            self._emit("pointers_changed")

    def _move_software_raw(self, p, dx, dy):
        p.frac[0] += dx
        p.frac[1] += dy
        ix, iy = int(p.frac[0]), int(p.frac[1])
        if not ix and not iy:
            return
        p.frac[0] -= ix
        p.frac[1] -= iy
        q = self.x.query_pointer(p.master)
        if not q:
            return
        rs = geometry.allowed_rects(self.monitors, p.cfg["display"]["monitors"])
        tx, ty = q[0] + ix, q[1] + iy
        if self.feature("screen-edges") and p.cfg["display"]["edgeMode"] == "wrap":
            w = geometry.wrap(rs, q[0], q[1], ix, iy)
            if w:
                tx, ty = w
        self.x.warp(p.master, *geometry.clamp(rs, tx, ty))

    # ------------------------------------------------------------------ device test
    def _test_event(self, p, ev):
        e = {"key": p.key, "name": p.name, "kind": p.kind}
        if ev.kind == "raw_motion":
            e.update(type="motion", dx=ev.dx, dy=ev.dy, values=dict(ev.values))
        else:
            e.update(type="button", button=ev.detail, press=ev.press)
        self.test_listener(e)

    def _test_key(self, ev):
        for kd in self.keyboard_devices:
            if ev.device in kd.keyboards:
                self.test_listener({"key": kd.key, "name": kd.name, "kind": "keyboard", "type": "key",
                                    "keycode": ev.detail, "press": ev.press,
                                    "keyname": self.x.keysym_name(ev.detail)})
                return

    # ------------------------------------------------------------------ status
    def pointer_list(self):
        """Pointers for the settings window: (key, settings, status text)."""
        out = []
        for key in self.cfg["pointers"]:
            p = self.pointers.get(key)
            if p is None:
                status = T("未接続")
            elif not p.present:
                status = T("取り外し中")
            elif not self.enabled:
                status = T("停止中")
            elif not p.cfg["enabled"]:
                status = T("使わない")
            elif self._is_native(p):
                status = T("システムのポインタ")
            elif key == self.main_key:
                status = T("メイン（システムのポインタ）")
            elif p.own:
                status = T("専用ポインタ")
            else:
                status = T("未使用（動かすと専用ポインタになります）")
            out.append((key, self.cfg["pointers"][key], status))
        return out

    def environment(self):
        if not self.x:
            return {}
        return {"xi": "%d.%d" % self.x.xi_version, "barriers": self.x.has_barriers,
                "monitors": [(m.name, m.x, m.y, m.width, m.height) for m in self.monitors],
                "session": os.environ.get("XDG_SESSION_TYPE", ""), "desktop": os.environ.get("XDG_CURRENT_DESKTOP", "")}
