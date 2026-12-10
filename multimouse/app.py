"""The application: tray icon, hotkey actions, profiles, settings window, lifetime."""

import argparse
import os
import shutil
import signal
import socket
import subprocess
import sys
import threading
import time

from . import VERSION, appicon, config, deps, i18n, maintenance
from .i18n import T

log = maintenance.log


def socket_path():
    # XDG_RUNTIME_DIR is private to the user; without it, use the user's own state folder
    # rather than the shared /tmp, where another user could take the name first.
    run = os.environ.get("XDG_RUNTIME_DIR")
    if not run or not os.path.isdir(run):
        run = config.state_dir()
        os.makedirs(run, mode=0o700, exist_ok=True)
    disp = "".join(c if c.isalnum() else "_" for c in os.environ.get("DISPLAY", ""))
    return os.path.join(run, "multimouse-%d-%s.sock" % (os.getuid(), disp))


def send_to_running(command):
    """Hands a command to a running MultiMouse. True when one answered."""
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(2)
    try:
        s.connect(socket_path())
        s.sendall(command.encode() + b"\n")
        return True
    except OSError:
        return False
    finally:
        s.close()


def notify(title, text):
    log.info("%s: %s", title, text)
    if shutil.which("notify-send"):
        try:
            subprocess.Popen(["notify-send", "-a", "MultiMouse", "-i", appicon.path(64) or "input-mouse", title, text],
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        except OSError:
            pass


def parse_args(argv):
    ap = argparse.ArgumentParser(prog="multimouse", description="MultiMouse for Linux (X11)")
    ap.add_argument("--minimized", action="store_true", help="start in the tray only")
    ap.add_argument("--settings", action="store_true", help="open the settings window")
    ap.add_argument("--show-help", action="store_true", help="open the help window")
    ap.add_argument("--safe", action="store_true", help="start with the pointers turned off")
    ap.add_argument("--restore", action="store_true",
                    help="undo what MultiMouse changed on the input devices and exit")
    ap.add_argument("--quit", action="store_true", help="end the running MultiMouse")
    ap.add_argument("--version", action="version", version="MultiMouse " + VERSION)
    return ap.parse_args(argv)


def wait_until_ended(timeout=5.0):
    """Waits for a running MultiMouse to close its socket. True when it did."""
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        try:
            s.connect(socket_path())
        except OSError:
            return True
        finally:
            s.close()
        time.sleep(0.1)
    return False


def check_session():
    """An error text when this desktop session cannot run MultiMouse ("" when it can)."""
    if not os.environ.get("DISPLAY"):
        return T("X11 の画面に接続できません（DISPLAY が設定されていません）。")
    if os.environ.get("XDG_SESSION_TYPE", "").lower() == "wayland" or os.environ.get("WAYLAND_DISPLAY"):
        return T("Wayland のセッションでは動作しません。X11（Xorg）のセッションでログインし直してください。\n"
                 "Ubuntu 24.04: ログイン画面の歯車から「Ubuntu on Xorg」を選ぶ。\n"
                 "Ubuntu 25.10 以降: 標準のデスクトップ（GNOME）は X11 で動かないため、Xfce などを入れて"
                 "（sudo apt install xubuntu-desktop）ログイン画面で選ぶ。\n詳しくはヘルプの「動作環境」を参照。")
    parts = deps.missing()
    if parts:
        return T("次のものが見つからないため、開始できません: %1\n入れ方は「install.sh --check」で確認できます。",
                 ", ".join(parts))
    return ""


def main(argv=None):
    args = parse_args(sys.argv[1:] if argv is None else argv)
    config_store = config.Store()
    cfg = config_store.load()
    i18n.set_language(cfg["global"]["language"])
    if args.quit:
        return 0 if send_to_running("quit") and wait_until_ended() else 1
    if args.restore:
        from . import x11
        from .restore import Record
        if send_to_running("quit"):
            wait_until_ended()  # a running copy undoes its own changes as it ends
        try:
            d = x11.Display()
        except Exception as e:  # no X display
            print(e, file=sys.stderr)
            return 1
        r = Record()
        r.load()
        r.apply(d)
        print(T("入力デバイスを元の状態に戻しました。"))
        return 0
    problem = check_session()
    if problem:
        _error_dialog(problem)
        return 1
    if send_to_running("help" if args.show_help else "minimized" if args.minimized else "show"):
        return 0
    maintenance.setup_logging()
    log.info("MultiMouse %s starting", VERSION)
    app = App(config_store, cfg, args)
    return app.run()


def _error_dialog(text):
    print(text, file=sys.stderr)
    try:
        import gi
        gi.require_version("Gtk", "3.0")
        from gi.repository import Gtk
        if Gtk.init_check()[0]:
            d = Gtk.MessageDialog(message_type=Gtk.MessageType.ERROR, buttons=Gtk.ButtonsType.CLOSE,
                                  text="MultiMouse")
            d.format_secondary_text(text)
            d.run()
            d.destroy()
    except Exception:
        pass


class App:
    def __init__(self, store, cfg, args):
        import gi
        gi.require_version("Gtk", "3.0")
        from gi.repository import GLib, Gtk
        self.Gtk, self.GLib = Gtk, GLib
        self.store = store
        self.cfg = cfg
        self.args = args
        self.engine = None
        self.overlay = None
        self.tray = None
        self.settings_win = None
        self.help_win = None
        self.devtest_win = None
        self.save_due = None
        self.safe_mode = args.safe
        self.server = None
        self.update_info = None
        self.quitting = False

    # ------------------------------------------------------------------ start
    def run(self):
        Gtk, GLib = self.Gtk, self.GLib
        from gi.repository import Gdk
        from . import engine as engine_mod
        from . import overlay as overlay_mod
        from .tray import Tray
        # MultiMouse adds and removes master pointers. GTK keeps addressing a removed one for a
        # moment (setting the cursor of its windows for it), and an X error stops a GTK program
        # by default. A trap that is never popped turns such errors into nothing.
        Gdk.error_trap_push()
        self._apply_ui_theme()
        try:
            self.engine = engine_mod.Engine(self.cfg, host=self)
            self.engine.open()
        except Exception as e:
            log.exception("start failed")
            _error_dialog(T("MultiMouse を開始できませんでした: %1", e))
            return 1
        shift = {self.engine.x.keycode("Shift_L"), self.engine.x.keycode("Shift_R")}
        if shift & self.engine.x.keys_down():
            self.safe_mode = True
        if self.store.load_error:
            notify("MultiMouse", T("設定ファイルを読み込めなかったため、初期設定で開始しました。"))
        self.overlay = overlay_mod.Overlay(self.engine)
        if self.safe_mode:
            self.engine.set_enabled(False)
            self.engine.grab_hotkeys()
        else:
            self.engine.start()
        self.tray = Tray(self)
        GLib.io_add_watch(self.engine.fileno(), GLib.PRIORITY_HIGH, GLib.IO_IN | GLib.IO_HUP | GLib.IO_ERR,
                          self._on_x)
        self.tick_fast = True
        self.tick_id = GLib.timeout_add(self.TICK_MS, self._tick)
        for sig in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
            GLib.unix_signal_add(GLib.PRIORITY_DEFAULT, sig, self._on_signal)
        self._listen()
        if self.args.show_help:
            self.show_help()
        if not (self.args.minimized or self.args.show_help) or self.safe_mode:
            self.show_settings()
        if self.safe_mode:
            notify("MultiMouse", T("セーフモードで起動しました。ポインタは停止しています。"))
        GLib.timeout_add_seconds(3, self._startup_tasks)
        Gtk.main()
        self._shutdown()
        return 0

    def _apply_ui_theme(self):
        Gtk = self.Gtk
        s = Gtk.Settings.get_default()
        if s:
            theme = self.cfg["global"]["uiTheme"]
            if theme in ("light", "dark"):
                s.set_property("gtk-application-prefer-dark-theme", theme == "dark")

    def _startup_tasks(self):
        g = self.cfg["global"]
        if config.feature_on(g, "backup") and g["backupKeep"] > 0:
            try:
                self.store.backup(g["backupKeep"])
            except OSError:
                pass
        self._auto_update()
        # Like the Windows version: every half hour, check when due (every 6 hours,
        # an hour after a failed check) and announce what was held back.
        self.GLib.timeout_add_seconds(30 * 60, self._auto_update)
        if config.feature_on(g, "app-profiles"):
            w = self.engine.x.active_window() if self.engine and self.engine.x else 0
            if w:
                self.active_window(self.engine.process_name(w), self.engine.x.window_title(w))
        return False

    def _listen(self):
        path = socket_path()
        try:
            os.unlink(path)
        except OSError:
            pass
        srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        try:
            srv.bind(path)
            os.chmod(path, 0o600)
            srv.listen(4)
        except OSError:
            log.exception("single instance socket")
            srv.close()
            return
        srv.setblocking(False)
        self.server = srv
        self.GLib.io_add_watch(srv.fileno(), self.GLib.IO_IN, self._on_client)

    def _on_client(self, fd, cond):
        try:
            conn, _ = self.server.accept()
        except OSError:
            return True
        conn.settimeout(1)
        try:
            cmd = conn.recv(256).decode(errors="replace").strip()
        except OSError:
            cmd = ""
        finally:
            conn.close()
        if cmd == "show":
            self.show_settings()
        elif cmd == "help":
            self.show_help()
        elif cmd == "quit":
            self.quit()
        return True

    # ------------------------------------------------------------------ loop
    def _on_x(self, fd, cond):
        if cond & (self.GLib.IO_HUP | self.GLib.IO_ERR) or not self.engine.dispatch():
            log.error("X connection lost")
            self.quit()
            return False
        if not self.engine.idle():
            self.wake()
        return True

    TICK_MS = 15        # while something happens
    IDLE_TICK_MS = 500  # nothing to do: as the Windows version, no busy timer when idle

    def _tick(self):
        if self.engine and self.engine.x:
            try:
                self.engine.tick()
            except Exception:
                log.exception("tick")
        if self.quitting:
            return False
        idle = bool(self.engine) and self.engine.idle()
        if idle == self.tick_fast:  # change of pace
            self.tick_fast = not idle
            self.tick_id = self.GLib.timeout_add(self.TICK_MS if self.tick_fast else self.IDLE_TICK_MS, self._tick)
            return False
        return True

    def wake(self):
        """Input arrived: back to the quick pace at once."""
        if not self.tick_fast and not self.quitting:
            self.GLib.source_remove(self.tick_id)
            self.tick_fast = True
            self.tick_id = self.GLib.timeout_add(self.TICK_MS, self._tick)
        if self.overlay:
            self.overlay.wake()

    def _on_signal(self):
        self.quit()
        return False

    def quit(self):
        if self.quitting:
            return
        self.quitting = True
        self.Gtk.main_quit()

    def _shutdown(self):
        if self.save_due:
            self._save_now()
        if self.overlay:
            self.overlay.destroy()
        if self.engine:
            try:
                self.engine.stop()
            except Exception:
                log.exception("stop")
        if self.server:
            self.server.close()
            try:
                os.unlink(socket_path())
            except OSError:
                pass
        log.info("MultiMouse ended")

    # ------------------------------------------------------------------ settings
    def config_edited(self, reapply=True):
        """The settings window changed something: apply now, save shortly."""
        if reapply and self.engine:
            self.engine.set_config(self.cfg)
        self.schedule_save()
        if self.tray:
            self.tray.rebuild()

    def schedule_save(self):
        if self.save_due:
            self.GLib.source_remove(self.save_due)
        self.save_due = self.GLib.timeout_add(400, self._save_now)

    def _save_now(self):
        self.save_due = None
        try:
            self.store.save(self.cfg)
        except OSError as e:
            notify("MultiMouse", T("設定を保存できませんでした: %1", e))
        return False

    def replace_config(self, cfg):
        """Settings from a profile, a backup or an imported file."""
        self.cfg = config.normalize_config(cfg)
        i18n.set_language(self.cfg["global"]["language"])
        if self.engine:
            self.engine.set_config(self.cfg)
        self.schedule_save()
        if self.settings_win:
            self.settings_win.reload()
        if self.tray:
            self.tray.rebuild()

    def set_enabled(self, on):
        if self.safe_mode and on:
            self.safe_mode = False
        self.cfg["global"]["enabled"] = bool(on)
        self.engine.set_config(self.cfg)
        self.schedule_save()
        if self.tray:
            self.tray.rebuild()
        if self.settings_win:
            self.settings_win.refresh_status()

    def apply_profile(self, name):
        for e in self.cfg["profiles"]:
            if e["name"] == name:
                cfg = config.apply_profile(self.cfg, e["data"])
                cfg["global"]["activeProfile"] = name
                self.replace_config(cfg)
                return True
        return False

    def show_settings(self, page=None):
        from .ui_settings import SettingsWindow
        if self.settings_win is None:
            self.settings_win = SettingsWindow(self)
        self.settings_win.present_page(page)

    def settings_closed(self):
        self.settings_win = None

    def show_help(self, topic=None):
        from .ui_help import HelpWindow
        if self.help_win is None:
            self.help_win = HelpWindow(self)
        self.help_win.show_topic(topic)

    def show_device_test(self):
        from .ui_devtest import DeviceTestWindow
        if self.devtest_win is None:
            self.devtest_win = DeviceTestWindow(self)
        self.devtest_win.present()

    # ------------------------------------------------------------------ update
    AUTO_CHECK_SECONDS = 6 * 3600  # GitHub allows 60 unauthenticated API calls an hour

    def _auto_update(self):
        g = self.cfg["global"]
        if not self.safe_mode and config.feature_on(g, "updates") and g["updateAutoCheck"]:
            last = g["updateLastCheck"]
            if not (0 <= time.time() - last < self.AUTO_CHECK_SECONDS):
                self.check_update(quiet=True)
            else:
                self._announce_update()
        return True

    def _announce_update(self):
        """Once per version and run, none for a version the user chose to skip, and not
        while a program fills the screen (a game, a presentation): then later."""
        g = self.cfg["global"]
        latest = g["updateLatestVersion"]
        if not latest or not maintenance.newer(latest, VERSION) or latest == g["updateSkipVersion"]:
            return
        if latest == getattr(self, "announced", "") or not config.feature_on(g, "updates"):
            return
        if self.engine and self.engine.x and self.engine.x.active_window_fullscreen():
            return
        self.announced = latest
        notify("MultiMouse", T("新しいバージョン %1 があります。設定の「メンテナンス」から更新できます。", latest))

    def check_update(self, quiet=False, done=None):
        g = self.cfg["global"]

        def work():
            try:
                info = maintenance.check(self.cfg)
                err = None
            except Exception as e:  # network, format
                info, err = None, e
            self.GLib.idle_add(self._update_checked, info, err, quiet, done)

        threading.Thread(target=work, daemon=True).start()
        g["updateLastCheck"] = maintenance.now_unix()

    def _update_checked(self, info, err, quiet, done):
        g = self.cfg["global"]
        if err is not None:
            log.warning("update check failed: %s", err)
            if quiet:
                # Offline at the start, for instance: try again in about an hour, quietly.
                g["updateLastCheck"] = maintenance.now_unix() - self.AUTO_CHECK_SECONDS + 3600
                self.schedule_save()
            if done:
                done(None, err)
            return False
        self.update_info = info
        latest = info["version"]
        g["updateLatestVersion"] = latest if maintenance.newer(latest, VERSION) else ""
        self.schedule_save()
        if quiet:
            self._announce_update()
        if self.tray:
            self.tray.rebuild()
        if done:
            done(info, None)
        return False

    def install_update(self, done):
        info = self.update_info

        def work():
            try:
                maintenance.install(self.cfg, info)
                err = None
            except Exception as e:
                err = e
            self.GLib.idle_add(done, err)

        threading.Thread(target=work, daemon=True).start()

    def restart(self):
        """Starts this program again (after an update)."""
        self._save_now()
        if self.engine:
            self.engine.stop()
            self.engine = None
        if self.server:
            self.server.close()
            self.server = None
            try:
                os.unlink(socket_path())
            except OSError:
                pass
        cmd = maintenance.launcher_command()
        os.execv(cmd[0], cmd + ["--settings"])

    # ------------------------------------------------------------------ engine events
    def pointers_changed(self):
        if self.tray:
            self.tray.rebuild()
        if self.settings_win:
            self.settings_win.refresh_status()

    def config_changed(self):
        self.schedule_save()
        if self.settings_win:
            self.settings_win.refresh_pointers()

    def moved(self, p):
        if self.overlay:
            self.overlay.wake()

    def flash(self, p):
        if self.overlay:
            self.overlay.flash(p)

    def ripple(self, p, idx):
        if self.overlay:
            self.overlay.ripple(p, idx)

    def gesture(self, p, path, strokes):
        if self.overlay:
            self.overlay.gesture(p, path, strokes)

    def autoscroll(self, p, anchor):
        if self.overlay:
            self.overlay.autoscroll(p, anchor)

    def dwell(self, p, frac):
        if self.overlay:
            self.overlay.dwell_progress(p, frac)

    def warning(self, text):
        notify("MultiMouse", text)

    def lock(self, locked):
        notify("MultiMouse", T("優先ポインタ以外のクリックを止めました。") if locked
               else T("すべてのポインタでクリックできます。"))
        if self.tray:
            self.tray.rebuild()

    def automation(self, p):
        if self.tray:
            self.tray.rebuild()

    def recording(self, key, active):
        if self.tray:
            self.tray.rebuild()

    def recorded(self, key, script):
        if self.settings_win:
            self.settings_win.recorded(key, script)

    def active_window(self, process, title):
        g = self.cfg["global"]
        if not config.feature_on(g, "app-profiles") or not config.feature_on(g, "profiles") or self.safe_mode:
            return
        name = config.profile_for_window(self.cfg, process, title)
        if name and name != g["activeProfile"]:
            if self.apply_profile(name):
                log.info("profile %s for %s", name, process)

    def hotkey(self, name):
        o = self.overlay
        if name == "toggle":
            self.set_enabled(not self.engine.enabled)
            notify("MultiMouse", T("ポインタを有効にしました。") if self.engine.enabled else T("ポインタを停止しました。"))
        elif name == "highlight" and o:
            o.highlight_all()
        elif name == "identify" and o:
            o.identify()
        elif name == "menu" and self.tray:
            self.tray.popup_at_pointer()
        elif name in ("annotate", "annotate-exit") and o:
            on = not o.annotating if name == "annotate" else False
            if not o.set_annotating(on):
                notify("MultiMouse", T("画面への書き込みには、ウィンドウの合成（コンポジット）が有効なデスクトップが必要です。"))
            self.engine.extra_hotkeys = [("Esc", ("annotate-exit", None))] if o.annotating else []
            self.engine.grab_hotkeys()
        elif name == "spotlight" and o:
            if not o.toggle_spotlight():
                notify("MultiMouse", T("スポットライトには、ウィンドウの合成（コンポジット）が有効なデスクトップが必要です。"))
        elif name == "magnifier" and o:
            o.toggle_magnifier()
        if self.tray:
            self.tray.rebuild()
