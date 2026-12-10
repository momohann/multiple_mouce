#!/bin/sh
# MultiMouse for Linux: install for the current user, or remove it.
#
#   ./install.sh                      install (or update) into ~/.local/share/multimouse
#   ./install.sh --uninstall          remove it and undo its changes to the input devices
#   ./install.sh --uninstall --purge  also delete the settings, logs and cache
#   ./install.sh --check              only check that the required packages are present
#
# Nothing is installed system wide and root is never needed.

set -eu

SRC=$(cd "$(dirname "$0")" && pwd -P)
DATA_HOME=${XDG_DATA_HOME:-$HOME/.local/share}
CONFIG_HOME=${XDG_CONFIG_HOME:-$HOME/.config}
STATE_HOME=${XDG_STATE_HOME:-$HOME/.local/state}
CACHE_HOME=${XDG_CACHE_HOME:-$HOME/.cache}
DEST=$DATA_HOME/multimouse
BIN=$HOME/.local/bin/multimouse
APPS=$DATA_HOME/applications
PYTHON=${PYTHON:-python3}

say() { printf '%s\n' "$*"; }
die() { printf 'install.sh: %s\n' "$*" >&2; exit 1; }

ja() {
    case "${LC_ALL:-${LC_MESSAGES:-${LANG:-}}}" in ja*) return 0 ;; *) return 1 ;; esac
}

msg() {  # msg "Japanese" "English"
    if ja; then say "$1"; else say "$2"; fi
}

check() {
    missing=0
    if ! command -v "$PYTHON" >/dev/null 2>&1; then
        msg "Python 3 が見つかりません。" "Python 3 was not found."
        missing=1
    elif ! "$PYTHON" -c 'import sys; sys.exit(sys.version_info < (3, 8))'; then
        msg "Python 3.8 以降が必要です。" "Python 3.8 or later is needed."
        missing=1
    elif ! parts=$("$PYTHON" -c 'import sys; sys.path.insert(0, sys.argv[1]); from multimouse import deps; sys.exit(deps.main())' "$SRC" 2>/dev/null); then
        # the same check as when MultiMouse starts (multimouse/deps.py)
        msg "次のものが見つかりません:" "These were not found:"
        printf '%s\n' "${parts:-?}" | sed 's/^/  - /'
        missing=1
    fi
    if [ "$missing" -ne 0 ]; then
        msg "必要なパッケージを入れてから、もう一度実行してください:" "Install the required packages, then run this again:"
        say "  Debian / Ubuntu: sudo apt install python3-gi python3-gi-cairo gir1.2-gtk-3.0 gir1.2-ayatanaappindicator3-0.1 libxi6 libxtst6 libxfixes3 libxrandr2"
        say "  Fedora:          sudo dnf install python3-gobject python3-cairo gtk3 libayatana-appindicator-gtk3 libXi libXtst libXfixes libXrandr"
        say "  Arch:            sudo pacman -S python-gobject python-cairo gtk3 libayatana-appindicator libxi libxtst libxfixes libxrandr"
        return 1
    fi
    if ! "$PYTHON" -c 'import gi
try:
    gi.require_version("AyatanaAppIndicator3", "0.1")
except ValueError:
    gi.require_version("AppIndicator3", "0.1")' 2>/dev/null; then
        msg "（任意）AppIndicator がないため、パネルのアイコンは古い方式で表示します。" \
            "(Optional) AppIndicator is missing, so the panel icon uses the older system tray."
    fi
    if [ "${XDG_SESSION_TYPE:-}" = "wayland" ] || [ -n "${WAYLAND_DISPLAY:-}" ]; then
        msg "注意: 今は Wayland のセッションです。MultiMouse は X11（Xorg）のセッションでだけ動きます。" \
            "Note: this is a Wayland session. MultiMouse runs only in an X11 (Xorg) session."
    fi
    return 0
}

copy_program() {
    [ -f "$SRC/multimouse.py" ] && [ -d "$SRC/multimouse" ] || die "run this from the MultiMouse folder"
    mkdir -p "$DATA_HOME"
    stage=$(mktemp -d "$DATA_HOME/.multimouse-install.XXXXXX")
    trap 'rm -rf "$stage"' EXIT
    mkdir -p "$stage/multimouse" "$stage/lang" "$stage/help"
    cp "$SRC"/multimouse/*.py "$stage/multimouse/"
    cp "$SRC"/lang/*.txt "$stage/lang/"
    cp "$SRC"/help/*.md "$stage/help/"
    for f in multimouse.py install.sh README.md version.json; do
        [ -f "$SRC/$f" ] && cp "$SRC/$f" "$stage/"
    done
    chmod 755 "$stage/multimouse.py" "$stage/install.sh"
    chmod -R u+rwX,go+rX,go-w "$stage"
    if [ -d "$DEST" ]; then
        rm -rf "$DEST.old"
        mv "$DEST" "$DEST.old"
    fi
    mv "$stage" "$DEST"
    rm -rf "$DEST.old"
    trap - EXIT
}

write_launchers() {
    mkdir -p "$(dirname "$BIN")" "$APPS"
    py=$(command -v "$PYTHON")
    cat > "$BIN.tmp" <<EOF
#!/bin/sh
# Starts MultiMouse for Linux (written by install.sh).
exec "$py" "$DEST/multimouse.py" "\$@"
EOF
    chmod 755 "$BIN.tmp"
    mv "$BIN.tmp" "$BIN"
    cat > "$APPS/multimouse.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=MultiMouse
Comment=One pointer per mouse
Comment[ja]=マウスごとに専用のポインタ
Exec="$BIN" --settings
Icon=input-mouse
Terminal=false
Categories=Utility;Accessibility;
Keywords=mouse;pointer;multi;MPX;
EOF
    cat > "$APPS/multimouse-help.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=MultiMouse Help
Name[ja]=MultiMouse ヘルプ
Exec="$BIN" --show-help
Icon=help-browser
Terminal=false
Categories=Utility;Accessibility;
EOF
    if command -v update-desktop-database >/dev/null 2>&1; then
        update-desktop-database "$APPS" >/dev/null 2>&1 || true
    fi
    # "Start at login" set up from an earlier copy now starts the installed one.
    auto=$CONFIG_HOME/autostart/multimouse.desktop
    if [ -f "$auto" ]; then
        flag=""
        if grep -q -- "--minimized" "$auto"; then flag=" --minimized"; fi
        { grep -v '^Exec=' "$auto"; printf 'Exec="%s"%s\n' "$BIN" "$flag"; } > "$auto.tmp"
        mv "$auto.tmp" "$auto"
    fi
}

install_all() {
    check || exit 1
    running=0
    if [ -x "$BIN" ] && "$BIN" --quit >/dev/null 2>&1; then
        running=1
    fi
    copy_program
    write_launchers
    msg "MultiMouse をインストールしました: $DEST" "MultiMouse is installed in $DEST"
    msg "アプリの一覧の「MultiMouse」か、端末の「multimouse」で起動します。" \
        "Start it from the application list (MultiMouse) or with the command: multimouse"
    case ":$PATH:" in
        *":$HOME/.local/bin:"*) ;;
        *) msg "（~/.local/bin が PATH にないため、端末では $BIN で起動してください）" \
               "(~/.local/bin is not in PATH; in a terminal, start it as $BIN)" ;;
    esac
    if [ "$running" -eq 1 ]; then
        msg "起動中の MultiMouse を終了しました。もう一度起動してください。" \
            "The running MultiMouse was closed. Start it again."
    fi
}

uninstall_all() {
    purge=$1
    if [ -f "$DEST/multimouse.py" ]; then
        prog="$DEST/multimouse.py"
    else
        prog="$SRC/multimouse.py"
    fi
    if [ -f "$prog" ] && command -v "$PYTHON" >/dev/null 2>&1; then
        # --restore also ends a running copy, then undoes every change to the input devices
        if [ -n "${DISPLAY:-}" ]; then
            "$PYTHON" "$prog" --restore >/dev/null 2>&1 || true
        else
            "$PYTHON" "$prog" --quit >/dev/null 2>&1 || true
        fi
    fi
    rm -f "$CONFIG_HOME/autostart/multimouse.desktop" "$APPS/multimouse.desktop" "$APPS/multimouse-help.desktop"
    if [ -f "$BIN" ] && grep -q "multimouse.py" "$BIN" 2>/dev/null; then
        rm -f "$BIN"
    fi
    if [ -d "$DEST" ] && [ -f "$DEST/multimouse.py" ]; then
        rm -rf "$DEST"
    fi
    if [ "$purge" -eq 1 ]; then
        rm -rf "$CONFIG_HOME/multimouse" "$STATE_HOME/multimouse" "$CACHE_HOME/multimouse"
        msg "設定・ログ・キャッシュも削除しました。" "The settings, logs and cache were deleted too."
    else
        msg "設定は $CONFIG_HOME/multimouse に残しています（消すときは --purge）。" \
            "The settings are kept in $CONFIG_HOME/multimouse (use --purge to delete them)."
    fi
    if command -v update-desktop-database >/dev/null 2>&1; then
        update-desktop-database "$APPS" >/dev/null 2>&1 || true
    fi
    msg "MultiMouse をアンインストールしました。" "MultiMouse is uninstalled."
}

mode=install
purge=0
for arg in "$@"; do
    case $arg in
        --uninstall) mode=uninstall ;;
        --purge) purge=1 ;;
        --check) mode=check ;;
        -h|--help) sed -n '2,9p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) die "unknown option: $arg" ;;
    esac
done

case $mode in
    install) install_all ;;
    uninstall) uninstall_all "$purge" ;;
    check) check && msg "必要なものはそろっています。" "Everything needed is present." ;;
esac
