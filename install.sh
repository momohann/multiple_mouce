#!/bin/sh
# MultiMouse for Linux: install for the current user, or remove it.
#
#   ./install.sh                      install (or update) into ~/.local/share/multimouse
#   ./install.sh --yes                the same, installing missing packages without asking first
#   ./install.sh --no-deps            the same, never installing packages (only listing them)
#   ./install.sh --uninstall          remove it and undo its changes to the input devices
#   ./install.sh --uninstall --purge  also delete the settings, logs and cache
#   ./install.sh --check              only check that the required packages are present
#
# MultiMouse itself goes into your home folder. Only missing system packages
# (GTK for Python and a few X libraries) are installed with the system's package
# manager, after asking, which needs the administrator password (sudo or pkexec).

set -eu

SRC=$(cd "$(dirname "$0")" && pwd -P)
DATA_HOME=${XDG_DATA_HOME:-$HOME/.local/share}
CONFIG_HOME=${XDG_CONFIG_HOME:-$HOME/.config}
STATE_HOME=${XDG_STATE_HOME:-$HOME/.local/state}
CACHE_HOME=${XDG_CACHE_HOME:-$HOME/.cache}
DEST=$DATA_HOME/multimouse
BIN=$HOME/.local/bin/multimouse
APPS=$DATA_HOME/applications
# The system's Python by default: the packages installed below are for it (not for pyenv, conda ...).
if [ -z "${PYTHON:-}" ]; then
    if [ -x /usr/bin/python3 ]; then PYTHON=/usr/bin/python3; else PYTHON=python3; fi
fi

say() { printf '%s\n' "$*"; }
die() { printf 'install.sh: %s\n' "$*" >&2; exit 1; }

ja() {
    case "${LC_ALL:-${LC_MESSAGES:-${LANG:-}}}" in ja*) return 0 ;; *) return 1 ;; esac
}

msg() {  # msg "Japanese" "English"
    if ja; then say "$1"; else say "$2"; fi
}

# The packages MultiMouse needs, for the package manager of this system (Debian / Ubuntu first).
# Sets PM (apt, dnf, pacman or "") and PKGS.
package_plan() {
    PM=""
    PKGS=""
    if command -v apt-get >/dev/null 2>&1; then
        PM=apt
        PKGS="python3 python3-gi python3-gi-cairo gir1.2-gtk-3.0 gir1.2-ayatanaappindicator3-0.1 libxi6 libxtst6 libxfixes3 libxrandr2"
    elif command -v dnf >/dev/null 2>&1; then
        PM=dnf
        PKGS="python3 python3-gobject python3-cairo gtk3 libayatana-appindicator-gtk3 libXi libXtst libXfixes libXrandr"
    elif command -v pacman >/dev/null 2>&1; then
        PM=pacman
        PKGS="python python-gobject python-cairo gtk3 libayatana-appindicator libxi libxtst libxfixes libxrandr"
    fi
}

show_package_commands() {
    msg "必要なパッケージを入れてから、もう一度実行してください:" "Install the required packages, then run this again:"
    say "  Debian / Ubuntu: sudo apt install python3-gi python3-gi-cairo gir1.2-gtk-3.0 gir1.2-ayatanaappindicator3-0.1 libxi6 libxtst6 libxfixes3 libxrandr2"
    say "  Fedora:          sudo dnf install python3-gobject python3-cairo gtk3 libayatana-appindicator-gtk3 libXi libXtst libXfixes libXrandr"
    say "  Arch:            sudo pacman -S python-gobject python-cairo gtk3 libayatana-appindicator libxi libxtst libxfixes libxrandr"
}

# Runs "$@" as root: directly when already root, else with sudo (in a terminal) or pkexec (a password window).
as_root() {
    if [ "$(id -u)" -eq 0 ]; then
        "$@"
    elif command -v sudo >/dev/null 2>&1 && { [ -t 0 ] || sudo -n true 2>/dev/null; }; then
        sudo "$@"
    elif command -v pkexec >/dev/null 2>&1 && [ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ]; then
        pkexec "$@"
    else
        return 127
    fi
}

# Installs the missing packages after asking (yes=1: without asking). Returns non-zero when nothing was installed.
install_packages() {
    yes=$1
    package_plan
    if [ -z "$PM" ]; then
        msg "このシステムのパッケージ管理を判別できないため、自動では入れられません。"             "The package manager of this system is not known, so nothing can be installed automatically."
        return 1
    fi
    msg "MultiMouse に必要なパッケージを、システムのパッケージ管理（$PM）で入れます:"         "MultiMouse needs these packages, installed with the system's package manager ($PM):"
    say "  $PKGS"
    if [ "$yes" -ne 1 ]; then
        if [ ! -t 0 ]; then
            msg "（確認できないため入れません。入れるときは --yes を付けて実行してください）"                 "(Not installed: there is no terminal to ask in. Run this again with --yes to install them.)"
            return 1
        fi
        if ja; then printf '%s' "入れますか？ 管理者のパスワードを求められます。[Y/n] "
        else printf '%s' "Install them? The administrator password is asked for. [Y/n] "; fi
        read -r answer || answer=n
        case $answer in ""|[Yy]*) ;; *) return 1 ;; esac
    fi
    case $PM in
        # stale package lists are refreshed only when the first try fails
        apt) as_root sh -c "apt-get install -y --no-install-recommends $PKGS || { apt-get update && apt-get install -y --no-install-recommends $PKGS; }" ;;
        dnf) as_root dnf install -y $PKGS ;;
        pacman) as_root pacman -S --needed --noconfirm $PKGS ;;
    esac
    rc=$?
    if [ "$rc" -eq 127 ]; then
        msg "管理者として実行する方法（sudo か pkexec）がありません。" "There is no way to run as administrator (sudo or pkexec)."
    fi
    return "$rc"
}

check() {
    missing=0
    if ! command -v "$PYTHON" >/dev/null 2>&1; then
        msg "Python 3 が見つかりません。" "Python 3 was not found."
        missing=1
    elif ! "$PYTHON" -c 'import sys; sys.exit(sys.version_info < (3, 9))'; then
        msg "Python 3.9 以降が必要です。" "Python 3.9 or later is needed."
        missing=1
    elif ! parts=$("$PYTHON" -c 'import sys; sys.path.insert(0, sys.argv[1]); from multimouse import deps; sys.exit(deps.main())' "$SRC" 2>/dev/null); then
        # the same check as when MultiMouse starts (multimouse/deps.py)
        msg "次のものが見つかりません:" "These were not found:"
        printf '%s\n' "${parts:-?}" | sed 's/^/  - /'
        missing=1
    fi
    if [ "$missing" -ne 0 ]; then
        [ "${1:-}" = quiet ] || show_package_commands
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
        msg "  Ubuntu 24.04: ログイン画面の歯車から「Ubuntu on Xorg」を選んでログインし直す。" \
            "  Ubuntu 24.04: choose \"Ubuntu on Xorg\" with the gear on the login screen, then log in again."
        msg "  Ubuntu 25.10 以降: GNOME は X11 で動かないため、Xfce などを入れてログイン画面で選ぶ（sudo apt install xubuntu-desktop）。" \
            "  Ubuntu 25.10 or later: GNOME has no X11 session; install Xfce or similar and choose it at login (sudo apt install xubuntu-desktop)."
    fi
    return 0
}

copy_program() {
    [ -f "$SRC/multimouse.py" ] && [ -d "$SRC/multimouse" ] || die "run this from the MultiMouse folder"
    mkdir -p "$DATA_HOME"
    stage=$(mktemp -d "$DATA_HOME/.multimouse-install.XXXXXX")
    trap 'rm -rf "$stage"' EXIT
    mkdir -p "$stage/multimouse/icons" "$stage/lang" "$stage/help"
    cp "$SRC"/multimouse/*.py "$stage/multimouse/"
    cp "$SRC"/multimouse/icons/*.png "$stage/multimouse/icons/" 2>/dev/null || true
    cp "$SRC"/lang/*.txt "$stage/lang/"
    cp "$SRC"/help/*.md "$stage/help/"
    for f in multimouse.py install.sh README.md LICENSE version.json; do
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
    ICON=$DEST/multimouse/icons/multimouse-256.png
    [ -f "$ICON" ] || ICON=input-mouse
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
Icon=$ICON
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
Icon=$ICON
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
    deps=$1
    if ! check quiet; then
        if [ "$deps" = never ] || ! install_packages "$([ "$deps" = yes ] && echo 1 || echo 0)" || ! check quiet; then
            show_package_commands
            exit 1
        fi
        msg "必要なパッケージを入れました。" "The required packages are installed."
    fi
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
deps=ask
for arg in "$@"; do
    case $arg in
        --uninstall) mode=uninstall ;;
        --purge) purge=1 ;;
        --check) mode=check ;;
        -y|--yes) deps=yes ;;
        --no-deps) deps=never ;;
        -h|--help) sed -n '2,13p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) die "unknown option: $arg" ;;
    esac
done

case $mode in
    install) install_all "$deps" ;;
    uninstall) uninstall_all "$purge" ;;
    check) check && msg "必要なものはそろっています。" "Everything needed is present." ;;
esac
