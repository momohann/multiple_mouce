"""Key combinations ("Ctrl+Alt+Shift+F12") in the Windows version's notation.

Names, aliases and formatting follow src/core/Settings.cpp (parseHotkey and
formatHotkey) so settings files work on both systems. "Win" is the Super key.
"""

from dataclasses import dataclass

# Windows key name -> X keysym name.
NAMED_KEYS = [
    ("Pause", "Pause"), ("Space", "space"), ("PageUp", "Prior"), ("PageDown", "Next"),
    ("End", "End"), ("Home", "Home"), ("Left", "Left"), ("Up", "Up"),
    ("Right", "Right"), ("Down", "Down"), ("Insert", "Insert"), ("Delete", "Delete"),
    ("ScrollLock", "Scroll_Lock"), ("Enter", "Return"), ("Esc", "Escape"), ("Tab", "Tab"),
    ("Backspace", "BackSpace"), ("PrintScreen", "Print"), ("Apps", "Menu"),
    ("VolumeMute", "XF86AudioMute"), ("VolumeDown", "XF86AudioLowerVolume"),
    ("VolumeUp", "XF86AudioRaiseVolume"), ("NextTrack", "XF86AudioNext"),
    ("PrevTrack", "XF86AudioPrev"), ("MediaStop", "XF86AudioStop"), ("PlayPause", "XF86AudioPlay"),
    ("BrowserBack", "XF86Back"), ("BrowserForward", "XF86Forward"), ("BrowserRefresh", "XF86Reload"),
    ("Plus", "plus"), ("Comma", "comma"), ("Minus", "minus"), ("Period", "period"),
]
ALIASES = [("Escape", "Esc"), ("Return", "Enter"), ("Del", "Delete"), ("Ins", "Insert"),
           ("PgUp", "PageUp"), ("PgDn", "PageDown")]

_BY_LOWER = {n.lower(): n for n, _ in NAMED_KEYS}
_BY_LOWER.update({a.lower(): t for a, t in ALIASES})
_SYM = dict(NAMED_KEYS)


@dataclass(frozen=True)
class Hotkey:
    key: str = ""          # canonical Windows-style name: "A", "7", "F12", "PageUp"
    ctrl: bool = False
    alt: bool = False
    shift: bool = False
    win: bool = False

    def valid(self):
        return bool(self.key)

    def keysym_name(self):
        if not self.key:
            return ""
        if len(self.key) == 1:
            return self.key.lower() if self.key.isalpha() else self.key
        return _SYM.get(self.key, self.key)  # F1..F24 are the same in X


def parse(s):
    h = dict(key="", ctrl=False, alt=False, shift=False, win=False)
    for part in (p.strip() for p in (s or "").split("+")):
        if not part:
            continue
        low = part.lower()
        if low in ("ctrl", "control"):
            h["ctrl"] = True
        elif low == "alt":
            h["alt"] = True
        elif low == "shift":
            h["shift"] = True
        elif low in ("win", "super"):
            h["win"] = True
        else:
            up = part.upper()
            if len(up) == 1 and (("A" <= up <= "Z") or ("0" <= up <= "9")):
                h["key"] = up
            elif len(up) >= 2 and up[0] == "F" and up[1:].isdigit():
                n = int(up[1:])
                if 1 <= n <= 24:
                    h["key"] = "F%d" % n
            elif low in _BY_LOWER:
                h["key"] = _BY_LOWER[low]
    return Hotkey(**h)


def format(h):
    if not h.valid():
        return ""
    s = ""
    if h.ctrl:
        s += "Ctrl+"
    if h.alt:
        s += "Alt+"
    if h.shift:
        s += "Shift+"
    if h.win:
        s += "Win+"
    return s + h.key


def normalize(s):
    return format(parse(s))


def from_keysym(keysym_name, ctrl=False, alt=False, shift=False, win=False):
    """The hotkey for a key pressed in a "press a key" field ("" for modifiers alone)."""
    if not keysym_name:
        return Hotkey()
    if len(keysym_name) == 1 and keysym_name.isalnum():
        key = keysym_name.upper()
    elif keysym_name[0] == "F" and keysym_name[1:].isdigit() and 1 <= int(keysym_name[1:]) <= 24:
        key = keysym_name
    else:
        key = ""
        for name, sym in NAMED_KEYS:
            if sym == keysym_name:
                key = name
                break
        if keysym_name in ("KP_Enter",):
            key = "Enter"
    return Hotkey(key, ctrl, alt, shift, win) if key else Hotkey()
