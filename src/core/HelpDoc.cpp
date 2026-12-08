#include "core/HelpDoc.h"

#include <algorithm>

#include <cstdint>
#include <cstdio>

namespace mm {

namespace {

std::string trimRight(const std::string& s) {
    size_t e = s.size();
    while (e > 0 && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r')) --e;
    return s.substr(0, e);
}

std::string trim(const std::string& s) {
    size_t b = 0;
    while (b < s.size() && (s[b] == ' ' || s[b] == '\t')) ++b;
    return trimRight(s.substr(b));
}

bool startsWith(const std::string& s, const char* prefix) { return s.rfind(prefix, 0) == 0; }

bool isAscii(unsigned char c) { return c < 0x80; }

// Joins two lines of one paragraph: a space between words of Latin text, nothing
// between Japanese text (which has no spaces).
void joinLine(std::string& paragraph, const std::string& line) {
    if (paragraph.empty()) {
        paragraph = line;
        return;
    }
    if (line.empty()) return;
    if (isAscii(static_cast<unsigned char>(paragraph.back())) && isAscii(static_cast<unsigned char>(line.front()))) {
        paragraph += ' ';
    }
    paragraph += line;
}

bool isTableSeparator(const std::string& t) {
    bool dash = false;
    for (char c : t) {
        if (c == '-') dash = true;
        else if (c != '|' && c != ':' && c != ' ') return false;
    }
    return dash;
}

std::vector<std::string> splitCells(const std::string& t) {
    std::vector<std::string> cells;
    std::string s = t;
    if (!s.empty() && s.front() == '|') s.erase(0, 1);
    if (!s.empty() && s.back() == '|') s.pop_back();
    size_t start = 0;
    bool inCode = false;
    for (size_t i = 0; i <= s.size(); ++i) {
        if (i < s.size() && s[i] == '`') inCode = !inCode;
        if (i == s.size() || (s[i] == '|' && !inCode)) {
            cells.push_back(trim(s.substr(start, i - start)));
            start = i + 1;
        }
    }
    return cells;
}

// Length of a "1. " / "12. " prefix, or 0.
size_t numberedPrefix(const std::string& t) {
    size_t i = 0;
    while (i < t.size() && t[i] >= '0' && t[i] <= '9') ++i;
    if (i == 0 || i + 1 >= t.size() || t[i] != '.' || t[i + 1] != ' ') return 0;
    return i + 2;
}

// UTF-8 -> code points (invalid bytes become U+FFFD).
std::vector<uint32_t> codePoints(const std::string& s) {
    std::vector<uint32_t> out;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        uint32_t cp = 0xFFFD;
        size_t n = 1;
        if (c < 0x80) {
            cp = c;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < s.size()) {
            cp = ((c & 0x1Fu) << 6) | (static_cast<unsigned char>(s[i + 1]) & 0x3Fu);
            n = 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < s.size()) {
            cp = ((c & 0x0Fu) << 12) | ((static_cast<unsigned char>(s[i + 1]) & 0x3Fu) << 6) |
                 (static_cast<unsigned char>(s[i + 2]) & 0x3Fu);
            n = 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < s.size()) {
            cp = ((c & 0x07u) << 18) | ((static_cast<unsigned char>(s[i + 1]) & 0x3Fu) << 12) |
                 ((static_cast<unsigned char>(s[i + 2]) & 0x3Fu) << 6) | (static_cast<unsigned char>(s[i + 3]) & 0x3Fu);
            n = 4;
        }
        out.push_back(cp);
        i += n;
    }
    return out;
}

void rtfUnit(std::string& out, uint32_t unit) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "\\u%d?", static_cast<int>(static_cast<int16_t>(static_cast<uint16_t>(unit))));
    out += buf;
}

void rtfText(std::string& out, const std::string& utf8) {
    for (uint32_t cp : codePoints(utf8)) {
        if (cp == '\\' || cp == '{' || cp == '}') {
            out += '\\';
            out += static_cast<char>(cp);
        } else if (cp == '\t') {
            out += "\\tab ";
        } else if (cp >= 0x20 && cp < 0x7F) {
            out += static_cast<char>(cp);
        } else if (cp < 0x20) {
            // control characters are dropped
        } else if (cp > 0xFFFF) {
            cp -= 0x10000;
            rtfUnit(out, 0xD800 + (cp >> 10));
            rtfUnit(out, 0xDC00 + (cp & 0x3FF));
        } else {
            rtfUnit(out, cp);
        }
    }
}

void rtfSpans(std::string& out, const std::vector<HelpSpan>& spans, int codeSize, int bodySize, int codeColor,
              int bodyColor) {
    for (const HelpSpan& s : spans) {
        if (s.code) out += "{\\f1\\fs" + std::to_string(codeSize) + "\\cf" + std::to_string(codeColor) + " ";
        else if (s.bold) out += "{\\b ";
        else out += "{";
        rtfText(out, s.text);
        out += "}";
    }
    (void)bodySize;
    (void)bodyColor;
}

std::string colorEntry(unsigned rgb) {
    return "\\red" + std::to_string((rgb >> 16) & 0xFF) + "\\green" + std::to_string((rgb >> 8) & 0xFF) + "\\blue" +
           std::to_string(rgb & 0xFF) + ";";
}

std::string asciiLower(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

}  // namespace

std::vector<HelpSpan> parseHelpInline(const std::string& text) {
    std::vector<HelpSpan> spans;
    std::string cur;
    bool bold = false;
    auto flush = [&](bool code) {
        if (!cur.empty()) spans.push_back({cur, bold && !code, code});
        cur.clear();
    };
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '`') {
            size_t end = text.find('`', i + 1);
            if (end != std::string::npos) {
                flush(false);
                cur = text.substr(i + 1, end - i - 1);
                flush(true);
                i = end;
                continue;
            }
        }
        if (text.compare(i, 2, "**") == 0) {
            flush(false);
            bold = !bold;
            ++i;
            continue;
        }
        cur += text[i];
    }
    flush(false);
    return spans;
}

std::vector<HelpTopic> parseHelp(const std::string& input) {
    std::vector<HelpTopic> topics;
    std::string text = input;
    if (startsWith(text, "\xEF\xBB\xBF")) text.erase(0, 3);

    std::string paragraph;
    HelpBlockKind paragraphKind = HelpBlockKind::Paragraph;
    bool inTable = false;
    bool inComment = false;
    bool inFence = false;
    size_t fenceIndent = 0;
    auto flush = [&]() {
        if (!paragraph.empty() && !topics.empty()) {
            HelpBlock b;
            b.kind = paragraphKind;
            b.spans = parseHelpInline(paragraph);
            topics.back().blocks.push_back(std::move(b));
        }
        paragraph.clear();
        paragraphKind = HelpBlockKind::Paragraph;
    };
    auto add = [&](HelpBlock b) {
        flush();
        if (!topics.empty()) topics.back().blocks.push_back(std::move(b));
    };

    size_t pos = 0;
    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos);
        std::string raw = trimRight(text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos));
        pos = nl == std::string::npos ? text.size() + 1 : nl + 1;

        std::string t = trim(raw);
        // ``` fences: code, also inside a list item (indented like the fence).
        if (startsWith(t, "```")) {
            flush();
            inFence = !inFence;
            fenceIndent = raw.find_first_not_of(' ');
            continue;
        }
        if (inFence) {
            // Blank lines inside the fence are empty here (trimRight).
            size_t lead = std::min(fenceIndent, raw.find_first_not_of(' '));
            HelpBlock b;
            b.kind = HelpBlockKind::Code;
            b.spans.push_back({lead >= raw.size() ? std::string() : raw.substr(lead), false, true});
            add(std::move(b));
            continue;
        }
        // HTML comments (notes for the editor; GitHub hides them too). A comment starts a line.
        if (inComment || startsWith(t, "<!--")) {
            inComment = t.find("-->") == std::string::npos;
            continue;
        }
        bool table = !t.empty() && t.front() == '|';
        if (!table) inTable = false;
        if (t.empty()) {
            flush();
            continue;
        }
        if (startsWith(raw, "# ")) {
            flush();
            HelpTopic topic;
            // "# Title <!-- id -->": the id the settings window opens the topic by.
            std::string title = trim(raw.substr(2));
            size_t open = title.rfind("<!--");
            if (open != std::string::npos && title.size() >= open + 7 && title.compare(title.size() - 3, 3, "-->") == 0) {
                topic.id = trim(title.substr(open + 4, title.size() - open - 7));
                title = trimRight(title.substr(0, open));
            }
            topic.title = title;
            topics.push_back(std::move(topic));
            continue;
        }
        if (startsWith(raw, "## ")) {
            HelpBlock b;
            b.kind = HelpBlockKind::Heading;
            b.spans = parseHelpInline(trim(raw.substr(3)));
            add(std::move(b));
            continue;
        }
        size_t indent = raw.find_first_not_of(' ');
        if (startsWith(t, "- ")) {
            HelpBlock b;
            b.kind = HelpBlockKind::Bullet;
            b.level = static_cast<int>(indent / 2);
            b.spans = parseHelpInline(t.substr(2));
            add(std::move(b));
            continue;
        }
        if (indent >= 4) {
            HelpBlock b;
            b.kind = HelpBlockKind::Code;
            b.spans.push_back({raw.substr(4), false, true});
            add(std::move(b));
            continue;
        }
        if (size_t n = numberedPrefix(t)) {
            HelpBlock b;
            b.kind = HelpBlockKind::Numbered;
            b.number = t.substr(0, n - 1);
            b.spans = parseHelpInline(t.substr(n));
            add(std::move(b));
            continue;
        }
        if (table) {
            if (isTableSeparator(t)) continue;
            HelpBlock b;
            b.kind = HelpBlockKind::TableRow;
            b.header = !inTable;
            for (const std::string& c : splitCells(t)) b.cells.push_back(parseHelpInline(c));
            inTable = true;
            add(std::move(b));
            continue;
        }
        if (startsWith(t, "> ") || t == ">") {
            if (paragraphKind != HelpBlockKind::Note) flush();
            paragraphKind = HelpBlockKind::Note;
            joinLine(paragraph, trim(t.substr(1)));
            continue;
        }
        if (paragraphKind != HelpBlockKind::Paragraph) flush();
        joinLine(paragraph, t);
    }
    flush();
    return topics;
}

std::string helpPlainText(const HelpTopic& topic) {
    std::string out = topic.title;
    auto spans = [&](const std::vector<HelpSpan>& list) {
        out += '\n';
        for (const HelpSpan& s : list) out += s.text;
    };
    for (const HelpBlock& b : topic.blocks) {
        spans(b.spans);
        for (const auto& c : b.cells) spans(c);
    }
    return out;
}

bool helpTopicMatches(const HelpTopic& topic, const std::string& query) {
    std::string q = asciiLower(query);
    size_t b = q.find_first_not_of(' ');
    if (b == std::string::npos) return true;
    q = trimRight(q.substr(b));
    return asciiLower(helpPlainText(topic)).find(q) != std::string::npos;
}

std::string helpToRtf(const HelpTopic& topic, const HelpRtfStyle& st) {
    const int body = st.sizeHalfPoints;
    const int code = body - 2 > 12 ? body - 2 : body;
    const std::string fs = "\\fs" + std::to_string(body);
    std::string out = "{\\rtf1\\ansi\\ansicpg1252\\deff0\\uc1{\\fonttbl{\\f0\\fnil\\fcharset" + std::to_string(st.charset) + " ";
    out += st.font + ";}{\\f1\\fmodern\\fcharset0 " + st.codeFont + ";}}";
    out += "{\\colortbl ;" + colorEntry(st.text) + colorEntry(st.heading) + colorEntry(st.note) + colorEntry(st.accent) +
           colorEntry(st.code) + "}";
    out += "\\viewkind4\\f0" + fs + "\\cf1\n";
    // Paragraph spacing in twips (1/20 pt), scaled with the text.
    auto tw = [&](int atTenPointFive) { return std::to_string(atTenPointFive * body / 21); };
    const std::string line = "\\sl" + tw(330) + "\\slmult0";

    out += "\\pard\\sa" + tw(200) + "\\cf2\\b\\fs" + std::to_string(body * 8 / 5) + " ";
    rtfText(out, topic.title);
    out += "\\b0" + fs + "\\cf1\\par\n";

    for (size_t i = 0; i < topic.blocks.size(); ++i) {
        const HelpBlock& b = topic.blocks[i];
        const bool nextIsCode = i + 1 < topic.blocks.size() && topic.blocks[i + 1].kind == HelpBlockKind::Code;
        switch (b.kind) {
            case HelpBlockKind::Heading:
                out += "\\pard\\keepn\\sb" + tw(280) + "\\sa" + tw(100) + "\\cf2\\b\\fs" + std::to_string(body * 5 / 4) + " ";
                rtfSpans(out, b.spans, code, body, 5, 1);
                out += "\\b0" + fs + "\\cf1\\par\n";
                break;
            case HelpBlockKind::Paragraph:
                out += "\\pard" + line + "\\sa" + tw(160) + " ";
                rtfSpans(out, b.spans, code, body, 5, 1);
                out += "\\par\n";
                break;
            case HelpBlockKind::Note:
                out += "\\pard" + line + "\\li" + tw(240) + "\\sb" + tw(60) + "\\sa" + tw(200) + "\\cf4\\b ";
                rtfSpans(out, b.spans, code, body, 4, 4);
                out += "\\b0\\cf1\\par\n";
                break;
            case HelpBlockKind::Bullet:
            case HelpBlockKind::Numbered: {
                int left = 300 + 300 * b.level;
                out += "\\pard" + line + "\\li" + tw(left) + "\\fi-" + tw(240) + "\\tx" + tw(left) + "\\sa" + tw(80) + " ";
                if (b.kind == HelpBlockKind::Bullet) rtfText(out, b.level == 0 ? "\xE2\x80\xA2" : "\xE2\x80\x93");
                else rtfText(out, b.number);
                out += "\\tab ";
                rtfSpans(out, b.spans, code, body, 5, 1);
                out += "\\par\n";
                break;
            }
            case HelpBlockKind::TableRow: {
                if (b.header || b.cells.empty()) break;  // the column names say nothing new here
                out += "\\pard\\keepn" + line + "\\sb" + tw(60) + "\\sa" + tw(20) + "\\b ";
                rtfSpans(out, b.cells[0], code, body, 5, 1);
                out += "\\b0\\par\n";
                out += "\\pard" + line + "\\li" + tw(360) + "\\sa" + tw(100) + "\\cf1 ";
                for (size_t c = 1; c < b.cells.size(); ++c) {
                    if (c > 1) out += " \\endash  ";
                    rtfSpans(out, b.cells[c], code, body, 5, 1);
                }
                out += "\\par\n";
                break;
            }
            case HelpBlockKind::Code:
                out += "\\pard\\li" + tw(360) + "\\sa" + (nextIsCode ? std::string("0") : tw(160)) + "\\f1\\fs" +
                       std::to_string(code) + "\\cf5 ";
                for (const HelpSpan& s : b.spans) rtfText(out, s.text);
                out += "\\f0" + fs + "\\cf1\\par\n";
                break;
        }
    }
    out += "}";
    return out;
}

}  // namespace mm
