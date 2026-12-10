#!/usr/bin/env python3
"""Writes version.json: the version and the SHA-256 of every file the updater replaces.

Run it after changing any file of the Linux version (tests/test_release.py checks that it is current):

    python3 tools/make_version.py
"""

import json
import os
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
sys.path.insert(0, ROOT)

from multimouse import VERSION, maintenance  # noqa: E402


def build(root=ROOT):
    return {"version": VERSION, "files": maintenance.manifest(root)}


def text(root=ROOT):
    return json.dumps(build(root), indent=2, ensure_ascii=False) + "\n"


def main():
    path = os.path.join(ROOT, "version.json")
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text())
    print("wrote", path)
    return 0


if __name__ == "__main__":
    sys.exit(main())
