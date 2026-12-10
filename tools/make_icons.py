#!/usr/bin/env python3
"""Writes multimouse/icons/multimouse-<size>.png and multimouse-off-<size>.png (needs Pillow).

The icon is the Windows version's: the color images come from its res/app.ico
(two overlapping arrows, blue and red), and the gray "off" images are drawn the
way the Windows tray draws its off icon (ui/Tray.cpp). Run from this folder:

    python3 tools/make_icons.py path/to/res/app.ico
"""
import os
import sys

from PIL import Image, ImageDraw

ARROW = [(0, 0), (0, 13), (3.2, 10.1), (5.4, 15), (7.4, 14.1), (5.3, 9.4), (9.4, 9.4)]
SIZES = [16, 24, 32, 48, 64, 128, 256]
OFF = ((150, 150, 150, 255), (200, 200, 200, 255))  # the Windows tray's colors while off
SS = 8  # supersampling


def render(size, colors):
    """The same drawing as res/make_icons.py of the Windows version, in other colors."""
    big = size * SS
    img = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    s = big / 20.0
    outline = max(SS, round(1.1 * s))
    for (ox, oy), fill in zip(((1.0, 1.0), (8.5, 3.5)), colors):
        pts = [((x + ox) * s, (y + oy) * s) for x, y in ARROW]
        d.polygon(pts, fill=fill)
        d.line(pts + [pts[0]], fill=(0, 0, 0, 255), width=outline, joint="curve")
    return img.resize((size, size), Image.LANCZOS)


def main(ico):
    out = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "multimouse", "icons")
    os.makedirs(out, exist_ok=True)
    src = Image.open(ico)
    for size in SIZES:
        if (size, size) in src.info.get("sizes", ()):
            src.size = (size, size)
            on = src.convert("RGBA")
        else:  # a size the .ico does not hold: scaled from the largest
            src.size = max(src.info["sizes"])
            on = src.convert("RGBA").resize((size, size), Image.LANCZOS)
        on.save(os.path.join(out, "multimouse-%d.png" % size), optimize=True)
        render(size, OFF).save(os.path.join(out, "multimouse-off-%d.png" % size), optimize=True)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(sys.argv[1])
