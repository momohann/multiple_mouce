"""Updates, autostart, version.json and install.sh."""

import ctypes
import hashlib
import json
import os
import stat
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

from tests import ROOT
from multimouse import VERSION, config, deps, maintenance

import importlib.util

_spec = importlib.util.spec_from_file_location("make_version", os.path.join(ROOT, "tools", "make_version.py"))
make_version = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(make_version)


class Versions(unittest.TestCase):
    def test_compare(self):
        self.assertTrue(maintenance.newer("0.5.10", "0.5.9"))
        self.assertTrue(maintenance.newer("1.0", "0.9.9"))
        self.assertFalse(maintenance.newer("0.5.2", "0.5.2"))
        self.assertFalse(maintenance.newer("0.5.1", "0.5.2"))

    def test_update_source_is_the_linux_branch(self):
        self.assertEqual(maintenance._url("version.json"),
                         "https://raw.githubusercontent.com/momohann/multiple_mouce/claude/linux/version.json")
        self.assertEqual(maintenance._url("multimouse/app.py"),
                         "https://raw.githubusercontent.com/momohann/multiple_mouce/claude/linux/multimouse/app.py")

    def test_version_json_is_current(self):
        with open(os.path.join(ROOT, "version.json"), encoding="utf-8") as f:
            self.assertEqual(f.read(), make_version.text(), "run tools/make_version.py")

    def test_version_json_lists_the_program(self):
        files = make_version.build()["files"]
        self.assertEqual(make_version.build()["version"], VERSION)
        for rel in ("multimouse.py", "install.sh", "multimouse/app.py", "multimouse/icons/multimouse-48.png",
                    "lang/en.txt", "help/help-ja.md", "help/help-en.md"):
            self.assertIn(rel, files)
        # the source and the distribution branch have different READMEs: never compared by the updater
        self.assertNotIn("README.md", files)
        self.assertFalse([r for r in files if "__pycache__" in r or r.endswith(".pyc")])
        for rel in files:
            self.assertTrue(maintenance._safe_rel(rel), rel)


class SafePaths(unittest.TestCase):
    def test_only_program_files(self):
        for good in ("multimouse/app.py", "lang/en.txt", "help/help-ja.md", "multimouse.py", "install.sh"):
            self.assertTrue(maintenance._safe_rel(good), good)
        for bad in ("../x", "/etc/passwd", "multimouse/../../x", ".git/config", "bin/evil", "multimouse/.x",
                    "multimouse\\x", "multimouse//x", "multimouse", "", None, "~/.bashrc"):
            self.assertFalse(maintenance._safe_rel(bad), bad)


class Install(unittest.TestCase):
    """maintenance.install with the network replaced by a dictionary."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.app = os.path.join(self.tmp.name, "app")
        os.makedirs(os.path.join(self.app, "multimouse"))
        with open(os.path.join(self.app, "multimouse", "x.py"), "w") as f:
            f.write("old\n")
        self.cfg = config.default_config()

    def tearDown(self):
        self.tmp.cleanup()

    def run_install(self, served, files):
        info = {"version": "9.9.9", "files": files}
        with mock.patch.object(maintenance, "APP_ROOT", self.app), \
                mock.patch.object(maintenance, "_fetch", lambda rel, cfg, **kw: served[rel]):
            maintenance.install(self.cfg, info)

    def read(self, rel):
        with open(os.path.join(self.app, rel), encoding="utf-8") as f:
            return f.read()

    def test_replaces_checked_files(self):
        served = {"multimouse/x.py": b"new\n", "install.sh": b"#!/bin/sh\n"}
        files = {k: hashlib.sha256(v).hexdigest() for k, v in served.items()}
        self.run_install(served, files)
        self.assertEqual(self.read("multimouse/x.py"), "new\n")
        self.assertTrue(os.stat(os.path.join(self.app, "install.sh")).st_mode & stat.S_IXUSR)

    def test_bad_checksum_changes_nothing(self):
        served = {"multimouse/x.py": b"new\n", "lang/en.txt": b"evil"}
        files = {"multimouse/x.py": hashlib.sha256(b"new\n").hexdigest(), "lang/en.txt": "0" * 64}
        with self.assertRaises(ValueError):
            self.run_install(served, files)
        self.assertEqual(self.read("multimouse/x.py"), "old\n")

    def test_unsafe_path_changes_nothing(self):
        served = {"multimouse/x.py": b"new\n", "../outside": b"x"}
        files = {k: hashlib.sha256(v).hexdigest() for k, v in served.items()}
        with self.assertRaises(ValueError):
            self.run_install(served, files)
        self.assertEqual(self.read("multimouse/x.py"), "old\n")
        self.assertFalse(os.path.exists(os.path.join(self.tmp.name, "outside")))

    def test_check_rejects_bad_json(self):
        with mock.patch.object(maintenance, "_fetch", lambda rel, cfg, limit=0, ref="": b'{"version": 1}'), \
                mock.patch.object(maintenance, "head_commit", lambda cfg: ""):
            with self.assertRaises(ValueError):
                maintenance.check(self.cfg)

    def test_files_are_read_at_the_checked_commit(self):
        sha = "0123456789abcdef0123456789abcdef01234567"
        asked = []

        def fetch(rel, cfg, limit=0, ref=""):
            asked.append((rel, ref))
            if rel == "version.json":
                return json.dumps({"version": "9.9.9", "files": {"multimouse/x.py": hashlib.sha256(b"new\n").hexdigest()}}).encode()
            return b"new\n"
        with mock.patch.object(maintenance, "_fetch", fetch), \
                mock.patch.object(maintenance, "head_commit", lambda cfg: sha), \
                mock.patch.object(maintenance, "APP_ROOT", self.app):
            info = maintenance.check(self.cfg)
            maintenance.install(self.cfg, info)
        self.assertEqual(asked, [("version.json", sha), ("multimouse/x.py", sha)])
        self.assertEqual(self.read("multimouse/x.py"), "new\n")

    def test_commit_ids(self):
        sha = "0123456789abcdef0123456789ABCDEF01234567"
        self.assertEqual(maintenance.parse_commit((sha + "\n").encode()), sha.lower())
        self.assertEqual(maintenance.parse_commit(b'{"message": "API rate limit exceeded"}'), "")
        self.assertEqual(maintenance.parse_commit(sha[1:]), "")
        self.assertEqual(maintenance._url("version.json", ref=sha.lower()),
                         "https://raw.githubusercontent.com/momohann/multiple_mouce/%s/version.json" % sha.lower())
        self.assertEqual(maintenance.head_url(),
                         "https://api.github.com/repos/momohann/multiple_mouce/commits/claude/linux")

    def test_plain_http_is_refused(self):
        cfg = config.default_config()
        cfg["global"]["updateUrl"] = "http://example.invalid/version.json"
        with mock.patch.object(maintenance, "read_token", lambda: ""):
            with self.assertRaises(ValueError):
                maintenance._fetch("version.json", cfg)


class Autostart(unittest.TestCase):
    def test_desktop_quoting(self):
        q = maintenance.desktop_quote
        self.assertEqual(q("/usr/bin/python3"), "/usr/bin/python3")
        self.assertEqual(q("/home/a b/x"), '"/home/a b/x"')
        self.assertEqual(q('/x/$HOME"`'), '"/x/\\$HOME\\"\\`"')

    def test_written_entry(self):
        with tempfile.TemporaryDirectory() as d, mock.patch.dict(os.environ, {"XDG_CONFIG_HOME": d}), \
                mock.patch.object(maintenance, "launcher_command", lambda: ["/opt/my apps/mm", "100%"]):
            maintenance.set_autostart(True, minimized=True)
            self.assertTrue(maintenance.autostart_on())
            with open(maintenance.autostart_path(), encoding="utf-8") as f:
                text = f.read()
            self.assertIn('Exec="/opt/my apps/mm" 100%% --minimized\n', text)
            self.assertNotIn("OnlyShowIn", text)
            maintenance.set_autostart(False)
            self.assertFalse(maintenance.autostart_on())


class Dependencies(unittest.TestCase):
    """A missing package is named instead of the program failing as it starts."""

    def test_missing_cairo_is_named(self):
        real = deps.importlib.import_module

        def import_module(name, *args):
            if name == "cairo":
                raise ImportError("No module named 'cairo'")
            return real(name, *args)
        with mock.patch.object(deps.importlib, "import_module", import_module):
            got = deps.missing()
        self.assertTrue([m for m in got if "python3-gi-cairo" in m], got)

    def test_missing_library_is_named(self):
        real = ctypes.CDLL

        def cdll(name, *args, **kwargs):
            if "Xtst" in str(name):
                raise OSError(name)
            return real(name, *args, **kwargs)
        with mock.patch.object(deps.ctypes, "CDLL", cdll):
            self.assertIn("libXtst", deps.missing())

    def test_the_program_does_not_start(self):
        from multimouse import app
        with mock.patch.dict(os.environ, {"DISPLAY": ":0", "XDG_SESSION_TYPE": "x11"}), \
                mock.patch.object(app.deps, "missing", return_value=["libXi"]):
            os.environ.pop("WAYLAND_DISPLAY", None)
            self.assertIn("libXi", app.check_session())
            self.assertIn("install.sh --check", app.check_session())


class InstallScript(unittest.TestCase):
    def setUp(self):
        self.home = tempfile.TemporaryDirectory()
        env = {k: v for k, v in os.environ.items() if not k.startswith("XDG_")}
        env.update(HOME=self.home.name, PYTHON=sys.executable, LANG="C", DISPLAY="")
        self.env = env

    def tearDown(self):
        self.home.cleanup()

    def sh(self, *args):
        return subprocess.run(["sh", os.path.join(ROOT, "install.sh")] + list(args), env=self.env,
                              capture_output=True, text=True, timeout=60)

    def test_syntax_and_mode(self):
        self.assertEqual(subprocess.run(["sh", "-n", os.path.join(ROOT, "install.sh")]).returncode, 0)
        for rel in ("install.sh", "multimouse.py"):
            self.assertTrue(os.stat(os.path.join(ROOT, rel)).st_mode & stat.S_IXUSR, rel)

    def test_install_and_uninstall(self):
        h = self.home.name
        r = self.sh()
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        dest = os.path.join(h, ".local", "share", "multimouse")
        for rel in ("multimouse.py", "multimouse/app.py", "lang/en.txt", "help/help-ja.md", "install.sh"):
            self.assertTrue(os.path.exists(os.path.join(dest, rel)), rel)
        launcher = os.path.join(h, ".local", "bin", "multimouse")
        out = subprocess.run([launcher, "--version"], env=self.env, capture_output=True, text=True, timeout=60)
        self.assertEqual(out.stdout.strip(), "MultiMouse " + VERSION, out.stderr)
        apps = os.path.join(h, ".local", "share", "applications")
        self.assertTrue(os.path.exists(os.path.join(apps, "multimouse.desktop")))
        self.assertTrue(os.path.exists(os.path.join(apps, "multimouse-help.desktop")))
        # an autostart entry made by an earlier copy now starts the installed one
        auto = os.path.join(h, ".config", "autostart", "multimouse.desktop")
        os.makedirs(os.path.dirname(auto))
        with open(auto, "w") as f:
            f.write("[Desktop Entry]\nType=Application\nExec=/old/python3 /old/multimouse.py --minimized\n")
        self.assertEqual(self.sh().returncode, 0)  # install again over the old copy
        with open(auto) as f:
            self.assertIn('Exec="%s" --minimized' % launcher, f.read())
        with mock.patch.object(maintenance, "APP_ROOT", dest), mock.patch.dict(os.environ, {"HOME": h}):
            self.assertEqual(maintenance.launcher_command(), [launcher])
        cfg_dir = os.path.join(h, ".config", "multimouse")
        os.makedirs(cfg_dir, exist_ok=True)
        with open(os.path.join(cfg_dir, "settings.json"), "w") as f:
            f.write("{}")
        r = self.sh("--uninstall")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        for path in (dest, launcher, auto, os.path.join(apps, "multimouse.desktop")):
            self.assertFalse(os.path.exists(path), path)
        self.assertTrue(os.path.exists(os.path.join(cfg_dir, "settings.json")))
        r = self.sh("--uninstall", "--purge")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertFalse(os.path.exists(cfg_dir))

    def test_check_names_what_is_missing(self):
        block = os.path.join(self.home.name, "block")
        os.makedirs(block)
        with open(os.path.join(block, "sitecustomize.py"), "w") as f:
            f.write("import sys\nsys.modules['cairo'] = None  # as if pycairo were not installed\n")
        self.env["PYTHONPATH"] = block
        r = self.sh("--check")
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("  - pycairo", r.stdout)
        self.assertIn("python3-gi-cairo", r.stdout)
        self.assertNotEqual(self.sh().returncode, 0)  # nothing is installed either
        self.assertFalse(os.path.exists(os.path.join(self.home.name, ".local", "share", "multimouse")))

    def test_unknown_option(self):
        self.assertNotEqual(self.sh("--bogus").returncode, 0)


if __name__ == "__main__":
    unittest.main()
