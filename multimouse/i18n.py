"""Japanese is the source language; lang/en.txt holds the English table.

The table has the same format as the Windows version's lang/en.txt: one
"Japanese<TAB>English" pair per line, \\n \\t \\\\ escapes, %1..%9 placeholders.
"""

import locale
import os

_HERE = os.path.dirname(os.path.abspath(__file__))
_english = False
_table = None


def _unescape(s):
    out = []
    i = 0
    while i < len(s):
        c = s[i]
        if c == "\\" and i + 1 < len(s):
            n = s[i + 1]
            out.append({"n": "\n", "t": "\t", "\\": "\\"}.get(n, "\\" + n))
            i += 2
            continue
        out.append(c)
        i += 1
    return "".join(out)


def table_path():
    for p in (os.path.join(_HERE, "..", "lang", "en.txt"), os.path.join(_HERE, "lang", "en.txt")):
        if os.path.exists(p):
            return os.path.normpath(p)
    return os.path.normpath(os.path.join(_HERE, "..", "lang", "en.txt"))


def load_table(path=None):
    table = {}
    try:
        with open(path or table_path(), encoding="utf-8") as f:
            for line in f:
                line = line.rstrip("\n").rstrip("\r")
                if not line or line.startswith("#") or "\t" not in line:
                    continue
                ja, en = line.split("\t", 1)
                table[_unescape(ja)] = _unescape(en)
    except OSError:
        pass
    return table


def system_is_japanese():
    for var in ("LC_ALL", "LC_MESSAGES", "LANG", "LANGUAGE"):
        v = os.environ.get(var)
        if v:
            return v.lower().startswith("ja")
    try:
        loc = locale.getlocale()[0] or ""
    except ValueError:
        loc = ""
    return loc.lower().startswith("ja")


def set_language(lang):
    """lang: "auto" | "ja" | "en"."""
    global _english, _table
    if lang == "en":
        _english = True
    elif lang == "ja":
        _english = False
    else:
        _english = not system_is_japanese()
    if _english and _table is None:
        _table = load_table()


def english():
    return _english


def fill(text, *args):
    for i, a in enumerate(args[:9], 1):
        text = text.replace("%" + str(i), str(a))
    return text


def T(ja, *args):
    """Translate a Japanese UI string and fill in %1..%9."""
    text = ja
    if _english:
        text = (_table or {}).get(ja, ja)
    return fill(text, *args) if args else text


def L(ja, en):
    """A pair written in place (long help-like texts that are not in the table)."""
    return en if _english else ja
