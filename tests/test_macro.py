"""Macros: the same cases as the Windows tests (macro_parse, macro_player, macro_auto_click, macro_recorder)."""

import unittest

from multimouse import config, macro


def play(script, repeat, speed, until, start=1000, seed=7):
    out = []
    p = macro.Player()
    p.start(macro.parse(script).steps, repeat, speed, start, seed)
    t = start
    while t <= until and p.running:
        while True:
            s = p.next(t)
            if s is None:
                break
            out.append((t, s))
        t += 1
    return out


class Parse(unittest.TestCase):
    SCRIPT = ("# comment\nclick\nclick right 2\ndouble\nクリック 右\ndown left\nup left\nmove 100 -20\n"
              "moveby 5 5\ncenter\nreturn\nwheel -3\nhwheel 2\nkeys Ctrl+C\ntext Hello # world\n"
              "wait 100\nwait 1.5s\nwait 200-100\n繰り返し 3\n  待つ 50\n終わり\n")

    def test_all_steps(self):
        r = macro.parse(self.SCRIPT)
        self.assertTrue(r.ok, r)
        s = r.steps
        self.assertEqual(len(s), 20)
        self.assertEqual((s[0].op, s[0].button, s[0].a), ("click", 0, 1))
        self.assertEqual((s[1].button, s[1].a, s[1].line), (1, 2, 3))
        self.assertEqual((s[2].op, s[2].a), ("click", 2))
        self.assertEqual(s[3].button, 1)
        self.assertEqual((s[6].op, s[6].a, s[6].b), ("move", 100, -20))
        self.assertEqual((s[10].op, s[10].a), ("wheel", -3))
        self.assertEqual(s[12].text, "Ctrl+C")
        self.assertEqual((s[13].op, s[13].text), ("text", "Hello # world"))
        self.assertEqual((s[15].a, s[15].b), (1500, 1500))
        self.assertEqual((s[16].a, s[16].b), (100, 200))
        self.assertEqual((s[17].op, s[17].a), ("repeat", 3))
        self.assertEqual(s[19].op, "end")

    def test_errors(self):
        cases = [
            ("click\njump 3", "unknown-step", 2), ("click sideways", "bad-button", 1),
            ("move 10", "missing-value", 1), ("move 10 abc", "bad-number", 1), ("wheel 0", "bad-number", 1),
            ("wait -5\nclick", "bad-number", 1), ("wait 0x10\nclick", "bad-number", 1),
            ("keys Ctrl+NoSuchKey", "bad-keys", 1), ("repeat 2\nclick", "repeat-not-closed", 1),
            ("click\nend", "end-without-repeat", 2), ("repeat 0\nend\nclick", "empty-repeat", 2),
            ("wait 100\n# nothing", "no-action", 0), ("", "no-action", 0),
            ("repeat 1\n" * 9 + "click\n", "too-deep", 9),
        ]
        for script, err, line in cases:
            r = macro.parse(script)
            self.assertEqual((r.ok, r.error, r.line, r.steps), (False, err, line, []), script)
            self.assertTrue(macro.error_text(r))

    def test_format_round_trip(self):
        r = macro.parse(self.SCRIPT)
        again = macro.parse("".join(macro.format_step(s) + "\n" for s in r.steps))
        self.assertTrue(again.ok)
        strip = [(s.op, s.button, s.a, s.b, s.text) for s in r.steps]
        self.assertEqual([(s.op, s.button, s.a, s.b, s.text) for s in again.steps], strip)

    def test_find_macro_and_hotkeys(self):
        macros = [{"name": " Copy ", "hotkey": "Ctrl+Alt+1"}, {"name": "paste", "hotkey": ""}]
        self.assertEqual(macro.find_macro(macros, "copy"), 0)
        self.assertEqual(macro.find_macro(macros, "PASTE"), 1)
        self.assertEqual(macro.find_macro(macros, ""), -1)
        cfg = config.default_config()
        p = config.make_default_pointer(0, "mouse", "m")
        p["macro"]["macros"] = [dict(name="a", script="click", repeat=1, speed=100, hotkey="Ctrl+Alt+1")]
        p["macro"]["autoClick"]["hotkey"] = "Ctrl+Alt+2"
        cfg["pointers"]["m"] = p
        self.assertEqual(macro.macro_hotkeys(cfg), [("m", -1, "Ctrl+Alt+2"), ("m", 0, "Ctrl+Alt+1")])


class Player(unittest.TestCase):
    def test_gaps_and_waits(self):
        a = play("click\nclick right\nwait 100\nclick middle", 1, 100, 5000)
        self.assertEqual([(t, s.button) for t, s in a], [(1000, 0), (1000 + macro.STEP_GAP_MS, 1), (1110, 2)])

    def test_speed(self):
        f = play("click\nwait 100\nclick", 1, 200, 5000)
        self.assertEqual([t for t, _ in f], [1000, 1050])

    def test_nested_repeat(self):
        n = play("repeat 3\nrepeat 2\nclick\nend\nwheel 1\nend", 1, 100, 10000)
        self.assertEqual(sum(1 for _, s in n if s.op == "click"), 6)
        self.assertEqual(sum(1 for _, s in n if s.op == "wheel"), 3)

    def test_repeat_whole_script(self):
        self.assertEqual(len(play("click\nwait 10", 4, 100, 100000)), 4)
        p = macro.Player()
        p.start(macro.parse("click\nwait 10").steps, 0, 100, 0, 1)
        count = 0
        for t in range(1000):
            while p.next(t):
                count += 1
        self.assertTrue(p.running)
        self.assertEqual(count, 100)
        p.stop()
        self.assertIsNone(p.next(2000))

    def test_stall_does_not_burst(self):
        p = macro.Player()
        p.start(macro.parse("click\nwait 10").steps, 0, 100, 0, 1)
        count = 0
        while p.next(0):
            count += 1
        while p.next(60000):
            count += 1
        self.assertEqual(count, 2)

    def test_random_waits_in_range(self):
        r = play("repeat 50\nclick\nwait 20-40\nend", 1, 100, 100000)
        self.assertEqual(len(r), 50)
        for (a, _), (b, _) in zip(r, r[1:]):
            self.assertTrue(20 <= b - a <= 40)

    def test_zero_waits_do_not_spin(self):
        p = macro.Player()
        p.start(macro.parse("click\nrepeat 0\nwait 0\nend").steps, 1, 100, 0, 1)
        count = 0
        while p.next(0):
            count += 1
        self.assertEqual(count, 1)
        self.assertTrue(p.running)


class AutoClick(unittest.TestCase):
    def settings(self, **kw):
        ac = config.pointer_defaults()["macro"]["autoClick"]
        ac.update(kw)
        return ac

    def test_timing(self):
        p = macro.Player()
        p.start(macro.auto_click_steps(self.settings(intervalMs=100, holdMs=20)), 5, 100, 0, 3)
        out = []
        for t in range(2000):
            if not p.running:
                break
            while True:
                s = p.next(t)
                if s is None:
                    break
                out.append((t, s))
        self.assertEqual(len(out), 10)
        self.assertEqual((out[0][1].op, out[1][1].op), ("down", "up"))
        self.assertEqual(out[1][0] - out[0][0], 20)
        self.assertEqual(out[2][0] - out[0][0], 100)
        self.assertEqual(out[8][0], 400)

    def test_fixed_position_and_double(self):
        steps = macro.auto_click_steps(self.settings(clicks=2, button=1, fixedPosition=True, x=300, y=400,
                                                     randomPercent=20, intervalMs=100, holdMs=20))
        self.assertEqual((steps[0].op, steps[0].a, steps[0].b), ("move", 300, 400))
        downs = [s for s in steps if s.op == "down"]
        self.assertEqual(len(downs), 2)
        self.assertTrue(all(s.button == 1 for s in downs))
        self.assertEqual(steps[-1].op, "wait")
        self.assertLess(steps[-1].a, steps[-1].b)


class Recorder(unittest.TestCase):
    def test_record_and_play(self):
        r = macro.Recorder()
        r.start(1000, 10, 10)
        for i in range(1, 31):
            r.move(10 + i, 10, 1000 + i)
        r.button(0, True, 40, 10, 1100)
        r.button(0, False, 40, 10, 1150)
        r.wheel(120, False, 40, 10, 1300)
        r.wheel(120, False, 40, 10, 1310)
        r.wheel(-60, False, 40, 10, 1400)
        r.button(1, True, 40, 10, 1500)
        r.button(1, False, 40, 10, 2000)
        script = r.finish(2100)
        self.assertFalse(r.active)
        parsed = macro.parse(script)
        self.assertTrue(parsed.ok, script)
        ops = [s.op for s in parsed.steps]
        self.assertTrue(2 <= ops.count("move") <= 5)
        self.assertEqual(ops.count("click"), 1)
        self.assertEqual((ops.count("down"), ops.count("up")), (1, 1))
        self.assertEqual(sum(s.a for s in parsed.steps if s.op == "wheel"), 2)
        self.assertIn("move 40 10", script)
        p = macro.Player()
        p.start(parsed.steps, 1, 100, 0, 1)
        last_up = 0
        for t in range(3000):
            if not p.running:
                break
            while True:
                s = p.next(t)
                if s is None:
                    break
                if s.op == "up":
                    last_up = t
        self.assertTrue(990 <= last_up <= 1010, last_up)
        self.assertEqual(macro.Recorder().finish(5), "")


if __name__ == "__main__":
    unittest.main()
