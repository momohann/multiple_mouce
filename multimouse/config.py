"""Settings: the same JSON file layout as the Windows version (version 3).

A settings file can be copied between Windows and Linux: keys only one system
uses are kept as they are. Pointers are keyed by device; on Linux the key is
"linux:<bus>:<vendor>:<product>:<serial or name>" (see devices.py).
"""

import copy
import glob
import json
import math
import os
import time

from . import i18n
from .i18n import T

CONFIG_VERSION = 3

PALETTE = [
    (255, 64, 64, 255), (48, 128, 255, 255), (40, 190, 90, 255), (255, 176, 0, 255),
    (176, 80, 255, 255), (0, 200, 200, 255), (255, 96, 176, 255), (140, 100, 60, 255),
    (120, 120, 120, 255), (160, 220, 40, 255),
]

DEFAULT_CURVE = [[0.0, 1.0], [4.0, 1.0], [12.0, 1.8], [30.0, 2.6], [60.0, 3.0]]

DEFAULT_GESTURES = [
    {"pattern": "L", "action": "Alt+Left"},
    {"pattern": "R", "action": "Alt+Right"},
    {"pattern": "U", "action": "Ctrl+Home"},
    {"pattern": "D", "action": "Ctrl+End"},
    {"pattern": "DR", "action": "Ctrl+W"},
    {"pattern": "DL", "action": "!minimize"},
    {"pattern": "UR", "action": "Ctrl+T"},
    {"pattern": "UL", "action": "Ctrl+Shift+T"},
    {"pattern": "UD", "action": "F5"},
]
STANDARD_GESTURE_PATTERNS = ["L", "R", "U", "D", "DR", "DL", "UR", "UL", "UD", "LR", "RL", "DU"]

DEVICE_KINDS = ["mouse", "absolute", "touchpad", "touchscreen", "pen", "synthetic", "gamepad", "unknown"]
MOVEMENT_MODES = ["windows", "hardware", "custom", "curve"]
EDGE_MODES = ["normal", "wrap", "sticky"]
BUTTON_ACTIONS = ["default", "left", "right", "middle", "back", "forward", "double-click", "copy",
                  "paste", "cut", "undo", "redo", "keys", "autoscroll", "gesture", "disabled",
                  "auto-click-hold", "auto-click-toggle", "macro", "drag-lock", "precision"]
CLICK_SOUNDS = ["off", "click", "tick", "pop", "bell", "file"]
SHAPES = ["windows", "arrow", "circle", "crosshair", "dot"]
HIGHLIGHT_STYLES = ["ring", "halo"]
TARGET_MODES = ["standard", "fixed"]
HIDDEN_CURSOR_RULES = ["other-window", "always", "never"]
MOUSE_BUTTONS = 5  # left, right, middle, back, forward
MAX_MACROS = 32


def color_hex(c):
    return "#%02X%02X%02X%02X" % tuple(c)


def parse_color(s, default):
    if not isinstance(s, str) or not s.startswith("#"):
        return list(default)
    h = s[1:]
    try:
        if len(h) == 3:
            return [int(h[0], 16) * 17, int(h[1], 16) * 17, int(h[2], 16) * 17, 255]
        if len(h) in (6, 8):
            v = [int(h[i:i + 2], 16) for i in range(0, len(h), 2)]
            return v + [255] if len(v) == 3 else v
    except ValueError:
        pass
    return list(default)


def palette_hex(index):
    return color_hex(PALETTE[index % len(PALETTE)])


def pointer_defaults():
    return {
        "name": "",
        "tags": [],
        "enabled": True,
        "product": "",
        "kind": "mouse",
        "target": {"mode": "standard", "process": "", "titleContains": "", "tabContains": "",
                   "confine": True, "hiddenCursor": "other-window"},
        "movement": {"mode": "windows", "sensitivity": 1.0, "acceleration": 0.0, "accelOffset": 0.0,
                     "accelCap": 4.0, "xScale": 1.0, "yScale": 1.0, "invertX": False, "invertY": False,
                     "curveX": copy.deepcopy(DEFAULT_CURVE), "curveY": copy.deepcopy(DEFAULT_CURVE),
                     "curveSeparateY": False},
        "display": {"monitors": [], "absoluteMonitor": "", "edgeMode": "normal", "stickyDistance": 40},
        "appearance": {"shape": "windows", "fill": "#FF4040FF", "outline": "#000000FF", "size": 1.0,
                       "opacity": 1.0, "images": {}, "showLabel": False, "scaleWithDpi": True,
                       "hideInCapture": False},
        "highlight": {"style": "ring", "color": "#FFDC00C8", "radius": 26, "thickness": 3,
                      "always": False, "onClick": False, "onMoveAfterIdle": False, "idleMs": 3000,
                      "durationMs": 700},
        "windows": {},
        "buttons": {"map": [{"action": "default"} for _ in range(MOUSE_BUTTONS)],
                    "invertWheel": False, "invertHWheel": False, "autoscrollSpeed": 100},
        "gestures": {"bindings": copy.deepcopy(DEFAULT_GESTURES), "showTrail": True, "minStroke": 24},
        "assist": {"viewOnly": False, "priority": False, "autoHideMs": 0, "dwellClick": False,
                   "dwellMs": 1000, "dwellRadius": 8, "sound": "off", "soundFile": "", "soundVolume": 60,
                   "pairedKeyboard": ""},
        "pen": {"pressureSize": False, "pressureMin": 0.6, "pressureMax": 1.8, "eraserLook": True,
                "eraserColor": "#FAFAFAFF"},
        "macro": {"autoClick": {"button": 0, "clicks": 1, "intervalMs": 100, "randomPercent": 0,
                                "holdMs": 20, "count": 0, "fixedPosition": False, "x": 0, "y": 0,
                                "stopOnMove": True, "hotkey": ""},
                  "macros": [], "stopOnButton": True, "precisionPercent": 30},
    }


def global_defaults():
    return {
        "enabled": True,
        "hideSystemCursor": True,
        "hideForAppCursor": True,
        "interaction": "hybrid",
        "hoverStickyMs": 120,
        "crossPointerDoubleClickGuard": True,
        "syntheticAsPointer": True,
        "showDigitizerPointers": True,
        "startWithWindows": False,      # Linux: start at login
        "startMinimized": True,
        "toggleHotkey": "Ctrl+Alt+Shift+F12",
        "highlightHotkey": "Ctrl+Alt+Shift+F11",
        "alwaysShowNames": False,
        "identifyHotkey": "Ctrl+Alt+Shift+F10",
        "menuHotkey": "Ctrl+Alt+Shift+M",
        "showUnusedDevices": False,
        "servicePrompted": False,
        "disabledFeatures": [],
        "language": "auto",
        "gatherHotkey": "Ctrl+Alt+Shift+G",
        "annotateHotkey": "Ctrl+Alt+Shift+D",
        "spotlightHotkey": "Ctrl+Alt+Shift+S",
        "magnifierHotkey": "Ctrl+Alt+Shift+Z",
        "lockOthersHotkey": "Ctrl+Alt+Shift+L",
        "macroStopHotkey": "Ctrl+Alt+Shift+X",
        "annotateWidth": 4,
        "annotateKeep": False,
        "spotlightRadius": 150,
        "spotlightDim": 65,
        "magnifierZoom": 200,
        "magnifierSize": 260,
        "priorityHoldMs": 2000,
        "ownerIndicator": False,
        "penDimsMice": False,
        "penDimOpacity": 30,
        "penBlocksMouseClicks": False,
        "palmRejection": False,
        "touchAllFingers": True,
        "gamepadEnabled": False,
        "gamepadSpeed": 1.0,
        "gamepadDeadzone": 20,
        "keyboardPairing": False,
        "updateUrl": "",
        "updateToken": "",
        "updateAutoCheck": True,
        "updateLastCheck": 0,
        "updateLatestVersion": "",
        "updateSkipVersion": "",
        "backupKeep": 10,
        "crossOsImport": False,  # beta: read settings files of the Windows version
        "uiTheme": "light",
        "uiScale": 100,
        "uiSpacing": 120,
        "uiSliderSize": 1,
        "activeProfile": "",
        "appRulesEnabled": True,
        "ruleFallbackProfile": "",
        # ---- Linux only
        "mainDevice": "",               # device that keeps the system pointer ("" = first used)
    }


# Value ranges (min, max) checked when loading, like the Windows version's clamps.
POINTER_RANGES = {
    ("movement", "sensitivity"): (0.05, 20.0), ("movement", "acceleration"): (0.0, 5.0),
    ("movement", "accelOffset"): (0.0, 100.0), ("movement", "accelCap"): (0.0, 50.0),
    ("movement", "xScale"): (0.05, 20.0), ("movement", "yScale"): (0.05, 20.0),
    ("display", "stickyDistance"): (5, 400),
    ("appearance", "size"): (0.5, 4.0), ("appearance", "opacity"): (0.1, 1.0),
    ("highlight", "radius"): (8, 200), ("highlight", "thickness"): (1, 20),
    ("highlight", "idleMs"): (200, 60000), ("highlight", "durationMs"): (100, 5000),
    ("buttons", "autoscrollSpeed"): (10, 500),
    ("gestures", "minStroke"): (8, 400),
    ("assist", "autoHideMs"): (0, 600000), ("assist", "dwellMs"): (200, 10000),
    ("assist", "dwellRadius"): (1, 100), ("assist", "soundVolume"): (0, 100),
    ("pen", "pressureMin"): (0.1, 4.0), ("pen", "pressureMax"): (0.1, 4.0),
    ("macro", "precisionPercent"): (5, 100),
}
AUTOCLICK_RANGES = {"button": (0, 4), "clicks": (1, 3), "intervalMs": (10, 600000),
                    "randomPercent": (0, 50), "holdMs": (0, 5000), "count": (0, 1000000)}
GLOBAL_RANGES = {
    "hoverStickyMs": (0, 2000), "annotateWidth": (1, 40), "spotlightRadius": (40, 800),
    "spotlightDim": (10, 95), "magnifierZoom": (125, 800), "magnifierSize": (100, 800),
    "priorityHoldMs": (200, 60000), "penDimOpacity": (5, 100), "gamepadSpeed": (0.1, 5.0),
    "gamepadDeadzone": (0, 80), "backupKeep": (0, 100), "uiScale": (90, 150),
    "uiSpacing": (100, 160), "uiSliderSize": (0, 2),
}


def _coerce(value, default):
    """value converted to the type of default (default when it cannot be)."""
    if isinstance(default, bool):
        return value if isinstance(value, bool) else default
    if isinstance(default, int):
        if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value):
            return default
        return int(round(value))
    if isinstance(default, float):
        if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value):
            return default
        return float(value)
    if isinstance(default, str):
        return value if isinstance(value, str) else default
    if isinstance(default, list):
        return value if isinstance(value, list) else copy.deepcopy(default)
    if isinstance(default, dict):
        return _merge(value, default) if isinstance(value, dict) else copy.deepcopy(default)
    return value


def _merge(value, template):
    """template's keys filled in and typed; keys template does not know are kept."""
    out = dict(value)
    for k, d in template.items():
        out[k] = _coerce(value.get(k, d), d) if k in value else copy.deepcopy(d)
    return out


def _clamp(v, lo, hi):
    return max(lo, min(hi, v))


def _enum(v, allowed, default):
    return v if v in allowed else default


def normalize_curve(pts):
    good = []
    for p in pts if isinstance(pts, list) else []:
        if not isinstance(p, list) or len(p) != 2:
            continue
        a, b = p
        if isinstance(a, bool) or isinstance(b, bool) or not isinstance(a, (int, float)) \
                or not isinstance(b, (int, float)):
            continue
        if not (a >= 0.0 and b >= 0.0):  # also drops NaN
            continue
        good.append([min(float(a), 1000.0), min(float(b), 50.0)])
    good.sort(key=lambda p: p[0])
    unique = []
    for p in good:
        if unique and p[0] - unique[-1][0] < 0.01:
            unique[-1] = p
        else:
            unique.append(p)
    unique = unique[:12]
    return unique if len(unique) >= 2 else copy.deepcopy(DEFAULT_CURVE)


def normalize_pointer(p):
    p = _merge(p if isinstance(p, dict) else {}, pointer_defaults())
    for (sect, key), (lo, hi) in POINTER_RANGES.items():
        p[sect][key] = _clamp(p[sect][key], lo, hi)
    p["kind"] = _enum(p["kind"], DEVICE_KINDS, "unknown")
    p["tags"] = [t for t in p["tags"] if isinstance(t, str)]
    t = p["target"]
    t["mode"] = _enum(t["mode"], TARGET_MODES, "standard")
    t["hiddenCursor"] = _enum(t["hiddenCursor"], HIDDEN_CURSOR_RULES, "other-window")
    m = p["movement"]
    m["mode"] = _enum(m["mode"], MOVEMENT_MODES, "windows")
    m["curveX"] = normalize_curve(m["curveX"])
    m["curveY"] = normalize_curve(m["curveY"])
    d = p["display"]
    d["monitors"] = [x for x in d["monitors"] if isinstance(x, str)]
    d["edgeMode"] = _enum(d["edgeMode"], EDGE_MODES, "normal")
    a = p["appearance"]
    a["shape"] = _enum(a["shape"], SHAPES, "windows")
    a["fill"] = color_hex(parse_color(a["fill"], (255, 64, 64, 255)))
    a["outline"] = color_hex(parse_color(a["outline"], (0, 0, 0, 255)))
    if not isinstance(a["images"], dict):
        a["images"] = {}
    h = p["highlight"]
    h["style"] = _enum(h["style"], HIGHLIGHT_STYLES, "ring")
    h["color"] = color_hex(parse_color(h["color"], (255, 220, 0, 200)))
    b = p["buttons"]
    entries = []
    for i in range(MOUSE_BUTTONS):
        e = b["map"][i] if i < len(b["map"]) and isinstance(b["map"][i], dict) else {}
        action = _enum(e.get("action"), BUTTON_ACTIONS, "default")
        entry = {"action": action}
        if isinstance(e.get("keys"), str) and e["keys"]:
            entry["keys"] = e["keys"]
        entries.append(entry)
    b["map"] = entries
    g = p["gestures"]
    g["bindings"] = [{"pattern": e["pattern"], "action": e.get("action", "") if isinstance(e.get("action"), str) else ""}
                     for e in g["bindings"]
                     if isinstance(e, dict) and isinstance(e.get("pattern"), str) and e["pattern"]]
    s = p["assist"]
    s["sound"] = _enum(s["sound"], CLICK_SOUNDS, "off")
    pen = p["pen"]
    pen["eraserColor"] = color_hex(parse_color(pen["eraserColor"], (250, 250, 250, 255)))
    if pen["pressureMax"] < pen["pressureMin"]:
        pen["pressureMax"] = pen["pressureMin"]
    mc = p["macro"]
    ac = mc["autoClick"]
    for k, (lo, hi) in AUTOCLICK_RANGES.items():
        ac[k] = _clamp(ac[k], lo, hi)
    macros = []
    for e in mc["macros"][:MAX_MACROS]:
        if not isinstance(e, dict):
            continue
        e = _merge(e, {"name": "", "script": "", "repeat": 1, "speed": 100, "hotkey": ""})
        e["repeat"] = _clamp(e["repeat"], 0, 1000000)
        e["speed"] = _clamp(e["speed"], 10, 1000)
        macros.append(e)
    mc["macros"] = macros
    return p


def normalize_global(g):
    g = _merge(g if isinstance(g, dict) else {}, global_defaults())
    for k, (lo, hi) in GLOBAL_RANGES.items():
        g[k] = _clamp(g[k], lo, hi)
    g["interaction"] = _enum(g["interaction"], ["hybrid", "mouse-only"], "hybrid")
    g["language"] = _enum(g["language"], ["auto", "ja", "en"], "auto")
    g["uiTheme"] = _enum(g["uiTheme"], ["light", "dark", "system"], "light")
    g["disabledFeatures"] = [f for f in g["disabledFeatures"] if isinstance(f, str)]
    return g


def make_default_pointer(index, kind, product):
    p = pointer_defaults()
    p["kind"] = kind
    p["product"] = product
    base = {
        "touchscreen": T("タッチ"), "pen": T("ペン"), "touchpad": T("タッチパッド"),
        "synthetic": T("合成入力"), "gamepad": T("ゲームパッド"),
    }.get(kind, T("マウス"))
    p["name"] = "%s %d" % (base, index + 1)
    p["appearance"]["fill"] = palette_hex(index)
    if kind == "touchscreen":
        p["appearance"]["shape"] = "circle"
    elif kind == "pen":
        p["appearance"]["shape"] = "dot"
    return p


PLATFORM = "linux"  # what this version writes into its settings files


def settings_platform(root):
    """The system a settings file was written on: "windows", "linux", or "" when it
    cannot be told. Files without "platform" (before 0.6.0) are told by their device
    keys: the Linux version's start with "linux:"."""
    if not isinstance(root, dict):
        return ""
    p = root.get("platform")
    if p in ("windows", "linux"):
        return p
    pointers = root.get("pointers") if isinstance(root.get("pointers"), dict) else {}
    if any(isinstance(k, str) and k.startswith("linux:") for k in pointers):
        return "linux"
    return "windows" if pointers else ""


def macro_counts(cfg):
    """(macros, macros that press keys or type text) in a configuration."""
    from . import macro
    total = typing = 0
    for p in cfg["pointers"].values():
        for m in p["macro"]["macros"]:
            total += 1
            r = macro.parse(m.get("script", ""))
            if any(s.op in ("keys", "text") for s in r.steps):
                typing += 1
    return total, typing


def normalize_config(root):
    root = root if isinstance(root, dict) else {}
    out = dict(root)
    out["version"] = CONFIG_VERSION
    out["platform"] = PLATFORM
    out["global"] = normalize_global(root.get("global"))
    pointers = root.get("pointers")
    out["pointers"] = {k: normalize_pointer(v) for k, v in (pointers.items() if isinstance(pointers, dict) else [])
                       if isinstance(k, str)}
    profiles = []
    for e in root.get("profiles") or []:
        if isinstance(e, dict) and isinstance(e.get("name"), str) and e["name"] and isinstance(e.get("data"), dict):
            profiles.append({"name": e["name"], "data": e["data"]})
    out["profiles"] = profiles
    rules = []
    for e in root.get("appRules") or []:
        if isinstance(e, dict) and isinstance(e.get("profile"), str):
            rules.append({"process": e.get("process", "") if isinstance(e.get("process"), str) else "",
                          "titleContains": e.get("titleContains", "") if isinstance(e.get("titleContains"), str) else "",
                          "profile": e["profile"]})
    out["appRules"] = rules
    return out


def default_config():
    return normalize_config({})


# ---------------------------------------------------------------- features

FEATURES = [
    # key, group, Japanese name, English name, default on
    ("diagnostics", "maintenance", "診断レポート", "Diagnostic report", True),
    ("device-test", "maintenance", "デバイステスト", "Device test", True),
    ("updates", "maintenance", "更新の確認", "Update check", True),
    ("backup", "maintenance", "設定のバックアップと復元", "Settings backup and restore", True),
    ("button-mapping", "pointer", "ボタンの割り当て", "Button remapping", True),
    ("gestures", "pointer", "マウスジェスチャー", "Mouse gestures", True),
    ("scroll-invert", "pointer", "スクロールの反転", "Scroll inversion", True),
    ("autoscroll", "pointer", "自動スクロール", "Autoscroll", True),
    ("screen-edges", "pointer", "画面端の動作", "Screen edge behavior", True),
    ("curve-editor", "pointer", "加速カーブの編集", "Acceleration curve editor", True),
    ("gather", "pointer", "ポインタを集める・呼び出す", "Gather and summon pointers", True),
    ("view-only", "collaboration", "見るだけのポインタ", "View-only pointers", True),
    ("annotation", "collaboration", "画面への書き込み", "Screen annotation", True),
    ("spotlight", "collaboration", "スポットライトと拡大鏡", "Spotlight and magnifier", True),
    ("priority", "collaboration", "優先ポインタ", "Priority pointer", True),
    ("keyboard-pairing", "collaboration", "キーボードのペアリング（実験的）", "Keyboard pairing (experimental)", False),
    ("owner-indicator", "collaboration", "実カーソルの持ち主表示", "Real cursor owner indicator", True),
    ("pen-pressure", "pen-touch", "筆圧サイズ・消しゴム表示", "Pressure size and eraser look", True),
    ("pen-priority", "pen-touch", "ペン優先", "Pen priority", True),
    ("touch-options", "pen-touch", "タッチの扱い", "Touch options", True),
    ("gamepad", "pen-touch", "ゲームパッドをポインタに", "Gamepad as a pointer", True),
    ("auto-hide", "accessibility", "自動で隠す", "Auto-hide", True),
    ("dwell-click", "accessibility", "滞留クリック", "Dwell click", True),
    ("click-sounds", "accessibility", "クリック音", "Click sounds", True),
    ("profiles", "other", "プロファイル", "Profiles", True),
    ("app-profiles", "other", "アプリ別の自動切り替え", "Per application profiles", True),
    ("capture-hide", "other", "録画・画面共有での非表示", "Hide from screen capture", True),
    ("macros", "automation", "オートクリッカーとマクロ", "Auto clicker and macros", True),
]
# Features the X Window System cannot provide (kept in the file, not offered).
UNAVAILABLE_FEATURES = {"capture-hide", "owner-indicator"}


def feature_on(g, key):
    return key not in UNAVAILABLE_FEATURES and key not in g.get("disabledFeatures", [])


def feature_name(key):
    for k, _, ja, en, _ in FEATURES:
        if k == key:
            return en if i18n.english() else ja
    return key


# ---------------------------------------------------------------- movement

def windows_magnitude(dx, dy):
    ax, ay = abs(dx), abs(dy)
    return max(ax, ay) + min(ax, ay) / 2.0


def evaluate_curve(pts, x):
    if not pts:
        return 1.0
    if x <= pts[0][0]:
        return pts[0][1]
    for (ax, ay), (bx, by) in zip(pts, pts[1:]):
        if x <= bx:
            span = bx - ax
            return by if span <= 0 else ay + (by - ay) * (x - ax) / span
    return pts[-1][1]


def compute_motion(dx, dy, m):
    """Movement of the "custom" and "curve" modes (src/core/Acceleration.cpp)."""
    fx, fy = float(dx), float(dy)
    mode = m["mode"]
    if mode == "custom":
        mag = windows_magnitude(fx, fy)
        gain = 1.0 + m["acceleration"] * max(0.0, mag - m["accelOffset"])
        if m["accelCap"] > 0:
            gain = min(gain, m["accelCap"])
        gain *= m["sensitivity"]
        ox, oy = fx * gain * m["xScale"], fy * gain * m["yScale"]
    elif mode == "curve":
        mag = math.hypot(fx, fy)
        gx = evaluate_curve(m["curveX"], mag)
        gy = evaluate_curve(m["curveY"], mag) if m["curveSeparateY"] else gx
        ox, oy = fx * gx, fy * gy
    else:
        ox, oy = fx, fy
    if m["invertX"]:
        ox = -ox
    if m["invertY"]:
        oy = -oy
    return ox, oy


def software_movement(p):
    """True when MultiMouse moves this pointer itself (custom / curve modes)."""
    return p["movement"]["mode"] in ("custom", "curve")


# ---------------------------------------------------------------- profiles

PROFILE_GLOBAL_KEYS = [
    # behavior that belongs to a profile (not maintenance, window look or the profile list)
    "enabled", "interaction", "hoverStickyMs", "alwaysShowNames", "showUnusedDevices",
    "disabledFeatures", "toggleHotkey", "highlightHotkey", "identifyHotkey", "menuHotkey",
    "gatherHotkey", "annotateHotkey", "spotlightHotkey", "magnifierHotkey", "lockOthersHotkey",
    "macroStopHotkey", "annotateWidth", "annotateKeep", "spotlightRadius", "spotlightDim",
    "magnifierZoom", "magnifierSize", "priorityHoldMs", "penDimsMice", "penDimOpacity",
    "penBlocksMouseClicks", "palmRejection", "touchAllFingers", "gamepadEnabled", "gamepadSpeed",
    "gamepadDeadzone", "keyboardPairing", "mainDevice",
]


def profile_snapshot(cfg):
    g = cfg["global"]
    return {"global": {k: copy.deepcopy(g[k]) for k in PROFILE_GLOBAL_KEYS if k in g},
            "pointers": copy.deepcopy(cfg["pointers"])}


def apply_profile(cfg, data):
    """cfg with a profile's data applied (pointers it does not know keep their settings)."""
    out = copy.deepcopy(cfg)
    g = data.get("global") if isinstance(data.get("global"), dict) else {}
    for k in PROFILE_GLOBAL_KEYS:
        if k in g:
            out["global"][k] = copy.deepcopy(g[k])
    pointers = data.get("pointers") if isinstance(data.get("pointers"), dict) else {}
    for key, p in pointers.items():
        out["pointers"][key] = copy.deepcopy(p)
    return normalize_config(out)


def rule_matches(rule, process, title):
    proc = rule.get("process", "").lower()
    if proc:
        p = (process or "").lower()
        # "firefox" matches "firefox", "firefox.exe" and "Firefox" (WM_CLASS)
        if p != proc and p != proc.removesuffix(".exe") and p + ".exe" != proc:
            return False
    sub = rule.get("titleContains", "").lower()
    return not sub or sub in (title or "").lower()


def profile_for_window(cfg, process, title):
    g = cfg["global"]
    if not g["appRulesEnabled"]:
        return None
    for r in cfg["appRules"]:
        if (r["process"] or r["titleContains"]) and rule_matches(r, process, title):
            return r["profile"]
    return g["ruleFallbackProfile"] or None


# ---------------------------------------------------------------- storage

def config_dir():
    base = os.environ.get("XDG_CONFIG_HOME") or os.path.join(os.path.expanduser("~"), ".config")
    return os.path.join(base, "multimouse")


def state_dir():
    base = os.environ.get("XDG_STATE_HOME") or os.path.join(os.path.expanduser("~"), ".local", "state")
    return os.path.join(base, "multimouse")


def atomic_write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        f.write(text)
        f.flush()
        os.fsync(f.fileno())
    os.replace(tmp, path)


def dumps(cfg):
    return json.dumps(cfg, ensure_ascii=False, indent=2) + "\n"


class Store:
    def __init__(self, path=None):
        self.path = path or os.path.join(config_dir(), "settings.json")
        self.load_error = ""

    def load(self):
        self.load_error = ""
        try:
            with open(self.path, encoding="utf-8") as f:
                return normalize_config(json.load(f))
        except FileNotFoundError:
            return default_config()
        except (OSError, ValueError) as e:
            self.load_error = str(e)
            # keep the broken file for the user, start with defaults
            try:
                os.replace(self.path, self.path + ".broken-%d" % int(time.time()))
            except OSError:
                pass
            return default_config()

    def save(self, cfg):
        atomic_write(self.path, dumps(normalize_config(cfg)))

    # ---- backups
    def backup_dir(self):
        return os.path.join(os.path.dirname(self.path), "backups")

    def backups(self):
        """Backup files, newest first."""
        def age(path):
            try:
                return (os.path.getmtime(path), path)
            except OSError:
                return (0.0, path)
        return sorted(glob.glob(os.path.join(self.backup_dir(), "settings-*.json")), key=age, reverse=True)

    def backup(self, keep, force=False):
        """Copies the settings file into backups/ (unless it equals the newest copy)."""
        try:
            with open(self.path, encoding="utf-8") as f:
                text = f.read()
        except OSError:
            return ""
        existing = self.backups()
        if existing and not force:
            try:
                with open(existing[0], encoding="utf-8") as f:
                    if f.read() == text:
                        return ""
            except OSError:
                pass
        name = time.strftime("settings-%Y%m%d-%H%M%S.json")
        path = os.path.join(self.backup_dir(), name)
        n = 1
        while os.path.exists(path):
            n += 1
            path = os.path.join(self.backup_dir(), name.replace(".json", "-%d.json" % n))
        atomic_write(path, text)
        for old in self.backups()[max(1, keep):]:
            try:
                os.remove(old)
            except OSError:
                pass
        return path

    @staticmethod
    def read_file(path):
        return normalize_config(Store.read_raw(path))

    @staticmethod
    def read_raw(path):
        """The file's JSON as it is (for settings_platform), not yet checked."""
        with open(path, encoding="utf-8") as f:
            return json.load(f)
