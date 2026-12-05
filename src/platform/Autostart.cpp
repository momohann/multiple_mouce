#include "platform/Autostart.h"

#include <vector>

#include "platform/Log.h"
#include "platform/SecureDesktop.h"
#include "platform/Win.h"

namespace mm::autostart {

namespace {
constexpr const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr const wchar_t* kValue = L"MultiMouse";
constexpr const wchar_t* kAppKey = L"Software\\MultiMouse";
constexpr const wchar_t* kLauncherValue = L"LauncherPath";

std::wstring readString(const wchar_t* key, const wchar_t* value) {
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, key, value, RRF_RT_REG_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS ||
        size < sizeof(wchar_t)) {
        return {};
    }
    std::vector<wchar_t> buf(size / sizeof(wchar_t) + 1);
    if (RegGetValueW(HKEY_CURRENT_USER, key, value, RRF_RT_REG_SZ, nullptr, buf.data(), &size) != ERROR_SUCCESS) {
        return {};
    }
    return buf.data();
}

bool fileExists(const std::wstring& path) {
    DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

bool samePath(const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) == 0; }

bool writeRun(const std::wstring& exe) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS) return false;
    std::wstring cmd = L"\"" + exe + L"\" --autostart";
    LONG r = RegSetValueExW(key, kValue, 0, REG_SZ, reinterpret_cast<const BYTE*>(cmd.c_str()),
                            static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
    return r == ERROR_SUCCESS;
}
}  // namespace

bool isEnabled() {
    DWORD size = 0;
    return RegGetValueW(HKEY_CURRENT_USER, kRunKey, kValue, RRF_RT_REG_SZ, nullptr, nullptr, &size) == ERROR_SUCCESS;
}

bool setEnabled(bool enabled) {
    if (enabled) return writeRun(preferredExe());
    return remove();
}

bool remove() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS) return false;
    LONG r = RegDeleteValueW(key, kValue);
    RegCloseKey(key);
    return r == ERROR_SUCCESS || r == ERROR_FILE_NOT_FOUND;
}

void rememberLauncher(const std::wstring& exe) {
    if (exe.empty() || samePath(exe, secure_desktop::installedExe())) return;
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kAppKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) !=
        ERROR_SUCCESS) {
        return;
    }
    RegSetValueExW(key, kLauncherValue, 0, REG_SZ, reinterpret_cast<const BYTE*>(exe.c_str()),
                   static_cast<DWORD>((exe.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
}

std::wstring preferredExe() {
    std::wstring self = exePath();
    if (!samePath(self, secure_desktop::installedExe())) return self;
    std::wstring launcher = readString(kAppKey, kLauncherValue);
    if (!launcher.empty() && !samePath(launcher, self) && fileExists(launcher)) return launcher;
    return self;
}

void repairTarget() {
    std::wstring cmd = readString(kRunKey, kValue);
    if (cmd.empty()) return;
    std::wstring installed = secure_desktop::installedExe();
    std::wstring lowerCmd = cmd, lowerInstalled = installed;
    for (auto& c : lowerCmd) c = static_cast<wchar_t>(towlower(c));
    for (auto& c : lowerInstalled) c = static_cast<wchar_t>(towlower(c));
    if (lowerCmd.find(lowerInstalled) == std::wstring::npos) return;
    std::wstring target = preferredExe();
    if (samePath(target, installed)) return;
    if (writeRun(target)) logf("autostart: now starts the user's copy instead of the service's copy");
}

}  // namespace mm::autostart
