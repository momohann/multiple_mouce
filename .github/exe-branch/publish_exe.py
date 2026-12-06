#!/usr/bin/env python3
"""Put a CI build on the download branch (claude/win64-exe).

Used by the publish-exe job in .github/workflows/build.yml:
  publish_exe.py --source <checkout> --artifact <dir> --exe <download-branch checkout> --commit <sha>

Copies MultiMouse-Setup.exe and MultiMouse-portable.zip, and updates version.json
(version from CMakeLists.txt, notes from update-notes.txt next to this script),
SHA256SUMS.txt and the version / source lines at the top of README.md.
"""
import argparse
import hashlib
import json
import pathlib
import re
import shutil
import sys

FILES = ("MultiMouse-Setup.exe", "MultiMouse-portable.zip")
SUMS = ("MultiMouse-Setup.exe", "MultiMouse-portable.zip", "MultiMouse-Cleanup.zip")


def sha256(path: pathlib.Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--source", required=True)
    ap.add_argument("--artifact", required=True)
    ap.add_argument("--exe", required=True)
    ap.add_argument("--commit", required=True)
    ap.add_argument("--branch", default="")
    a = ap.parse_args()
    source, artifact, exe = (pathlib.Path(p) for p in (a.source, a.artifact, a.exe))

    m = re.search(r"project\(MultiMouse VERSION ([0-9]+\.[0-9]+\.[0-9]+)", (source / "CMakeLists.txt").read_text("utf-8"))
    if not m:
        sys.exit("version not found in CMakeLists.txt")
    version = m.group(1)
    notes = " ".join(l.strip() for l in (pathlib.Path(__file__).with_name("update-notes.txt")).read_text("utf-8").splitlines()
                     if l.strip() and not l.startswith("#"))

    for name in FILES:
        src = artifact / name
        if not src.is_file() or src.stat().st_size < 100_000:
            sys.exit(f"missing or too small: {src}")
        shutil.copyfile(src, exe / name)

    vpath = exe / "version.json"
    info = json.loads(vpath.read_text("utf-8")) if vpath.exists() else {}
    info["version"] = version
    info.setdefault("url", "https://raw.githubusercontent.com/momohann/multiple_mouce/claude/win64-exe/MultiMouse-Setup.exe")
    info["sha256"] = sha256(exe / "MultiMouse-Setup.exe")
    info["notes"] = notes
    vpath.write_text(json.dumps(info, ensure_ascii=False, indent=2) + "\n", "utf-8")

    lines = [f"{sha256(exe / n)}  {n}\n" for n in SUMS if (exe / n).is_file()]
    (exe / "SHA256SUMS.txt").write_text("".join(lines), "utf-8")

    readme = exe / "README.md"
    if readme.exists():
        text = readme.read_text("utf-8")
        text = re.sub(r"^(# MultiMouse 実行ファイル \(Windows x64\)) v[0-9.]+", rf"\g<1> v{version}", text, count=1, flags=re.M)
        branch = a.branch or "claude/inspiring-newton-pzpxeh"
        text = re.sub(r"^- 元のソース: .*$", f"- 元のソース: `{branch}` のコミット `{a.commit[:7]}`", text, count=1, flags=re.M)
        text = re.sub(r"^- ビルド: .*$",
                      "- ビルド: GitHub Actions の Visual Studio (MSVC, x64)、Release、静的リンク、"
                      "CFG・CET・ASLR・DEP の保護を有効化", text, count=1, flags=re.M)
        readme.write_text(text, "utf-8")

    print(f"published {version} from {a.commit[:7]}: sha256 {info['sha256']}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
