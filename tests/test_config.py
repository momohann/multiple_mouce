"""Settings: defaults, normalization, movement math, profiles and storage."""

import json
import math
import os
import tempfile
import unittest

from multimouse import config

WINDOWS_FEATURE_KEYS = [
    "diagnostics", "device-test", "updates", "backup", "button-mapping", "gestures", "scroll-invert", "autoscroll",
    "screen-edges", "curve-editor", "gather", "view-only", "annotation", "spotlight", "priority", "keyboard-pairing",
    "owner-indicator", "pen-pressure", "pen-priority", "touch-options", "gamepad", "auto-hide", "dwell-click",
    "click-sounds", "profiles", "app-profiles", "capture-hide", "macros",
]


class Defaults(unittest.TestCase):
    def test_default_config_is_stable(self):
        a = config.default_config()
        self.assertEqual(a["version"], config.CONFIG_VERSION)
        self.assertEqual(config.normalize_config(json.loads(config.dumps(a))), a)

    def test_hotkeys_match_windows(self):
        g = config.global_defaults()
        self.assertEqual(g["toggleHotkey"], "Ctrl+Alt+Shift+F12")
        self.assertEqual(g["menuHotkey"], "Ctrl+Alt+Shift+M")
        self.assertEqual(g["macroStopHotkey"], "Ctrl+Alt+Shift+X")

    def test_default_pointer(self):
        p = config.make_default_pointer(1, "pen", "Wacom")
        self.assertEqual(p["kind"], "pen")
        self.assertEqual(p["appearance"]["shape"], "dot")
        self.assertTrue(p["name"].endswith(" 2"))
        self.assertNotEqual(config.palette_hex(0), config.palette_hex(1))


class Normalize(unittest.TestCase):
    def test_bad_values_fall_back(self):
        p = config.normalize_pointer({
            "kind": "toaster", "movement": {"mode": "warp", "sensitivity": 1e9, "curveX": "x"},
            "appearance": {"fill": "nonsense", "size": -4},
            "buttons": {"map": [{"action": "explode"}, {"action": "keys", "keys": "Ctrl+C"}]},
            "macro": {"macros": [{"name": "m", "speed": 99999}, "junk"]},
        })
        self.assertEqual(p["kind"], "unknown")
        self.assertEqual(p["movement"]["mode"], "windows")
        self.assertLessEqual(p["movement"]["sensitivity"], 20)
        self.assertEqual(p["movement"]["curveX"], config.DEFAULT_CURVE)
        self.assertEqual(p["buttons"]["map"][0], {"action": "default"})
        self.assertEqual(p["buttons"]["map"][1], {"action": "keys", "keys": "Ctrl+C"})
        self.assertEqual(len(p["buttons"]["map"]), config.MOUSE_BUTTONS)
        self.assertEqual(len(p["macro"]["macros"]), 1)
        self.assertEqual(p["macro"]["macros"][0]["speed"], 1000)
        self.assertTrue(p["appearance"]["fill"].startswith("#"))

    def test_unknown_keys_are_kept(self):
        cfg = config.normalize_config({"global": {"futureSetting": 3}, "somethingNew": [1],
                                       "pointers": {"k": {"windowsOnly": {"a": 1}}}})
        self.assertEqual(cfg["global"]["futureSetting"], 3)
        self.assertEqual(cfg["somethingNew"], [1])
        self.assertEqual(cfg["pointers"]["k"]["windowsOnly"], {"a": 1})

    def test_types_are_enforced(self):
        g = config.normalize_global({"enabled": "yes", "backupKeep": True, "gamepadSpeed": float("nan")})
        self.assertIs(g["enabled"], True)
        self.assertEqual(g["backupKeep"], config.global_defaults()["backupKeep"])
        self.assertTrue(math.isfinite(g["gamepadSpeed"]))

    def test_curve(self):
        pts = config.normalize_curve([[20, 3], [0, 1], [10, 2], [10.001, 2.5], [-1, 2]])
        self.assertEqual(len(pts), 3)
        self.assertEqual(pts[0][0], 0)
        self.assertGreater(pts[1][0], 9.9)
        self.assertEqual(pts[2][0], 20)
        self.assertAlmostEqual(config.evaluate_curve(pts, 0), 1.0)
        self.assertAlmostEqual(config.evaluate_curve(pts, 5), 1.0 + 0.5 * (pts[1][1] - 1.0), 3)
        self.assertAlmostEqual(config.evaluate_curve(pts, 100), 3.0)
        self.assertEqual(config.normalize_curve([[1, 1]]), config.DEFAULT_CURVE)


class Motion(unittest.TestCase):
    """The same cases as the Windows tests (accel_modes, speed_curve)."""

    def movement(self, **kw):
        m = config.pointer_defaults()["movement"]
        m.update(kw)
        return m

    def test_hardware_and_system_modes_pass_through(self):
        self.assertEqual(config.compute_motion(7, -3, self.movement(mode="hardware")), (7, -3))
        self.assertEqual(config.compute_motion(7, -3, self.movement(mode="windows")), (7, -3))

    def test_custom(self):
        m = self.movement(mode="custom", sensitivity=2.0, acceleration=0.0, invertY=True)
        self.assertEqual(config.compute_motion(3, 4, m), (6, -8))
        m.update(acceleration=1.0, accelCap=3.0, invertY=False)
        x, _ = config.compute_motion(100, 0, m)
        self.assertAlmostEqual(x, 100 * 3.0 * 2.0)

    def test_curve(self):
        m = self.movement(mode="curve", curveX=[[0, 1], [10, 3]], curveY=[[0, 2], [10, 2]])
        x, y = config.compute_motion(3, 4, m)  # speed 5 -> gain 2
        self.assertAlmostEqual(x, 6.0)
        self.assertAlmostEqual(y, 8.0)
        m["curveSeparateY"] = True
        _, y = config.compute_motion(0, 20, m)  # speed 20: Y gain 2
        self.assertAlmostEqual(y, 40.0)

    def test_software_movement(self):
        p = config.pointer_defaults()
        self.assertFalse(config.software_movement(p))
        p["movement"]["mode"] = "curve"
        self.assertTrue(config.software_movement(p))


class Features(unittest.TestCase):
    def test_unavailable_features_are_off(self):
        g = config.global_defaults()
        for key in config.UNAVAILABLE_FEATURES:
            self.assertFalse(config.feature_on(g, key))
        self.assertTrue(config.feature_on(g, "macros"))
        g["disabledFeatures"] = ["macros"]
        self.assertFalse(config.feature_on(g, "macros"))

    def test_feature_keys_match_windows(self):
        # the keys of src/core/Features.cpp of the Windows version 0.5.2, in the same order
        self.assertEqual([key for key, *_ in config.FEATURES], WINDOWS_FEATURE_KEYS)


class Profiles(unittest.TestCase):
    def test_snapshot_and_apply(self):
        cfg = config.default_config()
        cfg["pointers"]["a"] = config.make_default_pointer(0, "mouse", "A")
        cfg["global"]["spotlightRadius"] = 300
        snap = config.profile_snapshot(cfg)
        cfg["global"]["spotlightRadius"] = 100
        cfg["pointers"]["a"]["name"] = "changed"
        cfg["pointers"]["b"] = config.make_default_pointer(1, "mouse", "B")
        out = config.apply_profile(cfg, snap)
        self.assertEqual(out["global"]["spotlightRadius"], 300)
        self.assertEqual(out["pointers"]["a"]["name"], snap["pointers"]["a"]["name"])
        self.assertIn("b", out["pointers"])  # not in the profile: kept

    def test_rules(self):
        cfg = config.default_config()
        g = cfg["global"]
        cfg["appRules"] = [{"process": "firefox.exe", "titleContains": "", "profile": "web"},
                           {"process": "", "titleContains": "slides", "profile": "talk"}]
        g["appRulesEnabled"] = True
        g["ruleFallbackProfile"] = "base"
        self.assertEqual(config.profile_for_window(cfg, "firefox", "x"), "web")
        self.assertEqual(config.profile_for_window(cfg, "Firefox", "x"), "web")
        self.assertEqual(config.profile_for_window(cfg, "evince", "My Slides"), "talk")
        self.assertEqual(config.profile_for_window(cfg, "gedit", "notes"), "base")
        g["appRulesEnabled"] = False
        self.assertIsNone(config.profile_for_window(cfg, "firefox", "x"))


class Storage(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.path = os.path.join(self.dir.name, "settings.json")

    def tearDown(self):
        self.dir.cleanup()

    def test_save_load(self):
        s = config.Store(self.path)
        cfg = s.load()
        self.assertEqual(cfg, config.default_config())
        cfg["global"]["spotlightRadius"] = 222
        s.save(cfg)
        self.assertEqual(config.Store(self.path).load()["global"]["spotlightRadius"], 222)

    def test_broken_file_is_kept_aside(self):
        with open(self.path, "w") as f:
            f.write("{not json")
        s = config.Store(self.path)
        self.assertEqual(s.load(), config.default_config())
        self.assertTrue(s.load_error)
        self.assertTrue(any(n.startswith("settings.json.broken-") for n in os.listdir(self.dir.name)))

    def test_windows_file_reads(self):
        """A settings file written by the Windows version loads and keeps its Windows-only keys."""
        win = {"version": 3, "global": {"hideSystemCursor": True, "toggleHotkey": "Ctrl+Alt+F9"},
               "pointers": {"hid:vid_046d&pid_c077": {"name": "Logi", "windows": {"swapButtons": True}}}}
        with open(self.path, "w", encoding="utf-8") as f:
            json.dump(win, f)
        cfg = config.Store(self.path).load()
        self.assertEqual(cfg["global"]["toggleHotkey"], "Ctrl+Alt+F9")
        self.assertTrue(cfg["global"]["hideSystemCursor"])
        self.assertEqual(cfg["pointers"]["hid:vid_046d&pid_c077"]["windows"], {"swapButtons": True})

    def test_backups_rotate_newest_first(self):
        s = config.Store(self.path)
        for i in range(4):
            cfg = s.load()
            cfg["global"]["spotlightRadius"] = 100 + i
            s.save(cfg)
            path = s.backup(2, force=True)
            os.utime(path, (1000 + i, 1000 + i))
        files = s.backups()
        self.assertEqual(len(files), 2)
        self.assertEqual(config.Store.read_file(files[0])["global"]["spotlightRadius"], 103)
        self.assertEqual(s.backup(2), "")  # unchanged since the newest copy


if __name__ == "__main__":
    unittest.main()


class Platform(unittest.TestCase):
    """Settings files say which system wrote them; reading another system's is a beta."""

    def test_written_files_say_linux(self):
        cfg = config.normalize_config({})
        self.assertEqual(json.loads(config.dumps(cfg))["platform"], "linux")
        self.assertFalse(cfg["global"]["crossOsImport"])

    def test_platform_of_files(self):
        self.assertEqual(config.settings_platform({"platform": "windows", "pointers": {}}), "windows")
        self.assertEqual(config.settings_platform({"pointers": {"linux:Logitech USB Receiver": {}}}), "linux")
        self.assertEqual(config.settings_platform({"pointers": {"usb:046d:c52b": {}}}), "windows")
        self.assertEqual(config.settings_platform({"global": {}}), "")
        self.assertEqual(config.settings_platform([]), "")

    def test_macro_counts(self):
        cfg = config.normalize_config({"pointers": {"linux:a": {"macro": {"macros": [
            {"name": "a", "script": "click left"}, {"name": "b", "script": "keys Ctrl+C"},
            {"name": "c", "script": "text hello"}]}}}})
        self.assertEqual(config.macro_counts(cfg), (3, 2))


class TouchpadPointer(unittest.TestCase):
    def test_touchpad_has_a_pointer_of_its_own(self):
        from multimouse import engine
        self.assertNotIn("touchpad", engine.NATIVE_KINDS)
        self.assertEqual(set(engine.NATIVE_KINDS), {"touchscreen", "pen"})
