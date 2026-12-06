#!/usr/bin/env python3
"""Draws res/app.ico and res/setup.ico (needs Pillow). Run from the repository root:

    python3 res/make_icons.py

The design matches the tray icon drawn at run time (ui/Tray.cpp): two overlapping
arrows, blue and red. The setup icon adds a green "install" badge.
"""
from PIL import Image, ImageDraw

ARROW = [(0, 0), (0, 13), (3.2, 10.1), (5.4, 15), (7.4, 14.1), (5.3, 9.4), (9.4, 9.4)]
SIZES = [16, 20, 24, 32, 40, 48, 64, 128, 256]
SS = 8  # supersampling


def arrow_points(ox, oy, s):
    return [((x + ox) * s, (y + oy) * s) for x, y in ARROW]


def render(size, badge=False):
    big = size * SS
    img = Image.new('RGBA', (big, big), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    s = big / 20.0
    outline = max(SS, round(1.1 * s))
    for ox, oy, fill in ((1.0, 1.0, (48, 128, 255, 255)), (8.5, 3.5, (255, 64, 64, 255))):
        pts = arrow_points(ox, oy, s)
        d.polygon(pts, fill=fill)
        d.line(pts + [pts[0]], fill=(0, 0, 0, 255), width=outline, joint='curve')
    if badge:
        # Green circle with a white down arrow, bottom left.
        r = big * 0.24
        cx, cy = big * 0.27, big * 0.73
        d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=(30, 160, 70, 255), outline=(0, 0, 0, 255), width=outline)
        w = r * 0.32
        d.rectangle((cx - w / 2, cy - r * 0.6, cx + w / 2, cy + r * 0.1), fill=(255, 255, 255, 255))
        d.polygon([(cx - r * 0.55, cy), (cx + r * 0.55, cy), (cx, cy + r * 0.62)], fill=(255, 255, 255, 255))
    return img.resize((size, size), Image.LANCZOS)


def save(path, badge):
    images = [render(sz, badge) for sz in SIZES]
    images[-1].save(path, format='ICO', sizes=[(sz, sz) for sz in SIZES], append_images=images[:-1])


if __name__ == '__main__':
    save('res/app.ico', False)
    save('res/setup.ico', True)
