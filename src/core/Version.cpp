#include "core/Version.h"

#include "core/Json.h"

namespace mm {

bool parseVersion(std::string_view s, Version& out) {
    size_t i = 0;
    if (i < s.size() && (s[i] == 'v' || s[i] == 'V')) ++i;
    int parts[3] = {0, 0, 0};
    int count = 0;
    while (count < 3) {
        if (i >= s.size() || s[i] < '0' || s[i] > '9') break;
        long v = 0;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
            v = v * 10 + (s[i] - '0');
            if (v > 1000000) return false;
            ++i;
        }
        parts[count++] = static_cast<int>(v);
        if (i < s.size() && s[i] == '.' && count < 3) {
            ++i;
            continue;
        }
        break;
    }
    if (count == 0) return false;
    out = {parts[0], parts[1], parts[2]};
    return true;
}

int compareVersions(const Version& a, const Version& b) {
    if (a.major != b.major) return a.major < b.major ? -1 : 1;
    if (a.minor != b.minor) return a.minor < b.minor ? -1 : 1;
    if (a.patch != b.patch) return a.patch < b.patch ? -1 : 1;
    return 0;
}

bool isNewerVersion(std::string_view candidate, std::string_view current) {
    Version a, b;
    if (!parseVersion(candidate, a)) return false;
    if (!parseVersion(current, b)) return true;
    return compareVersions(a, b) > 0;
}

bool parseUpdateManifest(std::string_view text, UpdateManifest& out) {
    json::ParseResult r = json::parse(text);
    if (!r.ok || !r.value.isObject()) return false;
    UpdateManifest m;
    m.version = r.value["version"].asString();
    m.url = r.value["url"].asString();
    m.sha256 = r.value["sha256"].asString();
    m.notes = r.value["notes"].asString();
    Version v;
    if (!parseVersion(m.version, v)) return false;
    if (m.url.rfind("https://", 0) != 0 || m.url.size() < 12) return false;
    if (m.sha256.size() != 64) return false;
    for (char& c : m.sha256) {
        if (c >= 'A' && c <= 'F') c = static_cast<char>(c - 'A' + 'a');
        bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        if (!hex) return false;
    }
    out = std::move(m);
    return true;
}

}  // namespace mm
