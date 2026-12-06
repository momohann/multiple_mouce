// Version numbers and the update manifest (platform independent).
#pragma once

#include <string>
#include <string_view>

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
//                   "sha256":"<64 hex>","notes":"..."}
struct UpdateManifest {
    std::string version;
    std::string url;
    std::string sha256;  // lower case hex
    std::string notes;
};
// False when the JSON is invalid or version / url / sha256 are missing or malformed.
// Only https URLs are accepted.
bool parseUpdateManifest(std::string_view json, UpdateManifest& out);

}  // namespace mm
