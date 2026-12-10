#!/usr/bin/env python3
"""Collect a GitHub release of the Windows version from the download branches.

Used by the release job in .github/workflows/build.yml:
  release.py --source <checkout> --exe <claude/win64-exe checkout> --portable <claude/win64-portable checkout>
             --out <dir>

The release gets the very files the download branches serve (no new build): MultiMouse-Setup.exe and
MultiMouse-Cleanup.zip from claude/win64-exe, MultiMouse-portable.zip from claude/win64-portable.
Each is checked against its branch's SHA256SUMS.txt, and both branches must hold the version of
CMakeLists.txt (publish first with "[publish-exe]").

Writes <dir>/assets/ (the files and SHA256SUMS.txt) and <dir>/notes.md, and prints
"version=..." and "commit=..." (the short source commit of the build) for $GITHUB_OUTPUT.
"""
import argparse
import hashlib
import json
import pathlib
import re
import shutil
import sys

REPO = "momohann/multiple_mouce"
FILES = (("exe", "MultiMouse-Setup.exe"), ("portable", "MultiMouse-portable.zip"), ("exe", "MultiMouse-Cleanup.zip"))


def sums(branch):
    out = {}
    for line in (branch / "SHA256SUMS.txt").read_text(encoding="utf-8").splitlines():
        if line.strip():
            digest, name = line.split(None, 1)
            out[name.strip().lstrip("*")] = digest.lower()
    return out


def source_version(source):
    m = re.search(r"project\(MultiMouse VERSION (\d+\.\d+\.\d+)", (source / "CMakeLists.txt").read_text(encoding="utf-8"))
    if not m:
        raise SystemExit("no version in CMakeLists.txt")
    return m.group(1)


def build_commit(exe):
    m = re.search(r"のコミット `([0-9a-f]{7,40})`", (exe / "README.md").read_text(encoding="utf-8"))
    if not m:
        raise SystemExit("claude/win64-exe README.md names no source commit")
    return m.group(1)


def changes(source, version):
    out, inside = [], False
    for line in (source / "docs" / "CHANGELOG.md").read_text(encoding="utf-8").splitlines():
        if line.startswith("## "):
            if inside:
                break
            inside = line[3:].strip() == version
            continue
        if inside:
            out.append(line)
    if not out:
        raise SystemExit("docs/CHANGELOG.md has no section for " + version)
    return "\n".join(out).strip()


def notes(source, version, commit):
    blob = f"https://github.com/{REPO}/blob/"
    return "\n".join([
        f"MultiMouse {version}（Windows 10 1809 以降 / Windows 11、64 ビット）。",
        "",
        "## ダウンロード",
        "",
        "| ファイル | 内容 |",
        "|---|---|",
        "| `MultiMouse-Setup.exe` | 標準版（推奨）。インストールして使う。「インストールされているアプリ」から変更・削除できる |",
        "| `MultiMouse-portable.zip` | ポータブル版。インストールせず、展開したフォルダーで使う |",
        "| `MultiMouse-Cleanup.zip` | 後片付けツール。MultiMouse を先に削除してしまったときに使う |",
        "| `SHA256SUMS.txt` | 上の 3 つの SHA-256 |",
        "",
        "署名がないため、SmartScreen の警告が出ることがある。「詳細情報」→「実行」で起動できる。",
        f"使い方は [ヘルプ]({blob}main/help/help-ja.md)（English: [help]({blob}main/help/help-en.md)）を参照。",
        "同じファイルは配布ブランチ "
        f"[`claude/win64-exe`](https://github.com/{REPO}/tree/claude/win64-exe) と "
        f"[`claude/win64-portable`](https://github.com/{REPO}/tree/claude/win64-portable) にもある"
        f"（ビルド元のコミット `{commit}`）。",
        "",
        f"## {version} の変更点",
        "",
        changes(source, version),
        "",
        f"これまでの変更は [変更履歴]({blob}main/docs/CHANGELOG.md) を参照。",
        "",
    ])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--source", required=True, type=pathlib.Path)
    ap.add_argument("--exe", required=True, type=pathlib.Path)
    ap.add_argument("--portable", required=True, type=pathlib.Path)
    ap.add_argument("--out", required=True, type=pathlib.Path)
    a = ap.parse_args()
    version = source_version(a.source)
    branches = {"exe": a.exe, "portable": a.portable}
    for kind, path in branches.items():
        got = json.loads((path / "version.json").read_text(encoding="utf-8"))["version"]
        if got != version:
            raise SystemExit(f"claude/win64-{kind} holds {got}, the source is {version}: publish it first ([publish-exe])")
    assets = a.out / "assets"
    assets.mkdir(parents=True, exist_ok=True)
    lines = []
    for kind, name in FILES:
        src = branches[kind] / name
        digest = hashlib.sha256(src.read_bytes()).hexdigest()
        if sums(branches[kind]).get(name) != digest:
            raise SystemExit(f"{name} does not match SHA256SUMS.txt of its branch")
        shutil.copyfile(src, assets / name)
        lines.append(f"{digest}  {name}\n")
    (assets / "SHA256SUMS.txt").write_text("".join(lines), encoding="utf-8")
    commit = build_commit(a.exe)
    (a.out / "notes.md").write_text(notes(a.source, version, commit), encoding="utf-8")
    print(f"version={version}")
    print(f"commit={commit}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
