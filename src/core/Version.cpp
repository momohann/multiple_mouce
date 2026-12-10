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

namespace {

bool httpsUrl(const std::string& url) { return url.rfind("https://", 0) == 0 && url.size() >= 12; }

bool sha256Hex(std::string& h) {
    if (h.size() != 64) return false;
    for (char& c : h) {
        if (c >= 'A' && c <= 'F') c = static_cast<char>(c - 'A' + 'a');
        bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        if (!hex) return false;
    }
    return true;
}

bool safeRelativePath(const std::string& p) {
    if (p.empty() || p.size() > 120 || p.front() == '/' || p.back() == '/') return false;
    if (p.find("..") != std::string::npos || p.find("//") != std::string::npos) return false;
    for (char c : p) {
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' ||
                  c == '_' || c == '/';
        if (!ok) return false;
    }
    return true;
}

}  // namespace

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
    if (!httpsUrl(m.url) || !sha256Hex(m.sha256)) return false;
    const json::Value& files = r.value["files"];
    if (files.isArray()) {
        for (const json::Value& f : files.asArray()) {
            UpdateFile u{f["path"].asString(), f["url"].asString(), f["sha256"].asString()};
            if (!safeRelativePath(u.path) || !httpsUrl(u.url) || !sha256Hex(u.sha256)) return false;
            m.files.push_back(std::move(u));
        }
    }
    out = std::move(m);
    return true;
}

namespace {

bool repoChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' ||
           c == '_';
}

// Percent-encodes everything but unreserved characters and '/'.
std::string encodePath(std::string_view s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        bool keep = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
                    c == '.' || c == '_' || c == '~' || c == '/';
        if (keep) {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

bool lowerEquals(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = static_cast<char>(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = static_cast<char>(y - 'A' + 'a');
        if (x != y) return false;
    }
    return true;
}

// A relative file path inside a repository: no "..", ".", empty segments or queries.
bool safeRepoPath(std::string_view p) {
    if (p.empty() || p.front() == '/' || p.back() == '/') return false;
    size_t start = 0;
    while (start <= p.size()) {
        size_t end = p.find('/', start);
        if (end == std::string_view::npos) end = p.size();
        std::string_view seg = p.substr(start, end - start);
        if (seg.empty() || seg == "." || seg == "..") return false;
        for (char c : seg) {
            if (static_cast<unsigned char>(c) < 0x20 || c == '?' || c == '#' || c == '\\' || c == '%') return false;
        }
        start = end + 1;
    }
    return true;
}

}  // namespace

bool validGitHubBranch(const GitHubBranch& b) {
    size_t slash = b.repo.find('/');
    if (slash == std::string::npos || slash == 0 || slash + 1 >= b.repo.size()) return false;
    if (b.repo.find('/', slash + 1) != std::string::npos) return false;
    for (size_t i = 0; i < b.repo.size(); ++i) {
        if (i != slash && !repoChar(b.repo[i])) return false;
    }
    if (b.branch.empty() || b.branch.size() > 200 || b.branch.front() == '/' || b.branch.back() == '/') return false;
    if (b.branch.find("..") != std::string::npos || b.branch.find("//") != std::string::npos) return false;
    for (char c : b.branch) {
        auto u = static_cast<unsigned char>(c);
        if (u <= 0x20 || u == 0x7F || c == '~' || c == '^' || c == ':' || c == '?' || c == '*' || c == '[' ||
            c == '\\' || c == '#' || c == '%') {
            return false;
        }
    }
    return true;
}

std::string gitHubContentsUrl(const GitHubBranch& b, std::string_view path) {
    return "https://api.github.com/repos/" + b.repo + "/contents/" + encodePath(path) + "?ref=" + encodePath(b.branch);
}

std::string gitHubRawUrl(const GitHubBranch& b, std::string_view path) {
    return "https://raw.githubusercontent.com/" + b.repo + "/" + encodePath(b.branch) + "/" + encodePath(path);
}

std::string gitHubHeadUrl(const GitHubBranch& b) {
    return "https://api.github.com/repos/" + b.repo + "/commits/" + encodePath(b.branch);
}

std::string parseCommitId(std::string_view body) {
    auto space = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!body.empty() && space(body.front())) body.remove_prefix(1);
    while (!body.empty() && space(body.back())) body.remove_suffix(1);
    if (body.size() != 40) return {};
    std::string out;
    for (char c : body) {
        if (c >= 'A' && c <= 'F') c = static_cast<char>(c - 'A' + 'a');
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return {};
        out += c;
    }
    return out;
}

std::string gitHubPathInBranch(std::string_view url, const GitHubBranch& b) {
    if (!validGitHubBranch(b)) return {};
    constexpr std::string_view kHttps = "https://";
    if (url.substr(0, kHttps.size()) != kHttps) return {};
    url.remove_prefix(kHttps.size());
    size_t hostEnd = url.find('/');
    if (hostEnd == std::string_view::npos) return {};
    std::string_view host = url.substr(0, hostEnd);
    std::string_view rest = url.substr(hostEnd + 1);
    // Owner and repository names are not case sensitive on GitHub.
    if (rest.size() <= b.repo.size() || !lowerEquals(rest.substr(0, b.repo.size()), b.repo) ||
        rest[b.repo.size()] != '/') {
        return {};
    }
    rest.remove_prefix(b.repo.size() + 1);
    if (lowerEquals(host, "raw.githubusercontent.com")) {
        constexpr std::string_view kHeads = "refs/heads/";
        if (rest.substr(0, kHeads.size()) == kHeads) rest.remove_prefix(kHeads.size());
    } else if (lowerEquals(host, "github.com")) {
        constexpr std::string_view kRaw = "raw/";
        if (rest.substr(0, kRaw.size()) != kRaw) return {};
        rest.remove_prefix(kRaw.size());
    } else {
        return {};
    }
    if (rest.size() <= b.branch.size() || rest.substr(0, b.branch.size()) != b.branch || rest[b.branch.size()] != '/') {
        return {};
    }
    rest.remove_prefix(b.branch.size() + 1);
    if (!safeRepoPath(rest)) return {};
    return std::string(rest);
}

}  // namespace mm
