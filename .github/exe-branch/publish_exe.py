#!/usr/bin/env python3
"""Put a CI build on a download branch.

Used by the publish-exe job in .github/workflows/build.yml:
  publish_exe.py --kind setup    --source <checkout> --artifact <dir> --out <claude/win64-exe checkout> --commit <sha>
  publish_exe.py --kind portable --source <checkout> --artifact <dir> --out <claude/win64-portable checkout> --commit <sha>

setup:    MultiMouse-Setup.exe; version.json points at it.
portable: the unpacked MultiMouse-portable.zip and the zip itself; version.json points at
          MultiMouse.exe and lists lang/en.txt in "files", which a portable copy also replaces.

Both write version.json (version from CMakeLists.txt, notes from update-notes.txt next to this
script), SHA256SUMS.txt, README.md (dist/README-<kind>.md with the build lines filled in) and
docs/ (the help and the change history, which the README links to).
"""
import argparse
import hashlib
import json
import pathlib
import re
import shutil
import sys
import zipfile

REPO = "momohann/multiple_mouce"
BRANCH = {"setup": "claude/win64-exe", "portable": "claude/win64-portable"}
# Files the portable branch takes from the zip (anything else in the zip is an error).
PORTABLE_FILES = ("MultiMouse.exe", "README.md", "LICENSE.txt", "lang/en.txt", "tools/MultiMouse-Cleanup.bat",
                  "tools/MultiMouse-Cleanup.ps1")
# Copied to docs/ on both branches: source path -> name.
DOCS = {"help/help-ja.md": "help-ja.md", "help/help-en.md": "help-en.md", "docs/CHANGELOG.md": "CHANGELOG.md"}
# Files a portable copy replaces besides MultiMouse.exe (portableUpdateFile in the program).
PORTABLE_EXTRAS = ("lang/en.txt",)


def sha256(path: pathlib.Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def raw_url(kind: str, path: str) -> str:
    return f"https://raw.githubusercontent.com/{REPO}/{BRANCH[kind]}/{path}"


def need(path: pathlib.Path, min_size: int) -> None:
    if not path.is_file() or path.stat().st_size < min_size:
        sys.exit(f"missing or too small: {path}")


def unpack_portable(zip_path: pathlib.Path, out: pathlib.Path) -> None:
    with zipfile.ZipFile(zip_path) as z:
        names = [n for n in z.namelist() if not n.endswith("/")]
        rel = sorted(n.removeprefix("MultiMouse/") for n in names)
        if any(not n.startswith("MultiMouse/") for n in names) or rel != sorted(PORTABLE_FILES):
            sys.exit(f"unexpected portable zip contents: {names}")
        for n in names:
            target = out / n.removeprefix("MultiMouse/")
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(z.read(n))


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--kind", choices=sorted(BRANCH), required=True)
    ap.add_argument("--source", required=True)
    ap.add_argument("--artifact", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--commit", required=True)
    ap.add_argument("--branch", default="claude/inspiring-newton-pzpxeh")
    a = ap.parse_args()
    source, artifact, out = (pathlib.Path(p) for p in (a.source, a.artifact, a.out))

    m = re.search(r"project\(MultiMouse VERSION ([0-9]+\.[0-9]+\.[0-9]+)", (source / "CMakeLists.txt").read_text("utf-8"))
    if not m:
        sys.exit("version not found in CMakeLists.txt")
    version = m.group(1)
    notes = " ".join(l.strip() for l in (pathlib.Path(__file__).with_name("update-notes.txt")).read_text("utf-8").splitlines()
                     if l.strip() and not l.startswith("#"))

    info = {"version": version}
    if a.kind == "setup":
        need(artifact / "MultiMouse-Setup.exe", 100_000)
        shutil.copyfile(artifact / "MultiMouse-Setup.exe", out / "MultiMouse-Setup.exe")
        # The portable version has its own branch now.
        (out / "MultiMouse-portable.zip").unlink(missing_ok=True)
        info["url"] = raw_url("setup", "MultiMouse-Setup.exe")
        info["sha256"] = sha256(out / "MultiMouse-Setup.exe")
        sums = ["MultiMouse-Setup.exe", "MultiMouse-Cleanup.zip"]
    else:
        need(artifact / "MultiMouse-portable.zip", 100_000)
        unpack_portable(artifact / "MultiMouse-portable.zip", out)
        shutil.copyfile(artifact / "MultiMouse-portable.zip", out / "MultiMouse-portable.zip")
        need(out / "MultiMouse.exe", 100_000)
        info["url"] = raw_url("portable", "MultiMouse.exe")
        info["sha256"] = sha256(out / "MultiMouse.exe")
        info["files"] = [{"path": p, "url": raw_url("portable", p), "sha256": sha256(out / p)} for p in PORTABLE_EXTRAS]
        sums = ["MultiMouse-portable.zip", *(p for p in PORTABLE_FILES if p != "README.md")]
    info["notes"] = notes
    (out / "version.json").write_text(json.dumps(info, ensure_ascii=False, indent=2) + "\n", "utf-8")

    lines = [f"{sha256(out / n)}  {n}\n" for n in sums if (out / n).is_file()]
    (out / "SHA256SUMS.txt").write_text("".join(lines), "utf-8")

    if a.kind == "setup":  # the same name setup installs; the portable branch has it from the zip
        shutil.copyfile(source / "LICENSE", out / "LICENSE.txt")
    (out / "docs").mkdir(exist_ok=True)
    for src, name in DOCS.items():
        shutil.copyfile(source / src, out / "docs" / name)

    readme = (source / "dist" / f"README-{a.kind}.md").read_text("utf-8")
    if "<!-- build -->" not in readme:
        sys.exit("dist README lacks the <!-- build --> line")
    build = "\n".join([
        f"- バージョン: {version}",
        f"- ソース: `{a.branch}` のコミット `{a.commit[:7]}`",
        "- ビルド: GitHub Actions の Visual Studio (MSVC, x64)、Release、静的リンク、CFG・CET・ASLR・DEP 有効",
    ])
    (out / "README.md").write_text(readme.replace("<!-- build -->", build, 1), "utf-8")

    print(f"published {a.kind} {version} from {a.commit[:7]}: sha256 {info['sha256']}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
