"""The program's icon: the Windows version's two arrows (multimouse/icons, made by tools/make_icons.py)."""

import os

DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "icons")
SIZES = (16, 24, 32, 48, 64, 128, 256)
TRAY_SIZE = 48  # panels scale it down to their own size


def path(size=256, on=True):
    """The PNG nearest to the given size, not smaller when possible ("" when the icon files are missing)."""
    size = min(SIZES, key=lambda s: (s < size, abs(s - size)))
    p = os.path.join(DIR, "multimouse%s-%d.png" % ("" if on else "-off", size))
    return p if os.path.exists(p) else ""


def window_icons():
    """GdkPixbufs for Gtk.Window.set_icon_list ([] when the icon files are missing)."""
    from gi.repository import GdkPixbuf
    out = []
    for size in (16, 32, 48, 64, 128):
        p = path(size)
        if p:
            try:
                out.append(GdkPixbuf.Pixbuf.new_from_file(p))
            except Exception:  # a damaged file: the window keeps the theme's icon
                pass
    return out
