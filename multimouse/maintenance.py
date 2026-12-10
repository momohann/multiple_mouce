"""Start at login, diagnostic report, update check and update, logging."""

import hashlib
import json
import logging
import logging.handlers
import os
import platform
import re
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
import zipfile

from . import VERSION, appicon, config

UPDATE_REPO = "momohann/multiple_mouce"
UPDATE_BRANCH = "claude/linux"  # the Linux release branch: version.json and the program at its root
APP_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))  # .../linux (or the install folder)

log = logging.getLogger("multimouse")


def log_path():
    return os.path.join(config.state_dir(), "multimouse.log")


def setup_logging():
    os.makedirs(config.state_dir(), exist_ok=True)
    h = logging.handlers.RotatingFileHandler(log_path(), maxBytes=512 * 1024, backupCount=1, encoding="utf-8")
    h.setFormatter(logging.Formatter("%(asctime)s %(levelname)s %(message)s"))
    log.addHandler(h)
    log.setLevel(logging.INFO)


# ---------------------------------------------------------------- start at login

def autostart_path():
    base = os.environ.get("XDG_CONFIG_HOME") or os.path.join(os.path.expanduser("~"), ".config")
    return os.path.join(base, "autostart", "multimouse.desktop")


def launcher_command():
    """The command that starts this copy of MultiMouse."""
    installed = os.path.join(os.path.expanduser("~"), ".local", "bin", "multimouse")
    if os.path.isfile(installed) and os.access(installed, os.X_OK):
        try:
            with open(installed, encoding="utf-8") as f:
                text = f.read()
        except OSError:
            text = ""
        for here in {os.path.realpath(APP_ROOT), os.path.abspath(APP_ROOT)}:
            if os.path.join(here, "multimouse.py") in text:
                return [installed]
    return [sys.executable, os.path.join(APP_ROOT, "multimouse.py")]


def desktop_quote(arg):
    """One argument of an Exec= line (the desktop entry rules, not the shell's)."""
    if arg and not any(c in arg for c in ' \t\n"\'\\><~|&;$*?#()`'):
        return arg
    return '"' + "".join("\\" + c if c in '"`$\\' else c for c in arg) + '"'


def set_autostart(on, minimized=True):
    path = autostart_path()
    if not on:
        try:
            os.remove(path)
        except OSError:
            pass
        return
    cmd = " ".join(desktop_quote(c) for c in launcher_command()) + (" --minimized" if minimized else "")
    # In an Exec= value a backslash is escaped again by the file's string rules, and % is doubled.
    cmd = cmd.replace("\\", "\\\\").replace("%", "%%")
    text = "\n".join([
        "[Desktop Entry]", "Type=Application", "Name=MultiMouse", "Comment=One pointer per mouse",
        "Exec=" + cmd, "Icon=" + (appicon.path(256) or "input-mouse"), "Terminal=false", "X-GNOME-Autostart-enabled=true", ""])
    config.atomic_write(path, text)


def autostart_on():
    return os.path.exists(autostart_path())


# ---------------------------------------------------------------- diagnostics

def diagnostics(path, cfg, engine):
    """A zip with the log, the settings (without the update token), devices and environment."""
    safe = json.loads(json.dumps(cfg))
    safe["global"]["updateToken"] = ""
    env = {
        "version": VERSION, "python": sys.version, "platform": platform.platform(),
        "session": os.environ.get("XDG_SESSION_TYPE", ""), "desktop": os.environ.get("XDG_CURRENT_DESKTOP", ""),
        "engine": engine.environment() if engine else {},
    }
    devs = []
    if engine and engine.x:
        for d in engine.x.devices():
            devs.append({"id": d.id, "name": d.name, "use": d.use, "attachment": d.attachment,
                         "buttons": d.buttons, "absolute": d.absolute, "touch": d.touch})
        for pd in engine.physical:
            devs.append({"physical": pd.key, "name": pd.name, "kind": pd.kind, "pointers": pd.pointers,
                         "keyboards": pd.keyboards})
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("settings.json", json.dumps(safe, ensure_ascii=False, indent=2))
        z.writestr("environment.json", json.dumps(env, ensure_ascii=False, indent=2))
        z.writestr("devices.json", json.dumps(devs, ensure_ascii=False, indent=2))
        for p in (log_path(), log_path() + ".1"):
            if os.path.exists(p):
                z.write(p, os.path.basename(p))
    return path


# ---------------------------------------------------------------- update

def token_path():
    return os.path.join(config.config_dir(), "update-token")


def read_token():
    try:
        with open(token_path(), encoding="utf-8") as f:
            return f.read().strip()
    except OSError:
        return ""


def write_token(token):
    path = token_path()
    if not token:
        try:
            os.remove(path)
        except OSError:
            pass
        return
    os.makedirs(os.path.dirname(path), exist_ok=True)
    fd = os.open(path + ".tmp", os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    os.fchmod(fd, 0o600)  # a leftover .tmp keeps its old mode otherwise
    with os.fdopen(fd, "w", encoding="utf-8") as f:
        f.write(token.strip())
    os.replace(path + ".tmp", path)


def version_tuple(v):
    out = []
    for part in str(v).split("."):
        digits = "".join(ch for ch in part if ch.isdigit())
        out.append(int(digits) if digits else 0)
    return tuple(out + [0] * (4 - len(out)))


def newer(a, b):
    return version_tuple(a) > version_tuple(b)


def _url(path, url_override="", ref=""):
    if url_override:
        base = url_override.rsplit("/", 1)[0]
        return base + "/" + urllib.parse.quote(path)
    return "https://raw.githubusercontent.com/%s/%s/%s" % (
        UPDATE_REPO, urllib.parse.quote(ref or UPDATE_BRANCH), urllib.parse.quote(path))


def head_url():
    """The GitHub API answer for this URL (Accept: application/vnd.github.sha) is the
    id of the branch's newest commit."""
    return "https://api.github.com/repos/%s/commits/%s" % (UPDATE_REPO, urllib.parse.quote(UPDATE_BRANCH))


def parse_commit(body):
    """The commit id in such an answer, in lower case; "" for anything else."""
    text = body.decode("ascii", "replace").strip() if isinstance(body, bytes) else str(body).strip()
    return text.lower() if re.fullmatch(r"[0-9a-fA-F]{40}", text) else ""


def head_commit(cfg):
    """The branch's newest commit, so that version.json and the files it lists are read
    from the same moment (GitHub's caches of a branch can mix a new version.json with
    old files for a few minutes after it changes). "" when it cannot be found out: the
    branch is then read as it is."""
    if cfg["global"]["updateUrl"]:
        return ""
    headers = {"Accept": "application/vnd.github.sha", "User-Agent": "MultiMouse-Linux/" + VERSION}
    token = read_token()
    if token:
        headers["Authorization"] = "Bearer " + token
    try:
        with _OPENER.open(urllib.request.Request(head_url(), headers=headers), timeout=20) as r:
            return parse_commit(r.read(4096))
    except Exception as e:  # no network, the API's limit for the hour, ...
        log.info("newest commit unknown: %s", e)
        return ""


def _fetch(path, cfg, limit=8 * 1024 * 1024, ref=""):
    """A file of the published branch, at commit `ref` ("" = the branch as it is)."""
    token = read_token()
    override = cfg["global"]["updateUrl"]
    if token and not override:
        url = "https://api.github.com/repos/%s/contents/%s?ref=%s" % (
            UPDATE_REPO, urllib.parse.quote(path), urllib.parse.quote(ref or UPDATE_BRANCH, safe=""))
        headers = {"Accept": "application/vnd.github.raw", "Authorization": "Bearer " + token}
    else:
        url = override if (override and path == "version.json") else _url(path, override, ref)
        headers = {}
    if not url.startswith("https://"):
        raise ValueError("update URL must use https")
    req = urllib.request.Request(url, headers=dict(headers, **{"User-Agent": "MultiMouse-Linux/" + VERSION}))
    with _OPENER.open(req, timeout=20) as r:
        data = r.read(limit + 1)
    if len(data) > limit:
        raise ValueError("file too large")
    return data


class _SafeRedirect(urllib.request.HTTPRedirectHandler):
    """Follows redirects only to https, and never sends the token to another host."""

    def redirect_request(self, req, fp, code, msg, headers, newurl):
        if not newurl.startswith("https://"):
            raise urllib.error.HTTPError(newurl, code, "redirect to a non-https address", headers, fp)
        new = super().redirect_request(req, fp, code, msg, headers, newurl)
        if new is not None and urllib.parse.urlsplit(newurl).hostname != urllib.parse.urlsplit(req.full_url).hostname:
            new.remove_header("Authorization")
        return new


_OPENER = urllib.request.build_opener(_SafeRedirect)


def check(cfg):
    """version.json of the published Linux version: {"version", "notes", "files": {path: sha256}}."""
    commit = head_commit(cfg)
    info = json.loads(_fetch("version.json", cfg, 1024 * 1024, ref=commit).decode("utf-8"))
    if not isinstance(info, dict) or not isinstance(info.get("version"), str) \
            or not isinstance(info.get("files"), dict):
        raise ValueError("version.json is not valid")
    info["_commit"] = commit  # the files are read at the same commit
    return info


TOP_FILES = ("multimouse.py", "install.sh", "README.md")
TOP_DIRS = ("multimouse", "lang", "help")
# What version.json lists and the updater replaces. README.md is not among them: the source and the
# distribution branch each have their own, and a download holds the distribution branch's.
PROGRAM_FILES = ("multimouse.py", "install.sh")


def _safe_rel(path):
    """Only the program's own files: no absolute paths, "..", or files outside its folders."""
    if not isinstance(path, str) or not path or "\\" in path or path.startswith("/"):
        return False
    parts = path.split("/")
    if not all(parts) or any(p in (".", "..") or p.startswith(".") for p in parts):
        return False
    return path in TOP_FILES or (len(parts) > 1 and parts[0] in TOP_DIRS)


def install(cfg, info):
    """Downloads every file of the new version, checks it, then replaces the files of this copy."""
    if not os.access(APP_ROOT, os.W_OK):
        raise PermissionError(APP_ROOT)
    staged = {}
    for rel, digest in info["files"].items():
        if not _safe_rel(rel) or not isinstance(digest, str):
            raise ValueError("bad file entry: %r" % rel)
        data = _fetch(rel, cfg, ref=info.get("_commit", ""))
        if hashlib.sha256(data).hexdigest() != digest.lower():
            raise ValueError("checksum mismatch: " + rel)
        staged[rel] = data
    for rel, data in staged.items():
        dest = os.path.join(APP_ROOT, rel)
        os.makedirs(os.path.dirname(dest), exist_ok=True)
        tmp = dest + ".new"
        with open(tmp, "wb") as f:
            f.write(data)
        if rel in ("multimouse.py", "install.sh"):
            os.chmod(tmp, 0o755)
        os.replace(tmp, dest)
    log.info("updated to %s", info["version"])


def manifest(root=APP_ROOT):
    """version.json content for the files of a source tree (tools/make_version.py)."""
    files = {}
    for sub in TOP_DIRS:
        base = os.path.join(root, sub)
        for dirpath, dirnames, filenames in os.walk(base):
            dirnames[:] = [d for d in dirnames if d != "__pycache__"]
            for fn in sorted(filenames):
                if fn.endswith((".pyc", ".tmp", ".new")):
                    continue
                full = os.path.join(dirpath, fn)
                rel = os.path.relpath(full, root).replace(os.sep, "/")
                with open(full, "rb") as f:
                    files[rel] = hashlib.sha256(f.read()).hexdigest()
    for fn in PROGRAM_FILES:
        full = os.path.join(root, fn)
        if os.path.exists(full):
            with open(full, "rb") as f:
                files[fn] = hashlib.sha256(f.read()).hexdigest()
    return dict(sorted(files.items()))


def now_unix():
    return int(time.time())
