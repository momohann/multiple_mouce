#include "core/Profiles.h"

#include <algorithm>

#include "core/DeviceId.h"

namespace mm {

const std::vector<std::string>& profileGlobalKeys() {
    static const std::vector<std::string> kKeys = {
        "hideSystemCursor", "interaction", "hoverStickyMs", "crossPointerDoubleClickGuard", "syntheticAsPointer",
        "showDigitizerPointers", "alwaysShowNames", "annotateWidth", "annotateKeep", "spotlightRadius", "spotlightDim",
        "magnifierZoom", "magnifierSize", "priorityHoldMs", "ownerIndicator", "penDimsMice", "penDimOpacity",
        "penBlocksMouseClicks", "palmRejection", "touchAllFingers", "gamepadEnabled", "gamepadSpeed",
        "gamepadDeadzone", "keyboardPairing",
    };
    return kKeys;
}

json::Value captureProfile(const AppConfig& c) {
    json::Value all = toJson(c.global);
    json::Value g = json::Value::object();
    for (const auto& k : profileGlobalKeys()) {
        if (const json::Value* v = all.find(k)) g.set(k, *v);
    }
    json::Value pointers = json::Value::object();
    for (const auto& [key, p] : c.pointers) pointers.set(key, toJson(p));
    json::Value data = json::Value::object();
    data.set("global", g);
    data.set("pointers", pointers);
    return data;
}

void applyProfile(AppConfig& c, const json::Value& data) {
    json::Value all = toJson(c.global);
    const json::Value& g = data["global"];
    for (const auto& k : profileGlobalKeys()) {
        if (const json::Value* v = g.find(k)) all.set(k, *v);
    }
    c.global = globalFromJson(all);
    for (const auto& [key, v] : data["pointers"].asObject()) {
        if (key.empty() || !v.isObject()) continue;
        PointerSettings p = pointerFromJson(v);
        auto it = c.pointers.find(key);
        if (it != c.pointers.end()) {
            // Device information is kept current by the engine, not by profiles.
            p.product = it->second.product;
            p.kind = it->second.kind;
        }
        c.pointers[key] = p;
    }
}

const ProfileEntry* findProfile(const AppConfig& c, const std::string& name) {
    for (const auto& p : c.profiles) {
        if (p.name == name) return &p;
    }
    return nullptr;
}

void syncActiveProfile(AppConfig& c) {
    if (c.global.activeProfile.empty()) return;
    for (auto& p : c.profiles) {
        if (p.name == c.global.activeProfile) p.data = captureProfile(c);
    }
}

bool switchProfile(AppConfig& c, const std::string& name) {
    const ProfileEntry* target = findProfile(c, name);
    if (!target) return false;
    if (c.global.activeProfile == name) return true;
    syncActiveProfile(c);
    json::Value data = findProfile(c, name)->data;  // copy: syncActiveProfile may not touch it, but be safe
    applyProfile(c, data);
    c.global.activeProfile = name;
    return true;
}

bool saveProfileAs(AppConfig& c, const std::string& name) {
    if (name.empty() || name.size() > 100) return false;
    json::Value data = captureProfile(c);
    bool found = false;
    for (auto& p : c.profiles) {
        if (p.name == name) {
            p.data = data;
            found = true;
        }
    }
    if (!found) c.profiles.push_back({name, data});
    c.global.activeProfile = name;
    return true;
}

bool deleteProfile(AppConfig& c, const std::string& name) {
    auto it = std::find_if(c.profiles.begin(), c.profiles.end(), [&](const ProfileEntry& p) { return p.name == name; });
    if (it == c.profiles.end()) return false;
    c.profiles.erase(it);
    if (c.global.activeProfile == name) c.global.activeProfile.clear();
    if (c.global.ruleFallbackProfile == name) c.global.ruleFallbackProfile.clear();
    c.appRules.erase(std::remove_if(c.appRules.begin(), c.appRules.end(),
                                    [&](const AppRule& r) { return r.profile == name; }),
                     c.appRules.end());
    return true;
}

bool renameProfile(AppConfig& c, const std::string& from, const std::string& to) {
    if (to.empty() || to.size() > 100 || findProfile(c, to)) return false;
    bool found = false;
    for (auto& p : c.profiles) {
        if (p.name == from) {
            p.name = to;
            found = true;
        }
    }
    if (!found) return false;
    if (c.global.activeProfile == from) c.global.activeProfile = to;
    if (c.global.ruleFallbackProfile == from) c.global.ruleFallbackProfile = to;
    for (auto& r : c.appRules) {
        if (r.profile == from) r.profile = to;
    }
    return true;
}

namespace {
std::string stripExe(std::string s) {
    s = toLowerAscii(s);
    if (s.size() > 4 && s.compare(s.size() - 4, 4, ".exe") == 0) s.resize(s.size() - 4);
    return s;
}
}  // namespace

const AppRule* matchAppRule(const AppConfig& c, const std::string& process, const std::string& title) {
    std::string proc = stripExe(process);
    std::string lowTitle = toLowerAscii(title);
    for (const auto& r : c.appRules) {
        if (!findProfile(c, r.profile)) continue;
        if (!r.process.empty() && stripExe(r.process) != proc) continue;
        if (!r.titleContains.empty() && lowTitle.find(toLowerAscii(r.titleContains)) == std::string::npos) continue;
        if (r.process.empty() && r.titleContains.empty()) continue;
        return &r;
    }
    return nullptr;
}

}  // namespace mm
