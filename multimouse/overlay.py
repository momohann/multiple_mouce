"""What MultiMouse draws on the screen: pointer marks and names, highlights,
ripples, gesture trails, the autoscroll anchor, dwell progress, the spotlight,
the magnifier and screen annotation.

One transparent, click-through window covers the screen (it needs a compositing
window manager). Without a compositor only a small colored mark per pointer is
shown (shaped windows) and the screen-wide effects are not available.
"""

import math
import time

import cairo
import gi

gi.require_version("Gtk", "3.0")
gi.require_version("Gdk", "3.0")
gi.require_version("PangoCairo", "1.0")
from gi.repository import Gdk, GLib, Gtk, Pango, PangoCairo  # noqa: E402

from . import config, gesture  # noqa: E402
from .i18n import T  # noqa: E402


def now():
    return time.monotonic() * 1000.0


def rgba(hexstr, default=(255, 64, 64, 255)):
    c = config.parse_color(hexstr, default)
    return c[0] / 255.0, c[1] / 255.0, c[2] / 255.0, c[3] / 255.0


MAGNIFIER_REST_MS = 100  # how often the magnifier reads the screen again while its pointer rests
ARROW = [(0, 0), (0, 17), (4, 13), (7, 20), (10, 19), (7, 12), (12, 12)]


class Effect:
    def __init__(self, kind, key, start, duration, data=None):
        self.kind = kind
        self.key = key
        self.start = start
        self.duration = duration
        self.data = data


class Overlay:
    def __init__(self, engine):
        self.engine = engine
        self.effects = []
        self.trails = {}         # key -> (path, strokes)
        self.anchors = {}        # key -> (x, y)
        self.dwell = {}          # key -> fraction
        self.identify_until = 0.0
        self.spotlight = False
        self.annotating = False
        self.strokes = []        # [(color, width, [(x, y) ...])]
        self.current = {}        # key -> stroke being drawn
        self.magnifier = None
        self.dirty = []
        self.full_redraw = True
        self.last_rects = []
        screen = Gdk.Screen.get_default()
        self.composited = screen.is_composited()
        self.screen = screen
        self.win = None
        self.badges = {}         # key -> shaped window (no compositor)
        if self.composited:
            self._make_window()
        screen.connect("composited-changed", self._composited_changed)
        self.fast = True
        self.quiet_frames = 0
        self.timer = GLib.timeout_add(self.FRAME_MS, self._frame)
        self.raise_timer = GLib.timeout_add(400, self._raise)

    # ------------------------------------------------------------------ windows
    def _make_window(self):
        w = Gtk.Window(type=Gtk.WindowType.POPUP)
        w.set_app_paintable(True)
        visual = self.screen.get_rgba_visual()
        if visual:
            w.set_visual(visual)
        w.set_decorated(False)
        w.set_skip_taskbar_hint(True)
        w.set_skip_pager_hint(True)
        w.set_accept_focus(False)
        w.set_title("MultiMouse overlay")
        root = self.screen.get_root_window()
        w.move(0, 0)
        w.resize(max(1, root.get_width()), max(1, root.get_height()))
        w.connect("draw", self._draw)
        w.connect("realize", lambda *_: self._input_passthrough(True))
        w.show_all()
        self.win = w
        self._input_passthrough(not self.annotating)

    def _composited_changed(self, screen):
        self.composited = screen.is_composited()
        if self.composited and not self.win:
            for b in self.badges.values():
                b.destroy()
            self.badges = {}
            self._make_window()
        elif not self.composited and self.win:
            self.win.destroy()
            self.win = None
            self.spotlight = False
            self.set_annotating(False)

    def _input_passthrough(self, on):
        if not self.win or not self.win.get_window():
            return
        if on:
            self.win.input_shape_combine_region(cairo.Region())
        else:
            self.win.input_shape_combine_region(None)

    def _raise(self):
        if self.win and self.win.get_window():
            root = self.screen.get_root_window()
            if (self.win.get_allocated_width(), self.win.get_allocated_height()) != (root.get_width(),
                                                                                        root.get_height()):
                self.win.resize(root.get_width(), root.get_height())
            self.win.get_window().raise_()
        for b in self.badges.values():
            if b.get_window():
                b.get_window().raise_()
        if self.magnifier and self.magnifier.get_window():
            self.magnifier.get_window().raise_()
        return True

    def destroy(self):
        GLib.source_remove(self.timer)
        GLib.source_remove(self.raise_timer)
        if self.win:
            self.win.destroy()
        for b in self.badges.values():
            b.destroy()
        if self.magnifier:
            self.magnifier.destroy()

    # ------------------------------------------------------------------ engine events
    def pointer_moved(self, p):
        self.wake()
        self._invalidate_pointer(p)

    def flash(self, p, duration=None):
        self.wake()
        h = p.cfg["highlight"]
        self.effects.append(Effect("flash", p.key, now(), duration or h["durationMs"]))

    def ripple(self, p, idx):
        self.wake()
        h = p.cfg["highlight"]
        self.effects.append(Effect("ripple", p.key, now(), h["durationMs"], idx))

    def highlight_all(self):
        for p in self._visible_pointers():
            self.flash(p, 1200)

    def identify(self, seconds=3.0):
        self.wake()
        self.identify_until = now() + seconds * 1000
        self.full_redraw = True

    def gesture(self, p, path, strokes):
        self.wake()
        if path is None:
            self.trails.pop(p.key, None)
        else:
            self.trails[p.key] = (list(path), strokes)
        self.full_redraw = True

    def autoscroll(self, p, anchor):
        self.wake()
        if anchor is None:
            self.anchors.pop(p.key, None)
        else:
            self.anchors[p.key] = anchor
        self.full_redraw = True

    def dwell_progress(self, p, frac):
        if frac is None:
            self.dwell.pop(p.key, None)
        else:
            self.dwell[p.key] = frac

    def available(self):
        return self.win is not None

    def toggle_spotlight(self):
        self.wake()
        if not self.win:
            return False
        self.spotlight = not self.spotlight
        self.full_redraw = True
        return True

    def set_annotating(self, on):
        self.wake()
        if on and not self.win:
            return False
        self.annotating = on
        if not on:
            self.current = {}
            if not self.engine.g["annotateKeep"]:
                self.strokes = []
        self._input_passthrough(not on)
        self.full_redraw = True
        return True

    def _erase_near(self, x, y, r):
        keep = [st for st in self.strokes
                if not any((px - x) ** 2 + (py - y) ** 2 <= r * r for px, py in st[2])]
        if len(keep) != len(self.strokes):
            self.strokes = keep
            self.current = {k: v for k, v in self.current.items() if any(v is st for st in keep)}
            self.full_redraw = True

    def clear_annotation(self):
        self.strokes = []
        self.current = {}
        self.full_redraw = True

    def toggle_magnifier(self):
        self.wake()
        if self.magnifier:
            self.magnifier.destroy()
            self.magnifier = None
            return True
        self.magnifier = Magnifier(self)
        return True

    # ------------------------------------------------------------------ drawing
    def _visible_pointers(self):
        e = self.engine
        if not e.enabled:
            return []
        out = []
        for p in e.pointers.values():
            if p.master and p.cfg["enabled"] and not p.hidden_window:
                out.append(p)
        return out

    def _wants_mark(self, p, several):
        a = p.cfg["appearance"]
        if p.kind in ("pen", "touchscreen"):
            return self.engine.g["showDigitizerPointers"] and now() - p.last_move < 1500
        return several or a["shape"] != "windows" or a["showLabel"] or self.engine.g["alwaysShowNames"]

    def _invalidate_pointer(self, p):
        pass  # the frame timer redraws what moved

    FRAME_MS = 16       # while something moves or animates
    IDLE_FRAME_MS = 250  # nothing changes: rarely (the Windows version stops its timer)

    def wake(self):
        """Something may change on the screen: draw at the quick pace again."""
        self.quiet_frames = 0
        if not self.fast:
            GLib.source_remove(self.timer)
            self.fast = True
            self.timer = GLib.timeout_add(self.FRAME_MS, self._frame)

    def _pace(self, busy):
        """Called at the end of each frame; returns the timer's keep-going value."""
        self.quiet_frames = 0 if busy else self.quiet_frames + 1
        if self.fast and self.quiet_frames > 60:
            self.fast = False
            self.timer = GLib.timeout_add(self.IDLE_FRAME_MS, self._frame)
            return False
        if not self.fast and busy:
            self.wake()
            return False
        return True

    def _busy(self, rects):
        t = now()
        if self.full_redraw or self.spotlight or self.effects or self.trails or self.anchors or self.magnifier \
                or self.annotating or t < self.identify_until or rects != self.last_rects:
            return True
        return any(p.buttons or (p.dwell and not p.dwell[3]) for p in self._visible_pointers())

    def _frame(self):
        t = now()
        self.effects = [e for e in self.effects if t - e.start < e.duration]
        e = self.engine
        # annotation: pointers with the left button held draw
        if self.annotating:
            for p in self._visible_pointers():
                if 0 in p.buttons:
                    st = self.current.get(p.key)
                    if st is None:
                        st = (rgba(p.cfg["appearance"]["fill"]), e.g["annotateWidth"], [])
                        self.current[p.key] = st
                        self.strokes.append(st)
                    if not st[2] or st[2][-1] != (p.x, p.y):
                        st[2].append((p.x, p.y))
                        self.full_redraw = True
                else:
                    self.current.pop(p.key, None)
                if 1 in p.buttons:
                    self._erase_near(p.x, p.y, 16 + e.g["annotateWidth"])
                if 2 in p.buttons and self.strokes:
                    self.clear_annotation()
        if not self.win:
            rects = self._item_rects()
            busy = self._busy(rects)
            self.last_rects = rects
            self._update_badges()
            if self.magnifier:
                self.magnifier.update()
            return self._pace(busy)
        rects = self._item_rects()
        busy = self._busy(rects)
        if self.full_redraw or self.spotlight or self.effects or self.trails or self.strokes and self.annotating:
            self.win.queue_draw()
            self.full_redraw = False
        else:
            for r in rects + self.last_rects:
                self.win.queue_draw_area(*r)
        self.last_rects = rects
        if self.magnifier:
            self.magnifier.update()
        return self._pace(busy)

    def _item_rects(self):
        out = []
        for p in self._visible_pointers():
            a = p.cfg["appearance"]
            h = p.cfg["highlight"]
            r = int(max(40 * a["size"], h["radius"] + h["thickness"]) + 8)
            out.append((int(p.x) - r, int(p.y) - r, 2 * r + 160, 2 * r + 40))
        return out

    def _draw(self, widget, cr):
        cr.set_operator(cairo.OPERATOR_SOURCE)
        cr.set_source_rgba(0, 0, 0, 0)
        cr.paint()
        cr.set_operator(cairo.OPERATOR_OVER)
        e = self.engine
        t = now()
        pointers = self._visible_pointers()
        several = len([p for p in pointers if p.kind not in ("pen", "touchscreen")]) >= 2
        if self.spotlight:
            self._draw_spotlight(cr, pointers)
        for st in self.strokes:
            self._draw_stroke(cr, st)
        for key, (path, strokes) in self.trails.items():
            p = e.pointers.get(key)
            if p:
                self._draw_trail(cr, p, path, strokes)
        for key, (ax, ay) in self.anchors.items():
            self._draw_anchor(cr, ax, ay)
        for p in pointers:
            h = p.cfg["highlight"]
            if h["always"]:
                self._ring(cr, p.x, p.y, h, 1.0)
            for ef in self.effects:
                if ef.key != p.key:
                    continue
                f = (t - ef.start) / ef.duration
                if ef.kind == "ripple":
                    self._ripple(cr, p.x, p.y, h, f)
                elif ef.kind == "flash":
                    self._ring(cr, p.x, p.y, h, 1.0 - f, grow=1.0 + 0.6 * f)
            if p.key in self.dwell:
                self._draw_dwell(cr, p, self.dwell[p.key])
            if self._wants_mark(p, several):
                self._draw_mark(cr, p)
            show_name = p.cfg["appearance"]["showLabel"] or e.g["alwaysShowNames"] or t < self.identify_until
            if show_name:
                self._draw_label(cr, p, big=t < self.identify_until)
            if p.player or e.recording == p.key or p.drag_lock:
                self._draw_status(cr, p)
        if self.annotating:
            self._draw_banner(cr, T("書き込みモード: 左ボタンで描く、右ボタンで消す、中ボタンで全部消す。Esc キーかホットキーで終わります。"))

    def _ring(self, cr, x, y, h, alpha, grow=1.0):
        r, g, b, a = rgba(h["color"], (255, 220, 0, 200))
        radius = h["radius"] * grow
        if h["style"] == "halo":
            pat = cairo.RadialGradient(x, y, 0, x, y, radius)
            pat.add_color_stop_rgba(0, r, g, b, a * alpha * 0.6)
            pat.add_color_stop_rgba(1, r, g, b, 0)
            cr.set_source(pat)
            cr.arc(x, y, radius, 0, 2 * math.pi)
            cr.fill()
        else:
            cr.set_source_rgba(r, g, b, a * alpha)
            cr.set_line_width(h["thickness"])
            cr.arc(x, y, radius, 0, 2 * math.pi)
            cr.stroke()

    def _ripple(self, cr, x, y, h, f):
        r, g, b, a = rgba(h["color"], (255, 220, 0, 200))
        cr.set_source_rgba(r, g, b, a * (1 - f))
        cr.set_line_width(max(1.0, h["thickness"] * (1 - f) + 1))
        cr.arc(x, y, 6 + h["radius"] * f * 1.3, 0, 2 * math.pi)
        cr.stroke()

    def _draw_mark(self, cr, p):
        a = p.cfg["appearance"]
        size = a["size"]
        opacity = a["opacity"]
        e = self.engine
        if e.pen_blocking and e.g["penDimsMice"] and p.kind not in ("pen", "touchscreen") \
                and e.feature("pen-priority"):
            opacity *= e.g["penDimOpacity"] / 100.0
        fill = rgba(a["fill"])
        outline = rgba(a["outline"], (0, 0, 0, 255))
        x, y = p.x, p.y
        shape = a["shape"]
        if p.kind == "pen" and e.feature("pen-pressure"):
            pen = p.cfg["pen"]
            if pen["pressureSize"]:
                size *= pen["pressureMin"] + (pen["pressureMax"] - pen["pressureMin"]) * p.pressure
            if p.eraser and pen["eraserLook"]:
                er = rgba(pen["eraserColor"], (250, 250, 250, 255))
                cr.set_source_rgba(er[0], er[1], er[2], opacity)
                cr.rectangle(x - 8 * size, y - 5 * size, 16 * size, 10 * size)
                cr.fill_preserve()
                cr.set_source_rgba(outline[0], outline[1], outline[2], opacity)
                cr.set_line_width(1.5)
                cr.stroke()
                return
        cr.save()
        if shape == "arrow":
            cr.translate(x, y)
            cr.scale(size * 1.1, size * 1.1)
            cr.move_to(*ARROW[0])
            for pt in ARROW[1:]:
                cr.line_to(*pt)
            cr.close_path()
            cr.set_source_rgba(fill[0], fill[1], fill[2], opacity)
            cr.fill_preserve()
            cr.set_source_rgba(outline[0], outline[1], outline[2], opacity)
            cr.set_line_width(1.2 / size)
            cr.stroke()
        elif shape == "circle":
            cr.set_source_rgba(fill[0], fill[1], fill[2], opacity)
            cr.set_line_width(3 * size)
            cr.arc(x, y, 11 * size, 0, 2 * math.pi)
            cr.stroke()
        elif shape == "crosshair":
            cr.set_source_rgba(fill[0], fill[1], fill[2], opacity)
            cr.set_line_width(2 * size)
            s = 12 * size
            cr.move_to(x - s, y)
            cr.line_to(x + s, y)
            cr.move_to(x, y - s)
            cr.line_to(x, y + s)
            cr.stroke()
        elif shape == "dot":
            cr.set_source_rgba(fill[0], fill[1], fill[2], opacity)
            cr.arc(x, y, 5 * size, 0, 2 * math.pi)
            cr.fill_preserve()
            cr.set_source_rgba(outline[0], outline[1], outline[2], opacity)
            cr.set_line_width(1)
            cr.stroke()
        else:
            # "windows": the system pointer stays; a colored badge shows whose it is
            bx, by = x + 15 * size, y + 20 * size
            cr.set_source_rgba(fill[0], fill[1], fill[2], opacity)
            cr.arc(bx, by, 6 * size, 0, 2 * math.pi)
            cr.fill_preserve()
            cr.set_source_rgba(outline[0], outline[1], outline[2], opacity)
            cr.set_line_width(1.5)
            cr.stroke()
        cr.restore()

    def _text(self, cr, text, x, y, size=10, bold=False, bg=(0, 0, 0, 0.7), fg=(1, 1, 1, 1)):
        layout = PangoCairo.create_layout(cr)
        fd = Pango.FontDescription("Sans %s%d" % ("Bold " if bold else "", size))
        layout.set_font_description(fd)
        layout.set_text(text, -1)
        w, h = layout.get_pixel_size()
        pad = 4
        cr.set_source_rgba(*bg)
        _round_rect(cr, x, y, w + 2 * pad, h + 2 * pad, 5)
        cr.fill()
        cr.set_source_rgba(*fg)
        cr.move_to(x + pad, y + pad)
        PangoCairo.show_layout(cr, layout)
        return w + 2 * pad, h + 2 * pad

    def _draw_label(self, cr, p, big=False):
        fill = rgba(p.cfg["appearance"]["fill"])
        self._text(cr, p.name, p.x + 22, p.y + 26, size=16 if big else 10, bold=big,
                   bg=(fill[0] * 0.6, fill[1] * 0.6, fill[2] * 0.6, 0.85))

    def _draw_status(self, cr, p):
        e = self.engine
        if e.recording == p.key:
            text = T("● 記録中")
        elif p.player:
            text = T("▶ オートクリック") if p.player_kind == "auto" else T("▶ マクロ")
        else:
            text = T("ドラッグロック")
        self._text(cr, text, p.x + 22, p.y - 26, size=9, bg=(0.7, 0.1, 0.1, 0.85))

    def _draw_trail(self, cr, p, path, strokes):
        if len(path) < 2:
            return
        r, g, b, _ = rgba(p.cfg["appearance"]["fill"])
        cr.set_source_rgba(r, g, b, 0.8)
        cr.set_line_width(4)
        cr.set_line_join(cairo.LINE_JOIN_ROUND)
        cr.set_line_cap(cairo.LINE_CAP_ROUND)
        cr.move_to(*path[0])
        for pt in path[1:]:
            cr.line_to(*pt)
        cr.stroke()
        if strokes:
            action = gesture.action_for(p.cfg["gestures"]["bindings"], strokes)
            text = gesture.arrows(strokes) + ("  " + gesture.action_name(action) if action else "")
            self._text(cr, text, p.x + 20, p.y - 40, size=12, bold=True)

    def _draw_anchor(self, cr, x, y):
        cr.set_source_rgba(1, 1, 1, 0.85)
        cr.arc(x, y, 14, 0, 2 * math.pi)
        cr.fill_preserve()
        cr.set_source_rgba(0, 0, 0, 0.8)
        cr.set_line_width(1.5)
        cr.stroke()
        for dx, dy in ((0, -1), (0, 1), (-1, 0), (1, 0)):
            cx, cy = x + dx * 8, y + dy * 8
            cr.move_to(cx + dx * 4, cy + dy * 4)
            cr.line_to(cx - dy * 3, cy + dx * 3)
            cr.line_to(cx + dy * 3, cy - dx * 3)
            cr.close_path()
            cr.fill()

    def _draw_dwell(self, cr, p, frac):
        r, g, b, _ = rgba(p.cfg["appearance"]["fill"])
        cr.set_source_rgba(r, g, b, 0.9)
        cr.set_line_width(3)
        cr.arc(p.x, p.y, 16, -math.pi / 2, -math.pi / 2 + 2 * math.pi * frac)
        cr.stroke()

    def _draw_stroke(self, cr, st):
        (r, g, b, a), width, pts = st
        if len(pts) < 2:
            if pts:
                cr.set_source_rgba(r, g, b, a)
                cr.arc(pts[0][0], pts[0][1], width / 2, 0, 2 * math.pi)
                cr.fill()
            return
        cr.set_source_rgba(r, g, b, a)
        cr.set_line_width(width)
        cr.set_line_join(cairo.LINE_JOIN_ROUND)
        cr.set_line_cap(cairo.LINE_CAP_ROUND)
        cr.move_to(*pts[0])
        for pt in pts[1:]:
            cr.line_to(*pt)
        cr.stroke()

    def _draw_spotlight(self, cr, pointers):
        g = self.engine.g
        dim = g["spotlightDim"] / 100.0
        radius = g["spotlightRadius"]
        cr.save()
        cr.set_fill_rule(cairo.FILL_RULE_EVEN_ODD)
        root = self.screen.get_root_window()
        cr.rectangle(0, 0, root.get_width(), root.get_height())
        for p in pointers:
            cr.new_sub_path()
            cr.arc(p.x, p.y, radius, 0, 2 * math.pi)
        cr.set_source_rgba(0, 0, 0, dim)
        cr.fill()
        cr.restore()

    def _draw_banner(self, cr, text):
        root = self.screen.get_root_window()
        layout = PangoCairo.create_layout(cr)
        layout.set_font_description(Pango.FontDescription("Sans 11"))
        layout.set_text(text, -1)
        w, _ = layout.get_pixel_size()
        self._text(cr, text, max(0, (root.get_width() - w) // 2 - 6), 8, size=11, bg=(0.1, 0.1, 0.1, 0.8))

    # ------------------------------------------------------------------ without a compositor
    def _update_badges(self):
        pointers = self._visible_pointers()
        several = len([p for p in pointers if p.kind not in ("pen", "touchscreen")]) >= 2
        want = {p.key: p for p in pointers if self._wants_mark(p, several)}
        for key in list(self.badges):
            if key not in want:
                self.badges.pop(key).destroy()
        for key, p in want.items():
            b = self.badges.get(key)
            size = max(8, int(12 * p.cfg["appearance"]["size"]))
            if b is None:
                b = Gtk.Window(type=Gtk.WindowType.POPUP)
                b.set_app_paintable(True)
                b.set_accept_focus(False)
                b.resize(size, size)
                b.connect("draw", self._draw_badge, key)
                b.connect("realize", _badge_shape, size)
                b.show_all()
                self.badges[key] = b
            b.move(int(p.x + 15 * p.cfg["appearance"]["size"]) - size // 2,
                   int(p.y + 20 * p.cfg["appearance"]["size"]) - size // 2)

    def _draw_badge(self, widget, cr, key):
        p = self.engine.pointers.get(key)
        if p:
            fill = rgba(p.cfg["appearance"]["fill"])
            cr.set_source_rgb(fill[0], fill[1], fill[2])
            cr.paint()


def _badge_shape(widget, size):
    surf = cairo.ImageSurface(cairo.FORMAT_A1, size, size)
    c = cairo.Context(surf)
    c.arc(size / 2, size / 2, size / 2, 0, 2 * math.pi)
    c.fill()
    region = Gdk.cairo_region_create_from_surface(surf)
    widget.shape_combine_region(region)
    widget.input_shape_combine_region(cairo.Region())


def _round_rect(cr, x, y, w, h, r):
    cr.new_sub_path()
    cr.arc(x + w - r, y + r, r, -math.pi / 2, 0)
    cr.arc(x + w - r, y + h - r, r, 0, math.pi / 2)
    cr.arc(x + r, y + h - r, r, math.pi / 2, math.pi)
    cr.arc(x + r, y + r, r, math.pi, 1.5 * math.pi)
    cr.close_path()


class Magnifier(Gtk.Window):
    """A lens next to the pointer that moved last, showing the area around it enlarged."""

    def __init__(self, overlay):
        super().__init__(type=Gtk.WindowType.POPUP)
        self.overlay = overlay
        self.set_app_paintable(True)
        self.set_accept_focus(False)
        self.pixbuf = None  # the captured area, unscaled: cairo enlarges it while drawing
        self.zoom = 1.0
        self.last = None  # (x, y, size, zoom) of the last capture
        self.last_at = 0.0
        self.connect("draw", self._draw)
        self.connect("realize", lambda *_: self.input_shape_combine_region(cairo.Region()))
        self.size = 0
        self.update()
        self.show_all()

    def _pointer(self):
        ps = self.overlay._visible_pointers()
        return max(ps, key=lambda p: p.last_move, default=None)

    def update(self):
        g = self.overlay.engine.g
        size = g["magnifierSize"]
        zoom = g["magnifierZoom"] / 100.0
        if size != self.size:
            self.size = size
            self.resize(size, size)
        p = self._pointer()
        if not p:
            return
        root = Gdk.get_default_root_window()
        sw, sh = root.get_width(), root.get_height()
        src = max(8, int(size / zoom))
        sx = int(min(max(0, p.x - src / 2), sw - src))
        sy = int(min(max(0, p.y - src / 2), sh - src))
        # the lens sits beside the pointer, never over the area it shows
        lx = int(p.x + src / 2 + 24)
        if lx + size > sw:
            lx = int(p.x - src / 2 - 24 - size)
        lx = min(max(0, lx), max(0, sw - size))  # a lens wider than either side stays on screen
        ly = int(min(max(0, p.y - size / 2), sh - size))
        self.move(lx, ly)
        # A moving pointer is followed every frame; while it rests the area is read
        # again ten times a second, enough for a playing video or a blinking caret.
        key = (sx, sy, size, zoom)
        t = now()
        if key == self.last and t - self.last_at < MAGNIFIER_REST_MS:
            return
        pb = Gdk.pixbuf_get_from_window(root, sx, sy, src, src)
        if pb:
            self.pixbuf, self.zoom, self.last, self.last_at = pb, size / float(src), key, t
            self.queue_draw()

    def _draw(self, widget, cr):
        if self.pixbuf:
            cr.save()
            cr.scale(self.zoom, self.zoom)
            Gdk.cairo_set_source_pixbuf(cr, self.pixbuf, 0, 0)
            cr.get_source().set_filter(cairo.FILTER_GOOD)
            cr.paint()
            cr.restore()
        cr.set_source_rgba(0.1, 0.1, 0.1, 1)
        cr.set_line_width(3)
        cr.rectangle(1.5, 1.5, self.size - 3, self.size - 3)
        cr.stroke()
