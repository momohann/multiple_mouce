"""Tests of MultiMouse for Linux. Run from the top folder of this branch:

    python3 -m unittest discover -s tests -t . -v

The X11 tests (test_x11.py) need an X server with XInput 2.2, for example
"xvfb-run -s '-screen 0 1920x1080x24 +extension RANDR' python3 -m unittest ...".
"""

import os
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
if ROOT not in sys.path:
    sys.path.insert(0, ROOT)
