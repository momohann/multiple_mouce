// Version numbers and the update manifest (platform independent).
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace mm {

struct Version {
    int major = 0;
    int minor = 0;
    int patch = 0;
};

// "0.4.0", "v0.4.1", "1.2" (missing parts are 0). Trailing text after the numbers
// ("0.4.0-beta") is ignored.
bool parseVersion(std::string_view s, Version& out);
int compareVersions(const Version& a, const Version& b);  // <0, 0, >0
// True when `candidate` is a valid version newer than `current`.
bool isNewerVersion(std::string_view candidate, std::string_view current);

// Update manifest: {"version":"0.4.1","url":"https://.../MultiMouse-Setup.exe",
//                   "sha256":"<64 hex>","notes":"...",
//                   "files":[{"path":"lang/en.txt","url":"https://...","sha256":"<64 hex>"}]}
// The setup branch's url is the setup; the portable branch's url is MultiMouse.exe,
// with the other files of the portable copy in "files" (paths relative to the exe).
struct UpdateFile {
    std::string path;    // "lang/en.txt": letters, digits, '.', '-', '_' and '/', no ".."
    std::string url;
    std::string sha256;
};
struct UpdateManifest {
    std::string version;
    std::string url;
    std::string sha256;  // lower case hex
    std::string notes;
    std::vector<UpdateFile> files;
};
// False when the JSON is invalid or version / url / sha256 (also of a file) are missing
// or malformed. Only https URLs are accepted.
bool parseUpdateManifest(std::string_view json, UpdateManifest& out);

// The GitHub branch a build is published on (by default the one this program came
// from: MM_UPDATE_REPO / MM_UPDATE_BRANCH). Its version.json is the update manifest.
struct GitHubBranch {
    std::string repo;    // "owner/name"
    std::string branch;  // "claude/win64-exe"
};
// "owner/name" of letters, digits, '.', '-', '_'; a branch name without spaces, "..",
// control characters or a leading '/'.
bool validGitHubBranch(const GitHubBranch& b);
// https://api.github.com/repos/<repo>/contents/<path>?ref=<branch>: read with
// "Accept: application/vnd.github.raw"; with a token this also works for a private
// repository.
std::string gitHubContentsUrl(const GitHubBranch& b, std::string_view path);
// https://raw.githubusercontent.com/<repo>/<branch>/<path> (public repositories).
std::string gitHubRawUrl(const GitHubBranch& b, std::string_view path);
// https://api.github.com/repos/<repo>/commits/<branch>: read with
// "Accept: application/vnd.github.sha", the answer is the id of the branch's newest
// commit. Files read at that commit (in place of the branch name) all come from the
// same moment: GitHub's caches of a branch can mix a new version.json with old files
// for a few minutes after it changes.
std::string gitHubHeadUrl(const GitHubBranch& b);
// The commit id in such an answer (40 hexadecimal digits, spaces around ignored), in
// lower case; "" for anything else.
std::string parseCommitId(std::string_view body);
// The path of a file in that branch when `url` points into it
// (raw.githubusercontent.com/<repo>/[refs/heads/]<branch>/<path> or
// github.com/<repo>/raw/<branch>/<path>); "" for anything else.
std::string gitHubPathInBranch(std::string_view url, const GitHubBranch& b);

}  // namespace mm
