#!/usr/bin/env python3
"""Starts MultiMouse for Linux from this folder: ./multimouse.py [--minimized | --safe | --restore | --quit]."""

import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from multimouse.app import main  # noqa: E402

if __name__ == "__main__":
    sys.exit(main())
