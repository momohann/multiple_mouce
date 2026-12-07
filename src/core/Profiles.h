// Profiles (named settings sets) and per application rules (platform independent).
//
// The live settings (AppConfig::global / pointers) are what everything uses. The
// active profile mirrors them: switching stores the live settings into the profile
// that was active and loads the new one. A profile holds every pointer's settings
// and the behaviour part of the global settings; application-level settings
// (hotkeys, autostart, language, features, updates, profiles themselves) are shared
// by all profiles.
#pragma once

#include <string>
#include <vector>

#include "core/Json.h"
#include "core/Settings.h"

namespace mm {

json::Value captureProfile(const AppConfig& c);
// Pointers in `data` replace the live ones (others stay); profile global keys too.
void applyProfile(AppConfig& c, const json::Value& data);

const ProfileEntry* findProfile(const AppConfig& c, const std::string& name);
// Stores the live settings into the active profile (if any).
void syncActiveProfile(AppConfig& c);
// Switches to `name` (stores the current state first). False if it does not exist.
bool switchProfile(AppConfig& c, const std::string& name);
// Creates (or overwrites) `name` from the live settings and makes it active.
bool saveProfileAs(AppConfig& c, const std::string& name);
bool deleteProfile(AppConfig& c, const std::string& name);
bool renameProfile(AppConfig& c, const std::string& from, const std::string& to);

// First rule matching the window: process compared case-insensitively (".exe"
// optional), title "contains" case-insensitively. Rules naming a missing profile
// are skipped.
const AppRule* matchAppRule(const AppConfig& c, const std::string& process, const std::string& title);

// The global settings keys a profile carries.
const std::vector<std::string>& profileGlobalKeys();

}  // namespace mm
