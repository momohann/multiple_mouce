"""The release downloads: the download kit (MultiMouse-Linux-Setup.sh) and the zip (tools/make_dist.py)."""

import io
import os
import subprocess
import sys
import tarfile
import tempfile
import unittest
import zipfile

from tests import ROOT
from multimouse import VERSION

sys.path.insert(0, os.path.join(ROOT, "tools"))
import make_dist  # noqa: E402


class Contents(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.files = make_dist.program_files()
        cls.kit = make_dist.kit()
        cls.zip = make_dist.portable_zip()

    def test_program_files_only(self):
        self.assertIn("multimouse.py", self.files)
        self.assertIn("install.sh", self.files)
        self.assertIn("version.json", self.files)
        self.assertIn("help/help-ja.md", self.files)
        for rel in self.files:
            self.assertFalse(rel.startswith(("tests/", "tools/", "docs/", ".")), rel)
            self.assertNotIn("__pycache__", rel)

    def test_zip(self):
        with zipfile.ZipFile(io.BytesIO(self.zip)) as z:
            names = {i.filename: i for i in z.infolist()}
            self.assertEqual({n[len("MultiMouse/"):] for n in names if not n.endswith("/")}, set(self.files))
            for rel in self.files:
                mode = names["MultiMouse/" + rel].external_attr >> 16
                self.assertEqual(mode & 0o777, 0o755 if rel in make_dist.EXECUTABLE else 0o644, rel)
                with open(os.path.join(ROOT, rel), "rb") as f:
                    self.assertEqual(z.read("MultiMouse/" + rel), f.read(), rel)

    def test_kit_payload(self):
        head = self.kit[:4096].decode("utf-8", "replace")
        skip = int(head.split("\nSKIP=", 1)[1].split("\n", 1)[0])
        with tarfile.open(fileobj=io.BytesIO(self.kit[skip:]), mode="r:gz") as t:
            members = {m.name: m for m in t.getmembers()}
        self.assertEqual({n[len("MultiMouse/"):] for n, m in members.items() if m.isfile()}, set(self.files))
        self.assertEqual(members["MultiMouse/install.sh"].mode, 0o755)
        self.assertTrue(self.kit.startswith(b"#!/bin/sh\n"))

    def test_notes(self):
        n = make_dist.notes()
        for text in (make_dist.KIT, make_dist.ZIP, "## %s の変更点" % VERSION, make_dist.changes()):
            self.assertIn(text, n)
        self.assertEqual(make_dist.tag(), "linux-v" + VERSION)

    def test_readme_points_at_this_release(self):
        with open(os.path.join(ROOT, "README.md"), encoding="utf-8") as f:
            text = f.read()
        self.assertIn("/releases/tag/linux-v%s" % VERSION, text)
        for name in (make_dist.KIT, make_dist.ZIP):
            self.assertIn("/releases/download/linux-v%s/%s" % (VERSION, name), text)


class Kit(unittest.TestCase):
    """Runs the download kit as a user would, in a home folder of its own."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.home = os.path.join(self.tmp.name, "home")
        os.makedirs(self.home)
        self.path = os.path.join(self.tmp.name, make_dist.KIT)
        with open(self.path, "wb") as f:
            f.write(make_dist.kit())
        self.env = {"PATH": os.environ.get("PATH", "/usr/bin:/bin"), "HOME": self.home, "LANG": "C",
                    "PYTHON": sys.executable, "TMPDIR": self.tmp.name}

    def tearDown(self):
        self.tmp.cleanup()

    def run_kit(self, *args, path=None):
        return subprocess.run(["sh", path or self.path] + list(args), env=self.env, cwd=self.tmp.name,
                              capture_output=True, text=True, timeout=120)

    def leftovers(self):
        return [n for n in os.listdir(self.tmp.name) if n.startswith("multimouse-setup.")]

    def test_install_and_uninstall(self):
        r = self.run_kit()
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        launcher = os.path.join(self.home, ".local", "bin", "multimouse")
        out = subprocess.run([launcher, "--version"], env=self.env, capture_output=True, text=True, timeout=60)
        self.assertEqual(out.stdout.strip(), "MultiMouse " + VERSION, out.stderr)
        r = self.run_kit("--uninstall", "--purge")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertFalse(os.path.exists(launcher))
        self.assertFalse(os.path.exists(os.path.join(self.home, ".local", "share", "multimouse")))
        self.assertEqual(self.leftovers(), [])

    def test_extract(self):
        dest = os.path.join(self.tmp.name, "out")
        r = self.run_kit("--extract", dest)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertTrue(os.access(os.path.join(dest, "MultiMouse", "multimouse.py"), os.X_OK))
        self.assertNotEqual(self.run_kit("--extract", dest).returncode, 0)  # never over an existing folder

    def test_damaged_file_installs_nothing(self):
        with open(self.path, "rb") as f:
            data = bytearray(f.read())
        data[-5000] ^= 0xFF
        bad = os.path.join(self.tmp.name, "bad.sh")
        with open(bad, "wb") as f:
            f.write(bytes(data))
        r = self.run_kit(path=bad)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("damaged", r.stderr)
        self.assertFalse(os.path.exists(os.path.join(self.home, ".local", "share", "multimouse")))
        self.assertEqual(self.leftovers(), [])


if __name__ == "__main__":
    unittest.main()
