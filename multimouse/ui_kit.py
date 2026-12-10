"""Small GTK helpers for the settings pages: rows bound to a settings dictionary."""

import gi

gi.require_version("Gtk", "3.0")
gi.require_version("Gdk", "3.0")
from gi.repository import Gdk, Gtk  # noqa: E402

from . import config, hotkey  # noqa: E402
from .i18n import T  # noqa: E402


class Page(Gtk.ScrolledWindow):
    """A scrolling page of labelled rows. on_change() is called after every edit."""

    def __init__(self, on_change, spacing=1.2):
        super().__init__()
        self.set_policy(Gtk.PolicyType.NEVER, Gtk.PolicyType.AUTOMATIC)
        self.on_change = on_change
        self.box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=int(6 * spacing))
        self.box.set_margin_start(16)
        self.box.set_margin_end(16)
        self.box.set_margin_top(12)
        self.box.set_margin_bottom(16)
        self.add(self.box)
        self.updating = False

    def changed(self):
        if not self.updating:
            self.on_change()

    # ---- structure
    def section(self, title):
        lab = Gtk.Label(xalign=0)
        lab.set_markup("<b>%s</b>" % _esc(title))
        lab.set_margin_top(10)
        self.box.pack_start(lab, False, False, 0)
        return lab

    def note(self, text, warning=False):
        lab = Gtk.Label(label=text, xalign=0)
        lab.set_line_wrap(True)
        lab.set_max_width_chars(70)
        lab.get_style_context().add_class("dim-label")
        if warning:
            lab.set_markup("<span foreground='#b45309'>%s</span>" % _esc(text))
        self.box.pack_start(lab, False, False, 0)
        return lab

    def row(self, label, widget, desc=None):
        grid = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=12)
        lab = Gtk.Label(label=label, xalign=0)
        lab.set_size_request(230, -1)
        lab.set_line_wrap(True)
        grid.pack_start(lab, False, False, 0)
        grid.pack_start(widget, False, False, 0)
        self.box.pack_start(grid, False, False, 0)
        if desc:
            d = Gtk.Label(label=desc, xalign=0)
            d.set_line_wrap(True)
            d.set_max_width_chars(70)
            d.get_style_context().add_class("dim-label")
            d.set_margin_start(4)
            self.box.pack_start(d, False, False, 0)
        return grid

    def put(self, widget, expand=False):
        self.box.pack_start(widget, expand, expand, 0)
        return widget

    # ---- bound controls
    def check(self, label, d, key, desc=None, on_change=None):
        b = Gtk.CheckButton(label=label)
        b.set_active(bool(d[key]))

        def toggled(w):
            d[key] = w.get_active()
            if on_change:
                on_change()
            self.changed()
        b.connect("toggled", toggled)
        self.box.pack_start(b, False, False, 0)
        if desc:
            lab = Gtk.Label(label=desc, xalign=0)
            lab.set_line_wrap(True)
            lab.set_max_width_chars(70)
            lab.set_margin_start(26)
            lab.get_style_context().add_class("dim-label")
            self.box.pack_start(lab, False, False, 0)
        return b

    def spin(self, label, d, key, lo, hi, step=1, digits=0, *, desc=None, unit=""):
        adj = Gtk.Adjustment(value=d[key], lower=lo, upper=hi, step_increment=step, page_increment=step * 10)
        s = Gtk.SpinButton(adjustment=adj, digits=digits)
        s.set_value(d[key])

        def changed(w):
            v = w.get_value()
            d[key] = round(v, digits) if digits else int(round(v))
            self.changed()
        s.connect("value-changed", changed)
        box = Gtk.Box(spacing=6)
        box.pack_start(s, False, False, 0)
        if unit:
            box.pack_start(Gtk.Label(label=unit), False, False, 0)
        self.row(label, box, desc)
        return s

    def combo(self, label, d, key, options, desc=None, on_change=None):
        c = Gtk.ComboBoxText()
        for value, text in options:
            c.append(value, text)
        if not c.set_active_id(str(d[key])):
            c.set_active(0)

        def changed(w):
            v = w.get_active_id()
            if v is None:
                return
            d[key] = type(d[key])(v) if not isinstance(d[key], str) else v
            if on_change:
                on_change()
            self.changed()
        c.connect("changed", changed)
        self.row(label, c, desc)
        return c

    def entry(self, label, d, key, desc=None, placeholder="", width=30):
        e = Gtk.Entry()
        e.set_text(d[key])
        e.set_width_chars(width)
        if placeholder:
            e.set_placeholder_text(placeholder)

        def changed(w):
            d[key] = w.get_text()
            self.changed()
        e.connect("changed", changed)
        self.row(label, e, desc)
        return e

    def color(self, label, d, key, desc=None):
        b = Gtk.ColorButton()
        b.set_use_alpha(True)
        c = config.parse_color(d[key], (255, 64, 64, 255))
        b.set_rgba(Gdk.RGBA(c[0] / 255, c[1] / 255, c[2] / 255, c[3] / 255))

        def set_(w):
            r = w.get_rgba()
            d[key] = config.color_hex((round(r.red * 255), round(r.green * 255), round(r.blue * 255),
                                       round(r.alpha * 255)))
            self.changed()
        b.connect("color-set", set_)
        self.row(label, b, desc)
        return b

    def hotkey(self, label, d, key, desc=None, engine=None):
        b = HotkeyButton(d[key], engine)

        def set_(value):
            d[key] = value
            self.changed()
        b.on_set = set_
        self.row(label, b, desc)
        return b

    def button(self, label, cb):
        b = Gtk.Button(label=label)
        b.connect("clicked", lambda *_: cb())
        return b

    def buttons(self, *pairs):
        box = Gtk.Box(spacing=8)
        out = []
        for label, cb in pairs:
            b = self.button(label, cb)
            box.pack_start(b, False, False, 0)
            out.append(b)
        self.box.pack_start(box, False, False, 0)
        return out


class HotkeyButton(Gtk.Button):
    """Shows a key combination; click it, then press the keys (Backspace clears, Esc cancels)."""

    def __init__(self, value, engine=None):
        super().__init__()
        self.value = value
        self.engine = engine
        self.capturing = False
        self.on_set = None
        self._label()
        self.connect("clicked", self._start)
        self.connect("key-press-event", self._key)
        self.connect("focus-out-event", lambda *_: self._stop())

    def _label(self):
        self.set_label(T("キーを押してください…") if self.capturing else (self.value or T("（なし）")))

    def _start(self, *_):
        self.capturing = True
        if self.engine:
            self.engine.ungrab_hotkeys()  # MultiMouse's own hotkeys would take the keys
        self._label()

    def _stop(self):
        if self.capturing:
            self.capturing = False
            if self.engine:
                self.engine.grab_hotkeys()
            self._label()
        return False

    def _key(self, widget, ev):
        if not self.capturing:
            return False
        name = Gdk.keyval_name(ev.keyval) or ""
        if name == "Escape":
            self._stop()
            return True
        if name in ("BackSpace", "Delete") and not (ev.state & Gdk.ModifierType.CONTROL_MASK):
            self.value = ""
        else:
            st = ev.state
            # the key without Shift ("exclam" -> "1") so the combination reads like on the keyboard
            km = Gdk.Keymap.get_default()
            ok, base, *_ = km.translate_keyboard_state(ev.hardware_keycode, 0, ev.group)
            name = Gdk.keyval_name(base) if ok else name
            h = hotkey.from_keysym(name or "", bool(st & Gdk.ModifierType.CONTROL_MASK),
                                   bool(st & Gdk.ModifierType.MOD1_MASK), bool(st & Gdk.ModifierType.SHIFT_MASK),
                                   bool(st & Gdk.ModifierType.SUPER_MASK or st & Gdk.ModifierType.MOD4_MASK))
            if not h.valid():
                return True  # a modifier alone: keep waiting
            self.value = hotkey.format(h)
        self._stop()
        if self.on_set:
            self.on_set(self.value)
        return True


def _esc(s):
    return s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


def message(parent, text, secondary=None, kind=Gtk.MessageType.INFO, buttons=Gtk.ButtonsType.OK):
    d = Gtk.MessageDialog(transient_for=parent, modal=True, message_type=kind, buttons=buttons, text=text)
    if secondary:
        d.format_secondary_text(secondary)
    r = d.run()
    d.destroy()
    return r


def ask(parent, text, secondary=None):
    return message(parent, text, secondary, Gtk.MessageType.QUESTION, Gtk.ButtonsType.YES_NO) == Gtk.ResponseType.YES


def ask_text(parent, title, label, value=""):
    d = Gtk.Dialog(title=title, transient_for=parent, modal=True)
    d.add_buttons(T("キャンセル"), Gtk.ResponseType.CANCEL, "OK", Gtk.ResponseType.OK)
    d.set_default_response(Gtk.ResponseType.OK)
    box = d.get_content_area()
    box.set_spacing(8)
    box.set_margin_start(12)
    box.set_margin_end(12)
    box.set_margin_top(12)
    box.pack_start(Gtk.Label(label=label, xalign=0), False, False, 0)
    e = Gtk.Entry()
    e.set_text(value)
    e.set_activates_default(True)
    box.pack_start(e, False, False, 0)
    d.show_all()
    r = d.run()
    text = e.get_text().strip()
    d.destroy()
    return text if r == Gtk.ResponseType.OK else None


def choose_file(parent, title, save=False, name="", patterns=None):
    action = Gtk.FileChooserAction.SAVE if save else Gtk.FileChooserAction.OPEN
    d = Gtk.FileChooserDialog(title=title, transient_for=parent, action=action)
    d.add_buttons(T("キャンセル"), Gtk.ResponseType.CANCEL, T("保存") if save else T("開く"), Gtk.ResponseType.OK)
    if save:
        d.set_do_overwrite_confirmation(True)
        d.set_current_name(name)
    for label, pats in patterns or []:
        f = Gtk.FileFilter()
        f.set_name(label)
        for p in pats:
            f.add_pattern(p)
        d.add_filter(f)
    r = d.run()
    path = d.get_filename()
    d.destroy()
    return path if r == Gtk.ResponseType.OK else None
