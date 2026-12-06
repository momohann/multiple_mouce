// Maintenance helpers: settings backups, install information, reading files that
// are still open (logs), https downloads for the update check, system information
// for the diagnostic report.
#pragma once

#include <string>
#include <vector>

#include "core/Features.h"
#include "platform/Win.h"

namespace mm::maintenance {

// ---- settings backups: %APPDATA%\MultiMouse\backups\config-YYYYMMDD-HHMMSS.json
struct BackupFile {
    std::wstring path;
    std::wstring name;
    uint64_t time = 0;  // FILETIME of the last write
};
std::wstring backupDir();
std::vector<BackupFile> listBackups();  // newest first
// Copies the settings file into the backup folder unless the newest backup already
// has the same content (always with `force`), then keeps the `keep` newest backups.
// Returns the new file, or "" when none was written.
std::wstring backupSettings(const std::wstring& configPath, int keep, bool force);
void pruneBackups(int keep);

// ---- the installation
std::wstring programDir();                  // folder of MultiMouse.exe
bool readInstallManifest(InstallManifest& out);  // programDir\install.json (written by the setup)
std::wstring installedSetupPath();          // programDir\MultiMouseSetup.exe, "" when missing
// Applies install.json to the feature flags (no manifest = portable: every feature).
void loadInstalledFeatures();

// Reads a file that another handle may hold open for writing (log files).
bool readFileShared(const std::wstring& path, std::string& out, size_t maxBytes = 16u << 20);
bool writeFile(const std::wstring& path, const std::string& data);

// ---- network: GET over https only (WinHTTP, system proxy settings). `headers`
// ("Name: value") go to the URL's host only: a redirect to another host (or to http)
// is followed without them. `status` receives the final HTTP status (0 = no answer).
bool httpsGet(const std::wstring& url, std::string& out, std::wstring& error, size_t maxBytes = 64u << 20,
              const std::vector<std::wstring>& headers = {}, int* status = nullptr);

// ---- secrets kept in the settings file (the GitHub token): encrypted for this
// Windows user with DPAPI, hex encoded. "" when empty or on failure.
std::string protectSecret(const std::wstring& plain);
std::wstring unprotectSecret(const std::string& hex);

// ---- system information
std::string windowsVersion();   // "Windows 10.0.22631.4317 (23H2)"
std::string localTimeStamp();   // "20261205-153000"

}  // namespace mm::maintenance
