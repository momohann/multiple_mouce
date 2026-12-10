"""The tray icon and its menu (AppIndicator where the desktop has it, else a status icon)."""

import os

import gi

gi.require_version("Gtk", "3.0")
from gi.repository import Gtk  # noqa: E402

from . import appicon, config  # noqa: E402
from .i18n import T  # noqa: E402

try:
    gi.require_version("AyatanaAppIndicator3", "0.1")
    from gi.repository import AyatanaAppIndicator3 as AppIndicator  # noqa: E402
except (ValueError, ImportError):
    try:
        gi.require_version("AppIndicator3", "0.1")
        from gi.repository import AppIndicator3 as AppIndicator  # noqa: E402
    except (ValueError, ImportError):
        AppIndicator = None

# The Windows version's icon (gray while off); the theme's mouse icon if the files are missing.
# AppIndicator takes icon names and the folder to find them in; the older tray takes files.
HAVE_ICONS = bool(appicon.path(appicon.TRAY_SIZE)) and bool(appicon.path(appicon.TRAY_SIZE, on=False))
ICON_ON = appicon.path(appicon.TRAY_SIZE) if HAVE_ICONS else "input-mouse"
ICON_OFF = appicon.path(appicon.TRAY_SIZE, on=False) if HAVE_ICONS else "input-mouse-symbolic"


def _indicator_icon(icon):
    """The name AppIndicator looks up in appicon.DIR (the file name without .png), or a theme name."""
    return os.path.splitext(os.path.basename(icon))[0] if icon.startswith("/") else icon


def _set_status_icon(status, icon):
    if icon.startswith("/"):
        status.set_from_file(icon)
    else:
        status.set_from_icon_name(icon)


class Tray:
    def __init__(self, app):
        self.app = app
        self.menu = Gtk.Menu()
        self.indicator = None
        self.status = None
        if AppIndicator is not None:
            category = AppIndicator.IndicatorCategory.APPLICATION_STATUS
            if HAVE_ICONS:
                self.indicator = AppIndicator.Indicator.new_with_path("multimouse", _indicator_icon(ICON_ON), category,
                                                                      appicon.DIR)
            else:
                self.indicator = AppIndicator.Indicator.new("multimouse", ICON_ON, category)
            self.indicator.set_status(AppIndicator.IndicatorStatus.ACTIVE)
            self.indicator.set_title("MultiMouse")
        else:
            self.status = Gtk.StatusIcon()
            _set_status_icon(self.status, ICON_ON)
            self.status.set_title("MultiMouse")
            self.status.connect("activate", lambda *_: app.show_settings())
            self.status.connect("popup-menu", self._status_popup)
        self.rebuild()

    def _status_popup(self, icon, button, time):
        self.menu.popup(None, None, Gtk.StatusIcon.position_menu, icon, button, time)

    def popup_at_pointer(self):
        # no triggering event (a hotkey): the old call places the menu at the pointer
        self.menu.popup(None, None, None, None, 0, Gtk.get_current_event_time())

    def _item(self, label, cb=None, check=None, sensitive=True):
        if check is None:
            item = Gtk.MenuItem(label=label)
        else:
            item = Gtk.CheckMenuItem(label=label)
            item.set_active(check)
        if cb:
            item.connect("activate", lambda *_: cb())
        item.set_sensitive(sensitive)
        self.menu.append(item)
        return item

    def rebuild(self):
        app = self.app
        e = app.engine
        g = app.cfg["global"]
        for child in self.menu.get_children():
            self.menu.remove(child)
        on = bool(e and e.enabled)
        title = "MultiMouse" + ("" if on else " — " + T("停止中"))
        if app.update_info is not None and g["updateLatestVersion"]:
            title += " — " + T("更新があります")
        self._item(title, sensitive=False)
        self.menu.append(Gtk.SeparatorMenuItem())
        self._item(T("ポインタを使う"), lambda: app.set_enabled(not (app.engine and app.engine.enabled)), check=on)
        self._item(T("設定を開く…"), app.show_settings)
        if e:
            sub = Gtk.Menu()
            for key, p, status in e.pointer_list():
                ptr = e.pointers.get(key)
                item = Gtk.MenuItem(label="%s（%s）" % (p["name"], status))
                if ptr and ptr.own and ptr.master:
                    item.connect("activate", lambda _w, k=key: app.engine.summon(k))
                    item.set_tooltip_text(T("クリックすると今のカーソルの近くへ呼び出します"))
                else:
                    item.set_sensitive(False)
                sub.append(item)
            parent = self._item(T("ポインタ"))
            parent.set_submenu(sub)
        self.menu.append(Gtk.SeparatorMenuItem())
        o = app.overlay
        self._item(T("ポインタの名前を表示"), lambda: o and o.identify(), sensitive=on)
        if config.feature_on(g, "gather"):
            self._item(T("ポインタを集める"), lambda: e and e.gather(), sensitive=on)
        if config.feature_on(g, "annotation"):
            self._item(T("画面に書き込む"), lambda: app.hotkey("annotate"), check=bool(o and o.annotating),
                       sensitive=on and bool(o and o.available()))
        if config.feature_on(g, "spotlight"):
            self._item(T("スポットライト"), lambda: app.hotkey("spotlight"), check=bool(o and o.spotlight),
                       sensitive=on and bool(o and o.available()))
            self._item(T("拡大鏡"), lambda: app.hotkey("magnifier"), check=bool(o and o.magnifier), sensitive=on)
        if config.feature_on(g, "priority"):
            self._item(T("優先ポインタ以外のクリックを止める"),
                       lambda: e and e.toggle_lock_others(),
                       check=bool(e and e.locked), sensitive=on)
        if config.feature_on(g, "macros"):
            running = bool(e and (e.recording or any(p.player for p in e.pointers.values())))
            label = T("記録を終了") if e and e.recording else T("オートクリック・マクロを止める")
            self._item(label, lambda: e and e.stop_all_automation(), sensitive=running)
        self.menu.append(Gtk.SeparatorMenuItem())
        self._item(T("ヘルプ"), app.show_help)
        self._item(T("終了"), app.quit)
        self.menu.show_all()
        if self.indicator:
            self.indicator.set_menu(self.menu)
            self.indicator.set_icon_full(_indicator_icon(ICON_ON if on else ICON_OFF), "MultiMouse")
        if self.status:
            _set_status_icon(self.status, ICON_ON if on else ICON_OFF)
            self.status.set_tooltip_text(title)
