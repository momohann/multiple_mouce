#include "platform/Maintenance.h"

#include <wincrypt.h>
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

namespace {

struct HttpHandle {
    HINTERNET h = nullptr;
    explicit HttpHandle(HINTERNET v = nullptr) : h(v) {}
    HttpHandle(const HttpHandle&) = delete;
    HttpHandle& operator=(const HttpHandle&) = delete;
    ~HttpHandle() {
        if (h) WinHttpCloseHandle(h);
    }
};

bool sameHost(const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) == 0; }

}  // namespace

bool httpsGet(const std::wstring& firstUrl, std::string& out, std::wstring& error, size_t maxBytes,
              const std::vector<std::wstring>& headers, int* statusOut) {
    out.clear();
    if (statusOut) *statusOut = 0;
    HttpHandle session(WinHttpOpen(L"MultiMouse-Update", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                   WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session.h) {
        session.h = WinHttpOpen(L"MultiMouse-Update", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                                WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (!session.h) {
        error = tr(L"通信を開始できませんでした。");
        return false;
    }
    WinHttpSetTimeouts(session.h, 15000, 15000, 20000, 60000);
    std::wstring url = firstUrl;
    std::wstring firstHost;
    // Redirects are followed here, not by WinHTTP, so that the headers (a token) never
    // reach another host.
    for (int hop = 0; hop < 6; ++hop) {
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
        if (hop == 0) firstHost = host;
        bool withHeaders = !headers.empty() && sameHost(firstHost, host);
        HttpHandle connect(WinHttpConnect(session.h, host, uc.nPort, 0));
        std::wstring object = std::wstring(path) + extra;
        HttpHandle request(connect.h ? WinHttpOpenRequest(connect.h, L"GET", object.c_str(), nullptr, WINHTTP_NO_REFERER,
                                                          WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                                     : nullptr);
        if (!request.h) {
            error = trf(L"接続できませんでした（エラー %1）。", {std::to_wstring(GetLastError())});
            return false;
        }
        DWORD noRedirects = WINHTTP_DISABLE_REDIRECTS;
        WinHttpSetOption(request.h, WINHTTP_OPTION_DISABLE_FEATURE, &noRedirects, sizeof(noRedirects));
        if (withHeaders) {
            for (const auto& h : headers) {
                WinHttpAddRequestHeaders(request.h, h.c_str(), static_cast<DWORD>(-1L),
                                         WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
            }
        }
        if (!WinHttpSendRequest(request.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
            !WinHttpReceiveResponse(request.h, nullptr)) {
            error = trf(L"接続できませんでした（エラー %1）。", {std::to_wstring(GetLastError())});
            return false;
        }
        DWORD status = 0, size = sizeof(status);
        WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
        if (statusOut) *statusOut = static_cast<int>(status);
        if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
            wchar_t location[4096] = {};
            DWORD len = sizeof(location);
            if (!WinHttpQueryHeaders(request.h, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX, location, &len,
                                     WINHTTP_NO_HEADER_INDEX) ||
                location[0] == 0) {
                error = trf(L"サーバーがエラーを返しました（HTTP %1）。", {std::to_wstring(status)});
                return false;
            }
            url = location[0] == L'/' ? L"https://" + std::wstring(host) + location : std::wstring(location);
            continue;
        }
        if (status != 200) {
            error = trf(L"サーバーがエラーを返しました（HTTP %1）。", {std::to_wstring(status)});
            return false;
        }
        for (;;) {
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(request.h, &avail)) {
                error = tr(L"ダウンロード中に接続が切れました。");
                out.clear();
                return false;
            }
            if (avail == 0) break;
            if (out.size() + avail > maxBytes) {
                error = tr(L"ファイルが大きすぎます。");
                out.clear();
                return false;
            }
            size_t at = out.size();
            out.resize(at + avail);
            DWORD read = 0;
            if (!WinHttpReadData(request.h, out.data() + at, avail, &read)) {
                error = tr(L"ダウンロード中に接続が切れました。");
                out.clear();
                return false;
            }
            out.resize(at + read);
        }
        return true;
    }
    error = tr(L"転送先が多すぎます。");
    return false;
}

namespace {
const wchar_t kSecretEntropy[] = L"MultiMouse update token";
}

std::string protectSecret(const std::wstring& plain) {
    if (plain.empty()) return {};
    DATA_BLOB in{static_cast<DWORD>(plain.size() * sizeof(wchar_t)),
                 reinterpret_cast<BYTE*>(const_cast<wchar_t*>(plain.data()))};
    DATA_BLOB entropy{sizeof(kSecretEntropy), reinterpret_cast<BYTE*>(const_cast<wchar_t*>(kSecretEntropy))};
    DATA_BLOB outBlob{};
    if (!CryptProtectData(&in, L"MultiMouse", &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &outBlob)) {
        logf("protectSecret failed (%lu)", GetLastError());
        return {};
    }
    static const char* hex = "0123456789abcdef";
    std::string result;
    result.reserve(outBlob.cbData * 2);
    for (DWORD i = 0; i < outBlob.cbData; ++i) {
        result += hex[outBlob.pbData[i] >> 4];
        result += hex[outBlob.pbData[i] & 15];
    }
    LocalFree(outBlob.pbData);
    return result;
}

std::wstring unprotectSecret(const std::string& text) {
    if (text.empty() || text.size() % 2 != 0) return {};
    std::vector<BYTE> bytes(text.size() / 2);
    auto nibble = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (size_t i = 0; i < bytes.size(); ++i) {
        int hi = nibble(text[2 * i]), lo = nibble(text[2 * i + 1]);
        if (hi < 0 || lo < 0) return {};
        bytes[i] = static_cast<BYTE>(hi * 16 + lo);
    }
    DATA_BLOB in{static_cast<DWORD>(bytes.size()), bytes.data()};
    DATA_BLOB entropy{sizeof(kSecretEntropy), reinterpret_cast<BYTE*>(const_cast<wchar_t*>(kSecretEntropy))};
    DATA_BLOB outBlob{};
    // Fails for a settings file copied from another user or PC: the token is then unset.
    if (!CryptUnprotectData(&in, nullptr, &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &outBlob)) return {};
    std::wstring plain(reinterpret_cast<const wchar_t*>(outBlob.pbData), outBlob.cbData / sizeof(wchar_t));
    SecureZeroMemory(outBlob.pbData, outBlob.cbData);
    LocalFree(outBlob.pbData);
    return plain;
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
