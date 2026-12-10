"""Mouse gestures: strokes L / R / U / D (a port of src/core/Gesture.cpp)."""

import math

from .i18n import L

MAX_STROKES = 8
MAX_PATH = 2048

COMMANDS = ["!minimize", "!maximize", "!close", "!desktop", "!switch"]
_COMMAND_NAMES = {
    "!minimize": ("最小化", "Minimize"),
    "!maximize": ("最大化 / 元に戻す", "Maximize / restore"),
    "!close": ("ウィンドウを閉じる", "Close window"),
    "!desktop": ("デスクトップを表示", "Show desktop"),
    "!switch": ("前のウィンドウへ", "Previous window"),
}


class Tracker:
    def __init__(self):
        self.active = False
        self.strokes = ""
        self.path = []
        self.travelled = 0.0

    def begin(self, x, y):
        self.active = True
        self.anchor = (x, y)
        self.last = (x, y)
        self.strokes = ""
        self.travelled = 0.0
        self.path = [(x, y)]

    def add(self, x, y, min_stroke):
        """True when a new stroke was recognised."""
        if not self.active:
            return False
        self.travelled += math.hypot(x - self.last[0], y - self.last[1])
        self.last = (x, y)
        if len(self.path) < MAX_PATH:
            self.path.append((x, y))
        else:
            self.path[-1] = (x, y)
        dx, dy = x - self.anchor[0], y - self.anchor[1]
        if math.hypot(dx, dy) < min_stroke:
            return False
        if abs(dx) >= abs(dy):
            d = "L" if dx < 0 else "R"
        else:
            d = "U" if dy < 0 else "D"
        self.anchor = (x, y)
        if self.strokes.endswith(d) or len(self.strokes) >= MAX_STROKES:
            return False
        self.strokes += d
        return True

    def end(self):
        self.active = False
        return self.strokes


def arrows(pattern):
    return "".join({"L": "←", "U": "↑", "R": "→", "D": "↓"}.get(c, c) for c in pattern)


def action_name(action):
    if action in _COMMAND_NAMES:
        return L(*_COMMAND_NAMES[action])
    return action


def action_for(bindings, pattern):
    for b in bindings:
        if b["pattern"] == pattern:
            return b["action"]
    return ""
