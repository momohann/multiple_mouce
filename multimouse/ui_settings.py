"""The settings window: pointers on the left, their pages (or the global pages) on the right.

Every change is applied at once and saved a moment later, like on Windows.
"""

import copy
import os
import time

import gi

gi.require_version("Gtk", "3.0")
from gi.repository import Gdk, GLib, Gtk  # noqa: E402

from . import VERSION, appicon, config, gesture, i18n, macro, maintenance, sound  # noqa: E402
from .i18n import T  # noqa: E402
from .ui_curve import CurveEditor  # noqa: E402
from .ui_kit import Page, ask, ask_text, choose_file, message  # noqa: E402

GLOBAL_ROW = "__global__"

KIND_NAMES = {
    "mouse": "マウス", "absolute": "絶対座標マウス", "touchpad": "タッチパッド", "touchscreen": "タッチ",
    "pen": "ペン", "synthetic": "合成入力", "gamepad": "ゲームパッド", "unknown": "不明",
}
BUTTON_NAMES = ["左ボタン", "右ボタン", "中ボタン", "戻るボタン", "進むボタン"]
ACTION_NAMES = [
    ("default", "そのボタンのまま"), ("left", "左クリック"), ("right", "右クリック"), ("middle", "中クリック"),
    ("back", "戻る"), ("forward", "進む"), ("double-click", "ダブルクリック"), ("copy", "コピー"),
    ("paste", "貼り付け"), ("cut", "切り取り"), ("undo", "元に戻す"), ("redo", "やり直し"),
    ("keys", "キー操作…"), ("autoscroll", "自動スクロール"), ("gesture", "ジェスチャー"),
    ("auto-click-hold", "押している間オートクリック"), ("auto-click-toggle", "オートクリックのオン/オフ"),
    ("macro", "マクロを実行…"), ("drag-lock", "ドラッグロック"), ("precision", "押している間ゆっくり動かす"),
    ("disabled", "何もしない"),
]
ACTION_FEATURE = {"gesture": "gestures", "autoscroll": "autoscroll", "auto-click-hold": "macros",
                  "auto-click-toggle": "macros", "macro": "macros", "drag-lock": "macros", "precision": "macros"}
STEP_TEMPLATES = [
    ("クリック", "click left"), ("ダブルクリック", "double left"), ("右クリック", "click right"),
    ("押す / 離す", "down left\nup left"), ("移動（画面の位置）", "move 100 100"), ("相対移動", "moveby 50 0"),
    ("画面の中央へ", "center"), ("元の位置へ", "return"), ("ホイール", "wheel 3"), ("キー操作", "keys Ctrl+C"),
    ("文字を入力", "text こんにちは"), ("待つ", "wait 500"), ("ランダムに待つ", "wait 300-800"),
    ("繰り返し", "repeat 5\nclick left\nwait 200\nend"),
]


HOTKEY_LABELS = [
    ("toggleHotkey", "有効 / 無効の切り替え"), ("highlightHotkey", "全ポインタをハイライト"),
    ("identifyHotkey", "ポインタの名前を表示"), ("menuHotkey", "メニューをポインタの位置に開く"),
]
FEATURE_GROUP_NAMES = {
    "maintenance": "メンテナンス", "pointer": "ポインタ", "collaboration": "発表・共同作業",
    "pen-touch": "ペン・タッチ・ゲームパッド", "accessibility": "アクセシビリティ", "other": "その他",
    "automation": "自動操作",
}


class SettingsWindow(Gtk.Window):
    def __init__(self, app):
        super().__init__(title=T("MultiMouse - ポインタ設定"))
        self.app = app
        self.selected = GLOBAL_ROW
        self.global_tab = 0
        self.pointer_tab = 0
        self.set_default_size(1040, 720)
        icons = appicon.window_icons()
        if icons:
            self.set_icon_list(icons)
        else:
            self.set_icon_name("input-mouse")
        self.connect("destroy", lambda *_: app.settings_closed())
        self.connect("key-press-event", self._key)
        self._css = Gtk.CssProvider()
        Gtk.StyleContext.add_provider_for_screen(Gdk.Screen.get_default(), self._css,
                                                 Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION)
        self._apply_scale()
        outer = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
        self.add(outer)
        self.status = Gtk.Label(xalign=0)
        self.status.set_margin_start(12)
        self.status.set_margin_top(6)
        self.status.set_margin_bottom(6)
        outer.pack_start(self.status, False, False, 0)
        paned = Gtk.Paned()
        outer.pack_start(paned, True, True, 0)
        paned.pack1(self._left(), False, False)
        self.right = Gtk.Box()
        paned.pack2(self.right, True, False)
        paned.set_position(330)
        self.refresh_pointers()
        self.refresh_status()
        self.show_all()

    # ------------------------------------------------------------------ shell
    @property
    def cfg(self):
        return self.app.cfg

    @property
    def engine(self):
        return self.app.engine

    def changed(self):
        self.app.config_edited()

    def _apply_scale(self):
        g = self.cfg["global"]
        settings = Gtk.Settings.get_default()
        font = settings.get_property("gtk-font-name") if settings else "Sans 10"
        try:
            size = float(font.rsplit(" ", 1)[1])
        except (IndexError, ValueError):
            size = 10.0
        css = "#mm-settings, #mm-settings * { font-size: %.1fpt; }" % (size * g["uiScale"] / 100.0)
        self._css.load_from_data(css.encode())
        self.set_name("mm-settings")

    def _key(self, w, ev):
        if ev.keyval == Gdk.KEY_F1:
            self.app.show_help(self._help_topic())
            return True
        return False

    def _help_topic(self):
        """The help topic (an id in help/help-*.md) for the page that is shown."""
        if self.selected == GLOBAL_ROW:
            return "look" if self.global_tab == 1 else "global"
        return "macro" if self.pointer_tab == 8 else "pointer"

    def present_page(self, page=None):
        self.present()

    def reload(self):
        self._apply_scale()
        self.refresh_pointers()
        self.refresh_status()

    def refresh_status(self):
        e = self.engine
        if self.app.safe_mode:
            state = T("セーフモード（ポインタの機能は停止中）")
        elif not e or not e.enabled:
            state = T("無効")
        else:
            state = T("動作中")
        n = len([p for p in (e.pointers.values() if e else []) if p.own and p.master])
        text = T("状態: %1　専用ポインタ: %2　バージョン: %3", state, n, VERSION)
        prof = self.cfg["global"]["activeProfile"]
        if prof:
            text += "　" + T("プロファイル: %1", prof)
        self.status.set_text(text)
        if hasattr(self, "listbox"):
            self._fill_list()

    def recorded(self, key, script):
        """A recording ended: the script goes into the macro it was started for."""
        idx = getattr(self, "_pending_macro_index", -1)
        self._pending_macro_index = -1
        p = self.cfg["pointers"].get(key)
        if p is None or not (0 <= idx < len(p["macro"]["macros"])) or not script:
            return
        p["macro"]["macros"][idx]["script"] = script
        self.changed()
        if self.selected == key:
            self._macro_sel = idx
            self._rebuild_later()
        self.deiconify()
        self.present()

    # ------------------------------------------------------------------ left: pointer list
    def _left(self):
        box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6)
        box.set_margin_start(10)
        box.set_margin_end(6)
        box.set_margin_bottom(10)
        top = Gtk.Box(spacing=6)
        lab = Gtk.Label(xalign=0)
        lab.set_markup("<b>%s</b>" % T("ポインタ / デバイス"))
        top.pack_start(lab, True, True, 0)
        hb = Gtk.Button(label=T("ヘルプ (F1)"))
        hb.connect("clicked", lambda *_: self.app.show_help(self._help_topic()))
        top.pack_start(hb, False, False, 0)
        box.pack_start(top, False, False, 0)
        self.filter = Gtk.SearchEntry()
        self.filter.set_placeholder_text(T("名前・タグ・デバイス名で絞り込み"))
        self.filter.connect("search-changed", lambda *_: self._fill_list())
        box.pack_start(self.filter, False, False, 0)
        sw = Gtk.ScrolledWindow()
        sw.set_policy(Gtk.PolicyType.NEVER, Gtk.PolicyType.AUTOMATIC)
        self.listbox = Gtk.ListBox()
        self.listbox.connect("row-selected", self._row_selected)
        sw.add(self.listbox)
        box.pack_start(sw, True, True, 0)
        self.show_unused = Gtk.CheckButton(label=T("ポインタを持たないデバイスも表示する"))
        self.show_unused.set_active(self.cfg["global"]["showUnusedDevices"])
        self.show_unused.connect("toggled", self._toggle_unused)
        box.pack_start(self.show_unused, False, False, 0)
        row = Gtk.Box(spacing=6)
        for label, cb in ((T("識別"), self._identify), (T("ハイライト"), self._highlight),
                          (T("呼び出す"), self._summon), (T("設定を削除"), self._delete_pointer)):
            b = Gtk.Button(label=label)
            b.connect("clicked", lambda *_, c=cb: c())
            row.pack_start(b, False, False, 0)
        box.pack_start(row, False, False, 0)
        close = Gtk.Button(label=T("閉じる"))
        close.connect("clicked", lambda *_: self.destroy())
        box.pack_start(close, False, False, 0)
        return box

    def _toggle_unused(self, w):
        self.cfg["global"]["showUnusedDevices"] = w.get_active()
        self.changed()
        self._fill_list()

    def _fill_list(self):
        self._filling = True
        for r in self.listbox.get_children():
            self.listbox.remove(r)
        flt = self.filter.get_text().strip().lower()
        rows = [(GLOBAL_ROW, T("⚙ 全体設定"), "", "")]
        e = self.engine
        for key, p, status in (e.pointer_list() if e else [(k, v, "") for k, v in self.cfg["pointers"].items()]):
            if not self.cfg["global"]["showUnusedDevices"] and not (e and key in e.pointers):
                continue  # a device seen in an earlier session only
            text = " ".join([p["name"], p["product"], " ".join(p["tags"]), key]).lower()
            if flt and flt not in text:
                continue
            rows.append((key, p["name"], T(KIND_NAMES.get(p["kind"], "不明")), status))
        select = None
        for key, name, kind, status in rows:
            r = Gtk.ListBoxRow()
            r.key = key
            b = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=1)
            b.set_margin_top(5)
            b.set_margin_bottom(5)
            b.set_margin_start(6)
            title = Gtk.Box(spacing=6)
            if key != GLOBAL_ROW:
                swatch = Gtk.DrawingArea()
                swatch.set_size_request(12, 12)
                swatch.connect("draw", self._swatch, key)
                title.pack_start(swatch, False, False, 0)
            nl = Gtk.Label(label=name, xalign=0)
            nl.set_ellipsize(3)
            title.pack_start(nl, True, True, 0)
            b.pack_start(title, False, False, 0)
            if key != GLOBAL_ROW:
                sub = Gtk.Label(label=(" · " if i18n.english() else " ・ ").join((kind, status)), xalign=0)
                sub.get_style_context().add_class("dim-label")
                sub.set_ellipsize(3)
                b.pack_start(sub, False, False, 0)
            r.add(b)
            self.listbox.add(r)
            if key == self.selected:
                select = r
        self.listbox.show_all()
        if select is None:
            select = self.listbox.get_row_at_index(0)
            self.selected = GLOBAL_ROW
        self.listbox.select_row(select)
        self._filling = False

    def _swatch(self, w, cr, key):
        p = self.cfg["pointers"].get(key)
        if not p:
            return
        c = config.parse_color(p["appearance"]["fill"], (255, 64, 64, 255))
        cr.set_source_rgb(c[0] / 255, c[1] / 255, c[2] / 255)
        cr.arc(6, 6, 6, 0, 6.2832)
        cr.fill()

    def refresh_pointers(self):
        self._fill_list()
        self._show_selected(force=True)

    def _row_selected(self, lb, row):
        if row is None or getattr(self, "_filling", False) and row.key == self.selected:
            return
        if row.key != self.selected:
            self.selected = row.key
            self._show_selected(force=True)

    def _show_selected(self, force=False):
        for c in self.right.get_children():
            self.right.remove(c)
        if self.selected == GLOBAL_ROW or self.selected not in self.cfg["pointers"]:
            self.selected = GLOBAL_ROW
            nb, attr = self._global_pages(), "global_tab"
        else:
            nb, attr = self._pointer_pages(self.selected), "pointer_tab"
        self.right.pack_start(nb, True, True, 0)
        self.right.show_all()
        # GtkNotebook ignores set_current_page for pages that are not shown yet,
        # so the remembered tab is restored only after show_all.
        nb.set_current_page(min(getattr(self, attr), nb.get_n_pages() - 1))
        nb.connect("switch-page", lambda n, pg, i: setattr(self, attr, i))

    def _pointer(self):
        e = self.engine
        return e.pointers.get(self.selected) if e else None

    def _identify(self):
        if self.app.overlay:
            self.app.overlay.identify()

    def _highlight(self):
        p = self._pointer()
        if p and self.app.overlay:
            self.app.overlay.flash(p, 1500)
        elif self.app.overlay:
            self.app.overlay.highlight_all()

    def _summon(self):
        if self.engine and self.selected != GLOBAL_ROW:
            self.engine.summon(self.selected)

    def _delete_pointer(self):
        key = self.selected
        if key == GLOBAL_ROW:
            return
        p = self._pointer()
        if p and p.present:
            message(self, T("接続中のデバイスの設定は削除できません。"), T("取り外してから削除してください。"))
            return
        if not ask(self, T("「%1」の設定を削除しますか？", self.cfg["pointers"][key]["name"])):
            return
        del self.cfg["pointers"][key]
        if self.engine and key in self.engine.pointers and not self.engine.pointers[key].present:
            self.engine.pointers.pop(key, None)
        self.selected = GLOBAL_ROW
        self.changed()
        self.refresh_pointers()

    # ------------------------------------------------------------------ pages
    def _page(self):
        return Page(self.changed, self.cfg["global"]["uiSpacing"] / 100.0)

    def _pointer_pages(self, key):
        p = self.cfg["pointers"][key]
        nb = Gtk.Notebook()
        nb.set_scrollable(True)
        for title, build in ((T("一般"), self._pg_general), (T("移動"), self._pg_movement),
                             (T("ボタン"), self._pg_buttons), (T("ウィンドウ"), self._pg_window),
                             (T("ディスプレイ"), self._pg_display), (T("外観"), self._pg_appearance),
                             (T("ハイライト"), self._pg_highlight), (T("補助"), self._pg_assist),
                             (T("自動操作"), self._pg_macros)):
            page = self._page()
            build(page, key, p)
            nb.append_page(page, Gtk.Label(label=title))
        return nb

    def _global_pages(self):
        nb = Gtk.Notebook()
        nb.set_scrollable(True)
        for title, build in ((T("基本"), self._pg_basic), (T("設定画面"), self._pg_ui), (T("機能"), self._pg_features),
                             (T("発表・共同作業"), self._pg_collab), (T("デバイス"), self._pg_devices),
                             (T("プロファイル"), self._pg_profiles), (T("メンテナンス"), self._pg_maintenance)):
            page = self._page()
            build(page)
            nb.append_page(page, Gtk.Label(label=title))
        return nb

    def _feature(self, key):
        return config.feature_on(self.cfg["global"], key)

    # ---- pointer: general
    def _pg_general(self, pg, key, p):
        pg.section(T("このポインタ"))
        name = pg.entry(T("名前"), p, "name", T("ポインタの横や一覧に表示される名前です。"))
        name.connect("changed", lambda *_: self._fill_list_later())
        tags = Gtk.Entry()
        tags.set_text(", ".join(p["tags"]))
        tags.set_width_chars(30)

        def set_tags(w):
            p["tags"] = [t.strip() for t in w.get_text().split(",") if t.strip()]
            self.changed()
        tags.connect("changed", set_tags)
        pg.row(T("タグ（カンマ区切り）"), tags, T("「授業用」などの目印です。一覧の絞り込みに使えます。"))
        pg.check(T("このデバイスを MultiMouse で使う"), p, "enabled",
                 T("オフにすると、このデバイスはシステムのポインタを動かす普通のマウスに戻ります。"),
                 on_change=self._fill_list_later)
        pg.section(T("デバイス"))
        pg.row(T("製品名"), Gtk.Label(label=p["product"] or "-", xalign=0, selectable=True))
        pg.row(T("種類"), Gtk.Label(label=T(KIND_NAMES.get(p["kind"], "不明")), xalign=0))
        pg.row(T("デバイスキー"), Gtk.Label(label=key, xalign=0, selectable=True))
        ptr = self._pointer()
        if ptr and ptr.kind in ("touchscreen", "pen"):
            pg.note(T("タッチ・ペンはシステムのポインタをそのまま動かします（Windows 版と同じ）。"
                      "ここでは表示と割り当てだけを設定します。"))
        main = Gtk.CheckButton(label=T("このマウスをメイン（システムのポインタ）にする"))
        main.set_active(self.cfg["global"]["mainDevice"] == key)

        def set_main(w):
            self.cfg["global"]["mainDevice"] = key if w.get_active() else ""
            if self.engine:
                self.engine.main_key = key if w.get_active() else self.engine.main_key
            self.changed()
        main.connect("toggled", set_main)
        pg.put(main)
        pg.note(T("メインのマウスはシステムのポインタを動かします。ほかのマウスは、最初に動かしたときに専用のポインタになります。"
                  "変更は再起動後、またはデバイスを差し直したときに反映されます。"))
        pg.buttons((T("呼び出す"), self._summon), (T("このポインタをハイライト"), self._highlight))

    def _fill_list_later(self):
        GLib.timeout_add(600, lambda: (self._fill_list(), False)[1])

    # ---- pointer: movement
    def _pg_movement(self, pg, key, p):
        m = p["movement"]
        modes = [("windows", T("システムの設定（libinput）")), ("hardware", T("ハードウェアのまま（加速なし）")),
                 ("custom", T("カスタム（感度と加速）"))]
        if self._feature("curve-editor"):
            modes.append(("curve", T("加速カーブ")))
        pg.section(T("移動の仕方"))
        pg.combo(T("方式"), m, "mode", modes,
                 T("システムの設定: デスクトップのマウス設定のまま動きます。ハードウェアのまま: マウスの1カウントが1ピクセルです。"
                   "カスタム・加速カーブ: MultiMouse がこのマウスの動きを計算します。"),
                 on_change=lambda: self._rebuild_later())
        if m["mode"] == "custom":
            pg.section(T("カスタム"))
            pg.spin(T("感度"), m, "sensitivity", 0.05, 20, 0.05, 2, unit="×")
            pg.spin(T("加速"), m, "acceleration", 0, 5, 0.01, 2,
                    desc=T("速く動かしたとき、1回の報告あたりのカウントが「加速の開始」を超えた分だけ倍率が増えます。"))
            pg.spin(T("加速の開始"), m, "accelOffset", 0, 100, 0.5, 1, unit=T("カウント"))
            pg.spin(T("倍率の上限"), m, "accelCap", 0, 50, 0.1, 1, desc=T("0 は上限なしです。"), unit="×")
            pg.spin(T("横の倍率"), m, "xScale", 0.05, 20, 0.05, 2, unit="×")
            pg.spin(T("縦の倍率"), m, "yScale", 0.05, 20, 0.05, 2, unit="×")
        elif m["mode"] == "curve":
            pg.section(T("加速カーブ"))
            pg.note(T("点をドラッグして動かします。ダブルクリックで点を追加、右クリックで削除します。"))
            ed = CurveEditor(m["curveX"], lambda pts: (m.__setitem__("curveX", pts), self.changed()))
            pg.put(ed)
            pg.check(T("縦方向は別のカーブを使う"), m, "curveSeparateY", on_change=lambda: self._rebuild_later())
            if m["curveSeparateY"]:
                pg.note(T("縦方向のカーブ"))
                pg.put(CurveEditor(m["curveY"], lambda pts: (m.__setitem__("curveY", pts), self.changed())))
            pg.buttons((T("初期のカーブに戻す"), lambda: self._reset_curve(m)))
        pg.section(T("向き"))
        pg.check(T("左右を反転"), m, "invertX")
        pg.check(T("上下を反転"), m, "invertY")

    def _reset_curve(self, m):
        m["curveX"] = copy.deepcopy(config.DEFAULT_CURVE)
        m["curveY"] = copy.deepcopy(config.DEFAULT_CURVE)
        self.changed()
        self._rebuild_later()

    def _rebuild_later(self):
        GLib.idle_add(lambda: (self._show_selected(force=True), False)[1])

    # ---- pointer: buttons
    def _pg_buttons(self, pg, key, p):
        b = p["buttons"]
        if self._feature("button-mapping"):
            pg.section(T("ボタンの割り当て"))
            actions = [(v, T(t)) for v, t in ACTION_NAMES if v not in ACTION_FEATURE or self._feature(ACTION_FEATURE[v])]
            for i in range(config.MOUSE_BUTTONS):
                e = b["map"][i]
                box = Gtk.Box(spacing=6)
                c = Gtk.ComboBoxText()
                for v, t in actions:
                    c.append(v, t)
                if not c.set_active_id(e["action"]):
                    c.set_active(0)
                keys = Gtk.Entry()
                keys.set_width_chars(18)
                keys.set_text(e.get("keys", ""))
                keys.set_no_show_all(True)
                keys.set_visible(e["action"] in ("keys", "macro"))
                keys.set_placeholder_text("Ctrl+C" if e["action"] == "keys" else T("マクロの名前"))

                def on_action(w, e=e, keys=keys):
                    e["action"] = w.get_active_id() or "default"
                    keys.set_visible(e["action"] in ("keys", "macro"))
                    keys.set_placeholder_text("Ctrl+C" if e["action"] == "keys" else T("マクロの名前"))
                    if e["action"] not in ("keys", "macro"):
                        e.pop("keys", None)
                    self.changed()

                def on_keys(w, e=e):
                    if w.get_text():
                        e["keys"] = w.get_text()
                    else:
                        e.pop("keys", None)
                    self.changed()
                c.connect("changed", on_action)
                keys.connect("changed", on_keys)
                box.pack_start(c, False, False, 0)
                box.pack_start(keys, False, False, 0)
                pg.row(T(BUTTON_NAMES[i]), box)
            pg.note(T("キー操作は「Ctrl+Shift+T」のように書きます。マクロは「自動操作」タブで付けた名前を書きます。"))
        if self._feature("scroll-invert"):
            pg.section(T("ホイール"))
            pg.check(T("ホイールの向きを反転（ナチュラルスクロール）"), b, "invertWheel")
            pg.check(T("横ホイールの向きを反転"), b, "invertHWheel",
                     T("libinput のマウスでは、横の向きは縦の反転と同じ設定に従います（Linux の仕様）。"
                       "反転の切り替えは古い方式のスクロールにだけ効きます。"))
        if self._feature("autoscroll"):
            pg.spin(T("自動スクロールの速さ"), b, "autoscrollSpeed", 10, 500, 10, unit="%")
        if self._feature("gestures"):
            g = p["gestures"]
            pg.section(T("マウスジェスチャー"))
            pg.note(T("ボタンに「ジェスチャー」を割り当て、押したまま動かした形で操作します。動かさずに離すと普通のクリックです。"))
            commands = [(c, gesture.action_name(c)) for c in gesture.COMMANDS]
            for pat in config.STANDARD_GESTURE_PATTERNS:
                cb = Gtk.ComboBoxText.new_with_entry()
                for c, name in commands:
                    cb.append(c, name)
                for k in ("Alt+Left", "Alt+Right", "Ctrl+W", "Ctrl+T", "Ctrl+Shift+T", "Ctrl+Home", "Ctrl+End",
                          "F5", "Ctrl+Tab", "Ctrl+Shift+Tab"):
                    cb.append(k, k)
                cur = gesture.action_for(g["bindings"], pat)
                if not cb.set_active_id(cur):
                    cb.get_child().set_text(cur)

                def on_change(w, pat=pat):
                    v = w.get_active_id() or w.get_child().get_text().strip()
                    g["bindings"] = [x for x in g["bindings"] if x["pattern"] != pat]
                    if v:
                        g["bindings"].append({"pattern": pat, "action": v})
                    self.changed()
                cb.connect("changed", on_change)
                pg.row(gesture.arrows(pat), cb)
            pg.check(T("ジェスチャーの軌跡を表示する"), g, "showTrail")
            pg.spin(T("1画の長さ"), g, "minStroke", 8, 400, 2, unit="px")
            pg.buttons((T("初期の割り当てに戻す"), lambda: self._reset_gestures(g)))

    def _reset_gestures(self, g):
        g["bindings"] = copy.deepcopy(config.DEFAULT_GESTURES)
        self.changed()
        self._rebuild_later()

    # ---- pointer: window
    def _pg_window(self, pg, key, p):
        t = p["target"]
        pg.section(T("操作するウィンドウ"))
        pg.combo(T("方式"), t, "mode", [("standard", T("標準（ポインタの下のウィンドウ）")),
                                       ("fixed", T("決まったウィンドウの中だけ"))],
                 T("決まったウィンドウ: 下の条件に合うウィンドウの中にポインタを閉じ込めます。"),
                 on_change=lambda: self._rebuild_later())
        if t["mode"] == "fixed":
            pg.entry(T("アプリ（プロセス名）"), t, "process", T("例: firefox、libreoffice。空欄はどのアプリでも合います。"),
                     placeholder="firefox")
            pg.entry(T("タイトルに含む文字"), t, "titleContains", placeholder=T("（空欄はすべて）"))
            pg.check(T("ポインタをウィンドウの中に閉じ込める"), t, "confine")
            pg.buttons((T("前面のウィンドウから取り込む"), lambda: self._take_window(t)))
        pg.note(T("Linux では、タブ単位の指定と、アプリがカーソルを隠したときの表示の設定はありません。"
                  "各ポインタが本物のポインタなので、カーソルを隠すアプリではそのウィンドウの上だけで隠れます。"))

    def _take_window(self, t):
        e = self.engine
        if not e or not e.x:
            return
        message(self, T("5 秒以内に対象のウィンドウを前面にしてください。"))
        def grab():
            w = e.x.active_window()
            if w:
                t["process"] = e.process_name(w)
                t["titleContains"] = ""
                self.changed()
                self._rebuild_later()
            self.present()
            return False
        GLib.timeout_add(5000, grab)

    # ---- pointer: display
    def _pg_display(self, pg, key, p):
        d = p["display"]
        mons = self.engine.monitors if self.engine else []
        absolute = p["kind"] in ("absolute", "touchscreen", "pen")
        if absolute:
            pg.section(T("対応させるモニター"))
            pg.combo(T("モニター"), d, "absoluteMonitor", [("", T("画面全体"))] + [(m.name, self._mon_label(m)) for m in mons],
                     T("ペン・タッチ・絶対座標のデバイスの範囲を1台のモニターに合わせます。"))
        else:
            pg.section(T("使えるモニター"))
            pg.note(T("チェックしたモニターの中だけを動きます。何もチェックしないとすべてのモニターを使います。"))
            for m in mons:
                cb = Gtk.CheckButton(label=self._mon_label(m))
                cb.set_active(m.name in d["monitors"])

                def toggled(w, name=m.name):
                    if w.get_active() and name not in d["monitors"]:
                        d["monitors"].append(name)
                    elif not w.get_active() and name in d["monitors"]:
                        d["monitors"].remove(name)
                    self.changed()
                cb.connect("toggled", toggled)
                pg.put(cb)
            if self._feature("screen-edges"):
                pg.section(T("画面の端"))
                pg.combo(T("端での動き"), d, "edgeMode",
                         [("normal", T("止まる（普通）")), ("wrap", T("反対側へ回り込む")),
                          ("sticky", T("モニターの境目で引っかかる"))])
                pg.spin(T("境目を越えるのに必要な押し込み"), d, "stickyDistance", 5, 400, 5, unit="px")
            if self.engine and self.engine.x and not self.engine.x.has_barriers:
                pg.note(T("この X サーバーはポインタの壁（XFixes 5）に対応していないため、モニターの制限と引っかかりは使えません。"),
                        warning=True)

    @staticmethod
    def _mon_label(m):
        return "%s（%d×%d、%d, %d）%s" % (m.name, m.width, m.height, m.x, m.y, T(" メイン") if m.primary else "")

    # ---- pointer: appearance
    def _pg_appearance(self, pg, key, p):
        a = p["appearance"]
        pg.section(T("ポインタの見た目"))
        pg.note(T("Linux ではシステムのカーソルはそのまま表示され、その横に各ポインタの色の印を重ねて表示します"
                  "（ポインタが2つ以上あるとき）。"))
        pg.combo(T("印の形"), a, "shape", [("windows", T("カーソルの横に色の丸")), ("arrow", T("矢印")),
                                         ("circle", T("円")), ("crosshair", T("十字")), ("dot", T("点"))])
        pg.color(T("色"), a, "fill")
        pg.color(T("縁の色"), a, "outline")
        pg.spin(T("大きさ"), a, "size", 0.5, 4, 0.1, 1, unit="×")
        pg.spin(T("不透明度"), a, "opacity", 0.1, 1, 0.05, 2)
        pg.check(T("名前を常に表示する"), a, "showLabel")
        if p["kind"] == "pen" and self._feature("pen-pressure"):
            pen = p["pen"]
            pg.section(T("ペン"))
            pg.check(T("筆圧で大きさを変える"), pen, "pressureSize")
            pg.spin(T("最も軽いときの大きさ"), pen, "pressureMin", 0.1, 4, 0.1, 1, unit="×")
            pg.spin(T("最も強いときの大きさ"), pen, "pressureMax", 0.1, 4, 0.1, 1, unit="×")
            pg.check(T("消しゴム側は消しゴムの形で表示する"), pen, "eraserLook")
            pg.color(T("消しゴムの色"), pen, "eraserColor")
        if not self.app.overlay or not self.app.overlay.available():
            pg.note(T("ウィンドウの合成（コンポジット）が無効のため、印は小さな色の丸だけになります。"), warning=True)

    # ---- pointer: highlight
    def _pg_highlight(self, pg, key, p):
        h = p["highlight"]
        pg.section(T("ハイライト"))
        pg.combo(T("形"), h, "style", [("ring", T("輪")), ("halo", T("光の輪"))])
        pg.color(T("色"), h, "color")
        pg.spin(T("半径"), h, "radius", 8, 200, 1, unit="px")
        pg.spin(T("線の太さ"), h, "thickness", 1, 20, 1, unit="px")
        pg.check(T("常にハイライトする"), h, "always")
        pg.check(T("クリックしたときに波紋を表示する"), h, "onClick")
        pg.check(T("しばらく止まったあと動かしたときに光らせる"), h, "onMoveAfterIdle")
        pg.spin(T("止まっているとみなす時間"), h, "idleMs", 200, 60000, 100, unit="ms")
        pg.spin(T("アニメーションの長さ"), h, "durationMs", 100, 5000, 50, unit="ms")

    # ---- pointer: assist
    def _pg_assist(self, pg, key, p):
        s = p["assist"]
        pg.section(T("共同作業"))
        if self._feature("view-only"):
            pg.check(T("見るだけ（クリック・スクロールしない）"), s, "viewOnly",
                     T("指し示すためだけのポインタです。このマウスの動きは MultiMouse が伝えます。"))
        if self._feature("priority"):
            pg.check(T("優先ポインタ（先生用）"), s, "priority",
                     T("このポインタを使っている間は、ほかのポインタのクリックを止めます。"))
        if self._feature("auto-hide"):
            pg.section(T("自動で隠す"))
            pg.spin(T("動かさない時間"), s, "autoHideMs", 0, 600000, 500, desc=T("0 は隠しません。"), unit="ms")
        if self._feature("dwell-click"):
            pg.section(T("滞留クリック"))
            pg.check(T("止めるとクリックする"), s, "dwellClick")
            pg.spin(T("クリックまでの時間"), s, "dwellMs", 200, 10000, 100, unit="ms")
            pg.spin(T("止まっているとみなす範囲"), s, "dwellRadius", 1, 100, 1, unit="px")
        if self._feature("click-sounds"):
            pg.section(T("クリック音"))
            pg.combo(T("音"), s, "sound", [("off", T("なし")), ("click", T("クリック")), ("tick", T("チック")),
                                          ("pop", T("ポン")), ("bell", T("ベル")), ("file", T("ファイル…"))])
            fb = Gtk.Button(label=os.path.basename(s["soundFile"]) or T("ファイルを選ぶ…"))

            def pick(w):
                path = choose_file(self, T("音のファイル"), patterns=[(T("音声ファイル"), ["*.wav", "*.ogg", "*.oga"])])
                if path:
                    s["soundFile"] = path
                    s["sound"] = "file"
                    w.set_label(os.path.basename(path))
                    self.changed()
            fb.connect("clicked", pick)
            pg.row(T("音のファイル"), fb)
            pg.spin(T("音量"), s, "soundVolume", 0, 100, 5, unit="%")
            pg.buttons((T("試しに鳴らす"), lambda: sound.play(p)))
            if not sound.player():
                pg.note(T("paplay・pw-play・aplay のどれも見つからないため、音は鳴りません。"), warning=True)
        if self._feature("keyboard-pairing"):
            pg.section(T("キーボードのペアリング（実験的）"))
            kbs = [("", T("なし"))] + [(d.key, d.name) for d in (self.engine.keyboard_devices if self.engine else [])]
            pg.combo(T("ペアにするキーボード"), s, "pairedKeyboard", kbs,
                     T("そのキーボードの入力は、このポインタの下のウィンドウへ送られます。"
                       "「全体設定 > デバイス」でペアリングをオンにしてください。"))

    # ---- pointer: macros
    def _pg_macros(self, pg, key, p):
        if not self._feature("macros"):
            pg.note(T("「機能」で「オートクリッカーとマクロ」をオンにすると使えます。"))
            return
        mc = p["macro"]
        ac = mc["autoClick"]
        pg.section(T("オートクリッカー"))
        pg.combo(T("クリックするボタン"), ac, "button", [(str(i), T(BUTTON_NAMES[i])) for i in range(5)])
        pg.combo(T("1回のクリック"), ac, "clicks", [("1", T("シングル")), ("2", T("ダブル")), ("3", T("トリプル"))])
        pg.spin(T("間隔"), ac, "intervalMs", 10, 600000, 10, unit="ms")
        pg.spin(T("間隔のばらつき"), ac, "randomPercent", 0, 50, 1, unit="%")
        pg.spin(T("押している時間"), ac, "holdMs", 0, 5000, 5, unit="ms")
        pg.spin(T("回数"), ac, "count", 0, 1000000, 1, desc=T("0 は止めるまで続けます。"))
        pg.check(T("決まった位置をクリックする"), ac, "fixedPosition")
        pg.spin(T("X"), ac, "x", -100000, 100000, 1, unit="px")
        pg.spin(T("Y"), ac, "y", -100000, 100000, 1, unit="px")
        pg.check(T("マウスを動かしたら止める"), ac, "stopOnMove")
        pg.hotkey(T("オン/オフのホットキー"), ac, "hotkey", engine=self.engine)
        pg.buttons((T("開始 / 停止"), lambda: self._toggle_auto(key)))
        pg.section(T("マクロ"))
        pg.check(T("ボタンを押したら実行中のマクロを止める"), mc, "stopOnButton")
        pg.spin(T("精密移動の速さ"), mc, "precisionPercent", 5, 100, 5,
                desc=T("「押している間ゆっくり動かす」ボタンを押している間の速さです。"), unit="%")
        names = Gtk.ComboBoxText()
        for i, m in enumerate(mc["macros"]):
            names.append(str(i), m["name"] or T("（名前なし）"))
        box = Gtk.Box(spacing=6)
        box.pack_start(names, False, False, 0)
        for label, cb in ((T("追加"), lambda: self._macro_add(mc)), (T("削除"), lambda: self._macro_del(mc, names))):
            b = Gtk.Button(label=label)
            b.connect("clicked", lambda *_, c=cb: c())
            box.pack_start(b, False, False, 0)
        pg.row(T("マクロ"), box)
        self.macro_editor = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6)
        pg.put(self.macro_editor)
        self.macro_script_view = None
        names.connect("changed", lambda w: self._macro_edit(key, mc, int(w.get_active_id() or -1)))
        if mc["macros"]:
            names.set_active(min(getattr(self, "_macro_sel", 0), len(mc["macros"]) - 1))

    def _toggle_auto(self, key):
        e = self.engine
        p = e.pointers.get(key) if e else None
        if not p or not p.master:
            message(self, T("そのマウスが接続されていないか、まだ一度も動かしていません。"))
            return
        e.toggle_auto_click(p)

    def _macro_add(self, mc):
        if len(mc["macros"]) >= config.MAX_MACROS:
            return
        name = ask_text(self, T("マクロの追加"), T("マクロの名前"), T("マクロ %1", len(mc["macros"]) + 1))
        if name is None:
            return
        mc["macros"].append({"name": name, "script": "click left\nwait 500\n", "repeat": 1, "speed": 100,
                             "hotkey": ""})
        self._macro_sel = len(mc["macros"]) - 1
        self.changed()
        self._rebuild_later()

    def _macro_del(self, mc, names):
        i = int(names.get_active_id() or -1)
        if 0 <= i < len(mc["macros"]) and ask(self, T("「%1」を削除しますか？", mc["macros"][i]["name"])):
            del mc["macros"][i]
            self._macro_sel = 0
            self.changed()
            self._rebuild_later()

    def _macro_edit(self, key, mc, i):
        for c in self.macro_editor.get_children():
            self.macro_editor.remove(c)
        if not (0 <= i < len(mc["macros"])):
            return
        self._macro_sel = i
        m = mc["macros"][i]
        sub = Page(self.changed)
        sub.set_policy(Gtk.PolicyType.NEVER, Gtk.PolicyType.NEVER)
        name = sub.entry(T("名前"), m, "name")
        name.connect("changed", lambda *_: None)
        sub.spin(T("繰り返し"), m, "repeat", 0, 1000000, 1, desc=T("0 は止めるまで繰り返します。"), unit=T("回"))
        sub.spin(T("速さ"), m, "speed", 10, 1000, 10, desc=T("200% で待ち時間が半分になります。"), unit="%")
        sub.hotkey(T("実行 / 停止のホットキー"), m, "hotkey", engine=self.engine)
        view = Gtk.TextView()
        view.set_monospace(True)
        view.set_wrap_mode(Gtk.WrapMode.NONE)
        view.get_buffer().set_text(m["script"])
        err = Gtk.Label(xalign=0)
        err.set_line_wrap(True)

        def check_script(buf=None):
            b = view.get_buffer()
            m["script"] = b.get_text(b.get_start_iter(), b.get_end_iter(), False)
            r = macro.parse(m["script"])
            err.set_markup("<span foreground='#16a34a'>%s</span>" % T("問題ありません。") if r.ok else
                           "<span foreground='#dc2626'>%s</span>" % GLib.markup_escape_text(macro.error_text(r)))
            self.changed()
        view.get_buffer().connect("changed", check_script)
        sw = Gtk.ScrolledWindow()
        sw.set_size_request(-1, 200)
        sw.add(view)
        sub.put(sw)
        sub.put(err)
        insert = Gtk.ComboBoxText()
        insert.append("", T("手順を挿入…"))
        for label, text in STEP_TEMPLATES:
            if i18n.english():
                text = text.replace("こんにちは", "Hello")
            insert.append(text, T(label))
        insert.set_active(0)

        def do_insert(w):
            text = w.get_active_id()
            if text:
                buf = view.get_buffer()
                buf.insert_at_cursor(text + "\n")
                w.set_active(0)
        insert.connect("changed", do_insert)
        row = Gtk.Box(spacing=6)
        row.pack_start(insert, False, False, 0)
        for label, cb in ((T("実行 / 停止"), lambda: self._run_macro(key, i)),
                          (T("記録"), lambda: self._record(key, i))):
            b = Gtk.Button(label=label)
            b.connect("clicked", lambda *_, c=cb: c())
            row.pack_start(b, False, False, 0)
        sub.put(row)
        sub.note(T("書き方: click / double / down / up [left|right|middle|back|forward]、move x y、moveby dx dy、center、return、"
                   "wheel n、hwheel n、keys Ctrl+C、text 文字、wait 500（2s、100-300 も可）、repeat n … end、# はコメント。"))
        check_script()
        self.macro_script_view = view
        self.macro_editor.pack_start(sub, False, False, 0)
        self.macro_editor.show_all()

    def _run_macro(self, key, i):
        e = self.engine
        p = e.pointers.get(key) if e else None
        if not p or not p.master:
            message(self, T("そのマウスが接続されていないか、まだ一度も動かしていません。"))
            return
        e.toggle_macro(p, i)

    def _record(self, key, i):
        e = self.engine
        if not e or not e.start_recording(key):
            message(self, T("そのマウスが接続されていないか、まだ一度も動かしていません。"))
            return
        self._pending_macro_index = i
        stop = self.cfg["global"]["macroStopHotkey"]
        message(self, T("記録を始めました。"),
                T("そのマウスでクリック・移動・ホイールを操作してください。%1 かトレイのメニューで記録を終えます。", stop))
        self.iconify()

    # ---- global: basic
    def _pg_basic(self, pg):
        g = self.cfg["global"]
        pg.section(T("動作"))
        en = Gtk.CheckButton(label=T("マルチポインタを有効にする"))
        en.set_active(bool(self.engine and self.engine.enabled))
        en.connect("toggled", lambda w: self.app.set_enabled(w.get_active()))
        pg.put(en)
        auto = Gtk.CheckButton(label=T("ログイン時に起動する"))
        auto.set_active(maintenance.autostart_on())

        def set_auto(w):
            g["startWithWindows"] = w.get_active()
            maintenance.set_autostart(w.get_active(), g["startMinimized"])
            self.changed()
        auto.connect("toggled", set_auto)
        pg.put(auto)
        pg.check(T("起動時は設定画面を開かない（トレイだけ）"), g, "startMinimized",
                 on_change=lambda: maintenance.set_autostart(maintenance.autostart_on(), g["startMinimized"])
                 if maintenance.autostart_on() else None)
        pg.combo(T("表示言語"), g, "language", [("auto", T("システムに合わせる")), ("ja", "日本語"), ("en", "English")],
                 T("変更は MultiMouse の再起動後に反映されます。"))
        pg.check(T("すべてのポインタの名前を常に表示する"), g, "alwaysShowNames")
        pg.section(T("ホットキー"))
        for field, label in HOTKEY_LABELS:
            pg.hotkey(T(label), g, field, engine=self.engine)
        if self.engine and self.engine.hotkey_errors:
            pg.note(T("他のアプリが使っているため登録できなかったホットキー: %1", ", ".join(self.engine.hotkey_errors)),
                    warning=True)
        pg.section(T("Linux で使えないもの"))
        pg.note(T("ロック画面・ログイン画面でのポインタ表示、補助サービス、管理者の画面での操作、タブ単位の操作、"
                  "録画での非表示、ポインタごとのダブルクリック速度・スクロール量・軌跡、状態ごとのカーソル画像、"
                  "指ごとのタッチポインタは、X Window System の仕組みでは実現できないためありません。"
                  "Wayland のセッションでは動作しません。"))
        pg.buttons((T("詳しく（ヘルプ）"), lambda: self.app.show_help("linux")))

    # ---- global: window look
    def _pg_ui(self, pg):
        g = self.cfg["global"]
        pg.section(T("設定画面"))
        pg.combo(T("テーマ"), g, "uiTheme", [("light", T("ライト")), ("dark", T("ダーク")), ("system", T("システム"))],
                 on_change=self.app._apply_ui_theme)
        s = pg.spin(T("文字の大きさ"), g, "uiScale", 90, 150, 5, unit="%")
        s.connect("value-changed", lambda *_: self._apply_scale())
        pg.spin(T("行の間隔"), g, "uiSpacing", 100, 160, 5, desc=T("次にページを開いたときに反映されます。"), unit="%")

    # ---- global: features
    def _pg_features(self, pg):
        g = self.cfg["global"]
        pg.note(T("使わない機能をオフにすると、その設定項目も隠れます。"))
        last = None
        for key, group, ja, en, _default in config.FEATURES:
            if group != last:
                pg.section(T(FEATURE_GROUP_NAMES[group]))
                last = group
            cb = Gtk.CheckButton(label=en if i18n.english() else ja)
            unavailable = key in config.UNAVAILABLE_FEATURES
            cb.set_active(not unavailable and key not in g["disabledFeatures"])
            cb.set_sensitive(not unavailable)
            if unavailable:
                cb.set_tooltip_text(T("Linux（X11）では使えません。"))

            def toggled(w, key=key):
                if w.get_active():
                    g["disabledFeatures"] = [f for f in g["disabledFeatures"] if f != key]
                elif key not in g["disabledFeatures"]:
                    g["disabledFeatures"].append(key)
                self.changed()
            cb.connect("toggled", toggled)
            pg.put(cb)
        pg.buttons((T("ページを更新"), lambda: self._rebuild_later()))

    # ---- global: presentation / collaboration
    def _pg_collab(self, pg):
        g = self.cfg["global"]
        e = self.engine
        if self._feature("gather"):
            pg.section(T("ポインタを集める"))
            pg.hotkey(T("ホットキー"), g, "gatherHotkey", T("すべてのポインタを今のカーソルの周りに集めます。"), engine=e)
        if self._feature("annotation"):
            pg.section(T("画面への書き込み"))
            pg.hotkey(T("ホットキー"), g, "annotateHotkey",
                      T("左ボタンで描く、右ボタンで消す、中ボタンで全部消す。Esc キーかホットキーで終わります。"), engine=e)
            pg.spin(T("線の太さ"), g, "annotateWidth", 1, 40, 1, unit="px")
            pg.check(T("書き込みモードを終えても描いた線を残す"), g, "annotateKeep")
        if self._feature("spotlight"):
            pg.section(T("スポットライト"))
            pg.hotkey(T("ホットキー"), g, "spotlightHotkey", engine=e)
            pg.spin(T("明るい部分の半径"), g, "spotlightRadius", 40, 800, 10, unit="px")
            pg.spin(T("周りの暗さ"), g, "spotlightDim", 10, 95, 5, unit="%")
            pg.section(T("拡大鏡"))
            pg.hotkey(T("ホットキー"), g, "magnifierHotkey",
                      T("注意: 表示中は画面を読み取り続けるため、古い PC では動きが重くなることがあります。"), engine=e)
            pg.spin(T("倍率"), g, "magnifierZoom", 125, 800, 25, unit="%")
            pg.spin(T("大きさ"), g, "magnifierSize", 100, 800, 10, unit="px")
        if self._feature("priority"):
            pg.section(T("優先ポインタ"))
            pg.hotkey(T("ほかのポインタのクリックを止める / 戻す"), g, "lockOthersHotkey", engine=e)
            pg.spin(T("優先ポインタを使ったあと止めておく時間"), g, "priorityHoldMs", 200, 60000, 100, unit="ms")
        if self._feature("macros"):
            pg.section(T("自動操作"))
            pg.hotkey(T("すべてのオートクリック・マクロ・記録を止める"), g, "macroStopHotkey", engine=e)
        if self.app.overlay and not self.app.overlay.available():
            pg.note(T("ウィンドウの合成（コンポジット）が無効のため、書き込みとスポットライトは使えません。"), warning=True)

    # ---- global: devices
    def _pg_devices(self, pg):
        g = self.cfg["global"]
        pg.section(T("メインのマウス"))
        options = [("", T("最初に動かしたマウス"))] + [(k, p["name"]) for k, p in self.cfg["pointers"].items()
                                                     if p["kind"] in ("mouse", "absolute")]
        pg.combo(T("システムのポインタを動かすマウス"), g, "mainDevice", options,
                 T("変更は再起動後、またはデバイスを差し直したときに反映されます。"))
        if self._feature("pen-priority"):
            pg.section(T("ペン優先"))
            pg.check(T("ペンを使っている間、マウスのポインタを薄くする"), g, "penDimsMice")
            pg.spin(T("薄くしたときの不透明度"), g, "penDimOpacity", 5, 100, 5, unit="%")
            pg.check(T("ペンを使っている間、マウスのクリックを止める"), g, "penBlocksMouseClicks")
        if self._feature("touch-options"):
            pg.section(T("タッチ"))
            pg.check(T("ペンを使っている間、タッチを無視する（手のひら対策）"), g, "palmRejection")
            pg.check(T("ペン・タッチの位置に印を表示する"), g, "showDigitizerPointers")
        if self._feature("gamepad"):
            pg.section(T("ゲームパッド"))
            pg.check(T("ゲームパッドをポインタとして使う"), g, "gamepadEnabled",
                     T("左スティックで移動、右スティックでスクロール、A 左・B 右・X 中・LB 戻る・RB 進む。"))
            pg.note(T("注意: ゲームの操作中もポインタが動きます。ゲームで使うときはオフにしてください。"
                      "systemd を使わないディストリビューションでは、コントローラーを読むために input グループへの参加が必要なことがあります。"))
            pg.spin(T("速さ"), g, "gamepadSpeed", 0.1, 5, 0.1, 1, unit="×")
            pg.spin(T("スティックの遊び"), g, "gamepadDeadzone", 0, 80, 1, unit="%")
        if self._feature("keyboard-pairing"):
            pg.section(T("キーボードのペアリング（実験的）"))
            pg.check(T("キーボードをポインタと組にする"), g, "keyboardPairing",
                     T("組にしたキーボードの入力は、そのポインタの下のウィンドウへ送られます。組み合わせは各ポインタの「補助」で選びます。"))
        if self._feature("device-test"):
            pg.section(T("デバイステスト"))
            pg.buttons((T("デバイステストを開く"), self.app.show_device_test))

    # ---- global: profiles
    def _pg_profiles(self, pg):
        if not self._feature("profiles"):
            pg.note(T("「機能」で「プロファイル」をオンにすると使えます。"))
            return
        g = self.cfg["global"]
        pg.section(T("プロファイル"))
        pg.note(T("ポインタの設定と動作の設定一式に名前を付けて保存し、切り替えられます。"))
        store = Gtk.ListStore(str)
        for e in self.cfg["profiles"]:
            store.append([e["name"]])
        view = Gtk.TreeView(model=store)
        view.append_column(Gtk.TreeViewColumn(T("名前"), Gtk.CellRendererText(), text=0))
        view.set_size_request(-1, 140)
        pg.put(view)

        def sel():
            m, it = view.get_selection().get_selected()
            return m[it][0] if it else None

        def save_new():
            name = ask_text(self, T("プロファイルの保存"), T("プロファイルの名前"))
            if not name:
                return
            self.cfg["profiles"] = [e for e in self.cfg["profiles"] if e["name"] != name]
            self.cfg["profiles"].append({"name": name, "data": config.profile_snapshot(self.cfg)})
            g["activeProfile"] = name
            self.changed()
            self._rebuild_later()

        def overwrite():
            name = sel()
            if name and ask(self, T("「%1」を今の設定で上書きしますか？", name)):
                for e in self.cfg["profiles"]:
                    if e["name"] == name:
                        e["data"] = config.profile_snapshot(self.cfg)
                self.changed()

        def apply_():
            name = sel()
            if name:
                self.app.apply_profile(name)
                self._rebuild_later()

        def delete():
            name = sel()
            if name and ask(self, T("「%1」を削除しますか？", name)):
                self.cfg["profiles"] = [e for e in self.cfg["profiles"] if e["name"] != name]
                if g["activeProfile"] == name:
                    g["activeProfile"] = ""
                self.changed()
                self._rebuild_later()
        pg.buttons((T("今の設定を保存…"), save_new), (T("上書き"), overwrite), (T("切り替え"), apply_),
                   (T("削除"), delete))
        if self._feature("app-profiles"):
            pg.section(T("アプリ別の自動切り替え"))
            pg.check(T("前面のアプリに合わせてプロファイルを切り替える"), g, "appRulesEnabled")
            names = [("", T("（そのまま）"))] + [(e["name"], e["name"]) for e in self.cfg["profiles"]]
            pg.combo(T("どれにも合わないとき"), g, "ruleFallbackProfile", names)
            rules = Gtk.ListStore(str, str, str)
            for r in self.cfg["appRules"]:
                rules.append([r["process"], r["titleContains"], r["profile"]])
            rv = Gtk.TreeView(model=rules)
            for i, title in enumerate((T("アプリ（プロセス名）"), T("タイトルに含む文字"), T("プロファイル"))):
                cell = Gtk.CellRendererText()
                cell.set_property("editable", True)

                def edited(c, path, text, i=i):
                    rules[path][i] = text
                    self.cfg["appRules"][int(path)][("process", "titleContains", "profile")[i]] = text
                    self.changed()
                cell.connect("edited", edited)
                rv.append_column(Gtk.TreeViewColumn(title, cell, text=i))
            rv.set_size_request(-1, 140)
            pg.put(rv)

            def add_rule():
                prof = self.cfg["profiles"][0]["name"] if self.cfg["profiles"] else ""
                proc = ""
                if self.engine and self.engine.x:
                    w = self.engine.x.active_window()
                    proc = self.engine.process_name(w) if w else ""
                self.cfg["appRules"].append({"process": proc, "titleContains": "", "profile": prof})
                rules.append([proc, "", prof])
                self.changed()

            def del_rule():
                m, it = rv.get_selection().get_selected()
                if it:
                    i = int(m.get_path(it).to_string())
                    del self.cfg["appRules"][i]
                    m.remove(it)
                    self.changed()
            pg.buttons((T("規則を追加"), add_rule), (T("規則を削除"), del_rule))
            pg.note(T("セルをダブルクリックして編集します。プロセス名は「firefox」のように書きます（ps や「システムモニター」で確認できます）。"))

    # ---- global: maintenance
    def _pg_maintenance(self, pg):
        g = self.cfg["global"]
        pg.section(T("バージョン"))
        pg.note(T("MultiMouse for Linux %1", VERSION))
        if self._feature("updates"):
            pg.section(T("更新"))
            status = Gtk.Label(xalign=0)
            status.set_line_wrap(True)
            if g["updateLatestVersion"]:
                status.set_text(T("新しいバージョン %1 があります。", g["updateLatestVersion"]))
            pg.put(status)
            install_btn = Gtk.Button(label=T("更新する"))
            install_btn.set_sensitive(bool(self.app.update_info and g["updateLatestVersion"]))

            def checked(info, err):
                if err is not None:
                    status.set_text(T("確認できませんでした: %1", err))
                elif maintenance.newer(info["version"], VERSION):
                    status.set_text(T("新しいバージョン %1 があります。", info["version"]))
                    install_btn.set_sensitive(True)
                else:
                    status.set_text(T("最新のバージョンです。"))

            def check():
                status.set_text(T("確認しています…"))
                self.app.check_update(done=checked)

            def installed(err):
                if err is not None:
                    status.set_text(T("更新できませんでした: %1", err))
                    if isinstance(err, PermissionError):
                        message(self, T("このフォルダーには書き込めません。"),
                                T("新しい版を取得して install.sh を実行し直してください。"))
                    return False
                if ask(self, T("更新しました。MultiMouse を再起動しますか？")):
                    self.app.restart()
                return False

            def install():
                status.set_text(T("ダウンロードしています…"))
                install_btn.set_sensitive(False)
                self.app.install_update(installed)
            install_btn.connect("clicked", lambda *_: install())
            box = Gtk.Box(spacing=8)
            cb = Gtk.Button(label=T("今すぐ確認"))
            cb.connect("clicked", lambda *_: check())
            box.pack_start(cb, False, False, 0)
            box.pack_start(install_btn, False, False, 0)
            pg.put(box)
            pg.check(T("起動時と数時間ごとに確認する"), g, "updateAutoCheck")
            tok = Gtk.Entry()
            tok.set_visibility(False)
            tok.set_width_chars(30)
            tok.set_placeholder_text(T("（公開リポジトリなら不要）"))
            tok.set_text(maintenance.read_token())
            def token_changed(w):
                try:
                    maintenance.write_token(w.get_text())
                except OSError as e:
                    status.set_text(T("保存できませんでした: %1", e))
            tok.connect("changed", token_changed)
            pg.row(T("GitHub のトークン"), tok, T("非公開のリポジトリから更新するときだけ使います。"
                                               "設定ファイルとは別に、本人だけが読めるファイルに保存します。"))
        if self._feature("backup"):
            pg.section(T("設定のバックアップ"))
            pg.spin(T("自動バックアップを残す数"), g, "backupKeep", 0, 100, 1, desc=T("起動時に変更があれば保存します。0 は保存しません。"))
            pg.buttons((T("今すぐバックアップ"), self._backup_now), (T("バックアップから復元…"), self._restore_backup),
                       (T("書き出し…"), self._export), (T("読み込み…"), self._import))
            pg.check(T("（ベータ）他の OS の設定ファイルも読み込む"), g, "crossOsImport",
                     desc=T("Windows 版で書き出した設定を読み込めるようにします。ポインタごとの設定は引き継がれません。"))
        if self._feature("diagnostics"):
            pg.section(T("診断レポート"))
            pg.buttons((T("診断レポートを保存…"), self._diagnostics))
        pg.section(T("トラブルの解決"))
        pg.buttons((T("入力デバイスを元に戻して再適用"), self._reapply), (T("ヘルプ"), lambda: self.app.show_help("trouble")))
        pg.note(T("ポインタが動かなくなったときは、端末で「multimouse --restore」を実行すると元に戻ります。"))

    def _backup_now(self):
        self.app._save_now()
        path = self.app.store.backup(max(1, self.cfg["global"]["backupKeep"]), force=True)
        message(self, T("バックアップしました。") if path else T("バックアップできませんでした。"), path or None)

    def _restore_backup(self):
        files = self.app.store.backups()
        if not files:
            message(self, T("バックアップはまだありません。"))
            return
        d = Gtk.Dialog(title=T("バックアップから復元"), transient_for=self, modal=True)
        d.add_buttons(T("キャンセル"), Gtk.ResponseType.CANCEL, T("復元"), Gtk.ResponseType.OK)
        c = Gtk.ComboBoxText()
        for f in files:
            c.append(f, time.strftime("%Y-%m-%d %H:%M:%S", time.localtime(os.path.getmtime(f))))
        c.set_active(0)
        d.get_content_area().pack_start(c, False, False, 12)
        d.show_all()
        r = d.run()
        path = c.get_active_id()
        d.destroy()
        if r == Gtk.ResponseType.OK and path:
            try:
                self.app.replace_config(config.Store.read_file(path))
            except (OSError, ValueError) as e:
                message(self, T("読み込めませんでした: %1", e))

    def _export(self):
        path = choose_file(self, T("設定の書き出し"), save=True, name="multimouse-settings.json",
                           patterns=[("JSON", ["*.json"])])
        if path:
            try:
                safe = copy.deepcopy(self.cfg)
                safe["global"]["updateToken"] = ""
                config.atomic_write(path, config.dumps(safe))
            except OSError as e:
                message(self, T("保存できませんでした: %1", e))

    def _import(self):
        path = choose_file(self, T("設定の読み込み"), patterns=[("JSON", ["*.json"])])
        if path:
            try:
                raw = config.Store.read_raw(path)
                cfg = config.normalize_config(raw)
            except (OSError, ValueError) as e:
                message(self, T("読み込めませんでした: %1", e))
                return
            # A file of the Windows version: its devices have other names there, so its
            # pointer settings find no device here. Reading one is a beta feature.
            other_os = config.settings_platform(raw) == "windows"
            if other_os and not self.cfg["global"]["crossOsImport"]:
                message(self, T("これは Windows 版の設定ファイルです。"),
                        T("他の OS の設定ファイルの読み込みはベータ機能で、今はオフです。使うときは「メンテナンス」ページの"
                          "「（ベータ）他の OS の設定ファイルも読み込む」をオンにしてください。"))
                return
            detail = [T("今の設定は自動でバックアップされます。")]
            if other_os:
                detail.append(T("（ベータ）Windows 版の設定ファイルです。全体の設定は引き継がれますが、ポインタごとの設定は"
                                "機器の名前が OS ごとに違うため、この PC のマウスには当てはまりません。"))
            # Macros in a file from someone else can type into other programs: say so first
            # (as the Windows version does).
            macros, typing = config.macro_counts(cfg)
            if macros:
                detail.append(T("このファイルにはマクロが %1 個あり、そのうち %2 個はキー操作や文字の入力を送ります。"
                                "他の人から受け取ったファイルなら、読み込んだ後に「自動操作」ページで手順を確認してください。",
                                macros, typing))
            if ask(self, T("今の設定を読み込んだ設定で置き換えますか？"), "\n\n".join(detail)):
                self.app.store.backup(max(1, self.cfg["global"]["backupKeep"]), force=True)
                self.app.replace_config(cfg)

    def _diagnostics(self):
        path = choose_file(self, T("診断レポートの保存"), save=True,
                           name=time.strftime("multimouse-diagnostics-%Y%m%d-%H%M%S.zip"), patterns=[("ZIP", ["*.zip"])])
        if path:
            try:
                maintenance.diagnostics(path, self.cfg, self.engine)
                message(self, T("保存しました。"), path)
            except OSError as e:
                message(self, T("保存できませんでした: %1", e))

    def _reapply(self):
        e = self.engine
        if e:
            e.set_enabled(False)
            e.set_enabled(self.cfg["global"]["enabled"])
            message(self, T("入力デバイスを元に戻し、設定を適用し直しました。"))

