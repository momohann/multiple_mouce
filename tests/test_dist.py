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
                self.assertEqual(z.read("MultiMouse/" + rel), make_dist.file_data(rel), rel)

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
        for text in (make_dist.KIT, make_dist.ZIP, "README.md", "docs/CHANGELOG.md", VERSION):
            self.assertIn(text, n)
        self.assertLess(len(n.splitlines()), 15)  # an overview: the README has the details
        self.assertTrue(make_dist.changes())  # docs/CHANGELOG.md has a section for this version
        self.assertEqual(make_dist.tag(), "linux-v" + VERSION)

    def test_license_goes_with_every_download(self):
        self.assertIn("LICENSE", self.files)
        with open(os.path.join(ROOT, "LICENSE"), encoding="utf-8") as f:
            self.assertTrue(f.read().startswith("MIT License"))

    def test_distribution_branch(self):
        from multimouse import maintenance
        import json
        with tempfile.TemporaryDirectory() as tmp:
            out = os.path.join(tmp, "branch")
            files = make_dist.branch(out, source="0123456789abcdef")
            extra = {make_dist.KIT, make_dist.ZIP, "SHA256SUMS.txt", "docs/CHANGELOG.md"}
            self.assertEqual(set(files), set(self.files) | extra)
            # the updater reads the program at the branch root: version.json lists exactly those files
            with open(os.path.join(out, "version.json"), encoding="utf-8") as f:
                self.assertEqual(json.load(f)["files"], maintenance.manifest(out))
            with open(os.path.join(out, make_dist.KIT), "rb") as f:
                self.assertEqual(f.read(), self.kit)
            with open(os.path.join(out, "README.md"), encoding="utf-8") as f:
                readme = f.read()
            self.assertNotIn("@VERSION@", readme)
            self.assertNotIn("<!-- build -->", readme)
            self.assertIn("`main-linux` のコミット `0123456`", readme)
            self.assertIn("(%s)" % make_dist.KIT, readme)
            self.assertIn("(%s)" % make_dist.ZIP, readme)
            self.assertTrue(os.access(os.path.join(out, "install.sh"), os.X_OK))
            with self.assertRaises(FileExistsError):
                make_dist.branch(out)  # never over existing files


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

    def _stubs(self):
        """A system where the GTK packages are missing until a (stub) apt-get installs them."""
        bin_dir = os.path.join(self.tmp.name, "stubs")
        os.makedirs(bin_dir)
        flag = os.path.join(self.tmp.name, "installed")
        log = os.path.join(self.tmp.name, "apt.log")
        stubs = {
            "apt-get": '#!/bin/sh\necho "$@" >> "%s"\ntouch "%s"\n' % (log, flag),
            "id": "#!/bin/sh\necho 0\n",  # as root: never a real sudo in a test
            "python3": '#!/bin/sh\ncase "$*" in *deps.main*) [ -f "%s" ] || { echo "PyGObject + GTK 3"; exit 1; } ;; '
                       'esac\nexec "%s" "$@"\n' % (flag, sys.executable),
        }
        for name, text in stubs.items():
            path = os.path.join(bin_dir, name)
            with open(path, "w") as f:
                f.write(text)
            os.chmod(path, 0o755)
        self.env["PATH"] = bin_dir + os.pathsep + self.env["PATH"]
        self.env["PYTHON"] = os.path.join(bin_dir, "python3")
        return log

    def test_missing_packages_are_installed(self):
        log = self._stubs()
        r = self.run_kit("--yes")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        with open(log) as f:
            calls = f.read().split("\n")
        self.assertTrue(calls[0].startswith("install -y --no-install-recommends python3 python3-gi python3-gi-cairo"),
                        calls)
        self.assertTrue(os.path.exists(os.path.join(self.home, ".local", "share", "multimouse", "multimouse.py")))

    def test_packages_are_not_installed_without_asking(self):
        log = self._stubs()
        r = subprocess.run(["sh", self.path], env=self.env, cwd=self.tmp.name, capture_output=True, text=True,
                           timeout=120, stdin=subprocess.DEVNULL)  # no terminal to ask in
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("--yes", r.stdout)
        self.assertIn("sudo apt install", r.stdout)
        self.assertFalse(os.path.exists(log))
        r = self.run_kit("--no-deps")
        self.assertNotEqual(r.returncode, 0)
        self.assertFalse(os.path.exists(log))
        self.assertFalse(os.path.exists(os.path.join(self.home, ".local", "share", "multimouse")))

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
