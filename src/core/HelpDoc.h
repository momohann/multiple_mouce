// The help built into MultiMouse.exe (help/help-ja.txt, help/help-en.txt): a small
// text format parsed into topics, and RTF for the rich edit box of the help window.
// Platform independent.
//
// Format, one item per line:
//   # Title {#id}      a topic (an entry of the list on the left); the id is optional
//   ## Heading         a heading inside a topic
//   - text             a bullet; two more spaces of indent per nesting level
//   1. text            a numbered step
//   > text             a warning or note
//   | a | b |          a table row (a row of only dashes, as in Markdown, is skipped)
//       code           four spaces: a line of code
//   % comment          ignored
// Other lines are paragraphs; lines that follow each other join into one paragraph.
// Inline: **bold** and `code`.
#pragma once

#include <string>
#include <vector>

namespace mm {

struct HelpSpan {
    std::string text;  // UTF-8
    bool bold = false;
    bool code = false;
};

enum class HelpBlockKind { Paragraph, Heading, Bullet, Numbered, Note, TableRow, Code };

struct HelpBlock {
    HelpBlockKind kind = HelpBlockKind::Paragraph;
    int level = 0;                     // Bullet: nesting (0 = top)
    std::string number;                // Numbered: "1." ...
    std::vector<HelpSpan> spans;       // Paragraph, Heading, Bullet, Numbered, Note, Code
    std::vector<std::vector<HelpSpan>> cells;  // TableRow
    bool header = false;               // TableRow: the first row of a table
};

struct HelpTopic {
    std::string id;
    std::string title;
    std::vector<HelpBlock> blocks;
};

std::vector<HelpTopic> parseHelp(const std::string& text);

// "**a** and `b`" -> spans.
std::vector<HelpSpan> parseHelpInline(const std::string& text);

// The whole text of a topic (title, headings, all spans), for searching.
std::string helpPlainText(const HelpTopic& topic);

// Case-insensitive (ASCII letters) search; an empty query matches everything.
bool helpTopicMatches(const HelpTopic& topic, const std::string& query);

struct HelpRtfStyle {
    std::string font = "Segoe UI";
    std::string codeFont = "Consolas";
    int charset = 0;            // of `font`: 128 for a Japanese font, so kana and kanji use it
    int sizeHalfPoints = 21;    // body text (10.5 pt)
    unsigned text = 0x1F1F1F;   // 0xRRGGBB
    unsigned heading = 0x1F1F1F;
    unsigned note = 0x5A5A5A;
    unsigned accent = 0x0067C0; // warning bar and table terms
    unsigned code = 0x1F1F1F;
};

// RTF for one topic. Non-ASCII text is written as \uN escapes, so the result is
// plain ASCII.
std::string helpToRtf(const HelpTopic& topic, const HelpRtfStyle& style);

}  // namespace mm
