#include "core/Lang.h"

#include <atomic>

namespace mm::lang {

namespace {
std::atomic<int> g_language{static_cast<int>(Language::Japanese)};
}

void setLanguage(Language l) { g_language = static_cast<int>(l); }
Language current() { return static_cast<Language>(g_language.load()); }

std::string unescape(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        if (c != '\\' || i + 1 >= s.size()) {
            out.push_back(c);
            continue;
        }
        char n = s[++i];
        switch (n) {
            case 'n': out.push_back('\n'); break;
            case 't': out.push_back('\t'); break;
            case 'r': out.push_back('\r'); break;
            case '\\': out.push_back('\\'); break;
            case '"': out.push_back('"'); break;
            case '\'': out.push_back('\''); break;
            default:
                out.push_back('\\');
                out.push_back(n);
                break;
        }
    }
    return out;
}

std::vector<std::pair<std::string, std::string>> parseTable(std::string_view text, std::vector<int>* errors) {
    std::vector<std::pair<std::string, std::string>> out;
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF) {
        text.remove_prefix(3);
    }
    int lineNo = 0;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string_view::npos) end = text.size();
        std::string_view line = text.substr(pos, end - pos);
        pos = end + 1;
        ++lineNo;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.empty() || line[0] == '#') {
            if (end == text.size()) break;
            continue;
        }
        size_t tab = line.find('\t');
        if (tab == std::string_view::npos || tab == 0 || tab + 1 >= line.size() ||
            line.find('\t', tab + 1) != std::string_view::npos) {
            if (errors) errors->push_back(lineNo);
        } else {
            std::string key = unescape(line.substr(0, tab));
            std::string value = unescape(line.substr(tab + 1));
            bool replaced = false;
            for (auto& kv : out) {
                if (kv.first == key) {
                    kv.second = value;
                    replaced = true;
                    break;
                }
            }
            if (!replaced) out.emplace_back(std::move(key), std::move(value));
        }
        if (end == text.size()) break;
    }
    return out;
}

}  // namespace mm::lang
