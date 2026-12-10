"""What MultiMouse needs from the system. Checked by "install.sh --check" and when the program starts.

Only the standard library is imported at module level, so this works when the rest is missing.
"""

import ctypes
import ctypes.util
import importlib
import sys

# (name for find_library, soname used when find_library finds nothing): the same as x11.py
LIBRARIES = (("X11", "libX11.so.6"), ("Xi", "libXi.so.6"), ("Xfixes", "libXfixes.so.3"),
             ("Xrandr", "libXrandr.so.2"), ("Xtst", "libXtst.so.6"))


def _gtk():
    import gi
    gi.require_version("Gtk", "3.0")
    gi.require_version("Gdk", "3.0")
    gi.require_version("PangoCairo", "1.0")
    for name in ("Gdk", "Gtk", "PangoCairo"):
        importlib.import_module("gi.repository." + name)


def _cairo():
    importlib.import_module("cairo")  # pycairo: drawing of the pointer marks and the overlay
    import gi
    gi.require_foreign("cairo")  # GTK hands cairo contexts to Python (python3-gi-cairo)


def missing():
    """Names of the required parts that cannot be found ([] when everything is present)."""
    out = []
    for name, probe in (("PyGObject + GTK 3", _gtk), ("pycairo + PyGObject cairo support (python3-gi-cairo)", _cairo)):
        try:
            probe()
        except Exception:  # ImportError, ValueError (no such version) or a broken installation
            out.append(name)
    for name, soname in LIBRARIES:
        try:
            ctypes.CDLL(ctypes.util.find_library(name) or soname)
        except OSError:
            out.append("lib" + name)
    return out


def main():
    parts = missing()
    for name in parts:
        print(name)
    return 1 if parts else 0


if __name__ == "__main__":
    sys.exit(main())
