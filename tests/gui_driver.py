"""Drives the whole application once (run by test_x11.py in its own process).

Opens every page of the settings for every movement mode, the help, the device test and every
hotkey action, then quits. Prints "texts-in-japanese:" lines for Japanese text left in the English
window, and "result <rc> <errors>" at the end.

    python3 tests/gui_driver.py ja|en
"""

import os
import re
import sys
import traceback

sys.path.insert(0, os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")))

errors = []


def hook(t, v, tb):
    text = "".join(traceback.format_exception(t, v, tb))
    errors.append(text)
    print(text, file=sys.stderr, flush=True)  # also when the driver ends before its summary


sys.excepthook = hook

import gi  # noqa: E402

gi.require_version("Gtk", "3.0")
from gi.repository import GLib, Gtk  # noqa: E402

from multimouse import app as appmod, config, i18n  # noqa: E402

JAPANESE = re.compile(r"[぀-ヿ㐀-鿿]")
ALLOWED = {"日本語"}  # the language menu names itself in each language
lang = sys.argv[1] if len(sys.argv) > 1 else "ja"
store = config.Store()
cfg = store.load()
cfg["global"]["language"] = lang
cfg["global"]["updateAutoCheck"] = False  # no network in tests
i18n.set_language(lang)
a = appmod.App(store, cfg, appmod.parse_args(["--settings"]))
left_in_japanese = set()


def pump():
    while Gtk.events_pending():
        Gtk.main_iteration()


def texts(widget):
    out = []
    if isinstance(widget, Gtk.Label):
        out.append(widget.get_text())
    if isinstance(widget, Gtk.ComboBox) and widget.get_model() is not None:
        for row in widget.get_model():
            out.extend(str(c) for c in row if isinstance(c, str))
    if isinstance(widget, Gtk.Entry):
        out.append(widget.get_placeholder_text() or "")
    if isinstance(widget, Gtk.Notebook):
        for i in range(widget.get_n_pages()):
            out.append(widget.get_tab_label_text(widget.get_nth_page(i)) or "")
    if isinstance(widget, Gtk.TreeView):
        out.extend(c.get_title() for c in widget.get_columns())
    if isinstance(widget, Gtk.Container):
        for child in widget.get_children():
            out.extend(texts(child))
    return out


def check_language(widget, own_names):
    if lang != "en":
        return
    for t in texts(widget):
        if JAPANESE.search(t) and t not in ALLOWED and not any(n and n in t for n in own_names):
            left_in_japanese.add(t)


def drive():
    try:
        w = a.settings_win
        e = a.engine
        p = list(e.pointers.values())[0]
        e.main_key = "other"  # the X server's only mouse gets a pointer of its own
        e._on_motion(p, 3, 3)
        own_names = [x["name"] for x in a.cfg["pointers"].values()] + [x["product"] for x in a.cfg["pointers"].values()]
        w.selected = "__global__"
        w._show_selected()
        nb = w.right.get_children()[0]
        for i in range(nb.get_n_pages()):
            nb.set_current_page(i)
            pump()
            check_language(nb.get_nth_page(i), own_names)
        w.selected = p.key
        for mode in ("windows", "custom", "curve"):
            p.cfg["movement"]["mode"] = mode
            p.cfg["macro"]["macros"] = [{"name": "m1", "script": "click\nbad step", "repeat": 1, "speed": 100,
                                         "hotkey": ""}]
            w._show_selected()
            nb = w.right.get_children()[0]
            for i in range(nb.get_n_pages()):
                nb.set_current_page(i)
                pump()
                check_language(nb.get_nth_page(i), own_names)
        check_language(w, own_names)
        w.pointer_tab = 2
        w._show_selected()
        pump()
        if w.right.get_children()[0].get_current_page() != 2:
            errors.append("the remembered tab was not restored")
        a.show_help(w._help_topic())
        a.help_win.search.set_text("macro" if lang == "en" else "マクロ")
        pump()
        a.show_device_test()
        for name in ("highlight", "identify", "spotlight", "magnifier", "annotate", "annotate-exit", "menu",
                     "toggle", "toggle"):
            a.hotkey(name)
            pump()
        a.tray.rebuild()
        print("pointers", [(k, s) for k, _, s in e.pointer_list()])
    except Exception:
        errors.append(traceback.format_exc())
    GLib.timeout_add(300, lambda: (a.quit(), False)[1])
    return False


GLib.timeout_add(1500, drive)
rc = a.run()
for t in sorted(left_in_japanese):
    print("texts-in-japanese:", repr(t))
for err in errors:
    print(err, file=sys.stderr)
print("result", rc, len(errors))
