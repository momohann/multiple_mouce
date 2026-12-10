"""The acceleration curve editor: speed (counts per report) -> gain.

Drag a point to move it, double-click to add one, right-click a point to remove it.
"""

import gi

gi.require_version("Gtk", "3.0")
from gi.repository import Gdk, Gtk  # noqa: E402

from . import config  # noqa: E402
from .i18n import T  # noqa: E402

MARGIN = 34


class CurveEditor(Gtk.DrawingArea):
    def __init__(self, points, on_change):
        super().__init__()
        self.points = [list(p) for p in points]
        self.on_change = on_change
        self.drag = -1
        self.hover = None
        self.set_size_request(420, 240)
        self.add_events(Gdk.EventMask.BUTTON_PRESS_MASK | Gdk.EventMask.BUTTON_RELEASE_MASK
                        | Gdk.EventMask.POINTER_MOTION_MASK)
        self.connect("draw", self._draw)
        self.connect("button-press-event", self._press)
        self.connect("button-release-event", self._release)
        self.connect("motion-notify-event", self._motion)

    def set_points(self, points):
        self.points = [list(p) for p in points]
        self.queue_draw()

    def _range(self):
        xmax = max(60.0, max(p[0] for p in self.points) * 1.15)
        ymax = max(4.0, max(p[1] for p in self.points) * 1.15)
        return xmax, ymax

    def _to_screen(self, p):
        w, h = self.get_allocated_width(), self.get_allocated_height()
        xmax, ymax = self._range()
        return (MARGIN + p[0] / xmax * (w - MARGIN - 10), h - MARGIN - p[1] / ymax * (h - MARGIN - 10))

    def _to_curve(self, x, y):
        w, h = self.get_allocated_width(), self.get_allocated_height()
        xmax, ymax = self._range()
        cx = (x - MARGIN) / max(1, (w - MARGIN - 10)) * xmax
        cy = (h - MARGIN - y) / max(1, (h - MARGIN - 10)) * ymax
        return [round(max(0.0, min(1000.0, cx)), 2), round(max(0.0, min(50.0, cy)), 2)]

    def _hit(self, x, y):
        for i, p in enumerate(self.points):
            sx, sy = self._to_screen(p)
            if (sx - x) ** 2 + (sy - y) ** 2 <= 64:
                return i
        return -1

    def _draw(self, widget, cr):
        w, h = self.get_allocated_width(), self.get_allocated_height()
        ctx = self.get_style_context()
        fg = ctx.get_color(Gtk.StateFlags.NORMAL)
        cr.set_source_rgba(fg.red, fg.green, fg.blue, 0.25)
        cr.set_line_width(1)
        xmax, ymax = self._range()
        for gy in range(0, int(ymax) + 1):
            _, sy = self._to_screen([0, gy])
            cr.move_to(MARGIN, sy)
            cr.line_to(w - 10, sy)
        cr.stroke()
        cr.set_source_rgba(fg.red, fg.green, fg.blue, 0.8)
        cr.move_to(MARGIN, 10)
        cr.line_to(MARGIN, h - MARGIN)
        cr.line_to(w - 10, h - MARGIN)
        cr.stroke()
        cr.set_font_size(11)
        for gy in range(0, int(ymax) + 1):
            _, sy = self._to_screen([0, gy])
            cr.move_to(8, sy + 4)
            cr.show_text("%d×" % gy)
        step = 20 if xmax <= 120 else 100
        for gx in range(0, int(xmax) + 1, step):
            sx, _ = self._to_screen([gx, 0])
            cr.move_to(sx - 6, h - MARGIN + 16)
            cr.show_text(str(gx))
        cr.move_to(MARGIN + 4, h - 4)
        cr.show_text(T("縦: 倍率　横: 速さ（カウント/回）"))
        # the curve (flat before the first and after the last point)
        cr.set_source_rgba(0.19, 0.5, 1.0, 1)
        cr.set_line_width(2.5)
        first = self._to_screen([0, self.points[0][1]])
        cr.move_to(*first)
        for p in self.points:
            cr.line_to(*self._to_screen(p))
        cr.line_to(*self._to_screen([xmax, self.points[-1][1]]))
        cr.stroke()
        for i, p in enumerate(self.points):
            sx, sy = self._to_screen(p)
            cr.arc(sx, sy, 6 if i == self.drag else 5, 0, 6.2832)
            cr.set_source_rgba(1, 1, 1, 1)
            cr.fill_preserve()
            cr.set_source_rgba(0.19, 0.5, 1.0, 1)
            cr.set_line_width(2)
            cr.stroke()
        if self.hover is not None:
            p = self.points[self.hover]
            sx, sy = self._to_screen(p)
            cr.set_source_rgba(fg.red, fg.green, fg.blue, 1)
            cr.move_to(sx + 8, sy - 8)
            cr.show_text(T("速さ %1 → 倍率 %2", "%g" % p[0], "%g" % p[1]))

    def _press(self, widget, ev):
        i = self._hit(ev.x, ev.y)
        if ev.button == 3 and i >= 0 and len(self.points) > 2:
            del self.points[i]
            self._commit()
        elif ev.button == 1 and ev.type == Gdk.EventType._2BUTTON_PRESS and i < 0 and len(self.points) < 12:
            self.points.append(self._to_curve(ev.x, ev.y))
            self._commit()
        elif ev.button == 1 and i >= 0:
            self.drag = i
        return True

    def _motion(self, widget, ev):
        if self.drag >= 0:
            self.points[self.drag] = self._to_curve(ev.x, ev.y)
            self.hover = self.drag
            self.queue_draw()
        else:
            h = self._hit(ev.x, ev.y)
            if (h if h >= 0 else None) != self.hover:
                self.hover = h if h >= 0 else None
                self.queue_draw()
        return True

    def _release(self, widget, ev):
        if self.drag >= 0:
            self.drag = -1
            self._commit()
        return True

    def _commit(self):
        self.points = config.normalize_curve(self.points)
        self.hover = None
        self.queue_draw()
        self.on_change([list(p) for p in self.points])
