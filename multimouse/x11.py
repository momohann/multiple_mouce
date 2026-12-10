"""ctypes bindings for the parts of Xlib, XInput 2, XFixes, XRandR and XTest that
MultiMouse uses. One Display connection, used only from the GLib main loop thread.

Multi-pointer X (MPX, XInput 2) gives every master pointer its own cursor, focus
and buttons, so the program only arranges the device hierarchy and draws markers;
the X server moves and clicks each pointer itself.
"""
from __future__ import annotations

import ctypes
import ctypes.util
from ctypes import (CFUNCTYPE, POINTER, Structure, Union, byref, c_char_p, c_double, c_float, c_int, c_long,
                    c_uint, c_ubyte, c_ulong, c_void_p, cast)
from dataclasses import dataclass, field


def _load(name: str, soname: str):
    path = ctypes.util.find_library(name) or soname
    return ctypes.CDLL(path)


try:
    xlib = _load("X11", "libX11.so.6")
    xi = _load("Xi", "libXi.so.6")
    xfixes = _load("Xfixes", "libXfixes.so.3")
    xrandr = _load("Xrandr", "libXrandr.so.2")
    xtst = _load("Xtst", "libXtst.so.6")
except OSError as e:  # pragma: no cover - reported by the app
    raise ImportError(f"X11 libraries are missing: {e}") from e

Window = c_ulong
Atom = c_ulong
Time = c_ulong
XID = c_ulong

# --- constants -------------------------------------------------------------
GenericEvent = 35
KeyPress = 2
KeyRelease = 3
PropertyNotify = 28
GrabModeAsync = 1
AnyPropertyType = 0
PropModeReplace = 0
XA_ATOM = 4
XA_CARDINAL = 6
XA_INTEGER = 19
XA_STRING = 31
XA_WINDOW = 33
PropertyChangeMask = 1 << 22

XIAllDevices = 0
XIAllMasterDevices = 1
XIMasterPointer = 1
XIMasterKeyboard = 2
XISlavePointer = 3
XISlaveKeyboard = 4
XIFloatingSlave = 5

XIAddMaster = 1
XIRemoveMaster = 2
XIAttachSlave = 3
XIDetachSlave = 4
XIAttachToMaster = 1
XIFloating = 2

XIKeyClass = 0
XIButtonClass = 1
XIValuatorClass = 2
XIScrollClass = 3
XITouchClass = 8
XIDirectTouch = 1
XIModeAbsolute = 1
PRESSURE_LABEL = "Abs Pressure"  # the valuator label X drivers give a pen's pressure axis

XI_DeviceChanged = 1
XI_KeyPress = 2
XI_KeyRelease = 3
XI_ButtonPress = 4
XI_ButtonRelease = 5
XI_Motion = 6
XI_HierarchyChanged = 11
XI_PropertyEvent = 12
XI_RawKeyPress = 13
XI_RawKeyRelease = 14
XI_RawButtonPress = 15
XI_RawButtonRelease = 16
XI_RawMotion = 17
XI_RawTouchBegin = 22
XI_RawTouchUpdate = 23
XI_RawTouchEnd = 24
XI_BarrierHit = 25
XI_BarrierLeave = 26
XI_LASTEVENT = XI_BarrierLeave

XIMasterAdded = 1 << 0
XIMasterRemoved = 1 << 1
XISlaveAdded = 1 << 2
XISlaveRemoved = 1 << 3
XISlaveAttached = 1 << 4
XISlaveDetached = 1 << 5
XIDeviceEnabled = 1 << 6
XIDeviceDisabled = 1 << 7

BarrierPositiveX = 1
BarrierPositiveY = 2
BarrierNegativeX = 4
BarrierNegativeY = 8

ShiftMask = 1
LockMask = 2
ControlMask = 4
Mod1Mask = 8  # Alt
Mod2Mask = 16  # NumLock (usually)
Mod4Mask = 64  # Super


# --- structures ------------------------------------------------------------
class XErrorEvent(Structure):
    _fields_ = [("type", c_int), ("display", c_void_p), ("resourceid", XID), ("serial", c_ulong),
                ("error_code", c_ubyte), ("request_code", c_ubyte), ("minor_code", c_ubyte)]


class XEvent(Union):
    _fields_ = [("type", c_int), ("pad", c_long * 24)]


class XKeyEvent(Structure):
    _fields_ = [("type", c_int), ("serial", c_ulong), ("send_event", c_int), ("display", c_void_p),
                ("window", Window), ("root", Window), ("subwindow", Window), ("time", Time),
                ("x", c_int), ("y", c_int), ("x_root", c_int), ("y_root", c_int),
                ("state", c_uint), ("keycode", c_uint), ("same_screen", c_int)]


class XPropertyEvent(Structure):
    _fields_ = [("type", c_int), ("serial", c_ulong), ("send_event", c_int), ("display", c_void_p),
                ("window", Window), ("atom", Atom), ("time", Time), ("state", c_int)]


class XGenericEventCookie(Structure):
    _fields_ = [("type", c_int), ("serial", c_ulong), ("send_event", c_int), ("display", c_void_p),
                ("extension", c_int), ("evtype", c_int), ("cookie", c_uint), ("data", c_void_p)]


class XIEventMask(Structure):
    _fields_ = [("deviceid", c_int), ("mask_len", c_int), ("mask", POINTER(c_ubyte))]


class XIButtonState(Structure):
    _fields_ = [("mask_len", c_int), ("mask", POINTER(c_ubyte))]


class XIValuatorState(Structure):
    _fields_ = [("mask_len", c_int), ("mask", POINTER(c_ubyte)), ("values", POINTER(c_double))]


class XIModifierState(Structure):
    _fields_ = [("base", c_int), ("latched", c_int), ("locked", c_int), ("effective", c_int)]


XIGroupState = XIModifierState


class XIAnyClassInfo(Structure):
    _fields_ = [("type", c_int), ("sourceid", c_int)]


class XIButtonClassInfo(Structure):
    _fields_ = [("type", c_int), ("sourceid", c_int), ("num_buttons", c_int), ("labels", POINTER(Atom)),
                ("state", XIButtonState)]


class XIValuatorClassInfo(Structure):
    _fields_ = [("type", c_int), ("sourceid", c_int), ("number", c_int), ("label", Atom), ("min", c_double),
                ("max", c_double), ("value", c_double), ("resolution", c_int), ("mode", c_int)]


class XITouchClassInfo(Structure):
    _fields_ = [("type", c_int), ("sourceid", c_int), ("mode", c_int), ("num_touches", c_int)]


class XIDeviceInfoC(Structure):
    _fields_ = [("deviceid", c_int), ("name", c_char_p), ("use", c_int), ("attachment", c_int),
                ("enabled", c_int), ("num_classes", c_int), ("classes", POINTER(POINTER(XIAnyClassInfo)))]


class XIAddMasterInfo(Structure):
    _fields_ = [("type", c_int), ("name", c_char_p), ("send_core", c_int), ("enable", c_int)]


class XIRemoveMasterInfo(Structure):
    _fields_ = [("type", c_int), ("deviceid", c_int), ("return_mode", c_int), ("return_pointer", c_int),
                ("return_keyboard", c_int)]


class XIAttachSlaveInfo(Structure):
    _fields_ = [("type", c_int), ("deviceid", c_int), ("new_master", c_int)]


class XIDetachSlaveInfo(Structure):
    _fields_ = [("type", c_int), ("deviceid", c_int)]


class XIAnyHierarchyChangeInfo(Union):
    _fields_ = [("type", c_int), ("add", XIAddMasterInfo), ("remove", XIRemoveMasterInfo),
                ("attach", XIAttachSlaveInfo), ("detach", XIDetachSlaveInfo)]


class XIRawEvent(Structure):
    _fields_ = [("type", c_int), ("serial", c_ulong), ("send_event", c_int), ("display", c_void_p),
                ("extension", c_int), ("evtype", c_int), ("time", Time), ("deviceid", c_int), ("sourceid", c_int),
                ("detail", c_int), ("flags", c_int), ("valuators", XIValuatorState), ("raw_values", POINTER(c_double))]


class XIDeviceEvent(Structure):
    _fields_ = [("type", c_int), ("serial", c_ulong), ("send_event", c_int), ("display", c_void_p),
                ("extension", c_int), ("evtype", c_int), ("time", Time), ("deviceid", c_int), ("sourceid", c_int),
                ("detail", c_int), ("root", Window), ("event", Window), ("child", Window), ("root_x", c_double),
                ("root_y", c_double), ("event_x", c_double), ("event_y", c_double), ("flags", c_int),
                ("buttons", XIButtonState), ("valuators", XIValuatorState), ("mods", XIModifierState),
                ("group", XIGroupState)]


class XIHierarchyInfo(Structure):
    _fields_ = [("deviceid", c_int), ("attachment", c_int), ("use", c_int), ("enabled", c_int), ("flags", c_int)]


class XIHierarchyEvent(Structure):
    _fields_ = [("type", c_int), ("serial", c_ulong), ("send_event", c_int), ("display", c_void_p),
                ("extension", c_int), ("evtype", c_int), ("time", Time), ("flags", c_int), ("num_info", c_int),
                ("info", POINTER(XIHierarchyInfo))]


class XIBarrierEvent(Structure):
    _fields_ = [("type", c_int), ("serial", c_ulong), ("send_event", c_int), ("display", c_void_p),
                ("extension", c_int), ("evtype", c_int), ("time", Time), ("deviceid", c_int), ("sourceid", c_int),
                ("event", Window), ("root", Window), ("root_x", c_double), ("root_y", c_double), ("dx", c_double),
                ("dy", c_double), ("dtime", c_int), ("flags", c_int), ("barrier", XID), ("eventid", c_uint)]


class XDevice(Structure):
    _fields_ = [("device_id", XID), ("num_classes", c_int), ("classes", c_void_p)]


class XRRMonitorInfo(Structure):
    _fields_ = [("name", Atom), ("primary", c_int), ("automatic", c_int), ("noutput", c_int), ("x", c_int),
                ("y", c_int), ("width", c_int), ("height", c_int), ("mwidth", c_int), ("mheight", c_int),
                ("outputs", POINTER(c_ulong))]


class XColor(Structure):
    _fields_ = [("pixel", c_ulong), ("red", ctypes.c_ushort), ("green", ctypes.c_ushort),
                ("blue", ctypes.c_ushort), ("flags", ctypes.c_char), ("pad", ctypes.c_char)]


class XClientMessageEvent(Structure):
    _fields_ = [("type", c_int), ("serial", c_ulong), ("send_event", c_int), ("display", c_void_p),
                ("window", Window), ("message_type", Atom), ("format", c_int), ("data", c_long * 5)]


class XWindowAttributes(Structure):
    _fields_ = [("x", c_int), ("y", c_int), ("width", c_int), ("height", c_int), ("border_width", c_int),
                ("depth", c_int), ("visual", c_void_p), ("root", Window), ("class_", c_int),
                ("bit_gravity", c_int), ("win_gravity", c_int), ("backing_store", c_int),
                ("backing_planes", c_ulong), ("backing_pixel", c_ulong), ("save_under", c_int),
                ("colormap", c_ulong), ("map_installed", c_int), ("map_state", c_int),
                ("all_event_masks", c_long), ("your_event_mask", c_long), ("do_not_propagate_mask", c_long),
                ("override_redirect", c_int), ("screen", c_void_p)]


ErrorHandler = CFUNCTYPE(c_int, c_void_p, POINTER(XErrorEvent))


def _sig(lib, name, restype, *argtypes):
    f = getattr(lib, name)
    f.restype = restype
    f.argtypes = list(argtypes)
    return f


_sig(xlib, "XOpenDisplay", c_void_p, c_char_p)
_sig(xlib, "XCloseDisplay", c_int, c_void_p)
_sig(xlib, "XDefaultRootWindow", Window, c_void_p)
_sig(xlib, "XConnectionNumber", c_int, c_void_p)
_sig(xlib, "XPending", c_int, c_void_p)
_sig(xlib, "XNextEvent", c_int, c_void_p, POINTER(XEvent))
_sig(xlib, "XFlush", c_int, c_void_p)
_sig(xlib, "XSync", c_int, c_void_p, c_int)
_sig(xlib, "XFree", c_int, c_void_p)
_sig(xlib, "XInternAtom", Atom, c_void_p, c_char_p, c_int)
_sig(xlib, "XGetAtomName", c_void_p, c_void_p, Atom)
_sig(xlib, "XQueryExtension", c_int, c_void_p, c_char_p, POINTER(c_int), POINTER(c_int), POINTER(c_int))
_sig(xlib, "XGetEventData", c_int, c_void_p, POINTER(XGenericEventCookie))
_sig(xlib, "XFreeEventData", None, c_void_p, POINTER(XGenericEventCookie))
_sig(xlib, "XSetErrorHandler", c_void_p, c_void_p)
_sig(xlib, "XStringToKeysym", c_ulong, c_char_p)
_sig(xlib, "XKeysymToString", c_char_p, c_ulong)
_sig(xlib, "XKeysymToKeycode", c_ubyte, c_void_p, c_ulong)
_sig(xlib, "XkbKeycodeToKeysym", c_ulong, c_void_p, c_ubyte, c_int, c_int)
_sig(xlib, "XGrabKey", c_int, c_void_p, c_int, c_uint, Window, c_int, c_int, c_int)
_sig(xlib, "XUngrabKey", c_int, c_void_p, c_int, c_uint, Window)
_sig(xlib, "XQueryKeymap", c_int, c_void_p, POINTER(c_ubyte * 32))
_sig(xlib, "XSelectInput", c_int, c_void_p, Window, c_long)
_sig(xlib, "XGetWindowProperty", c_int, c_void_p, Window, Atom, c_long, c_long, c_int, Atom, POINTER(Atom),
     POINTER(c_int), POINTER(c_ulong), POINTER(c_ulong), POINTER(c_void_p))
_sig(xlib, "XGetWindowAttributes", c_int, c_void_p, Window, POINTER(XWindowAttributes))
_sig(xlib, "XTranslateCoordinates", c_int, c_void_p, Window, Window, c_int, c_int, POINTER(c_int),
     POINTER(c_int), POINTER(Window))
_sig(xlib, "XDisplayWidth", c_int, c_void_p, c_int)
_sig(xlib, "XDisplayHeight", c_int, c_void_p, c_int)
_sig(xlib, "XDefaultScreen", c_int, c_void_p)

_sig(xlib, "XCreateBitmapFromData", c_ulong, c_void_p, Window, c_char_p, c_uint, c_uint)
_sig(xlib, "XCreatePixmapCursor", c_ulong, c_void_p, c_ulong, c_ulong, POINTER(XColor), POINTER(XColor), c_uint,
     c_uint)
_sig(xlib, "XFreePixmap", c_int, c_void_p, c_ulong)
_sig(xlib, "XSendEvent", c_int, c_void_p, Window, c_int, c_long, POINTER(XEvent))
_sig(xlib, "XIconifyWindow", c_int, c_void_p, Window, c_int)
_sig(xlib, "XQueryTree", c_int, c_void_p, Window, POINTER(Window), POINTER(Window), POINTER(POINTER(Window)),
     POINTER(c_uint))
_sig(xlib, "XDisplayKeycodes", c_int, c_void_p, POINTER(c_int), POINTER(c_int))
_sig(xlib, "XGetKeyboardMapping", POINTER(c_ulong), c_void_p, c_ubyte, c_int, POINTER(c_int))
_sig(xlib, "XChangeKeyboardMapping", c_int, c_void_p, c_int, c_int, POINTER(c_ulong), c_int)
_sig(xi, "XISetFocus", c_int, c_void_p, c_int, Window, Time)
_sig(xi, "XIDefineCursor", c_int, c_void_p, c_int, Window, c_ulong)
_sig(xi, "XIUndefineCursor", c_int, c_void_p, c_int, Window)
_sig(xi, "XIQueryVersion", c_int, c_void_p, POINTER(c_int), POINTER(c_int))
_sig(xi, "XIQueryDevice", POINTER(XIDeviceInfoC), c_void_p, c_int, POINTER(c_int))
_sig(xi, "XIFreeDeviceInfo", None, POINTER(XIDeviceInfoC))
_sig(xi, "XIChangeHierarchy", c_int, c_void_p, POINTER(XIAnyHierarchyChangeInfo), c_int)
_sig(xi, "XISelectEvents", c_int, c_void_p, Window, POINTER(XIEventMask), c_int)
_sig(xi, "XIWarpPointer", c_int, c_void_p, c_int, Window, Window, c_double, c_double, c_uint, c_uint, c_double,
     c_double)
_sig(xi, "XIQueryPointer", c_int, c_void_p, c_int, Window, POINTER(Window), POINTER(Window), POINTER(c_double),
     POINTER(c_double), POINTER(c_double), POINTER(c_double), POINTER(XIButtonState), POINTER(XIModifierState),
     POINTER(XIGroupState))
_sig(xi, "XIListProperties", POINTER(Atom), c_void_p, c_int, POINTER(c_int))
_sig(xi, "XIGetProperty", c_int, c_void_p, c_int, Atom, c_long, c_long, c_int, Atom, POINTER(Atom),
     POINTER(c_int), POINTER(c_ulong), POINTER(c_ulong), POINTER(c_void_p))
_sig(xi, "XIChangeProperty", None, c_void_p, c_int, Atom, Atom, c_int, c_int, c_void_p, c_int)
_sig(xi, "XIGetClientPointer", c_int, c_void_p, Window, POINTER(c_int))
_sig(xi, "XISetClientPointer", c_int, c_void_p, Window, c_int)
_sig(xi, "XIBarrierReleasePointer", None, c_void_p, c_int, XID, c_uint)
_sig(xi, "XOpenDevice", POINTER(XDevice), c_void_p, XID)
_sig(xi, "XCloseDevice", c_int, c_void_p, POINTER(XDevice))
_sig(xi, "XGetDeviceButtonMapping", c_int, c_void_p, POINTER(XDevice), POINTER(c_ubyte), c_uint)
_sig(xi, "XSetDeviceButtonMapping", c_int, c_void_p, POINTER(XDevice), POINTER(c_ubyte), c_int)

_sig(xfixes, "XFixesQueryExtension", c_int, c_void_p, POINTER(c_int), POINTER(c_int))
_sig(xfixes, "XFixesQueryVersion", c_int, c_void_p, POINTER(c_int), POINTER(c_int))
_sig(xfixes, "XFixesCreatePointerBarrier", XID, c_void_p, Window, c_int, c_int, c_int, c_int, c_int, c_int,
     POINTER(c_int))
_sig(xfixes, "XFixesDestroyPointerBarrier", None, c_void_p, XID)

_sig(xrandr, "XRRGetMonitors", POINTER(XRRMonitorInfo), c_void_p, Window, c_int, POINTER(c_int))
_sig(xrandr, "XRRFreeMonitors", None, POINTER(XRRMonitorInfo))

_sig(xtst, "XTestQueryExtension", c_int, c_void_p, POINTER(c_int), POINTER(c_int), POINTER(c_int), POINTER(c_int))
_sig(xtst, "XTestFakeDeviceButtonEvent", c_int, c_void_p, POINTER(XDevice), c_uint, c_int, POINTER(c_int), c_int,
     c_ulong)
_sig(xtst, "XTestFakeDeviceKeyEvent", c_int, c_void_p, POINTER(XDevice), c_uint, c_int, POINTER(c_int), c_int,
     c_ulong)
_sig(xtst, "XTestFakeKeyEvent", c_int, c_void_p, c_uint, c_int, c_ulong)
_sig(xtst, "XTestFakeButtonEvent", c_int, c_void_p, c_uint, c_int, c_ulong)


# --- python side -----------------------------------------------------------
@dataclass
class DeviceInfo:
    id: int
    name: str
    use: int
    attachment: int
    enabled: bool
    buttons: int = 0
    absolute: bool = False  # absolute x/y axes (tablet, touch screen)
    touch: bool = False  # direct touch (touch screen)
    keys: bool = False
    axis_max: dict = field(default_factory=dict)  # valuator number -> maximum (pressure ...)
    pressure_axis: int = -1  # valuator labelled "Abs Pressure" (-1: none reported)

    @property
    def is_master(self) -> bool:
        return self.use in (XIMasterPointer, XIMasterKeyboard)

    @property
    def is_pointer(self) -> bool:
        return self.use in (XIMasterPointer, XISlavePointer) or (
            self.use == XIFloatingSlave and (self.buttons > 0 or self.absolute or not self.keys))

    @property
    def is_xtest(self) -> bool:
        return "XTEST" in self.name


@dataclass
class Monitor:
    name: str
    x: int
    y: int
    width: int
    height: int
    primary: bool = False

    def contains(self, x: float, y: float) -> bool:
        return self.x <= x < self.x + self.width and self.y <= y < self.y + self.height


@dataclass
class Event:
    """A decoded X event. kind: raw_motion, raw_button, raw_key, hierarchy, barrier_hit,
    key (core key press from a grab), property."""
    kind: str
    device: int = 0
    source: int = 0
    detail: int = 0
    press: bool = False
    dx: float = 0.0
    dy: float = 0.0
    values: dict = field(default_factory=dict)  # raw valuators: axis number -> value
    time: int = 0
    x: float = 0.0
    y: float = 0.0
    state: int = 0
    window: int = 0
    atom: int = 0
    barrier: int = 0
    eventid: int = 0
    changes: list = field(default_factory=list)  # hierarchy: [(deviceid, flags, use)]


class XError(RuntimeError):
    pass


def _bits(mask_ptr, mask_len: int) -> list[int]:
    out = []
    for i in range(mask_len):
        b = mask_ptr[i]
        for j in range(8):
            if b & (1 << j):
                out.append(i * 8 + j)
    return out


class Display:
    """One connection to the X server.

    Xlib has a single error handler for the whole process, shared with GTK's own connection.
    Errors of this connection are only read while one of its methods runs, so each method puts
    this connection's handler in place and gives the previous one (GTK's) back when it returns.
    """

    def __init__(self, name: str | None = None):
        self.dpy = xlib.XOpenDisplay(name.encode() if name else None)
        if not self.dpy:
            raise XError("cannot open the X display")
        self.errors: list[tuple[int, int, int]] = []
        self._labels: dict[int, str] = {}
        self._handler = ErrorHandler(self._on_error)
        self._handler_ptr = ctypes.cast(self._handler, c_void_p).value
        self._depth = 0
        self._saved_handler = None
        self._enter()
        try:
            self._init()
        except Exception:
            xlib.XCloseDisplay(self.dpy)
            self.dpy = None
            raise
        finally:
            self._leave()

    def _enter(self) -> None:
        self._depth += 1
        if self._depth == 1:
            self._saved_handler = xlib.XSetErrorHandler(self._handler_ptr)

    def _leave(self) -> None:
        self._depth -= 1
        if self._depth == 0:
            prev, self._saved_handler = self._saved_handler, None
            if prev != self._handler_ptr:
                xlib.XSetErrorHandler(prev)

    def _init(self) -> None:
        self.root = xlib.XDefaultRootWindow(self.dpy)
        op, ev, err = c_int(), c_int(), c_int()
        if not xlib.XQueryExtension(self.dpy, b"XInputExtension", byref(op), byref(ev), byref(err)):
            raise XError("the X server has no XInput extension")
        self.xi_opcode = op.value
        major, minor = c_int(2), c_int(3)
        if xi.XIQueryVersion(self.dpy, byref(major), byref(minor)) != 0 or (major.value, minor.value) < (2, 2):
            raise XError("XInput 2.2 or later is required")
        self.xi_version = (major.value, minor.value)
        fe, fr = c_int(), c_int()
        self.has_barriers = False
        if xfixes.XFixesQueryExtension(self.dpy, byref(fe), byref(fr)):
            fmaj, fmin = c_int(5), c_int(0)
            xfixes.XFixesQueryVersion(self.dpy, byref(fmaj), byref(fmin))
            self.has_barriers = fmaj.value >= 5 and self.xi_version >= (2, 3)
        a, b, c, d = c_int(), c_int(), c_int(), c_int()
        self.has_xtest = bool(xtst.XTestQueryExtension(self.dpy, byref(a), byref(b), byref(c), byref(d)))
        self._atoms: dict[str, int] = {}
        self._xdevices: dict[int, object] = {}

    # errors are recorded, never fatal (devices come and go at any time)
    def _on_error(self, dpy, ev) -> int:
        if dpy == self.dpy:
            e = ev.contents
            self.errors.append((e.error_code, e.request_code, e.minor_code))
            del self.errors[:-50]
        return 0

    def close(self) -> None:
        for dev in self._xdevices.values():
            xi.XCloseDevice(self.dpy, dev)
        self._xdevices.clear()
        if self.dpy:
            xlib.XCloseDisplay(self.dpy)
            self.dpy = None

    def fileno(self) -> int:
        return xlib.XConnectionNumber(self.dpy)

    def flush(self) -> None:
        xlib.XFlush(self.dpy)

    def sync(self) -> list:
        """Round trip; returns the X errors raised since the previous sync."""
        self.errors.clear()
        xlib.XSync(self.dpy, 0)
        return list(self.errors)

    def atom(self, name: str, only_if_exists: bool = False) -> int:
        if name not in self._atoms:
            self._atoms[name] = xlib.XInternAtom(self.dpy, name.encode(), 1 if only_if_exists else 0)
        return self._atoms[name]

    def _label(self, atom: int) -> str:
        # valuator labels repeat across devices: ask the server once per atom
        name = self._labels.get(atom)
        if name is None:
            name = self._labels[atom] = self.atom_name(atom)
        return name

    def atom_name(self, atom: int) -> str:
        if not atom:
            return ""
        p = xlib.XGetAtomName(self.dpy, atom)
        if not p:
            return ""
        s = cast(p, c_char_p).value.decode(errors="replace")
        xlib.XFree(p)
        return s

    def screen_size(self) -> tuple[int, int]:
        s = xlib.XDefaultScreen(self.dpy)
        return xlib.XDisplayWidth(self.dpy, s), xlib.XDisplayHeight(self.dpy, s)

    # --- devices -----------------------------------------------------------
    def devices(self) -> list[DeviceInfo]:
        n = c_int()
        info = xi.XIQueryDevice(self.dpy, XIAllDevices, byref(n))
        out = []
        if not info:
            return out
        try:
            for i in range(n.value):
                d = info[i]
                di = DeviceInfo(d.deviceid, (d.name or b"").decode(errors="replace"), d.use, d.attachment,
                                bool(d.enabled))
                axes_abs = 0
                for k in range(d.num_classes):
                    c = d.classes[k].contents
                    if c.type == XIButtonClass:
                        di.buttons = cast(d.classes[k], POINTER(XIButtonClassInfo)).contents.num_buttons
                    elif c.type == XIValuatorClass:
                        v = cast(d.classes[k], POINTER(XIValuatorClassInfo)).contents
                        if v.number in (0, 1) and v.mode == XIModeAbsolute:
                            axes_abs += 1
                        di.axis_max[v.number] = v.max
                        if v.label and di.pressure_axis < 0 and self._label(v.label) == PRESSURE_LABEL:
                            di.pressure_axis = v.number
                    elif c.type == XITouchClass:
                        t = cast(d.classes[k], POINTER(XITouchClassInfo)).contents
                        di.touch = t.mode == XIDirectTouch
                    elif c.type == XIKeyClass:
                        di.keys = True
                di.absolute = axes_abs == 2
                out.append(di)
        finally:
            xi.XIFreeDeviceInfo(info)
        return out

    def _hierarchy(self, change: XIAnyHierarchyChangeInfo) -> bool:
        self.errors.clear()
        xi.XIChangeHierarchy(self.dpy, byref(change), 1)
        xlib.XSync(self.dpy, 0)
        return not self.errors

    def add_master(self, name: str) -> bool:
        c = XIAnyHierarchyChangeInfo()
        c.add.type = XIAddMaster
        self._keep_name = name.encode()
        c.add.name = self._keep_name
        c.add.send_core = 1
        c.add.enable = 1
        return self._hierarchy(c)

    def remove_master(self, master: int, return_pointer: int = 2, return_keyboard: int = 3) -> bool:
        c = XIAnyHierarchyChangeInfo()
        c.remove.type = XIRemoveMaster
        c.remove.deviceid = master
        c.remove.return_mode = XIAttachToMaster
        c.remove.return_pointer = return_pointer
        c.remove.return_keyboard = return_keyboard
        return self._hierarchy(c)

    def attach(self, slave: int, master: int) -> bool:
        c = XIAnyHierarchyChangeInfo()
        c.attach.type = XIAttachSlave
        c.attach.deviceid = slave
        c.attach.new_master = master
        return self._hierarchy(c)

    def detach(self, slave: int) -> bool:
        c = XIAnyHierarchyChangeInfo()
        c.detach.type = XIDetachSlave
        c.detach.deviceid = slave
        return self._hierarchy(c)

    # --- pointer position --------------------------------------------------
    def query_pointer(self, device: int) -> tuple[float, float, int] | None:
        root, child = Window(), Window()
        rx, ry, wx, wy = c_double(), c_double(), c_double(), c_double()
        buttons = XIButtonState()
        mods, group = XIModifierState(), XIGroupState()
        ok = xi.XIQueryPointer(self.dpy, device, self.root, byref(root), byref(child), byref(rx), byref(ry),
                               byref(wx), byref(wy), byref(buttons), byref(mods), byref(group))
        mask = 0
        if buttons.mask:
            for b in _bits(buttons.mask, buttons.mask_len):
                mask |= 1 << b
            xlib.XFree(buttons.mask)
        if not ok:
            return None
        return rx.value, ry.value, mask

    def pointer_child(self, device: int) -> int:
        """Top-level window under the pointer (0 = the desktop)."""
        root, child = Window(), Window()
        rx, ry, wx, wy = c_double(), c_double(), c_double(), c_double()
        buttons = XIButtonState()
        mods, group = XIModifierState(), XIGroupState()
        xi.XIQueryPointer(self.dpy, device, self.root, byref(root), byref(child), byref(rx), byref(ry), byref(wx),
                          byref(wy), byref(buttons), byref(mods), byref(group))
        if buttons.mask:
            xlib.XFree(buttons.mask)
        return child.value or 0

    def warp(self, device: int, x: float, y: float) -> None:
        xi.XIWarpPointer(self.dpy, device, 0, self.root, 0, 0, 0, 0, float(x), float(y))
        xlib.XFlush(self.dpy)

    def client_pointer(self) -> int:
        d = c_int()
        xi.XIGetClientPointer(self.dpy, 0, byref(d))
        return d.value

    # --- events --------------------------------------------------------------
    def select_root(self, events: list[int], device: int = XIAllDevices) -> None:
        length = (XI_LASTEVENT >> 3) + 1
        buf = (c_ubyte * length)()
        for e in events:
            buf[e >> 3] |= 1 << (e & 7)
        m = XIEventMask(device, length, cast(buf, POINTER(c_ubyte)))
        xi.XISelectEvents(self.dpy, self.root, byref(m), 1)
        xlib.XSelectInput(self.dpy, self.root, PropertyChangeMask)
        xlib.XFlush(self.dpy)

    def pending(self) -> int:
        return xlib.XPending(self.dpy)

    def next_event(self) -> Event | None:
        ev = XEvent()
        xlib.XNextEvent(self.dpy, byref(ev))
        if ev.type == KeyPress or ev.type == KeyRelease:
            k = cast(byref(ev), POINTER(XKeyEvent)).contents
            return Event("key", detail=k.keycode, press=ev.type == KeyPress, state=k.state, time=k.time)
        if ev.type == PropertyNotify:
            p = cast(byref(ev), POINTER(XPropertyEvent)).contents
            return Event("property", window=p.window, atom=p.atom)
        if ev.type != GenericEvent:
            return None
        cookie = cast(byref(ev), POINTER(XGenericEventCookie)).contents
        if cookie.extension != self.xi_opcode or not xlib.XGetEventData(self.dpy, byref(cookie)):
            return None
        try:
            return self._decode(cookie.evtype, cookie.data)
        finally:
            xlib.XFreeEventData(self.dpy, byref(cookie))

    def _decode(self, evtype: int, data) -> Event | None:
        if evtype in (XI_RawMotion, XI_RawButtonPress, XI_RawButtonRelease, XI_RawKeyPress, XI_RawKeyRelease,
                      XI_RawTouchBegin, XI_RawTouchUpdate, XI_RawTouchEnd):
            r = cast(data, POINTER(XIRawEvent)).contents
            values = {}
            if r.valuators.mask_len and r.raw_values:
                for i, axis in enumerate(_bits(r.valuators.mask, r.valuators.mask_len)):
                    values[axis] = r.raw_values[i]
            if evtype == XI_RawMotion:
                return Event("raw_motion", device=r.deviceid, source=r.sourceid, dx=values.get(0, 0.0),
                             dy=values.get(1, 0.0), values=values, time=r.time)
            if evtype in (XI_RawButtonPress, XI_RawButtonRelease):
                return Event("raw_button", device=r.deviceid, source=r.sourceid, detail=r.detail,
                             press=evtype == XI_RawButtonPress, time=r.time)
            if evtype in (XI_RawKeyPress, XI_RawKeyRelease):
                return Event("raw_key", device=r.deviceid, detail=r.detail, press=evtype == XI_RawKeyPress,
                             time=r.time)
            return Event("raw_touch", device=r.deviceid, detail=r.detail, press=evtype != XI_RawTouchEnd,
                         values=values, time=r.time)
        if evtype == XI_HierarchyChanged:
            h = cast(data, POINTER(XIHierarchyEvent)).contents
            changes = [(h.info[i].deviceid, h.info[i].flags, h.info[i].use) for i in range(h.num_info)
                       if h.info[i].flags]
            return Event("hierarchy", changes=changes)
        if evtype == XI_BarrierHit:
            b = cast(data, POINTER(XIBarrierEvent)).contents
            return Event("barrier_hit", device=b.deviceid, dx=b.dx, dy=b.dy, x=b.root_x, y=b.root_y,
                         barrier=b.barrier, eventid=b.eventid)
        if evtype == XI_DeviceChanged:
            return Event("device_changed")
        return None

    # --- device properties ---------------------------------------------------
    def list_props(self, device: int) -> list[str]:
        n = c_int()
        p = xi.XIListProperties(self.dpy, device, byref(n))
        if not p:
            return []
        names = [self.atom_name(p[i]) for i in range(n.value)]
        xlib.XFree(p)
        return names

    def get_prop(self, device: int, name: str):
        """(type name, format, values) or None. Floats come back as floats."""
        prop = self.atom(name, True)
        if not prop:
            return None
        typ, fmt, n, after, data = Atom(), c_int(), c_ulong(), c_ulong(), c_void_p()
        if xi.XIGetProperty(self.dpy, device, prop, 0, 1024, 0, AnyPropertyType, byref(typ), byref(fmt), byref(n),
                            byref(after), byref(data)) != 0 or not typ.value:
            return None
        try:
            tname = self.atom_name(typ.value)
            count = n.value
            if fmt.value == 8:
                arr = cast(data, POINTER(c_ubyte))
                values = [arr[i] for i in range(count)]
                if tname == "STRING":
                    values = bytes(values).split(b"\0")[0].decode(errors="replace")
            elif fmt.value == 16:
                arr = cast(data, POINTER(ctypes.c_short))
                values = [arr[i] for i in range(count)]
            else:
                if tname == "FLOAT":
                    arr = cast(data, POINTER(c_float))
                    values = [round(arr[i], 6) for i in range(count)]
                else:
                    arr = cast(data, POINTER(ctypes.c_int32))
                    values = [arr[i] for i in range(count)]
            return tname, fmt.value, values
        finally:
            if data:
                xlib.XFree(data)

    def set_prop(self, device: int, name: str, values: list, type_name: str | None = None) -> bool:
        """Sets a property keeping its current type and format."""
        cur = self.get_prop(device, name)
        if cur is None:
            return False
        tname, fmt, old = cur
        if type_name:
            tname = type_name
        n = len(values)
        if tname == "FLOAT":
            buf = (c_float * n)(*[float(v) for v in values])
        elif fmt == 8:
            buf = (c_ubyte * n)(*[int(v) for v in values])
        elif fmt == 16:
            buf = (ctypes.c_short * n)(*[int(v) for v in values])
        else:
            buf = (ctypes.c_int32 * n)(*[int(v) for v in values])
        self.errors.clear()
        xi.XIChangeProperty(self.dpy, device, self.atom(name), self.atom(tname), fmt, PropModeReplace,
                            cast(buf, c_void_p), n)
        xlib.XSync(self.dpy, 0)
        return not self.errors

    # --- XInput 1 device handles (button maps, XTest device events) --------------
    def _xdevice(self, device: int):
        if device not in self._xdevices:
            self.errors.clear()
            d = xi.XOpenDevice(self.dpy, device)
            xlib.XSync(self.dpy, 0)
            if not d or self.errors:
                return None
            self._xdevices[device] = d
        return self._xdevices[device]

    def forget_device(self, device: int) -> None:
        d = self._xdevices.pop(device, None)
        if d:
            xi.XCloseDevice(self.dpy, d)

    def button_map(self, device: int) -> list[int] | None:
        d = self._xdevice(device)
        if not d:
            return None
        buf = (c_ubyte * 256)()
        n = xi.XGetDeviceButtonMapping(self.dpy, d, buf, 256)
        return [buf[i] for i in range(n)]

    def set_button_map(self, device: int, mapping: list[int]) -> bool:
        d = self._xdevice(device)
        if not d or not mapping:
            return False
        buf = (c_ubyte * len(mapping))(*mapping)
        self.errors.clear()
        r = xi.XSetDeviceButtonMapping(self.dpy, d, buf, len(mapping))
        xlib.XSync(self.dpy, 0)
        return r == 0 and not self.errors

    def fake_button(self, xtest_device: int, button: int, press: bool) -> bool:
        """A button event from the given XTEST slave (that is, from its master pointer)."""
        d = self._xdevice(xtest_device)
        if not d:
            return False
        xtst.XTestFakeDeviceButtonEvent(self.dpy, d, button, 1 if press else 0, None, 0, 0)
        xlib.XFlush(self.dpy)
        return True

    def fake_key(self, keycode: int, press: bool, xtest_keyboard: int = 0) -> None:
        d = self._xdevice(xtest_keyboard) if xtest_keyboard else None
        if d:
            xtst.XTestFakeDeviceKeyEvent(self.dpy, d, keycode, 1 if press else 0, None, 0, 0)
        else:
            xtst.XTestFakeKeyEvent(self.dpy, keycode, 1 if press else 0, 0)
        xlib.XFlush(self.dpy)

    # --- keyboard ------------------------------------------------------------
    def keysym(self, name: str) -> int:
        return xlib.XStringToKeysym(name.encode())

    def keycode(self, keysym_name: str) -> int:
        ks = self.keysym(keysym_name)
        return xlib.XKeysymToKeycode(self.dpy, ks) if ks else 0

    def keysym_name(self, keycode: int) -> str:
        ks = xlib.XkbKeycodeToKeysym(self.dpy, keycode, 0, 0)
        s = xlib.XKeysymToString(ks) if ks else None
        return s.decode() if s else ""

    def grab_key(self, keycode: int, modifiers: int) -> None:
        # The same key with NumLock and CapsLock on or off.
        for extra in (0, LockMask, Mod2Mask, LockMask | Mod2Mask):
            xlib.XGrabKey(self.dpy, keycode, modifiers | extra, self.root, 0, GrabModeAsync, GrabModeAsync)

    def ungrab_key(self, keycode: int, modifiers: int) -> None:
        for extra in (0, LockMask, Mod2Mask, LockMask | Mod2Mask):
            xlib.XUngrabKey(self.dpy, keycode, modifiers | extra, self.root)

    def keys_down(self) -> set[int]:
        buf = (c_ubyte * 32)()
        xlib.XQueryKeymap(self.dpy, byref(buf))
        return {i * 8 + j for i in range(32) for j in range(8) if buf[i] & (1 << j)}

    # --- monitors, barriers --------------------------------------------------
    def monitors(self) -> list[Monitor]:
        n = c_int()
        m = xrandr.XRRGetMonitors(self.dpy, self.root, 1, byref(n))
        out = []
        if m:
            for i in range(n.value):
                out.append(Monitor(self.atom_name(m[i].name) or f"monitor-{i}", m[i].x, m[i].y, m[i].width,
                                   m[i].height, bool(m[i].primary)))
            xrandr.XRRFreeMonitors(m)
        if not out:
            w, h = self.screen_size()
            out.append(Monitor("screen", 0, 0, w, h, True))
        return out

    def create_barrier(self, x1: int, y1: int, x2: int, y2: int, directions: int, devices: list[int]) -> int:
        if not self.has_barriers:
            return 0
        arr = (c_int * len(devices))(*devices)
        return xfixes.XFixesCreatePointerBarrier(self.dpy, self.root, x1, y1, x2, y2, directions, len(devices), arr)

    def destroy_barrier(self, barrier: int) -> None:
        if barrier:
            xfixes.XFixesDestroyPointerBarrier(self.dpy, barrier)

    def release_barrier(self, device: int, barrier: int, eventid: int) -> None:
        xi.XIBarrierReleasePointer(self.dpy, device, barrier, eventid)
        xlib.XFlush(self.dpy)

    # --- focus, cursors -------------------------------------------------------
    def set_focus(self, master_keyboard: int, window: int = 1) -> None:
        """Focus of a master keyboard (1 = PointerRoot: the window under its pointer)."""
        xi.XISetFocus(self.dpy, master_keyboard, window, 0)
        xlib.XFlush(self.dpy)

    def invisible_cursor(self) -> int:
        if not getattr(self, "_blank", 0):
            bits = xlib.XCreateBitmapFromData(self.dpy, self.root, b"\0", 1, 1)
            black = XColor()
            self._blank = xlib.XCreatePixmapCursor(self.dpy, bits, bits, byref(black), byref(black), 0, 0)
            xlib.XFreePixmap(self.dpy, bits)
        return self._blank

    def define_cursor(self, device: int, window: int, cursor: int) -> bool:
        self.errors.clear()
        xi.XIDefineCursor(self.dpy, device, window, cursor)
        xlib.XSync(self.dpy, 0)
        return not self.errors

    def undefine_cursor(self, device: int, window: int) -> None:
        self.errors.clear()
        xi.XIUndefineCursor(self.dpy, device, window)
        xlib.XSync(self.dpy, 0)

    def window_under(self, device: int) -> int:
        """The deepest window under a master pointer (0 = the root window)."""
        win = 0
        parent = self.root
        for _ in range(32):
            root, child = Window(), Window()
            rx, ry, wx, wy = c_double(), c_double(), c_double(), c_double()
            b, m, g = XIButtonState(), XIModifierState(), XIGroupState()
            self.errors.clear()
            ok = xi.XIQueryPointer(self.dpy, device, parent, byref(root), byref(child), byref(rx), byref(ry),
                                   byref(wx), byref(wy), byref(b), byref(m), byref(g))
            if b.mask:
                xlib.XFree(b.mask)
            if not ok or self.errors or not child.value:
                break
            win = parent = child.value
        return win

    def top_window_under(self, device: int) -> int:
        """The top-level child of the root window under a master pointer (0 = none)."""
        return self.pointer_child(device)

    # --- window manager requests (EWMH) -------------------------------------
    def send_wm_message(self, window: int, message: str, data: list) -> None:
        ev = XEvent()
        cm = cast(byref(ev), POINTER(XClientMessageEvent)).contents
        cm.type = 33  # ClientMessage
        cm.window = window
        cm.message_type = self.atom(message)
        cm.format = 32
        for i, v in enumerate(data[:5]):
            cm.data[i] = v
        # SubstructureRedirectMask | SubstructureNotifyMask
        xlib.XSendEvent(self.dpy, self.root, 0, (1 << 20) | (1 << 19), byref(ev))
        xlib.XFlush(self.dpy)

    def iconify(self, window: int) -> None:
        xlib.XIconifyWindow(self.dpy, window, xlib.XDefaultScreen(self.dpy))
        xlib.XFlush(self.dpy)

    def toplevel_of(self, window: int) -> int:
        """The client window (in _NET_CLIENT_LIST) that contains window, or window itself."""
        clients = set(self.client_windows())
        w = window
        for _ in range(32):
            if not w or w in clients:
                return w
            root, parent, children, n = Window(), Window(), POINTER(Window)(), c_uint()
            self.errors.clear()
            if not xlib.XQueryTree(self.dpy, w, byref(root), byref(parent), byref(children), byref(n)) \
                    or self.errors:
                return window
            if children:
                xlib.XFree(children)
            if parent.value == self.root or not parent.value:
                # a frame of the window manager: the client is one of its descendants
                return self._client_below(w, clients) or window
            w = parent.value
        return window

    def _client_below(self, w: int, clients: set, depth: int = 0) -> int:
        if w in clients:
            return w
        if depth > 4:
            return 0
        root, parent, children, n = Window(), Window(), POINTER(Window)(), c_uint()
        self.errors.clear()
        if not xlib.XQueryTree(self.dpy, w, byref(root), byref(parent), byref(children), byref(n)) or self.errors:
            return 0
        kids = [children[i] for i in range(n.value)] if children else []
        if children:
            xlib.XFree(children)
        for c in reversed(kids):
            found = self._client_below(c, clients, depth + 1)
            if found:
                return found
        return 0

    # --- typing text ---------------------------------------------------------
    def keycode_for_char(self, ch: str):
        """(keycode, shift) typing ch with the current layout, or None."""
        cp = ord(ch)
        ks = cp if (0x20 <= cp <= 0x7E or 0xA0 <= cp <= 0xFF) else 0x01000000 + cp
        if ch == "\n":
            ks = self.keysym("Return")
        elif ch == "\t":
            ks = self.keysym("Tab")
        kc = xlib.XKeysymToKeycode(self.dpy, ks)
        if not kc:
            return None, ks
        if xlib.XkbKeycodeToKeysym(self.dpy, kc, 0, 0) == ks:
            return (kc, False), ks
        if xlib.XkbKeycodeToKeysym(self.dpy, kc, 0, 1) == ks:
            return (kc, True), ks
        return None, ks

    def spare_keycode(self) -> int:
        """A keycode without keysyms (for characters the layout does not have)."""
        lo, hi = c_int(), c_int()
        xlib.XDisplayKeycodes(self.dpy, byref(lo), byref(hi))
        per = c_int()
        count = hi.value - lo.value + 1
        m = xlib.XGetKeyboardMapping(self.dpy, lo.value, count, byref(per))
        if not m:
            return 0
        try:
            for i in range(count - 1, -1, -1):
                if all(m[i * per.value + j] == 0 for j in range(per.value)):
                    return lo.value + i
        finally:
            xlib.XFree(m)
        return 0

    def set_keysym(self, keycode: int, keysym: int) -> None:
        arr = (c_ulong * 2)(keysym, keysym)
        xlib.XChangeKeyboardMapping(self.dpy, keycode, 2, arr, 1)
        xlib.XSync(self.dpy, 0)

    # --- windows -------------------------------------------------------------
    def window_prop(self, window: int, name: str, type_atom: int = AnyPropertyType):
        prop = self.atom(name, True)
        if not prop:
            return None
        typ, fmt, n, after, data = Atom(), c_int(), c_ulong(), c_ulong(), c_void_p()
        if xlib.XGetWindowProperty(self.dpy, window, prop, 0, 4096, 0, type_atom, byref(typ), byref(fmt), byref(n),
                                   byref(after), byref(data)) != 0 or not data.value:
            return None
        try:
            if fmt.value == 8:
                return ctypes.string_at(data, n.value)
            if fmt.value == 32:
                arr = cast(data, POINTER(c_ulong))
                return [arr[i] for i in range(n.value)]
            return None
        finally:
            xlib.XFree(data)

    def active_window(self) -> int:
        v = self.window_prop(self.root, "_NET_ACTIVE_WINDOW")
        return v[0] if v else 0

    def active_window_fullscreen(self) -> bool:
        """The active window fills the screen (a game, a presentation, a video)."""
        w = self.active_window()
        if not w:
            return False
        state = self.window_prop(w, "_NET_WM_STATE") or []
        full = self.atom("_NET_WM_STATE_FULLSCREEN", True)
        return bool(full) and isinstance(state, list) and full in state

    def client_windows(self) -> list[int]:
        v = self.window_prop(self.root, "_NET_CLIENT_LIST")
        return list(v) if v else []

    def window_class(self, window: int) -> str:
        v = self.window_prop(window, "WM_CLASS")
        if not v:
            return ""
        parts = v.split(b"\0")
        return (parts[1] if len(parts) > 1 and parts[1] else parts[0]).decode(errors="replace")

    def window_title(self, window: int) -> str:
        v = self.window_prop(window, "_NET_WM_NAME") or self.window_prop(window, "WM_NAME")
        return v.decode(errors="replace") if isinstance(v, bytes) else ""

    def window_pid(self, window: int) -> int:
        v = self.window_prop(window, "_NET_WM_PID")
        return v[0] if v else 0

    def window_rect(self, window: int) -> tuple[int, int, int, int] | None:
        """Outer rectangle (with the frame the window manager reports) in root coordinates."""
        attrs = XWindowAttributes()
        self.errors.clear()
        if not xlib.XGetWindowAttributes(self.dpy, window, byref(attrs)) or self.errors:
            return None
        if attrs.map_state != 2:  # IsViewable
            return None
        x, y, child = c_int(), c_int(), Window()
        xlib.XTranslateCoordinates(self.dpy, window, self.root, 0, 0, byref(x), byref(y), byref(child))
        ext = self.window_prop(window, "_NET_FRAME_EXTENTS")
        left, right, top, bottom = (ext[0], ext[1], ext[2], ext[3]) if ext and len(ext) == 4 else (0, 0, 0, 0)
        return x.value - left, y.value - top, attrs.width + left + right, attrs.height + top + bottom


def _with_handler(f):
    def call(self, *args, **kwargs):
        self._enter()
        try:
            return f(self, *args, **kwargs)
        finally:
            self._leave()
    call.__name__ = f.__name__
    call.__qualname__ = f.__qualname__
    call.__doc__ = f.__doc__
    return call


# Every method that talks to the X server runs with this connection's error handler (see Display).
for _name, _f in list(vars(Display).items()):
    if callable(_f) and not isinstance(_f, (staticmethod, classmethod, type)) \
            and _name not in ("__init__", "_enter", "_leave", "_on_error"):
        setattr(Display, _name, _with_handler(_f))
del _name, _f
