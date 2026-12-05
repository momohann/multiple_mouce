#include "core/WindowRules.h"

#include <algorithm>

namespace mm {

namespace {
char fold(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }
}  // namespace

bool containsNoCase(const std::string& haystack, const std::string& needle) {
    if (needle.empty()) return true;
    auto it = std::search(haystack.begin(), haystack.end(), needle.begin(), needle.end(),
                          [](char a, char b) { return fold(a) == fold(b); });
    return it != haystack.end();
}

bool equalsNoCase(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (fold(a[i]) != fold(b[i])) return false;
    }
    return true;
}

bool windowMatchesRule(const WindowTargetSettings& rule, const std::string& exeName, const std::string& title) {
    if (rule.process.empty() && rule.titleContains.empty()) return false;
    if (!rule.process.empty() && !equalsNoCase(rule.process, exeName)) return false;
    return containsNoCase(title, rule.titleContains);
}

bool titleShowsTab(const std::string& windowTitle, const std::string& tabContains) {
    return containsNoCase(windowTitle, tabContains);
}

bool visibleWhileCursorHidden(HiddenCursorRule rule, const HiddenCursorFacts& f) {
    switch (rule) {
        case HiddenCursorRule::Always:
            return true;
        case HiddenCursorRule::Never:
            return !(f.usingWindowVisible && f.usingWindowHides) && !f.underPointerHides;
        case HiddenCursorRule::OtherWindow:
        default:
            if (f.usingWindowVisible) return !f.usingWindowHides;
            return !f.underPointerHides;
    }
}

}  // namespace mm
