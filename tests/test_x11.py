"""Tests against a real X server (Xvfb in CI): the engine, the restore record and the whole application.

They need DISPLAY. Without it they are reported as skipped, unless MM_REQUIRE_X=1 (as in CI), where
a missing X server is a failure.
"""

import json
import os
import subprocess
import sys
import tempfile
import time
import unittest

from tests import ROOT

HAVE_X = bool(os.environ.get("DISPLAY"))


def setUpModule():
    if not HAVE_X:
        if os.environ.get("MM_REQUIRE_X") == "1":
            raise RuntimeError("MM_REQUIRE_X=1 but DISPLAY is not set")
        raise unittest.SkipTest("no X server (DISPLAY is not set)")


class Isolated(unittest.TestCase):
    """Settings, state and runtime folders of its own."""

    def setUp(self):
        self.home = tempfile.TemporaryDirectory()
        self.saved_env = dict(os.environ)
        for k, sub in (("XDG_CONFIG_HOME", "config"), ("XDG_STATE_HOME", "state"), ("XDG_CACHE_HOME", "cache"),
                       ("XDG_RUNTIME_DIR", "run")):
            os.environ[k] = os.path.join(self.home.name, sub)
            os.makedirs(os.environ[k], mode=0o700)

    def tearDown(self):
        os.environ.clear()
        os.environ.update(self.saved_env)
        self.home.cleanup()


class EngineTest(Isolated):
    def setUp(self):
        super().setUp()
        from multimouse import config, engine, i18n, x11
        i18n.set_language("ja")
        self.config, self.x11 = config, x11
        self.cfg = config.default_config()
        self.e = engine.Engine(self.cfg)
        self.e.start()
        mice = [p for p in self.e.pointers.values() if p.kind == "mouse" and p.slaves]
        self.assertTrue(mice, "the X server has no mouse")
        self.p = mice[0]
        self.slave = self.p.slaves[0]

    def tearDown(self):
        self.e.stop()
        super().tearDown()

    def own_pointer(self):
        self.e.main_key = "someone-else"  # the only mouse gets a pointer of its own
        self.e._on_motion(self.p, 3, 3)
        self.assertTrue(self.p.own)
        return self.p

    def masters(self):
        return [d for d in self.e.x.devices() if d.is_master and d.name.startswith("MultiMouse:")]

    def set_pos(self, x, y):
        self.e.x.warp(self.p.master, x, y)
        self.e.x.sync()

    def pos(self):
        return self.e.position(self.p)

    def test_own_master_and_teardown(self):
        p = self.own_pointer()
        names = [d.name for d in self.masters()]
        self.assertIn(p.master_name + " pointer", names)
        dev = {d.id: d for d in self.e.x.devices()}[self.slave]
        self.assertEqual(dev.attachment, p.master)
        self.assertEqual(self.e.pointer_list()[0][2], "専用ポインタ")
        self.e.set_enabled(False)
        self.assertEqual(self.masters(), [])
        dev = {d.id: d for d in self.e.x.devices()}[self.slave]
        self.assertEqual(dev.attachment, self.e.core_ptr)
        self.assertFalse(os.path.exists(self.e.record.path))

    def test_custom_movement_and_wrap(self):
        self.own_pointer()
        m = self.p.cfg["movement"]
        m.update(mode="custom", sensitivity=2.0, acceleration=0.0)
        self.e.set_config(self.cfg)
        ctm = self.e.x.get_prop(self.slave, "Coordinate Transformation Matrix")
        self.assertTrue(all(abs(v) < 1e-9 for v in ctm[2][:8]), ctm)  # the server no longer moves it
        self.set_pos(500, 500)
        self.e._on_motion(self.p, 10, 0)
        self.assertEqual(self.pos(), (520, 500))
        m["sensitivity"] = 1.0
        self.p.cfg["display"]["edgeMode"] = "wrap"
        self.e.set_config(self.cfg)
        width = self.e.monitors[0].width
        self.set_pos(width - 1, 300)
        self.e._on_motion(self.p, 5, 0)
        self.assertEqual(self.pos(), (4, 300))
        m["mode"] = "windows"
        self.e.set_config(self.cfg)
        ctm = self.e.x.get_prop(self.slave, "Coordinate Transformation Matrix")
        self.assertEqual([round(v, 6) for v in ctm[2]], [1, 0, 0, 0, 1, 0, 0, 0, 1])

    def test_button_map_and_lock(self):
        self.own_pointer()
        bmap = self.p.cfg["buttons"]["map"]
        bmap[0] = {"action": "right"}
        bmap[1] = {"action": "gesture"}
        self.e.set_config(self.cfg)
        self.assertEqual(self.e.x.button_map(self.slave)[:3], [3, 2, 0])
        # nobody is a priority pointer: the pointer in use keeps clicking
        self.e.toggle_lock_others()
        self.assertTrue(self.e.locked)
        self.assertFalse(self.p.blocked)
        self.e.toggle_lock_others()
        # with a priority pointer (another connected mouse), this one is stopped
        from multimouse.engine import Pointer
        other = self.config.make_default_pointer(5, "mouse", "x")
        other["assist"]["priority"] = True
        self.e.pointers["other"] = Pointer("other", other)
        self.e.toggle_lock_others()
        self.assertTrue(self.p.blocked)
        self.assertEqual(self.e.x.button_map(self.slave)[:3], [0, 0, 0])
        self.e.toggle_lock_others()
        self.assertFalse(self.p.blocked)
        self.assertEqual(self.e.x.button_map(self.slave)[:3], [3, 2, 0])
        self.e.set_enabled(False)
        self.assertEqual(self.e.x.button_map(self.slave)[:3], [1, 2, 3])

    def test_view_only_floats_the_device(self):
        self.own_pointer()
        self.p.cfg["assist"]["viewOnly"] = True
        self.e.set_config(self.cfg)
        dev = {d.id: d for d in self.e.x.devices()}[self.slave]
        self.assertEqual(dev.use, self.x11.XIFloatingSlave)
        self.assertTrue(self.e.software_moved(self.p))
        self.e.set_enabled(False)
        dev = {d.id: d for d in self.e.x.devices()}[self.slave]
        self.assertEqual(dev.use, self.x11.XISlavePointer)

    def test_macro_and_recording(self):
        self.own_pointer()
        self.p.cfg["macro"]["macros"] = [{"name": "m", "script": "move 100 100\nclick left\nmoveby 10 5",
                                          "repeat": 1, "speed": 100, "hotkey": ""}]
        self.e.toggle_macro(self.p, 0)
        end = time.monotonic() + 3
        while self.p.player and time.monotonic() < end:
            self.e.tick()
            time.sleep(0.01)
        self.assertIsNone(self.p.player)
        self.assertEqual(self.pos(), (110, 105))
        self.assertTrue(self.e.start_recording(self.p.key))
        self.set_pos(200, 150)
        self.e.recorder.move(200, 150, int(time.monotonic() * 1000) + 50)
        script = self.e.stop_recording()
        self.assertIn("move 200 150", script)

    def test_auto_click_count(self):
        self.own_pointer()
        ac = self.p.cfg["macro"]["autoClick"]
        ac.update(count=3, intervalMs=20, holdMs=5)
        self.e.start_auto_click(self.p)
        end = time.monotonic() + 3
        while self.p.player and time.monotonic() < end:
            self.e.tick()
            time.sleep(0.005)
        self.assertIsNone(self.p.player)

    def test_gather_and_summon(self):
        self.own_pointer()
        self.set_pos(1500, 900)
        self.e.x.warp(self.e.core_ptr, 300, 300)
        self.e.x.sync()
        self.e.gather()
        x, y = self.pos()
        self.assertLess(abs(x - 300) + abs(y - 300), 200)
        self.set_pos(1500, 900)
        self.e.summon(self.p.key)
        self.assertEqual(self.pos(), (340, 340))

    def test_keys_and_text(self):
        self.e.send_keys("Ctrl+C")
        self.e.type_text("aZ!")
        self.assertEqual(self.e.x.sync(), [])
        self.assertEqual(self.e.x.keys_down() - {0}, set())


class RestoreTest(Isolated):
    def test_restore_command_removes_leftovers(self):
        from multimouse import x11
        from multimouse.restore import Record
        d = x11.Display()
        try:
            self.assertTrue(d.add_master("MultiMouse:77"))
            d.sync()
            r = Record()
            r.save()  # a run that ended without cleaning up
            out = subprocess.run([sys.executable, os.path.join(ROOT, "multimouse.py"), "--restore"],
                                 capture_output=True, text=True, timeout=60, env=dict(os.environ, LANG="C"))
            self.assertEqual(out.returncode, 0, out.stderr)
            names = [x.name for x in d.devices()]
            self.assertFalse([n for n in names if n.startswith("MultiMouse:")], names)
        finally:
            for dev in d.devices():
                if dev.is_master and dev.name.startswith("MultiMouse:"):
                    d.remove_master(dev.id)
            d.close()


class ApplicationTest(Isolated):
    """The whole program in both languages (tests/gui_driver.py)."""

    def run_driver(self, lang):
        out = subprocess.run([sys.executable, os.path.join(ROOT, "tests", "gui_driver.py"), lang],
                             capture_output=True, text=True, timeout=180, env=dict(os.environ, HOME=self.home.name))
        log = out.stdout + out.stderr
        self.assertEqual(out.returncode, 0, log)
        self.assertIn("result 0 0", out.stdout, log)
        for bad in ("Traceback", "Gtk-CRITICAL", "Gdk-WARNING", "Gdk-CRITICAL", "GLib-CRITICAL"):
            self.assertNotIn(bad, log)
        return out.stdout

    def test_japanese(self):
        self.run_driver("ja")

    def test_english_has_no_japanese_left(self):
        out = self.run_driver("en")
        self.assertNotIn("texts-in-japanese", out)

    def test_settings_saved(self):
        self.run_driver("ja")
        path = os.path.join(os.environ["XDG_CONFIG_HOME"], "multimouse", "settings.json")
        with open(path, encoding="utf-8") as f:
            cfg = json.load(f)
        self.assertEqual(cfg["version"], 3)
        self.assertTrue(cfg["pointers"])


if __name__ == "__main__":
    unittest.main()
