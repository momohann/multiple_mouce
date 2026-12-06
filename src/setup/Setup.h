// MultiMouse setup (MultiMouse-Setup.exe): installs MultiMouse with the features and
// components the user picks, registers it in "Apps & features", changes the choice
// later ("--modify"), updates it ("--update") and removes it ("--uninstall").
//
// Everything the setup installs is embedded in it as resources (see
// res/setup_payload.rc.in), so it works offline. A feature is "installed" by
// listing it in install.json next to MultiMouse.exe; components are files or
// registrations (the helper service, the English UI table, the cleanup tool,
// shortcuts, autostart).
//
// The setup runs as the user. Machine wide steps (Program Files, HKLM, shortcuts for
// all users, the helper service) are done by a second copy started with the UAC
// prompt ("--elevated <step>"), so per-user steps (autostart, the user's own
// settings) always reach the user who runs the setup, even when an administrator
// approves the prompt for a standard user.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "core/Features.h"
#include "platform/Win.h"

namespace mm::setup {

inline constexpr const wchar_t* kAppExe = L"MultiMouse.exe";
inline constexpr const wchar_t* kSetupCopy = L"MultiMouseSetup.exe";
inline constexpr const wchar_t* kManifestFile = L"install.json";

// Components (InstallManifest::components).
inline constexpr const char* kCompService = "service";
inline constexpr const char* kCompEnglish = "english";
inline constexpr const char* kCompCleanup = "cleanup";
inline constexpr const char* kCompStartMenu = "startmenu";
inline constexpr const char* kCompDesktop = "desktop";
inline constexpr const char* kCompAutostart = "autostart";

struct ComponentInfo {
    const char* key;
    std::wstring name;  // in the user interface language
    std::wstring description;
    bool defaultOn;
    bool shortcut;  // "shortcuts and startup" group (else "additional components")
};
std::vector<ComponentInfo> components();

// What to install.
struct Plan {
    bool machine = true;  // all users (Program Files) or only this user
    std::wstring dir;
    std::vector<Feature> features;
    std::vector<std::string> components;
    // Uninstall: also the settings and logs (of every user, for all users installs).
    bool removeData = false;
    bool has(const char* component) const;
    void set(const char* component, bool on);
    InstallManifest manifest() const;
};

std::wstring defaultDir(bool machine);
Plan defaultPlan(bool machine);

// An installation found in "Apps & features" (or a folder with install.json).
struct Existing {
    bool found = false;
    bool machine = true;
    std::wstring dir;
    std::wstring version;
    bool hasManifest = false;
    InstallManifest manifest;
};
Existing findExisting();
// The plan that keeps an installation as it is (updating it to this version).
Plan planFor(const Existing& e);

// ---------------------------------------------------------------- results
enum Result : DWORD {
    kOk = 0,
    kCancelled = 1,
    kFilesFailed = 10,
    kRegistryFailed = 11,
    kServiceFailed = 12,
    kBadArguments = 13,
    kNotElevated = 14,
    kElevationRefused = 15,
    kAppStillRunning = 16,
    kNotInstalled = 17,
    kServiceLeft = 18,  // uninstalled, but the helper service (lock screen) could not be removed
};
std::wstring describe(DWORD result);

using Progress = std::function<void(const std::wstring& text)>;

// ---------------------------------------------------------------- steps
// Asks every running MultiMouse of this user to quit; ends the ones that do not.
DWORD closeRunningApp();
bool serviceInstalled();

// Done by the elevated copy for "all users", in this process for "only me".
DWORD installFiles(const Plan& plan, const Progress& progress);
DWORD registerUninstall(const Plan& plan);
DWORD createShortcuts(const Plan& plan);
// Installs, updates or removes the helper service as the plan says (elevated).
// `userConfig` is the settings file of the user who runs the setup.
DWORD applyService(const Plan& plan, const std::wstring& userConfig);
DWORD removeService(const std::wstring& dir);
// Removes what installFiles / registerUninstall / createShortcuts made.
DWORD removeInstallation(bool machine, const std::wstring& dir);

// Per user (never elevated).
void applyAutostart(const Plan& plan);
// "MultiMouse.exe --uninstall --quiet --keep-service": the user's part of removing
// MultiMouse (stops it, restores the mouse settings, autostart, its records).
DWORD runAppUninstall(const std::wstring& dir, bool machine, bool removeSettings);
// Starts MultiMouse as the signed-in user (also when the setup runs elevated).
bool launchApp(const std::wstring& dir);

// ---------------------------------------------------------------- elevation
// Runs "<this exe> --elevated <step> ..." with the UAC prompt and waits for it.
// Runs the step in this process when it is elevated already.
DWORD runElevatedStep(HWND owner, const std::wstring& step, const Plan& plan, const std::wstring& userConfig);
// Entry of the elevated copy.
DWORD elevatedMain(const std::vector<std::wstring>& args);

// ---------------------------------------------------------------- whole operations
// The work behind the wizard and the silent modes. They report progress, never
// show windows, and return a Result.
DWORD doInstall(HWND owner, const Plan& plan, const Existing& existing, const Progress& progress);
DWORD doUninstall(HWND owner, const Existing& existing, bool removeSettings, const Progress& progress);

// Helpers shared with the window code.
std::wstring userConfigPath();
std::wstring joinComponents(const std::vector<std::string>& list);
std::vector<std::string> splitComponents(const std::string& list);
bool sameFile(const std::wstring& a, const std::wstring& b);
std::wstring tempDir();
// Removes the temporary copy of MultiMouse.exe some steps extract.
void cleanupTemp();

}  // namespace mm::setup
