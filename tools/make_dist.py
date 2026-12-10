#!/usr/bin/env python3
"""Builds the downloads of a Linux release (used by the release job of .github/workflows/linux.yml).

    python3 tools/make_dist.py [--out DIR]                       (default DIR: out)
    python3 tools/make_dist.py --branch DIR [--source COMMIT]    the files of the distribution branch

DIR/MultiMouse-Linux-Setup.sh      the download kit: one file that installs MultiMouse for the current
                                   user when run with "sh MultiMouse-Linux-Setup.sh" (also --check,
                                   --uninstall [--purge], --extract DIR)
DIR/MultiMouse-Linux-portable.zip  the program in a folder MultiMouse/: run ./multimouse.py there without
                                   installing, or ./install.sh to install it
DIR/SHA256SUMS.txt                 the SHA-256 of both
DIR/notes.md                       the release notes (an overview; the details are in the README)

Both hold the same files: those version.json lists (what the updater replaces), version.json and LICENSE.

--branch writes the whole distribution branch (claude/linux): the same program files at its root (the
updater reads them there), the download kit, the zip, SHA256SUMS.txt, README.md (from dist/README.md),
LICENSE and docs/CHANGELOG.md.
"""

import argparse
import hashlib
import io
import os
import sys
import tarfile
import time
import zipfile

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
sys.path.insert(0, ROOT)

from multimouse import VERSION, maintenance  # noqa: E402

REPO = "momohann/multiple_mouce"
BRANCH = "claude/linux"  # the distribution branch (the updater reads it)
SOURCE_BRANCH = "main-linux"
KIT = "MultiMouse-Linux-Setup.sh"
ZIP = "MultiMouse-Linux-portable.zip"
FOLDER = "MultiMouse"
EXECUTABLE = ("multimouse.py", "install.sh")


def tag():
    return "linux-v" + VERSION


def program_files(root=ROOT):
    """Paths (relative, "/") of the files a download holds, sorted: the program (version.json lists it),
    version.json, LICENSE and README.md (the distribution branch's, see file_data)."""
    extra = {"version.json", "README.md"} | ({"LICENSE"} if os.path.exists(os.path.join(root, "LICENSE")) else set())
    return sorted(set(maintenance.manifest(root)) | extra)


def file_data(rel, root=ROOT):
    """The bytes a download holds for rel: README.md is the distribution branch's README."""
    if rel == "README.md":
        return dist_readme(root).encode("utf-8")
    with open(os.path.join(root, rel), "rb") as f:
        return f.read()


def _mode(rel):
    return 0o755 if rel in EXECUTABLE else 0o644


def _mtime():
    return int(os.environ.get("SOURCE_DATE_EPOCH") or time.time())


def _dirs(files):
    out = set()
    for rel in files:
        parts = rel.split("/")[:-1]
        for i in range(1, len(parts) + 1):
            out.add("/".join(parts[:i]))
    return sorted(out)


def payload(root=ROOT):
    """The program as a gzip-compressed tar archive, in a folder MultiMouse/."""
    files = program_files(root)
    mtime = _mtime()
    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode="w:gz", format=tarfile.PAX_FORMAT) as tar:
        def add(name, data=None, mode=0o755):
            info = tarfile.TarInfo(name)
            info.mtime, info.mode, info.uid, info.gid, info.uname, info.gname = mtime, mode, 0, 0, "", ""
            if data is None:
                info.type = tarfile.DIRTYPE
                tar.addfile(info)
            else:
                info.size = len(data)
                tar.addfile(info, io.BytesIO(data))
        add(FOLDER)
        for d in _dirs(files):
            add(FOLDER + "/" + d)
        for rel in files:
            add(FOLDER + "/" + rel, file_data(rel, root), _mode(rel))
    return buf.getvalue()


KIT_HEADER = r"""#!/bin/sh
# MultiMouse for Linux @VERSION@: download kit. Installs MultiMouse for the current user; only missing
# system packages are installed with the package manager, after asking (administrator password).
#
#   sh @KIT@                          install, or update an installed copy
#   sh @KIT@ --yes                    the same, installing missing packages without asking first
#   sh @KIT@ --no-deps                the same, never installing packages
#   sh @KIT@ --check                  only check that the required packages are present
#   sh @KIT@ --uninstall [--purge]    remove MultiMouse (--purge: its settings too)
#   sh @KIT@ --extract DIR            only unpack the program into DIR/MultiMouse
#
# The program follows this script as a gzip-compressed tar archive; SHA256 is its checksum.

set -eu
SKIP=@SKIP@
SHA256=@SHA256@

ja() {
    case "${LC_ALL:-${LC_MESSAGES:-${LANG:-}}}" in ja*) return 0 ;; *) return 1 ;; esac
}
msg() { if ja; then printf '%s\n' "$1"; else printf '%s\n' "$2"; fi; }
die() { msg "$1" "$2" >&2; exit 1; }

sha256() {
    if command -v sha256sum >/dev/null 2>&1; then
        sha256sum "$1" | cut -d ' ' -f 1
    elif command -v "${PYTHON:-python3}" >/dev/null 2>&1; then
        "${PYTHON:-python3}" -c 'import hashlib, sys; print(hashlib.sha256(open(sys.argv[1], "rb").read()).hexdigest())' "$1"
    fi
}

tmp=$(mktemp -d "${TMPDIR:-/tmp}/multimouse-setup.XXXXXX") ||
    die "一時フォルダーを作れません。" "Cannot make a temporary folder."
trap 'rm -rf "$tmp"' EXIT
trap 'exit 1' HUP INT TERM

tail -c +$((SKIP + 1)) "$0" > "$tmp/payload.tar.gz"
got=$(sha256 "$tmp/payload.tar.gz")
if [ -n "$got" ] && [ "$got" != "$SHA256" ]; then
    die "このファイルは壊れています（SHA-256 が一致しません）。ダウンロードし直してください。" \
        "This file is damaged (its SHA-256 does not match). Download it again."
fi
(cd "$tmp" && tar -xzf payload.tar.gz) ||
    die "プログラムを展開できません。" "Cannot unpack the program."

if [ "${1:-}" = "--extract" ]; then
    [ -n "${2:-}" ] || die "--extract には展開先のフォルダーを指定してください。" "--extract needs a folder."
    [ ! -e "$2/MultiMouse" ] || die "$2/MultiMouse は既にあります。" "$2/MultiMouse already exists."
    mkdir -p "$2"
    cp -R "$tmp/MultiMouse" "$2/"
    msg "$2/MultiMouse に展開しました。" "Unpacked into $2/MultiMouse."
    exit 0
fi

rc=0
sh "$tmp/MultiMouse/install.sh" "$@" || rc=$?
exit $rc
"""


def kit(root=ROOT):
    """The download kit: KIT_HEADER followed by the payload."""
    data = payload(root)
    sha = hashlib.sha256(data).hexdigest()
    skip = 0
    while True:  # the header's length depends on the number in it
        header = (KIT_HEADER.replace("@VERSION@", VERSION).replace("@KIT@", KIT).replace("@SHA256@", sha)
                  .replace("@SKIP@", str(skip))).encode("utf-8")
        if len(header) == skip:
            return header + data
        skip = len(header)


def portable_zip(root=ROOT):
    """The program in a folder MultiMouse/, with the file modes stored for unzip."""
    files = program_files(root)
    stamp = time.localtime(max(_mtime(), 315532800))[:6]  # zip dates start in 1980
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as z:
        def add(name, data=None, mode=0o755):
            info = zipfile.ZipInfo(name, stamp)
            info.create_system = 3  # Unix: unzip restores the mode below
            if data is None:
                info.external_attr = ((0o40000 | mode) << 16) | 0x10
                z.writestr(info, b"")
            else:
                info.external_attr = (0o100000 | mode) << 16
                info.compress_type = zipfile.ZIP_DEFLATED
                z.writestr(info, data)
        add(FOLDER + "/")
        for d in _dirs(files):
            add(FOLDER + "/" + d + "/")
        for rel in files:
            add(FOLDER + "/" + rel, file_data(rel, root), _mode(rel))
    return buf.getvalue()


def changes(root=ROOT):
    """This version's section of docs/CHANGELOG.md (without its heading)."""
    out, inside = [], False
    with open(os.path.join(root, "docs", "CHANGELOG.md"), encoding="utf-8") as f:
        for line in f:
            if line.startswith("## "):
                if inside:
                    break
                inside = line[3:].split("（")[0].split(" ")[0].strip() == VERSION
                continue
            if inside:
                out.append(line.rstrip("\n"))
    if not out:
        raise LookupError("docs/CHANGELOG.md has no section for " + VERSION)
    return "\n".join(out).strip()


def notes(root=ROOT):
    """The release notes: an overview only; the README has the details."""
    blob = "https://github.com/%s/blob/%s/" % (REPO, BRANCH)
    return "\n".join([
        "MultiMouse for Linux %s。複数のマウスを、それぞれ独立したポインタとして同時に使える Linux（X11）用"
        "ソフトウェア。Windows 版 %s と同じ設定ファイルと機能を持つ。" % (VERSION, VERSION),
        "",
        "| ファイル | 内容 |",
        "|---|---|",
        "| `%s` | ダウンロードキット（推奨）。`sh %s` で自分のユーザーにインストールする |" % (KIT, KIT),
        "| `%s` | zip 形式。展開したフォルダーで、インストールせずに使える |" % ZIP,
        "| `SHA256SUMS.txt` | 上の 2 つの SHA-256 |",
        "",
        "詳しくは [README](%sREADME.md) を参照（変更点は [変更履歴](%sdocs/CHANGELOG.md)）。" % (blob, blob),
        "",
    ])


def dist_readme(root=ROOT, source=""):
    """README.md of the distribution branch: dist/README.md with this version and its source."""
    with open(os.path.join(root, "dist", "README.md"), encoding="utf-8") as f:
        text = f.read()
    if "<!-- build -->" not in text:
        raise ValueError("dist/README.md lacks the <!-- build --> line")
    lines = ["- バージョン: %s" % VERSION]
    if source:
        lines.append("- ソース: `%s` のコミット `%s`" % (SOURCE_BRANCH, source[:7]))
    return text.replace("@VERSION@", VERSION).replace("<!-- build -->", "\n".join(lines), 1)


def branch(out, root=ROOT, source=""):
    """Writes the files of the distribution branch into out (an empty or missing folder)."""
    if os.path.isdir(out) and os.listdir(out):
        raise FileExistsError(out + " is not empty")
    for rel in program_files(root):
        dest = os.path.join(out, rel)
        os.makedirs(os.path.dirname(dest), exist_ok=True)
        with open(dest, "wb") as f:
            f.write(file_data(rel, root))
        os.chmod(dest, _mode(rel))
    build(out, root)
    os.remove(os.path.join(out, "notes.md"))
    with open(os.path.join(out, "README.md"), "w", encoding="utf-8") as f:
        f.write(dist_readme(root, source))
    os.makedirs(os.path.join(out, "docs"), exist_ok=True)
    with open(os.path.join(root, "docs", "CHANGELOG.md"), "rb") as f, \
            open(os.path.join(out, "docs", "CHANGELOG.md"), "wb") as g:
        g.write(f.read())
    return sorted(os.path.relpath(os.path.join(d, n), out).replace(os.sep, "/")
                  for d, _, names in os.walk(out) for n in names)


def build(out, root=ROOT):
    os.makedirs(out, exist_ok=True)
    made = {KIT: kit(root), ZIP: portable_zip(root)}
    for name, data in made.items():
        with open(os.path.join(out, name), "wb") as f:
            f.write(data)
    os.chmod(os.path.join(out, KIT), 0o755)
    with open(os.path.join(out, "SHA256SUMS.txt"), "w", encoding="utf-8") as f:
        for name, data in made.items():
            f.write("%s  %s\n" % (hashlib.sha256(data).hexdigest(), name))
    with open(os.path.join(out, "notes.md"), "w", encoding="utf-8") as f:
        f.write(notes(root))
    return [os.path.join(out, n) for n in (KIT, ZIP, "SHA256SUMS.txt")]


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--out", default=os.path.join(ROOT, "out"))
    ap.add_argument("--branch", metavar="DIR", help="write the distribution branch into DIR instead")
    ap.add_argument("--source", default="", help="the source commit, named in the branch's README")
    a = ap.parse_args(argv)
    if a.branch:
        for rel in branch(a.branch, source=a.source):
            print(rel)
        return 0
    for path in build(a.out):
        print(path)
    print("tag", tag())
    return 0


if __name__ == "__main__":
    sys.exit(main())
