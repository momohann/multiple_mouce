// User interface strings. The program is written with Japanese strings; with the
// English UI selected they are looked up in lang\en.txt next to the program (one
// "Japanese<TAB>English" pair per line, see core/Lang.h). A string without an entry
// stays Japanese. tests/test_main.cpp checks that every tr() / trf() literal has an
// entry in lang/en.txt.
#pragma once

#include <initializer_list>
#include <string>

namespace mm {

// The translation of `ja` (or `ja` itself). The pointer stays valid for the whole run.
const wchar_t* tr(const wchar_t* ja);
// tr() with "%1" .. "%9" replaced by `args`.
std::wstring trf(const wchar_t* ja, std::initializer_list<std::wstring> args);

// Chooses the language from the setting ("auto" | "ja" | "en") and loads the table.
// "auto" picks English when Windows' display language is not Japanese and the table
// is installed. Returns false when English was asked for but lang\en.txt is missing.
// Call once at startup, before any window is created.
bool initLanguage(const std::string& setting);
// The same choice with the table given as text (the setup carries it in its resources).
void initLanguageFromText(const std::string& setting, const std::string& table);
// lang\en.txt is installed next to the program.
bool englishAvailable();
std::wstring englishTablePath();

}  // namespace mm
