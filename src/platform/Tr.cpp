#include "platform/Tr.h"

#include <unordered_map>

#include "core/Lang.h"
#include "platform/ConfigStore.h"
#include "platform/Log.h"
#include "platform/Win.h"

namespace mm {

namespace {
// Filled once at startup (before other threads run) and only read afterwards.
std::unordered_map<std::wstring, std::wstring> g_table;
bool g_english = false;

std::wstring exeDir() {
    std::wstring exe = exePath();
    size_t slash = exe.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring(L".") : exe.substr(0, slash);
}
}  // namespace

const wchar_t* tr(const wchar_t* ja) {
    if (!g_english || !ja) return ja;
    auto it = g_table.find(ja);
    return it == g_table.end() ? ja : it->second.c_str();
}

std::wstring trf(const wchar_t* ja, std::initializer_list<std::wstring> args) {
    std::wstring f = tr(ja);
    std::wstring out;
    out.reserve(f.size() + 32);
    for (size_t i = 0; i < f.size(); ++i) {
        if (f[i] == L'%' && i + 1 < f.size() && f[i + 1] >= L'1' && f[i + 1] <= L'9') {
            size_t n = static_cast<size_t>(f[i + 1] - L'1');
            if (n < args.size()) out += *(args.begin() + n);
            ++i;
            continue;
        }
        out += f[i];
    }
    return out;
}

std::wstring englishTablePath() { return exeDir() + L"\\lang\\en.txt"; }

bool englishAvailable() { return GetFileAttributesW(englishTablePath().c_str()) != INVALID_FILE_ATTRIBUTES; }

namespace {
bool wantEnglish(const std::string& setting) {
    if (setting == "en" || setting == "ja") return setting == "en";
    return PRIMARYLANGID(GetUserDefaultUILanguage()) != LANG_JAPANESE;
}

bool loadTable(const std::string& text) {
    std::vector<int> errors;
    for (auto& [ja, en] : lang::parseTable(text, &errors)) g_table[widen(ja)] = widen(en);
    if (!errors.empty()) logf("lang\\en.txt: %zu malformed lines (first: %d)", errors.size(), errors.front());
    return !g_table.empty();
}

void choose(bool english) {
    g_english = english;
    lang::setLanguage(english ? lang::Language::English : lang::Language::Japanese);
}
}  // namespace

bool initLanguage(const std::string& setting) {
    bool want = wantEnglish(setting);
    g_table.clear();
    bool loaded = false;
    if (want) {
        std::string text;
        loaded = readWholeFile(englishTablePath(), text) && loadTable(text);
    }
    choose(want && loaded);
    return !(setting == "en" && !loaded);
}

void initLanguageFromText(const std::string& setting, const std::string& table) {
    g_table.clear();
    choose(wantEnglish(setting) && loadTable(table));
}

}  // namespace mm
