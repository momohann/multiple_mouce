// Optional features. The setup lets the user choose which ones to install; the
// portable (zip) version has all of them. Installed features can still be turned
// off on the "機能" page (GlobalSettings::disabledFeatures). A feature that is not
// installed or turned off is hidden in the settings window and ignored by the engine.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "core/Settings.h"

namespace mm {

enum class Feature : int {
    // maintenance / troubleshooting
    Diagnostics,      // diagnostic report (zip)
    DeviceTest,       // device test window
    Updates,          // update check / update from a file
    Backup,           // settings backup and restore
    // pointer operation
    ButtonMapping,    // per device button remapping
    Gestures,         // mouse gestures
    ScrollInvert,     // natural scrolling
    Autoscroll,       // middle button autoscroll
    ScreenEdges,      // wrap / sticky display edges
    CurveEditor,      // acceleration curve editor
    Gather,           // gather / summon pointers
    // collaboration / presentation
    ViewOnly,         // pointers that cannot click
    Annotation,       // drawing on the screen
    Spotlight,        // spotlight and magnifier
    Priority,         // priority ("teacher") pointer
    KeyboardPairing,  // keyboard <-> pointer pairing (experimental)
    OwnerIndicator,   // who owns the real cursor, converted / dropped clicks
    // pen / touch / gamepad
    PenPressure,      // pressure sized pen pointer, eraser look
    PenPriority,      // pen first: dim / block mouse pointers
    TouchOptions,     // per finger pointers, palm rejection
    Gamepad,          // gamepad as a pointer
    // accessibility
    AutoHide,         // hide pointers after idling
    DwellClick,       // click by resting the pointer
    ClickSounds,      // click sound per pointer
    // other
    Profiles,         // named settings sets
    AppProfiles,      // automatic profile per application
    CaptureHide,      // hide pointers from screen recordings
    // automation
    Macros,           // auto clicker, macros, drag lock, precision button (per pointer)
    Count
};
inline constexpr int kFeatureCount = static_cast<int>(Feature::Count);

enum class FeatureGroup { Maintenance, Pointer, Collaboration, PenTouch, Accessibility, Other, Automation };

struct FeatureInfo {
    Feature id;
    const char* key;  // stable id used in files and on the command line
    FeatureGroup group;
    const char* nameJa;
    const char* nameEn;
    const char* descJa;
    const char* descEn;
    bool defaultOn;     // pre-selected in the setup
    bool experimental;
};

const FeatureInfo& featureInfo(Feature f);
const FeatureInfo* featureByKey(std::string_view key);
const char* groupName(FeatureGroup g, bool english);

// ---- what this copy has (set once at startup, before the engine starts)
void setInstalledFeatures(const std::vector<Feature>& features);
void setAllFeaturesInstalled();
bool featureInstalled(Feature f);
// True when every feature is installed (the portable version).
bool allFeaturesInstalled();

// Installed and not turned off by the user.
bool featureOn(const GlobalSettings& g, Feature f);
void setFeatureDisabled(GlobalSettings& g, Feature f, bool disabled);

// ---- install manifest written by the setup next to MultiMouse.exe ("install.json")
struct InstallManifest {
    std::string version;
    std::vector<Feature> features;
    std::vector<std::string> components;  // "service", "english", "cleanup", "startmenu", "desktop", "autostart"
    std::string scope;                    // "machine" | "user"
    // Keys of every feature the setup offered (so an update can tell which features
    // are new since then and pre-select them).
    std::vector<std::string> offered;
    bool hasComponent(std::string_view c) const;
};
std::string serializeInstallManifest(const InstallManifest& m);
bool parseInstallManifest(std::string_view text, InstallManifest& out);
// "gestures,annotation" -> features (unknown keys are ignored).
std::vector<Feature> parseFeatureList(std::string_view list);
std::string joinFeatureList(const std::vector<Feature>& features);
std::vector<Feature> defaultFeatureSelection();
// Keys of all features of this version (InstallManifest::offered).
std::vector<std::string> allFeatureKeys();
// Features to install when updating `previous`: what was installed, plus the
// features this version added since then that are on by default.
std::vector<Feature> featuresAfterUpdate(const InstallManifest& previous);

}  // namespace mm
