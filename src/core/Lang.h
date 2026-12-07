// User interface language (Japanese is built in, English comes from lang\en.txt).
// Platform independent: the table parser is unit tested; the Windows UI wraps its
// strings in ui::tr(), which looks them up in the loaded table.
#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mm::lang {

enum class Language { Japanese, English };

void setLanguage(Language l);
Language current();
inline bool english() { return current() == Language::English; }

// Parses a translation table: one "Japanese<TAB>English" pair per line, UTF-8,
// '#' starts a comment line, empty lines are ignored. "\n", "\t" and "\\" are
// unescaped on both sides. Malformed lines are reported in `errors` (1-based line
// numbers) and skipped; a later duplicate of a key replaces the earlier one.
std::vector<std::pair<std::string, std::string>> parseTable(std::string_view text,
                                                            std::vector<int>* errors = nullptr);

// Unescapes the C-like escapes used in string literals and in the table.
std::string unescape(std::string_view s);

}  // namespace mm::lang
