"""Device test: each device's buttons, movement, report rate, pen pressure and keys, live."""

import time

import gi

gi.require_version("Gtk", "3.0")
from gi.repository import GLib, Gtk  # noqa: E402

from .i18n import T  # noqa: E402

X_BUTTON_NAMES = {1: "左", 2: "中", 3: "右", 4: "ホイール↑", 5: "ホイール↓", 6: "ホイール←", 7: "ホイール→",
                  8: "戻る", 9: "進む"}


class DeviceTestWindow(Gtk.Window):
    def __init__(self, app):
        super().__init__(title=T("MultiMouse - デバイステスト"))
        self.app = app
        self.set_default_size(820, 420)
        self.rows = {}   # device key -> dict
        self.store = Gtk.ListStore(str, str, str, str, str, str)
        box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8)
        box.set_margin_start(10)
        box.set_margin_end(10)
        box.set_margin_top(10)
        box.set_margin_bottom(10)
        self.add(box)
        lab = Gtk.Label(label=T("デバイスを動かしたり、ボタン・キーを押したりすると、その行が更新されます。"
                                "ペン・タッチは位置（0〜1）と筆圧を表示します。"), xalign=0)
        lab.set_line_wrap(True)
        box.pack_start(lab, False, False, 0)
        view = Gtk.TreeView(model=self.store)
        for i, title in enumerate((T("デバイス"), T("種類"), T("ボタン"), T("移動量"), T("報告レート"), T("最後の入力"))):
            col = Gtk.TreeViewColumn(title, Gtk.CellRendererText(), text=i)
            col.set_resizable(True)
            view.append_column(col)
        sw = Gtk.ScrolledWindow()
        sw.add(view)
        box.pack_start(sw, True, True, 0)
        close = Gtk.Button(label=T("閉じる"))
        close.connect("clicked", lambda *_: self.destroy())
        box.pack_start(close, False, False, 0)
        self.connect("destroy", self._closed)
        if app.engine:
            app.engine.test_listener = self._event
        self.timer = GLib.timeout_add(250, self._refresh)
        self.show_all()

    def _closed(self, *_):
        GLib.source_remove(self.timer)
        if self.app.engine and self.app.engine.test_listener == self._event:
            self.app.engine.test_listener = None
        self.app.devtest_win = None

    def _event(self, e):
        key = e["key"]
        r = self.rows.get(key)
        if r is None:
            it = self.store.append([e["name"], e["kind"], "", "", "", ""])
            r = self.rows[key] = {"iter": it, "buttons": set(), "dx": 0.0, "dy": 0.0, "times": [], "last": "",
                                  "kind": e["kind"]}
        t = time.monotonic()
        if e["type"] == "motion":
            if e["kind"] in ("pen", "touchscreen", "absolute"):
                v = e["values"]
                parts = []
                for axis, name in ((0, "x"), (1, "y"), (2, T("筆圧"))):
                    if axis in v:
                        parts.append("%s %.0f" % (name, v[axis]))
                r["last"] = " ".join(parts)
            else:
                r["dx"] += e["dx"]
                r["dy"] += e["dy"]
                r["last"] = "dx %+.0f dy %+.0f" % (e["dx"], e["dy"])
            r["times"].append(t)
            r["times"] = [x for x in r["times"] if t - x < 1.0]
        elif e["type"] == "button":
            name = T(X_BUTTON_NAMES.get(e["button"], str(e["button"])))
            if e["press"]:
                r["buttons"].add(name)
            else:
                r["buttons"].discard(name)
            r["last"] = name + (" ▼" if e["press"] else " ▲")
        elif e["type"] == "key":
            r["last"] = "%s (%d)%s" % (e["keyname"], e["keycode"], " ▼" if e["press"] else " ▲")

    def _refresh(self):
        t = time.monotonic()
        for r in self.rows.values():
            rate = len([x for x in r["times"] if t - x < 1.0])
            self.store.set(r["iter"], 2, " ".join(sorted(r["buttons"])), 3,
                           "%+.0f, %+.0f" % (r["dx"], r["dy"]) if r["kind"] not in ("keyboard",) else "",
                           4, "%d Hz" % rate if rate else "", 5, r["last"])
        return True
