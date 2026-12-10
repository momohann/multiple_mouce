"""Macros: the script language, player, auto clicker steps and recorder.

A port of src/core/Macro.cpp; scripts behave the same on Windows and Linux.

    click [button] [count]   double / triple [button]   down / up [button]
    move x y   moveby dx dy   center   return
    wheel n   hwheel n   keys Ctrl+C   text hello
    wait 500 | wait 2s | wait 100-300   repeat n ... end   (# comments)
"""

from dataclasses import dataclass, field

from . import hotkey
from .i18n import T

MAX_STEPS = 20000
MAX_NESTING = 8
STEP_GAP_MS = 10

WORDS = {
    "click": ("click", 1), "クリック": ("click", 1),
    "double": ("click", 2), "ダブルクリック": ("click", 2),
    "triple": ("click", 3), "トリプルクリック": ("click", 3),
    "down": ("down", 0), "押す": ("down", 0),
    "up": ("up", 0), "離す": ("up", 0),
    "move": ("move", 0), "移動": ("move", 0),
    "moveby": ("moveby", 0), "相対移動": ("moveby", 0),
    "center": ("center", 0), "中央": ("center", 0),
    "return": ("back", 0), "元の位置": ("back", 0),
    "wheel": ("wheel", 0), "ホイール": ("wheel", 0),
    "hwheel": ("hwheel", 0), "横ホイール": ("hwheel", 0),
    "keys": ("keys", 0), "キー": ("keys", 0),
    "text": ("text", 0), "文字": ("text", 0),
    "wait": ("wait", 0), "待つ": ("wait", 0),
    "repeat": ("repeat", 0), "繰り返し": ("repeat", 0),
    "end": ("end", 0), "終わり": ("end", 0),
}
BUTTON_NAMES = [
    ("left", "l", "左"), ("right", "r", "右"), ("middle", "m", "中"),
    ("back", "x1", "戻る"), ("forward", "x2", "進む"),
]
BUTTON_WORDS = ["left", "right", "middle", "back", "forward"]

_SPACES = (" ", "\t", "　")


def _lower_ascii(s):
    return "".join(chr(ord(c) + 32) if "A" <= c <= "Z" else c for c in s)


def _trim(s):
    return s.strip(" \t\r　")


def _tokens(s):
    out, cur = [], ""
    for c in s:
        if c in _SPACES:
            if cur:
                out.append(cur)
                cur = ""
        else:
            cur += c
    if cur:
        out.append(cur)
    return out


def _number(t, lo, hi, seconds=False):
    """A whole number in [lo, hi] (None if not); "2s" / "1.5s" are seconds when seconds."""
    s = _lower_ascii(t)
    scale = 1.0
    if seconds:
        if len(s) > 2 and s.endswith("ms"):
            s = s[:-2]
        elif len(s) > 1 and s.endswith("s"):
            s = s[:-1]
            scale = 1000.0
    if not s or len(s) > 12:
        return None
    for c in s:
        if not (("0" <= c <= "9") or c in "+-" or (c == "." and scale != 1.0)):
            return None
    try:
        v = float(s) * scale
    except ValueError:
        return None
    if not (lo <= v <= hi):
        return None
    return int(v + (0.5 if v >= 0 else -0.5))


def button_from_name(name):
    n = _lower_ascii(name)
    for i, names in enumerate(BUTTON_NAMES):
        if n in names:
            return i
    return -1


@dataclass
class Step:
    op: str
    line: int = 0
    button: int = 0
    a: int = 0
    b: int = 0
    text: str = ""


@dataclass
class ParseResult:
    ok: bool = True
    steps: list = field(default_factory=list)
    error: str = ""      # unknown-step, bad-button, bad-number, bad-keys, missing-value, too-many-steps,
                         # repeat-not-closed, end-without-repeat, too-deep, empty-repeat, no-action
    line: int = 0
    detail: str = ""


def parse(script):
    r = ParseResult()

    def fail(err, line, detail=""):
        return ParseResult(False, [], err, line, detail[:60])

    open_ = []
    any_action = False
    for line_no, raw in enumerate((script or "").split("\n"), 1):
        line = _trim(raw)
        if not line or line.startswith("#") or line.startswith("//"):
            continue
        end = 0
        while end < len(line) and line[end] not in _SPACES:
            end += 1
        word = _lower_ascii(line[:end])
        if word not in WORDS:
            return fail("unknown-step", line_no, line[:end])
        op, clicks = WORDS[word]
        rest = _trim(line[end:])
        if op != "text" and "#" in rest:
            rest = _trim(rest[:rest.index("#")])
        args = _tokens(rest)
        s = Step(op, line_no)
        if op in ("click", "down", "up"):
            s.a = clicks
            i = 0
            if i < len(args):
                b = button_from_name(args[i])
                if b >= 0:
                    s.button = b
                    i += 1
                elif not (op == "click" and _number(args[i], 1, 10) is not None):
                    return fail("bad-button", line_no, args[i])
            if i < len(args):
                n = _number(args[i], 1, 10) if op == "click" else None
                if n is None:
                    return fail("bad-number", line_no, args[i])
                s.a = n
                i += 1
            if i < len(args):
                return fail("bad-number", line_no, args[i])
            any_action = True
        elif op in ("move", "moveby"):
            if len(args) < 2:
                return fail("missing-value", line_no)
            a = _number(args[0], -100000, 100000)
            if a is None:
                return fail("bad-number", line_no, args[0])
            b = _number(args[1], -100000, 100000)
            if b is None:
                return fail("bad-number", line_no, args[1])
            if len(args) > 2:
                return fail("bad-number", line_no, args[2])
            s.a, s.b = a, b
            any_action = True
        elif op in ("center", "back"):
            if args:
                return fail("bad-number", line_no, args[0])
            any_action = True
        elif op in ("wheel", "hwheel"):
            if not args:
                return fail("missing-value", line_no)
            a = _number(args[0], -100, 100)
            if a is None or a == 0:
                return fail("bad-number", line_no, args[0])
            if len(args) > 1:
                return fail("bad-number", line_no, args[1])
            s.a = a
            any_action = True
        elif op == "keys":
            if not rest:
                return fail("missing-value", line_no)
            if not hotkey.parse(rest).valid():
                return fail("bad-keys", line_no, rest)
            s.text = rest
            any_action = True
        elif op == "text":
            if not rest:
                return fail("missing-value", line_no)
            s.text = rest[:2000]
            any_action = True
        elif op == "wait":
            if not args:
                return fail("missing-value", line_no)
            if len(args) > 1:
                return fail("bad-number", line_no, args[1])
            v = args[0]
            dash = v.find("-", 1)
            if dash >= 0:
                a = _number(v[:dash], 0, 3600000, True)
                b = _number(v[dash + 1:], 0, 3600000, True)
                if a is None or b is None:
                    return fail("bad-number", line_no, v)
                s.a, s.b = min(a, b), max(a, b)
            else:
                a = _number(v, 0, 3600000, True)
                if a is None:
                    return fail("bad-number", line_no, v)
                s.a = s.b = a
        elif op == "repeat":
            if not args:
                return fail("missing-value", line_no)
            a = _number(args[0], 0, 1000000)
            if a is None:
                return fail("bad-number", line_no, args[0])
            if len(args) > 1:
                return fail("bad-number", line_no, args[1])
            if len(open_) >= MAX_NESTING:
                return fail("too-deep", line_no)
            s.a = a
            open_.append(len(r.steps))
        elif op == "end":
            if args:
                return fail("bad-number", line_no, args[0])
            if not open_:
                return fail("end-without-repeat", line_no)
            if open_[-1] + 1 == len(r.steps):
                return fail("empty-repeat", line_no)
            open_.pop()
        if len(r.steps) >= MAX_STEPS:
            return fail("too-many-steps", line_no)
        r.steps.append(s)
    if open_:
        return fail("repeat-not-closed", r.steps[open_[-1]].line)
    if not any_action:
        return fail("no-action", 0)
    return r


def error_text(r):
    d = r.detail
    what = {
        "unknown-step": lambda: T("「%1」という手順はありません。", d),
        "bad-button": lambda: T("「%1」はボタンの名前ではありません（left / right / middle / back / forward）。", d),
        "bad-number": lambda: T("「%1」は使えない値です。", d),
        "bad-keys": lambda: T("「%1」はキー操作として認識できません。", d),
        "missing-value": lambda: T("値が足りません。"),
        "too-many-steps": lambda: T("手順が多すぎます。"),
        "repeat-not-closed": lambda: T("repeat に対応する end がありません。"),
        "end-without-repeat": lambda: T("end に対応する repeat がありません。"),
        "too-deep": lambda: T("repeat の入れ子が深すぎます（8 段まで）。"),
        "empty-repeat": lambda: T("repeat と end の間に手順がありません。"),
    }
    if r.ok or not r.error:
        return ""
    if r.error == "no-action":
        return T("クリック・移動・キー操作などの手順を書いてください。")
    return T("%1 行目: %2", r.line, what[r.error]())


def format_step(s):
    if s.op == "click":
        return "click " + BUTTON_WORDS[s.button] + (" %d" % s.a if s.a > 1 else "")
    if s.op in ("down", "up"):
        return s.op + " " + BUTTON_WORDS[s.button]
    if s.op in ("move", "moveby"):
        return "%s %d %d" % (s.op, s.a, s.b)
    if s.op == "center":
        return "center"
    if s.op == "back":
        return "return"
    if s.op in ("wheel", "hwheel"):
        return "%s %d" % (s.op, s.a)
    if s.op in ("keys", "text"):
        return s.op + " " + s.text
    if s.op == "wait":
        return "wait %d" % s.a + ("-%d" % s.b if s.b > s.a else "")
    if s.op == "repeat":
        return "repeat %d" % s.a
    return "end"


class Player:
    """Hands out the actions of a script as their time comes (all times in ms)."""

    def __init__(self):
        self.running = False
        self.steps = []

    def start(self, steps, repeat, speed, now, seed=0):
        self.steps = list(steps)
        self.loops = []
        self.pc = 0
        self.repeat = max(0, repeat)
        self.round = 0
        self.speed = max(10, min(1000, speed))
        self.clock = now
        self.gap_pending = False
        self.rng = (seed or 0x9E3779B9) & 0xFFFFFFFF
        self.running = bool(self.steps)

    def stop(self):
        self.running = False

    def wait_ms(self, s):
        v = s.a
        if s.b > s.a:
            r = self.rng
            r ^= (r << 13) & 0xFFFFFFFF
            r ^= r >> 17
            r ^= (r << 5) & 0xFFFFFFFF
            self.rng = r
            v = s.a + r % (s.b - s.a + 1)
        return (v * 100 + self.speed // 2) // self.speed

    def next_due(self):
        """Time of the next action (None when stopped)."""
        return self.clock if self.running else None

    def next(self, now):
        """The next action due at `now`, or None."""
        if not self.running:
            return None
        if now > self.clock + 250:
            self.clock = now
        for _ in range(10000):
            if now < self.clock:
                return None
            if self.pc >= len(self.steps):
                self.round += 1
                if self.repeat != 0 and self.round >= self.repeat:
                    self.running = False
                    return None
                self.pc = 0
                self.loops = []
                continue
            s = self.steps[self.pc]
            if s.op == "wait":
                self.clock += self.wait_ms(s)
                self.gap_pending = False
                self.pc += 1
                continue
            if s.op == "repeat":
                self.loops.append([self.pc, -1 if s.a == 0 else s.a - 1])
                self.pc += 1
                continue
            if s.op == "end":
                if not self.loops:
                    self.pc += 1
                    continue
                loop = self.loops[-1]
                if loop[1] == 0:
                    self.loops.pop()
                    self.pc += 1
                    continue
                if loop[1] > 0:
                    loop[1] -= 1
                self.pc = loop[0] + 1
                continue
            if self.gap_pending:
                self.gap_pending = False
                self.clock += max(2, STEP_GAP_MS * 100 // self.speed)
                if now < self.clock:
                    return None
            self.pc += 1
            self.gap_pending = True
            return s
        self.clock = now + 1
        return None


def auto_click_steps(ac):
    steps = []
    button = max(0, min(4, ac["button"]))
    clicks = max(1, min(3, ac["clicks"]))
    hold = max(1, min(2000, ac["holdMs"]))
    between = 40
    used = 0
    if ac["fixedPosition"]:
        steps.append(Step("move", a=ac["x"], b=ac["y"]))
        used += STEP_GAP_MS
    for i in range(clicks):
        steps.append(Step("down", button=button))
        steps.append(Step("wait", a=hold, b=hold))
        steps.append(Step("up", button=button))
        used += hold
        if i + 1 < clicks:
            steps.append(Step("wait", a=between, b=between))
            used += between
    interval = max(10, min(600000, ac["intervalMs"]))
    spread = interval * max(0, min(50, ac["randomPercent"])) // 100
    a = max(1, interval - spread - used)
    steps.append(Step("wait", a=a, b=max(a, interval + spread - used)))
    return steps


class Recorder:
    MOVE_EVERY_MS = 15
    MAX_EVENTS = 10000

    def __init__(self):
        self.active = False
        self.events = []

    def start(self, now, x, y):
        self.events = []
        self.active = True
        self.x = self.kept_x = x
        self.y = self.kept_y = y
        self.last_move = self.kept_move = now
        self.move_pending = False
        self.accum = {False: 0, True: 0}
        self._add(now, Step("move", a=x, b=y))

    def _add(self, t, s):
        if len(self.events) < self.MAX_EVENTS:
            self.events.append([t, s])

    def _flush_move(self):
        if not self.move_pending:
            return
        self._add(self.last_move, Step("move", a=self.x, b=self.y))
        self.kept_x, self.kept_y, self.kept_move = self.x, self.y, self.last_move
        self.move_pending = False

    def move(self, x, y, now):
        if not self.active:
            return
        self.x, self.y, self.last_move = x, y, now
        self.move_pending = x != self.kept_x or y != self.kept_y
        if self.move_pending and now - self.kept_move >= self.MOVE_EVERY_MS:
            self._flush_move()

    def button(self, button, down, x, y, now):
        if not self.active:
            return
        self.move(x, y, now)
        self._flush_move()
        self._add(now, Step("down" if down else "up", button=max(0, min(4, button))))

    def wheel(self, delta, horizontal, x, y, now):
        """delta in Windows units (120 = one notch; positive = up / right)."""
        if not self.active:
            return
        self.move(x, y, now)
        self._flush_move()
        self.accum[horizontal] += delta
        acc = self.accum[horizontal]
        notches = int(acc / 120)
        if notches == 0:
            return
        self.accum[horizontal] = acc - notches * 120
        op = "hwheel" if horizontal else "wheel"
        if self.events:
            t, last = self.events[-1]
            if last.op == op and (last.a > 0) == (notches > 0) and now - t < 120 and abs(last.a + notches) <= 100:
                last.a += notches
                return
        self._add(now, Step(op, a=max(-100, min(100, notches))))

    def finish(self, now):
        if not self.active:
            return ""
        self._flush_move()
        self.active = False
        out = []
        t0 = self.events[0][0] if self.events else now
        played = 0
        i = 0
        while i < len(self.events):
            t, step = self.events[i]
            step = Step(step.op, step.line, step.button, step.a, step.b, step.text)
            skip = 0
            if step.op == "down" and i + 1 < len(self.events):
                nt, ns = self.events[i + 1]
                if ns.op == "up" and ns.button == step.button and nt - t <= 200:
                    step.op = "click"
                    step.a = 1
                    skip = 1
            at = t - t0
            if i == 0:
                played = at
            elif at > played:
                out.append("wait %d" % min(at - played, 3600000))
                played = at
            else:
                played += STEP_GAP_MS
            out.append(format_step(step))
            i += 1 + skip
        self.events = []
        return "".join(line + "\n" for line in out)


def find_macro(macros, name):
    want = _lower_ascii(_trim(name or ""))
    if not want:
        return -1
    for i, m in enumerate(macros):
        if _lower_ascii(_trim(m["name"])) == want:
            return i
    return -1


def macro_hotkeys(cfg):
    """(pointer key, macro index or -1 for the auto clicker, hotkey), at most 64."""
    out = []
    for key, p in cfg["pointers"].items():
        m = p["macro"]
        if hotkey.parse(m["autoClick"]["hotkey"]).valid():
            out.append((key, -1, m["autoClick"]["hotkey"]))
        for i, e in enumerate(m["macros"]):
            if hotkey.parse(e["hotkey"]).valid():
                out.append((key, i, e["hotkey"]))
        if len(out) >= 64:
            return out[:64]
    return out
