"""Help files and the English table."""

import ast
import os
import re
import unittest

from tests import ROOT
from multimouse import help_doc, i18n

import importlib.util

_spec = importlib.util.spec_from_file_location("i18n_strings", os.path.join(ROOT, "tools", "i18n_strings.py"))
i18n_strings = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(i18n_strings)


def topics(lang):
    with open(os.path.join(ROOT, "help", "help-%s.md" % lang), encoding="utf-8") as f:
        return help_doc.parse(f.read())


class Help(unittest.TestCase):
    def test_languages_match(self):
        ja, en = topics("ja"), topics("en")
        self.assertEqual([t.id for t in ja], [t.id for t in en])
        for a, b in zip(ja, en):
            self.assertTrue(a.id, a.title)
            self.assertTrue(a.blocks and b.blocks, a.id)
            self.assertEqual(sum(x.kind == "heading" for x in a.blocks), sum(x.kind == "heading" for x in b.blocks),
                             a.id)
            self.assertEqual(sum(x.kind == "table" for x in a.blocks), sum(x.kind == "table" for x in b.blocks), a.id)

    def test_ids_used_by_the_program_exist(self):
        ids = {t.id for t in topics("ja")}
        used = set()
        for name in os.listdir(os.path.join(ROOT, "multimouse")):
            if not name.endswith(".py"):
                continue
            with open(os.path.join(ROOT, "multimouse", name), encoding="utf-8") as f:
                tree = ast.parse(f.read())
            for node in ast.walk(tree):
                if isinstance(node, ast.Call) and isinstance(node.func, ast.Attribute) \
                        and node.func.attr == "show_help" and node.args \
                        and isinstance(node.args[0], ast.Constant):
                    used.add(node.args[0].value)
                if isinstance(node, ast.FunctionDef) and node.name == "_help_topic":
                    for sub in ast.walk(node):
                        if isinstance(sub, ast.Constant) and isinstance(sub.value, str) and " " not in sub.value \
                                and sub.value.islower():
                            used.add(sub.value)
        self.assertTrue(used)
        self.assertLessEqual(used, ids)

    def test_tables_are_square(self):
        for lang in ("ja", "en"):
            for t in topics(lang):
                for b in t.blocks:
                    if b.kind == "table":
                        widths = {len(r) for r in b.rows}
                        self.assertEqual(len(widths), 1, (lang, t.id, b.rows[0]))

    def test_shortcuts_are_the_defaults(self):
        from multimouse import config
        g = config.global_defaults()
        with open(os.path.join(ROOT, "help", "help-ja.md"), encoding="utf-8") as f:
            text = f.read()
        for key in ("toggleHotkey", "highlightHotkey", "identifyHotkey", "menuHotkey", "macroStopHotkey"):
            self.assertIn("`%s`" % g[key], text, key)


class English(unittest.TestCase):
    def test_every_string_is_translated(self):
        missing = i18n_strings.missing(ROOT)
        self.assertEqual(missing, {}, "run tools/i18n_strings.py")

    def test_no_stale_entries(self):
        table = i18n.load_table(os.path.join(ROOT, "lang", "en.txt"))
        used = set(i18n_strings.collect(ROOT))
        self.assertEqual(sorted(set(table) - used), [])

    def test_placeholders_are_kept(self):
        table = i18n.load_table(os.path.join(ROOT, "lang", "en.txt"))
        for ja, en in table.items():
            self.assertEqual(sorted(re.findall(r"%\d", ja)), sorted(re.findall(r"%\d", en)), ja)
            self.assertTrue(en.strip(), ja)

    def test_switching(self):
        try:
            i18n.set_language("en")
            self.assertEqual(i18n.T("閉じる"), "Close")
            self.assertEqual(i18n.T("プロファイル: %1", "x"), "Profile: x")
            i18n.set_language("ja")
            self.assertEqual(i18n.T("プロファイル: %1", "x"), "プロファイル: x")
        finally:
            i18n.set_language("ja")


if __name__ == "__main__":
    unittest.main()
