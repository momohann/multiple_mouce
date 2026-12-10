"""The help text format (the same Markdown subset as the Windows help, see help/help-ja.md):

"# Title <!-- id -->" starts a topic, "## " a heading, "- " a bullet (two spaces per level),
"1. " a numbered item, "> " a note, "| a | b |" a table, ``` fenced or 4-space code,
**bold**, `code`, [text](link). HTML comment blocks are skipped.
"""

import os
import re
from dataclasses import dataclass, field

HERE = os.path.dirname(os.path.abspath(__file__))
_TOPIC = re.compile(r"^#\s+(.*?)\s*(?:<!--\s*([\w-]+)\s*-->)?\s*$")
_NUMBER = re.compile(r"^(\d+)\.\s+(.*)$")


@dataclass
class Block:
    kind: str          # heading, para, bullet, number, note, table, code
    text: str = ""
    level: int = 0
    rows: list = field(default_factory=list)


@dataclass
class Topic:
    id: str
    title: str
    blocks: list = field(default_factory=list)

    def plain(self):
        parts = [self.title]
        for b in self.blocks:
            parts.append(b.text)
            for r in b.rows:
                parts.extend(r)
        return strip_inline("\n".join(parts))


def strip_inline(s):
    s = re.sub(r"\[([^\]]+)\]\([^)]*\)", r"\1", s)
    return s.replace("**", "").replace("`", "")


def help_path(lang):
    for base in (os.path.join(HERE, "..", "help"), os.path.join(HERE, "help")):
        p = os.path.join(base, "help-%s.md" % lang)
        if os.path.exists(p):
            return os.path.normpath(p)
    return os.path.normpath(os.path.join(HERE, "..", "help", "help-%s.md" % lang))


def parse(text):
    topics = []
    cur = None
    para = []
    in_comment = False
    fence = None
    code = []

    def flush():
        if para and cur is not None:
            cur.blocks.append(Block("para", " ".join(para)))
        para.clear()

    lines = text.split("\n")
    i = 0
    while i < len(lines):
        raw = lines[i].rstrip("\r")
        i += 1
        if fence is not None:
            if raw.strip().startswith("```"):
                if cur is not None:
                    cur.blocks.append(Block("code", "\n".join(code)))
                fence, code = None, []
            else:
                code.append(raw[fence:] if raw[:fence].strip() == "" else raw.lstrip())
            continue
        if in_comment:
            if "-->" in raw:
                in_comment = False
            continue
        stripped = raw.strip()
        if stripped.startswith("<!--") and not raw.startswith("#"):
            flush()
            if "-->" not in stripped:
                in_comment = True
            continue
        if stripped.startswith("```"):
            flush()
            fence = len(raw) - len(raw.lstrip())
            code = []
            continue
        m = _TOPIC.match(raw)
        if m and raw.startswith("# "):
            flush()
            cur = Topic(m.group(2) or "topic%d" % len(topics), m.group(1))
            topics.append(cur)
            continue
        if cur is None:
            continue  # the lines before the first topic (a note for GitHub readers)
        if not stripped:
            flush()
            continue
        if raw.startswith("## "):
            flush()
            cur.blocks.append(Block("heading", raw[3:].strip()))
        elif raw.startswith("    ") and not para and not stripped.startswith(("-", "|")) \
                and not _NUMBER.match(stripped):
            flush()
            block = [raw[4:]]
            while i < len(lines) and (lines[i].startswith("    ") or not lines[i].strip()):
                if not lines[i].strip():
                    if i + 1 < len(lines) and lines[i + 1].startswith("    "):
                        block.append("")
                        i += 1
                        continue
                    break
                block.append(lines[i][4:].rstrip("\r"))
                i += 1
            cur.blocks.append(Block("code", "\n".join(block)))
        elif stripped.startswith("- ") or stripped.startswith("* "):
            flush()
            level = (len(raw) - len(raw.lstrip())) // 2
            cur.blocks.append(Block("bullet", stripped[2:], level))
        elif _NUMBER.match(stripped):
            flush()
            n = _NUMBER.match(stripped)
            cur.blocks.append(Block("number", n.group(2), int(n.group(1))))
        elif stripped.startswith(">"):
            flush()
            cur.blocks.append(Block("note", stripped.lstrip("> ").strip()))
        elif stripped.startswith("|"):
            flush()
            rows = []
            j = i - 1
            while j < len(lines) and lines[j].strip().startswith("|"):
                cells = [c.strip() for c in lines[j].strip().strip("|").split("|")]
                if not all(re.fullmatch(r":?-{2,}:?", c) for c in cells if c):
                    rows.append(cells)
                j += 1
            i = j
            cur.blocks.append(Block("table", rows=rows))
        else:
            para.append(stripped)
    flush()
    if fence is not None and cur is not None and code:
        cur.blocks.append(Block("code", "\n".join(code)))
    return topics


def load(lang):
    try:
        with open(help_path(lang), encoding="utf-8") as f:
            return parse(f.read())
    except OSError:
        return []


def inline_runs(text):
    """[(text, style)] with style "", "bold", "code" or "link" (links keep their text only)."""
    out = []
    pos = 0
    pattern = re.compile(r"\*\*(.+?)\*\*|`([^`]+)`|\[([^\]]+)\]\(([^)]*)\)")
    for m in pattern.finditer(text):
        if m.start() > pos:
            out.append((text[pos:m.start()], ""))
        if m.group(1) is not None:
            out.append((m.group(1), "bold"))
        elif m.group(2) is not None:
            out.append((m.group(2), "code"))
        else:
            out.append((m.group(3), "link"))
        pos = m.end()
    if pos < len(text):
        out.append((text[pos:], ""))
    return out
