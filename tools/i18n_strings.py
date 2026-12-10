#!/usr/bin/env python3
"""List the Japanese strings the Linux version translates, and those missing from lang/en.txt.

Strings are taken from T("...") calls and from the label tables that are passed to T() later.
Run it with no arguments to print the missing ones as "Japanese<TAB>" lines ready to be filled in.
"""

import ast
import glob
import os
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))

# Module-level tables whose Japanese labels reach T() through a variable:
# (module, name) -> "values" (dict values), "items" (list items) or the index of the label in each tuple.
TABLES = {
    ("ui_settings", "KIND_NAMES"): "values",
    ("ui_settings", "BUTTON_NAMES"): "items",
    ("ui_settings", "ACTION_NAMES"): 1,
    ("ui_settings", "STEP_TEMPLATES"): 0,
    ("ui_settings", "HOTKEY_LABELS"): 1,
    ("ui_settings", "FEATURE_GROUP_NAMES"): "values",
    ("ui_devtest", "X_BUTTON_NAMES"): "values",
}


def _table_strings(value, how):
    if how == "values":
        return list(value.values())
    if how == "items":
        return list(value)
    return [row[how] for row in value]


def collect(root=ROOT):
    """{Japanese string: "file:line"} for every string the program translates."""
    found = {}
    seen_tables = set()
    for path in sorted(glob.glob(os.path.join(root, "multimouse", "*.py"))):
        rel = os.path.relpath(path, root)
        with open(path, encoding="utf-8") as f:
            tree = ast.parse(f.read(), path)
        for node in ast.walk(tree):
            if (isinstance(node, ast.Call) and isinstance(node.func, ast.Name) and node.func.id == "T"
                    and node.args and isinstance(node.args[0], ast.Constant)
                    and isinstance(node.args[0].value, str)):
                found.setdefault(node.args[0].value, "%s:%d" % (rel, node.lineno))
        module = os.path.splitext(os.path.basename(path))[0]
        for node in tree.body:
            if (isinstance(node, ast.Assign) and len(node.targets) == 1
                    and isinstance(node.targets[0], ast.Name) and (module, node.targets[0].id) in TABLES):
                seen_tables.add((module, node.targets[0].id))
                value = ast.literal_eval(node.value)
                for s in _table_strings(value, TABLES[(module, node.targets[0].id)]):
                    found.setdefault(s, "%s:%d" % (rel, node.lineno))
    lost = set(TABLES) - seen_tables
    if lost:
        raise LookupError("label tables not found: %s" % sorted(lost))
    return found


def missing(root=ROOT):
    sys.path.insert(0, root)
    from multimouse import i18n
    table = i18n.load_table(os.path.join(root, "lang", "en.txt"))
    return {s: where for s, where in collect(root).items() if s not in table}


def main():
    miss = missing()
    for s, where in sorted(miss.items(), key=lambda kv: kv[1]):
        print("# %s\n%s\t" % (where, s.replace("\\", "\\\\").replace("\n", "\\n").replace("\t", "\\t")))
    print("%d missing" % len(miss), file=sys.stderr)
    return 1 if miss else 0


if __name__ == "__main__":
    sys.exit(main())
