#include "platform/Maintenance.h"

#include <winhttp.h>

#include <algorithm>
#include <cstdio>

#include "platform/ConfigStore.h"
#include "platform/Log.h"
#include "platform/Tr.h"

#ifndef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
#define WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY 4
#endif

namespace mm::maintenance {

namespace {
uint64_t fileTime(const FILETIME& ft) {
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

std::string regString(HKEY root, const wchar_t* key, const wchar_t* value) {
    wchar_t buf[256] = {};
    DWORD size = sizeof(buf);
    if (RegGetValueW(root, key, value, RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS) return {};
    return narrow(std::wstring(buf));
}

DWORD regDword(HKEY root, const wchar_t* key, const wchar_t* value) {
    DWORD v = 0, size = sizeof(v);
    if (RegGetValueW(root, key, value, RRF_RT_REG_DWORD, nullptr, &v, &size) != ERROR_SUCCESS) return 0;
    return v;
}
}  // namespace

// ---------------------------------------------------------------- backups

std::wstring backupDir() {
    std::wstring dir = appDataDir() + L"\\backups";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

std::vector<BackupFile> listBackups() {
    std::vector<BackupFile> out;
    std::wstring dir = backupDir();
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((dir + L"\\config-*.json").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        out.push_back({dir + L"\\" + fd.cFileName, fd.cFileName, fileTime(fd.ftLastWriteTime)});
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    // Names carry the time; sort by name (then time) so restores of old files keep order.
    std::sort(out.begin(), out.end(), [](const BackupFile& a, const BackupFile& b) {
        return a.name != b.name ? a.name > b.name : a.time > b.time;
    });
    return out;
}

void pruneBackups(int keep) {
    if (keep < 0) keep = 0;
    std::vector<BackupFile> all = listBackups();
    for (size_t i = static_cast<size_t>(keep); i < all.size(); ++i) DeleteFileW(all[i].path.c_str());
}

std::wstring backupSettings(const std::wstring& configPath, int keep, bool force) {
    std::string data;
    if (!readWholeFile(configPath, data) || data.empty()) return {};
    if (!force) {
        if (keep <= 0) return {};
        std::vector<BackupFile> all = listBackups();
        std::string newest;
        if (!all.empty() && readWholeFile(all.front().path, newest) && newest == data) return {};
    }
    std::wstring path = backupDir() + L"\\config-" + widen(localTimeStamp()) + L".json";
    for (int i = 2; GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES && i < 100; ++i) {
        path = backupDir() + L"\\config-" + widen(localTimeStamp()) + L"-" + std::to_wstring(i) + L".json";
    }
    if (!writeFileAtomic(path, data)) return {};
    pruneBackups(std::max(keep, force ? 1 : 0));
    logf("settings backed up to %s", narrow(path).c_str());
    return path;
}

// ---------------------------------------------------------------- installation

std::wstring programDir() {
    std::wstring exe = exePath();
    size_t slash = exe.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring(L".") : exe.substr(0, slash);
}

bool readInstallManifest(InstallManifest& out) {
    std::string text;
    if (!readWholeFile(programDir() + L"\\install.json", text)) return false;
    return parseInstallManifest(text, out);
}

std::wstring installedSetupPath() {
    std::wstring p = programDir() + L"\\MultiMouseSetup.exe";
    return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES ? p : std::wstring();
}

void loadInstalledFeatures() {
    InstallManifest m;
    if (readInstallManifest(m)) {
        setInstalledFeatures(m.features);
        logf("install.json: %zu features installed", m.features.size());
    } else {
        setAllFeaturesInstalled();
    }
}

// ---------------------------------------------------------------- files

bool readFileShared(const std::wstring& path, std::string& out, size_t maxBytes) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    GetFileSizeEx(h, &size);
    size_t n = static_cast<size_t>(std::min<long long>(size.QuadPart, static_cast<long long>(maxBytes)));
    // Logs: keep the end, which has the latest entries.
    if (static_cast<long long>(n) < size.QuadPart) {
        LARGE_INTEGER pos;
        pos.QuadPart = size.QuadPart - static_cast<long long>(n);
        SetFilePointerEx(h, pos, nullptr, FILE_BEGIN);
    }
    out.assign(n, '\0');
    DWORD read = 0;
    bool ok = n == 0 || ReadFile(h, out.data(), static_cast<DWORD>(n), &read, nullptr);
    out.resize(read);
    CloseHandle(h);
    return ok;
}

bool writeFile(const std::wstring& path, const std::string& data) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool ok = data.empty() || (WriteFile(h, data.data(), static_cast<DWORD>(data.size()), &written, nullptr) &&
                               written == data.size());
    CloseHandle(h);
    if (!ok) DeleteFileW(path.c_str());
    return ok;
}

// ---------------------------------------------------------------- network

bool httpsGet(const std::wstring& url, std::string& out, std::wstring& error, size_t maxBytes) {
    out.clear();
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256] = {}, path[2048] = {}, extra[2048] = {};
    uc.lpszHostName = host;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 2048;
    uc.lpszExtraInfo = extra;
    uc.dwExtraInfoLength = 2048;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) {
        error = tr(L"URL の形式が正しくありません。");
        return false;
    }
    if (uc.nScheme != INTERNET_SCHEME_HTTPS) {
        error = tr(L"https:// で始まる URL だけを使えます。");
        return false;
    }
    HINTERNET session = WinHttpOpen(L"MultiMouse-Update", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                    WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        session = WinHttpOpen(L"MultiMouse-Update", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                              WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (!session) {
        error = tr(L"通信を開始できませんでした。");
        return false;
    }
    WinHttpSetTimeouts(session, 15000, 15000, 20000, 60000);
    bool ok = false;
    HINTERNET connect = WinHttpConnect(session, host, uc.nPort, 0);
    HINTERNET request = nullptr;
    std::wstring object = std::wstring(path) + extra;
    if (connect) {
        request = WinHttpOpenRequest(connect, L"GET", object.c_str(), nullptr, WINHTTP_NO_REFERER,
                                     WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    }
    if (request && WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(request, nullptr)) {
        DWORD status = 0, size = sizeof(status);
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                            &status, &size, WINHTTP_NO_HEADER_INDEX);
        if (status != 200) {
            error = trf(L"サーバーがエラーを返しました（HTTP %1）。", {std::to_wstring(status)});
        } else {
            ok = true;
            for (;;) {
                DWORD avail = 0;
                if (!WinHttpQueryDataAvailable(request, &avail)) {
                    ok = false;
                    error = tr(L"ダウンロード中に接続が切れました。");
                    break;
                }
                if (avail == 0) break;
                if (out.size() + avail > maxBytes) {
                    ok = false;
                    error = tr(L"ファイルが大きすぎます。");
                    break;
                }
                size_t at = out.size();
                out.resize(at + avail);
                DWORD read = 0;
                if (!WinHttpReadData(request, out.data() + at, avail, &read)) {
                    ok = false;
                    error = tr(L"ダウンロード中に接続が切れました。");
                    break;
                }
                out.resize(at + read);
            }
        }
    } else if (error.empty()) {
        error = trf(L"接続できませんでした（エラー %1）。", {std::to_wstring(GetLastError())});
    }
    if (request) WinHttpCloseHandle(request);
    if (connect) WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    if (!ok) out.clear();
    return ok;
}

// ---------------------------------------------------------------- system information

std::string windowsVersion() {
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    OSVERSIONINFOW vi{};
    vi.dwOSVersionInfoSize = sizeof(vi);
    if (HMODULE ntdll = GetModuleHandleW(L"ntdll.dll")) {
        if (auto fn = reinterpret_cast<RtlGetVersionFn>(
                reinterpret_cast<void*>(GetProcAddress(ntdll, "RtlGetVersion")))) {
            fn(&vi);
        }
    }
    const wchar_t* key = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    char buf[160];
    snprintf(buf, sizeof(buf), "Windows %lu.%lu.%lu.%lu", vi.dwMajorVersion, vi.dwMinorVersion, vi.dwBuildNumber,
             regDword(HKEY_LOCAL_MACHINE, key, L"UBR"));
    std::string s = buf;
    std::string display = regString(HKEY_LOCAL_MACHINE, key, L"DisplayVersion");
    std::string product = regString(HKEY_LOCAL_MACHINE, key, L"ProductName");
    if (!product.empty() || !display.empty()) s += " (" + product + (display.empty() ? "" : " " + display) + ")";
    return s;
}

std::string localTimeStamp() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    char buf[32];
    snprintf(buf, sizeof(buf), "%04u%02u%02u-%02u%02u%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    return buf;
}

}  // namespace mm::maintenance
