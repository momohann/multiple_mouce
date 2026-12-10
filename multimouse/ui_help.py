"""The help window: topics on the left, the text on the right, search (Ctrl+F)."""

import gi

gi.require_version("Gtk", "3.0")
from gi.repository import Gdk, Gtk, Pango  # noqa: E402

from . import appicon, help_doc, i18n  # noqa: E402
from .i18n import T  # noqa: E402


class HelpWindow(Gtk.Window):
    def __init__(self, app):
        super().__init__(title=T("MultiMouse - ヘルプ"))
        self.app = app
        self.set_default_size(900, 640)
        icons = appicon.window_icons()
        if icons:
            self.set_icon_list(icons)
        else:
            self.set_icon_name("help-browser")
        self.connect("destroy", lambda *_: setattr(app, "help_win", None))
        self.connect("key-press-event", self._key)
        self.topics = help_doc.load("en" if i18n.english() else "ja")
        paned = Gtk.Paned()
        self.add(paned)
        left = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6)
        left.set_margin_start(8)
        left.set_margin_top(8)
        left.set_margin_bottom(8)
        self.search = Gtk.SearchEntry()
        self.search.set_placeholder_text(T("ヘルプを検索 (Ctrl+F)"))
        self.search.connect("search-changed", lambda *_: self._fill())
        left.pack_start(self.search, False, False, 0)
        sw = Gtk.ScrolledWindow()
        sw.set_policy(Gtk.PolicyType.NEVER, Gtk.PolicyType.AUTOMATIC)
        self.list = Gtk.ListBox()
        self.list.connect("row-selected", self._selected)
        sw.add(self.list)
        left.pack_start(sw, True, True, 0)
        paned.pack1(left, False, False)
        self.view = Gtk.TextView()
        self.view.set_editable(False)
        self.view.set_cursor_visible(False)
        self.view.set_wrap_mode(Gtk.WrapMode.WORD_CHAR)
        self.view.set_left_margin(20)
        self.view.set_right_margin(20)
        self.view.set_top_margin(14)
        self.view.set_bottom_margin(20)
        self.view.set_pixels_below_lines(4)
        buf = self.view.get_buffer()
        buf.create_tag("title", weight=Pango.Weight.BOLD, scale=1.5, pixels_below_lines=10)
        buf.create_tag("heading", weight=Pango.Weight.BOLD, scale=1.2, pixels_above_lines=12)
        buf.create_tag("bold", weight=Pango.Weight.BOLD)
        buf.create_tag("code", family="Monospace", background="rgba(127,127,127,0.18)")
        buf.create_tag("link", foreground="#2563eb")
        buf.create_tag("note", left_margin=36, style=Pango.Style.ITALIC, foreground="#b45309")
        buf.create_tag("match", background="#fde68a")
        for level in range(4):
            buf.create_tag("indent%d" % level, left_margin=28 + 22 * level)
        sw2 = Gtk.ScrolledWindow()
        sw2.add(self.view)
        paned.pack2(sw2, True, False)
        paned.set_position(260)
        self._fill()
        self.show_all()

    def _key(self, w, ev):
        if ev.keyval in (Gdk.KEY_f, Gdk.KEY_F) and ev.state & Gdk.ModifierType.CONTROL_MASK:
            self.search.grab_focus()
            return True
        if ev.keyval == Gdk.KEY_Escape:
            self.destroy()
            return True
        return False

    def _fill(self):
        q = self.search.get_text().strip().lower()
        for r in self.list.get_children():
            self.list.remove(r)
        for t in self.topics:
            if q and q not in t.plain().lower():
                continue
            row = Gtk.ListBoxRow()
            row.topic = t
            lab = Gtk.Label(label=t.title, xalign=0)
            lab.set_margin_top(4)
            lab.set_margin_bottom(4)
            lab.set_margin_start(6)
            row.add(lab)
            self.list.add(row)
        self.list.show_all()
        first = self.list.get_row_at_index(0)
        if first:
            self.list.select_row(first)
        elif not self.topics:
            self.view.get_buffer().set_text(T("ヘルプのファイルが見つかりません。"))

    def show_topic(self, topic_id=None):
        if topic_id:
            self.search.set_text("")
            for row in self.list.get_children():
                if row.topic.id == topic_id:
                    self.list.select_row(row)
                    break
        self.present()

    def _selected(self, lb, row):
        if row is None:
            return
        self._render(row.topic)

    def _insert(self, buf, text, *tags):
        for chunk, style in help_doc.inline_runs(text):
            names = list(tags) + ([style] if style else [])
            buf.insert_with_tags_by_name(buf.get_end_iter(), chunk, *names)

    def _render(self, t):
        buf = self.view.get_buffer()
        buf.set_text("")
        buf.insert_with_tags_by_name(buf.get_end_iter(), t.title + "\n", "title")
        for b in t.blocks:
            if b.kind == "heading":
                buf.insert_with_tags_by_name(buf.get_end_iter(), b.text + "\n", "heading")
            elif b.kind == "para":
                self._insert(buf, b.text)
                buf.insert(buf.get_end_iter(), "\n")
            elif b.kind == "bullet":
                tag = "indent%d" % min(b.level, 3)
                buf.insert_with_tags_by_name(buf.get_end_iter(), "• ", tag)
                self._insert(buf, b.text, tag)
                buf.insert(buf.get_end_iter(), "\n")
            elif b.kind == "number":
                buf.insert_with_tags_by_name(buf.get_end_iter(), "%d. " % b.level, "indent0")
                self._insert(buf, b.text, "indent0")
                buf.insert(buf.get_end_iter(), "\n")
            elif b.kind == "note":
                self._insert(buf, b.text, "note")
                buf.insert(buf.get_end_iter(), "\n")
            elif b.kind == "code":
                buf.insert_with_tags_by_name(buf.get_end_iter(), b.text + "\n", "code", "indent0")
            elif b.kind == "table":
                self._table(buf, b.rows)
        q = self.search.get_text().strip()
        if q:
            start = buf.get_start_iter()
            while True:
                found = start.forward_search(q, Gtk.TextSearchFlags.CASE_INSENSITIVE, None)
                if not found:
                    break
                buf.apply_tag_by_name("match", found[0], found[1])
                start = found[1]
        self.view.scroll_to_iter(buf.get_start_iter(), 0, False, 0, 0)

    def _table(self, buf, rows):
        grid = Gtk.Grid(column_spacing=18, row_spacing=4)
        grid.set_margin_start(28)
        for r, cells in enumerate(rows):
            for c, cell in enumerate(cells):
                lab = Gtk.Label(xalign=0)
                lab.set_line_wrap(True)
                lab.set_max_width_chars(48)
                markup = ""
                for chunk, style in help_doc.inline_runs(cell):
                    esc = chunk.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")
                    if style == "bold" or r == 0:
                        esc = "<b>%s</b>" % esc
                    elif style == "code":
                        esc = "<tt>%s</tt>" % esc
                    markup += esc
                lab.set_markup(markup)
                grid.attach(lab, c, r, 1, 1)
        anchor = buf.create_child_anchor(buf.get_end_iter())
        self.view.add_child_at_anchor(grid, anchor)
        grid.show_all()
        buf.insert(buf.get_end_iter(), "\n")
