#include "core/DeviceId.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace mm {

std::string toLowerAscii(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

std::string makeDeviceKey(const std::string& devicePath) {
    std::string k = toLowerAscii(devicePath);
    for (const char* prefix : {"\\\\?\\", "\\??\\", "\\\\.\\"}) {
        std::string p(prefix);
        if (k.rfind(p, 0) == 0) {
            k.erase(0, p.size());
            break;
        }
    }
    // Drop the trailing interface class GUID ("#{...}").
    size_t g = k.rfind("#{");
    if (g != std::string::npos && !k.empty() && k.back() == '}') k.erase(g);
    return k;
}

namespace {

bool parseHex(const std::string& s, size_t pos, size_t count, uint32_t& out) {
    if (pos + count > s.size()) return false;
    uint32_t v = 0;
    for (size_t i = 0; i < count; ++i) {
        char c = s[pos + i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
        else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
        else return false;
    }
    out = v;
    return true;
}

// Returns the hardware-id segment ("vid_046d&pid_c077&mi_00") of a key.
std::string hardwareSegment(const std::string& key) {
    size_t a = key.find('#');
    if (a == std::string::npos) return key;
    size_t b = key.find('#', a + 1);
    return key.substr(a + 1, b == std::string::npos ? std::string::npos : b - a - 1);
}

}  // namespace

DeviceIdentity parseDeviceIdentity(const std::string& pathOrKey) {
    DeviceIdentity id;
    id.key = makeDeviceKey(pathOrKey);
    std::string seg = hardwareSegment(id.key);

    uint32_t v = 0;
    size_t p = seg.find("vid_");
    if (p != std::string::npos && parseHex(seg, p + 4, 4, v)) {
        id.vid = static_cast<uint16_t>(v);
    } else if ((p = seg.find("vid&")) != std::string::npos && parseHex(seg, p + 4, 8, v)) {
        id.vid = static_cast<uint16_t>(v & 0xFFFF);
    }
    p = seg.find("pid_");
    if (p != std::string::npos && parseHex(seg, p + 4, 4, v)) {
        id.pid = static_cast<uint16_t>(v);
    } else if ((p = seg.find("pid&")) != std::string::npos && parseHex(seg, p + 4, 4, v)) {
        id.pid = static_cast<uint16_t>(v);
    }

    std::string sub;
    p = seg.find("&mi_");
    if (p != std::string::npos && p + 6 <= seg.size()) sub += seg.substr(p + 1, 5);
    p = seg.find("&col");
    if (p != std::string::npos && p + 6 <= seg.size()) {
        if (!sub.empty()) sub += '&';
        sub += seg.substr(p + 1, 5);
    }
    id.subFunction = sub;
    return id;
}

std::optional<std::string> matchStoredKey(const DeviceIdentity& device,
                                          const std::vector<std::string>& storedKeys,
                                          const std::set<std::string>& keysInUse) {
    for (const auto& k : storedKeys) {
        if (k == device.key) return k;
    }
    if (!device.hasVidPid()) return std::nullopt;

    std::vector<std::string> candidates;
    for (const auto& k : storedKeys) {
        if (keysInUse.count(k)) continue;
        std::string base;
        int slot = 0;
        if (splitSlotKey(k, base, slot)) continue;  // slot keys follow their device
        if (k == kSyntheticDeviceKey) continue;
        DeviceIdentity other = parseDeviceIdentity(k);
        if (other.vid == device.vid && other.pid == device.pid &&
            other.subFunction == device.subFunction) {
            candidates.push_back(k);
        }
    }
    if (candidates.empty()) return std::nullopt;
    std::sort(candidates.begin(), candidates.end());
    return candidates.front();
}

std::string makeSlotKey(const std::string& deviceKey, int slot) {
    return deviceKey + "@" + std::to_string(slot);
}

bool splitSlotKey(const std::string& key, std::string& deviceKey, int& slot) {
    size_t at = key.rfind('@');
    if (at == std::string::npos || at + 1 >= key.size()) return false;
    int v = 0;
    for (size_t i = at + 1; i < key.size(); ++i) {
        char c = key[i];
        if (c < '0' || c > '9') return false;
        v = v * 10 + (c - '0');
        if (v > 100000) return false;
    }
    deviceKey = key.substr(0, at);
    slot = v;
    return true;
}

std::string formatVidPid(const DeviceIdentity& id) {
    if (!id.hasVidPid()) return {};
    char buf[32];
    std::snprintf(buf, sizeof(buf), "VID_%04X PID_%04X", id.vid, id.pid);
    return buf;
}

}  // namespace mm
