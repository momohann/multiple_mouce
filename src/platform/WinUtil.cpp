#include "platform/Win.h"

#include <shlobj.h>

#include <vector>

namespace mm {

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

std::string narrow(const wchar_t* w, size_t len) {
    if (!w || len == 0) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w, static_cast<int>(len), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, static_cast<int>(len), s.data(), n, nullptr, nullptr);
    return s;
}

std::string narrow(const std::wstring& w) { return narrow(w.data(), w.size()); }

std::wstring exePath() {
    std::vector<wchar_t> buf(MAX_PATH);
    while (true) {
        DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (n == 0) return {};
        if (n < buf.size()) return std::wstring(buf.data(), n);
        buf.resize(buf.size() * 2);
    }
}

namespace {
std::wstring knownFolderSubdir(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_CREATE, nullptr, &p)) && p) {
        dir = p;
        CoTaskMemFree(p);
    } else {
        dir = L".";
    }
    dir += L"\\MultiMouse";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}
}  // namespace

std::wstring appDataDir() { return knownFolderSubdir(FOLDERID_RoamingAppData); }
std::wstring localDataDir() { return knownFolderSubdir(FOLDERID_LocalAppData); }

namespace {
DWORD integrityOfToken(HANDLE token) {
    DWORD len = 0;
    GetTokenInformation(token, TokenIntegrityLevel, nullptr, 0, &len);
    if (len == 0) return 0;
    std::vector<BYTE> buf(len);
    if (!GetTokenInformation(token, TokenIntegrityLevel, buf.data(), len, &len)) return 0;
    auto* til = reinterpret_cast<TOKEN_MANDATORY_LABEL*>(buf.data());
    PSID sid = til->Label.Sid;
    UCHAR count = *GetSidSubAuthorityCount(sid);
    if (count == 0) return 0;
    return *GetSidSubAuthority(sid, static_cast<DWORD>(count - 1));
}

DWORD integrityOfProcess(DWORD pid) {
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc) return 0xFFFFFFFF;  // cannot even open it: assume protected/higher
    HANDLE token = nullptr;
    DWORD level = 0xFFFFFFFF;
    if (OpenProcessToken(proc, TOKEN_QUERY, &token)) {
        level = integrityOfToken(token);
        CloseHandle(token);
    }
    CloseHandle(proc);
    return level;
}
}  // namespace

bool isProcessElevated() {
    static const bool elevated = [] {
        HANDLE token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
        TOKEN_ELEVATION e{};
        DWORD len = 0;
        BOOL ok = GetTokenInformation(token, TokenElevation, &e, sizeof(e), &len);
        CloseHandle(token);
        return ok && e.TokenIsElevated != 0;
    }();
    return elevated;
}

bool hasUiAccess() {
    static const bool uiAccess = [] {
        HANDLE token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
        DWORD v = 0;
        DWORD len = 0;
        BOOL ok = GetTokenInformation(token, TokenUIAccess, &v, sizeof(v), &len);
        CloseHandle(token);
        return ok && v != 0;
    }();
    return uiAccess;
}

std::wstring processImageName(DWORD pid) {
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc) return {};
    wchar_t buf[MAX_PATH * 2] = {};
    DWORD n = MAX_PATH * 2;
    std::wstring name;
    if (QueryFullProcessImageNameW(proc, 0, buf, &n)) {
        name.assign(buf, n);
        size_t slash = name.find_last_of(L"\\/");
        if (slash != std::wstring::npos) name.erase(0, slash + 1);
    }
    CloseHandle(proc);
    return name;
}

bool isWindowHigherIntegrity(HWND hwnd) {
    if (!hwnd) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(GetAncestor(hwnd, GA_ROOT), &pid);
    if (pid == 0 || pid == GetCurrentProcessId()) return false;
    static DWORD self = [] {
        HANDLE token = nullptr;
        DWORD level = 0;
        if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
            level = integrityOfToken(token);
            CloseHandle(token);
        }
        return level;
    }();
    return integrityOfProcess(pid) > self;
}

bool isWindowAboveUser(HWND hwnd) {
    if (!hwnd) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(GetAncestor(hwnd, GA_ROOT), &pid);
    if (pid == 0) return false;
    if (pid == GetCurrentProcessId()) return false;
    return integrityOfProcess(pid) > SECURITY_MANDATORY_MEDIUM_RID;
}

bool bringToFront(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return false;
    HWND fg = GetForegroundWindow();
    if (fg == hwnd) return true;
    if (SetForegroundWindow(hwnd)) return true;
    // Windows only lets the process with the last input change the foreground: share
    // the input state with the current foreground thread for a moment.
    DWORD fgThread = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
    DWORD me = GetCurrentThreadId();
    bool attached = fgThread != 0 && fgThread != me && AttachThreadInput(me, fgThread, TRUE);
    BOOL ok = SetForegroundWindow(hwnd);
    BringWindowToTop(hwnd);
    if (attached) AttachThreadInput(me, fgThread, FALSE);
    return ok != FALSE;
}

}  // namespace mm
