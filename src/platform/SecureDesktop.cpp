#include "platform/SecureDesktop.h"

#include <aclapi.h>
#include <sddl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <userenv.h>
#include <wtsapi32.h>

#include <atomic>
#include <deque>
#include <thread>
#include <vector>

#include "core/Json.h"
#include "core/Settings.h"
#include "platform/ConfigStore.h"
#include "platform/Log.h"
#include "platform/SystemMouse.h"
#include "platform/Tr.h"

namespace mm::secure_desktop {

namespace {

constexpr wchar_t kDisplayName[] = L"MultiMouse ロック画面ポインタ";
constexpr wchar_t kDescription[] =
    L"ロック画面・サインイン画面・UAC の画面に、入力デバイスごとの MultiMouse のポインタを表示します。";
constexpr wchar_t kMarkerFile[] = L"installed-by-multimouse.txt";
constexpr wchar_t kHelperDesktop[] = L"winsta0\\Winlogon";
constexpr wchar_t kUserDesktop[] = L"winsta0\\default";
constexpr wchar_t kPipeName[] = L"\\\\.\\pipe\\MultiMouse.UiAccess";

std::wstring knownFolder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::wstring s;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p) s = p;
    CoTaskMemFree(p);
    return s;
}

bool isDirectory(const std::wstring& path) {
    DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

// Creates the directory; refuses a junction / symbolic link planted in its place.
bool ensureDirectory(const std::wstring& path) {
    if (!isDirectory(path) && !CreateDirectoryW(path.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
        logf("secure: cannot create %s (%lu)", narrow(path).c_str(), GetLastError());
        return false;
    }
    DWORD a = GetFileAttributesW(path.c_str());
    if (a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_DIRECTORY) || (a & FILE_ATTRIBUTE_REPARSE_POINT)) {
        logf("secure: %s is not a plain directory", narrow(path).c_str());
        return false;
    }
    return true;
}

void deleteFilesIn(const std::wstring& dir) {
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) DeleteFileW((dir + L"\\" + fd.cFileName).c_str());
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

std::wstring lowerExt(const std::wstring& path) {
    size_t dot = path.find_last_of(L'.');
    size_t slash = path.find_last_of(L"\\/");
    if (dot == std::wstring::npos || (slash != std::wstring::npos && dot < slash)) return {};
    std::wstring e = path.substr(dot);
    for (auto& c : e) c = static_cast<wchar_t>(towlower(c));
    return e;
}

// The account this (elevated) process runs as: the user who asked for it.
bool isTokenUser(PSID sid) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    alignas(TOKEN_USER) BYTE buf[SECURITY_MAX_SID_SIZE + sizeof(TOKEN_USER)];
    DWORD n = 0;
    bool same = GetTokenInformation(token, TokenUser, buf, sizeof(buf), &n) &&
                EqualSid(sid, reinterpret_cast<TOKEN_USER*>(buf)->User.Sid);
    CloseHandle(token);
    return same;
}

// Copies a cursor image for the helper. The file must be a plain file (no link that
// leads elsewhere) of at most 4 MiB, owned by `owner` (the settings file's owner) or
// by the user running this, or in Windows' cursor folder.
bool copyUserImage(const std::wstring& src, const std::wstring& dst, PSID owner) {
    HANDLE h = CreateFileW(src.c_str(), GENERIC_READ | READ_CONTROL, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool ok = false;
    BY_HANDLE_FILE_INFORMATION info{};
    wchar_t finalPath[MAX_PATH * 2] = {};
    if (GetFileInformationByHandle(h, &info) && !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
        !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && info.nFileSizeHigh == 0 &&
        info.nFileSizeLow <= (4u << 20) &&
        GetFinalPathNameByHandleW(h, finalPath, MAX_PATH * 2, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS)) {
        // A junction in a folder of the path would lead elsewhere: the real path must
        // be the one in the settings.
        std::wstring real = finalPath;
        if (real.rfind(L"\\\\?\\", 0) == 0) real = real.substr(4);
        bool samePath = _wcsicmp(real.c_str(), src.c_str()) == 0;
        PSID fileOwner = nullptr;
        PSECURITY_DESCRIPTOR sd = nullptr;
        bool ownerOk = false;
        if (GetSecurityInfo(h, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION, &fileOwner, nullptr, nullptr, nullptr, &sd) ==
            ERROR_SUCCESS) {
            ownerOk = fileOwner && ((owner && EqualSid(owner, fileOwner)) || isTokenUser(fileOwner));
            LocalFree(sd);
        }
        wchar_t win[MAX_PATH] = {};
        GetWindowsDirectoryW(win, MAX_PATH);
        std::wstring cursors = std::wstring(win) + L"\\Cursors\\";
        bool windowsCursor = _wcsnicmp(real.c_str(), cursors.c_str(), cursors.size()) == 0;
        if (samePath && (ownerOk || windowsCursor)) {
            std::string data(info.nFileSizeLow, '\0');
            DWORD read = 0;
            if (ReadFile(h, data.data(), info.nFileSizeLow, &read, nullptr) && read == info.nFileSizeLow) {
                ok = writeFileAtomic(dst, data);
            }
        } else {
            logf("secure: %s is not the user's own image file, not copied", narrow(src).c_str());
        }
    }
    CloseHandle(h);
    return ok;
}

bool exportConfig(const std::wstring& source) {
    std::string text;
    if (!readWholeFile(source, text)) {
        DWORD err = GetLastError();
        if (err != ERROR_FILE_NOT_FOUND && err != ERROR_PATH_NOT_FOUND) {
            logf("secure: cannot read %s (%lu)", narrow(source).c_str(), err);
            return false;
        }
        // The setup installs the service before MultiMouse first ran: use the defaults.
        logf("secure: %s does not exist yet, using the default settings", narrow(source).c_str());
        text = "{}";
    }
    auto parsed = json::parse(text);
    if (!parsed.ok) {
        logf("secure: settings parse error: %s", parsed.error.c_str());
        return false;
    }
    AppConfig cfg = configFromJson(parsed.value);
    if (!ensureDirectory(installDir()) || !ensureDirectory(imageDir())) return false;
    deleteFilesIn(imageDir());

    // Cursor images are copied next to the settings; the helper refuses any other path.
    // This runs elevated with paths from a file the user can change: only image files
    // of the owner of that settings file (or Windows' own cursors) are copied, so it
    // cannot be used to copy another user's files to where everyone can read them.
    PSID owner = nullptr;
    PSECURITY_DESCRIPTOR ownerSd = nullptr;
    GetNamedSecurityInfoW(source.c_str(), SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION, &owner, nullptr, nullptr, nullptr,
                          &ownerSd);
    int n = 0;
    for (auto& [key, p] : cfg.pointers) {
        for (int r = 0; r < kCursorRoleCount; ++r) {
            CursorImage& ci = p.appearance.images[r];
            if (ci.empty()) continue;
            std::wstring src = widen(ci.path);
            std::wstring ext = lowerExt(src);
            bool allowed = ext == L".cur" || ext == L".ani" || ext == L".ico" || ext == L".png" || ext == L".bmp" ||
                           ext == L".gif";
            std::wstring dst = imageDir() + L"\\image" + std::to_wstring(++n) + ext;
            if (allowed && copyUserImage(src, dst, owner)) {
                ci.path = narrow(dst);
            } else {
                logf("secure: %s image for %s not copied", toString(static_cast<CursorRole>(r)), key.c_str());
                ci = CursorImage{};
            }
        }
    }
    if (ownerSd) LocalFree(ownerSd);
    // Settings that only make sense for the user's own session.
    cfg.global.startWithWindows = false;
    cfg.global.updateToken.clear();
    cfg.global.startMinimized = true;
    if (!writeFileAtomic(configPath(), json::serialize(toJson(cfg)))) {
        logf("secure: cannot write %s (%lu)", narrow(configPath()).c_str(), GetLastError());
        return false;
    }
    logf("secure: exported %zu pointer settings", cfg.pointers.size());
    return true;
}

bool waitForState(SC_HANDLE svc, DWORD state, DWORD timeoutMs) {
    uint64_t end = nowMs() + timeoutMs;
    SERVICE_STATUS ss{};
    while (QueryServiceStatus(svc, &ss)) {
        if (ss.dwCurrentState == state) return true;
        if (nowMs() > end) return false;
        Sleep(200);
    }
    return false;
}

bool stopService(SC_HANDLE svc, DWORD timeoutMs = 15000) {
    SERVICE_STATUS ss{};
    if (!QueryServiceStatus(svc, &ss)) return false;
    if (ss.dwCurrentState == SERVICE_STOPPED) return true;
    ControlService(svc, SERVICE_CONTROL_STOP, &ss);
    return waitForState(svc, SERVICE_STOPPED, timeoutMs);
}

bool runsAsSystem(HANDLE process) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(process, TOKEN_QUERY, &token)) return false;
    BYTE buf[256];
    DWORD n = 0;
    bool system = false;
    if (GetTokenInformation(token, TokenUser, buf, sizeof(buf), &n)) {
        system = IsWellKnownSid(reinterpret_cast<TOKEN_USER*>(buf)->User.Sid, WinLocalSystemSid) != FALSE;
    }
    CloseHandle(token);
    return system;
}

// MultiMouse processes running as SYSTEM: the service and the helpers it starts on
// the sign-in desktop of each session. Asks those a stopped service left behind to
// end (their stop event lets administrators signal it) and waits for them. No debug
// privilege: they are not forced.
int endSystemCopies() {
    WTS_SESSION_INFOW* sessions = nullptr;
    DWORD count = 0;
    if (WTSEnumerateSessionsW(WTS_CURRENT_SERVER_HANDLE, 0, 1, &sessions, &count)) {
        for (DWORD i = 0; i < count; ++i) {
            if (HANDLE e = OpenEventW(EVENT_MODIFY_STATE, FALSE, stopEventName(sessions[i].SessionId).c_str())) {
                SetEvent(e);
                CloseHandle(e);
            }
        }
        WTSFreeMemory(sessions);
    }
    std::wstring self = exePath();
    std::wstring name = self.substr(self.find_last_of(L"\\/") + 1);
    int left = 0;
    for (int attempt = 0; attempt < 30; ++attempt) {
        left = 0;
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap == INVALID_HANDLE_VALUE) return 0;
        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
            if (pe.th32ProcessID == GetCurrentProcessId()) continue;
            if (_wcsicmp(pe.szExeFile, name.c_str()) != 0 && _wcsicmp(pe.szExeFile, L"MultiMouse.exe") != 0) continue;
            if (HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID)) {
                if (runsAsSystem(h)) ++left;
                CloseHandle(h);
            }
        }
        CloseHandle(snap);
        if (left == 0) break;
        Sleep(100);
    }
    if (left) logf("secure: %d MultiMouse processes still run as SYSTEM (they end at the next restart)", left);
    return left;
}

bool copyWithRetry(const std::wstring& from, const std::wstring& to) {
    for (int i = 0; i < 10; ++i) {
        if (CopyFileW(from.c_str(), to.c_str(), FALSE)) return true;
        Sleep(500);  // the old helper may still be exiting
    }
    logf("secure: copy to %s failed (%lu)", narrow(to).c_str(), GetLastError());
    return false;
}

}  // namespace

// ====================================================================== paths

std::wstring installDir() {
    std::wstring pf = knownFolder(FOLDERID_ProgramFiles);
    if (pf.empty()) pf = L"C:\\Program Files";
    return pf + L"\\MultiMouse";
}
std::wstring installedExe() { return installDir() + L"\\MultiMouse.exe"; }
std::wstring configPath() { return installDir() + L"\\secure-desktop.json"; }
std::wstring imageDir() { return installDir() + L"\\images"; }
std::wstring logDir() { return installDir() + L"\\logs"; }

std::wstring stopEventName(DWORD session) {
    return L"Global\\MultiMouse.SecureDesktop.Stop." + std::to_wstring(session);
}

State queryState() {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) return State::Unknown;
    State st = State::NotInstalled;
    if (SC_HANDLE svc = OpenServiceW(scm, kServiceName, SERVICE_QUERY_STATUS)) {
        SERVICE_STATUS ss{};
        st = State::Unknown;
        if (QueryServiceStatus(svc, &ss)) {
            switch (ss.dwCurrentState) {
                case SERVICE_RUNNING: st = State::Running; break;
                case SERVICE_START_PENDING: st = State::Starting; break;
                default: st = State::Stopped; break;
            }
        }
        CloseServiceHandle(svc);
    } else if (GetLastError() != ERROR_SERVICE_DOES_NOT_EXIST) {
        st = State::Unknown;
    }
    CloseServiceHandle(scm);
    return st;
}

const wchar_t* describe(State s) {
    switch (s) {
        case State::NotInstalled: return tr(L"オフ");
        case State::Stopped: return tr(L"停止中（サービスが動いていません）");
        case State::Starting: return tr(L"開始中");
        case State::Running: return tr(L"オン（サービス実行中）");
        default: return tr(L"不明");
    }
}

// ====================================================================== UI Access (client)

bool installedCopyMatches() {
    std::wstring self = exePath();
    std::wstring inst = installedExe();
    if (_wcsicmp(self.c_str(), inst.c_str()) == 0) return true;
    WIN32_FILE_ATTRIBUTE_DATA a{}, b{};
    if (!GetFileAttributesExW(self.c_str(), GetFileExInfoStandard, &a) ||
        !GetFileAttributesExW(inst.c_str(), GetFileExInfoStandard, &b)) {
        return false;
    }
    if (a.nFileSizeHigh != b.nFileSizeHigh || a.nFileSizeLow != b.nFileSizeLow) return false;
    std::string x, y;
    return readWholeFile(self, x) && readWholeFile(inst, y) && x == y;
}

bool requestUiAccessLaunch(const std::wstring& mode) {
    HANDLE pipe = INVALID_HANDLE_VALUE;
    for (int i = 0; i < 3 && pipe == INVALID_HANDLE_VALUE; ++i) {
        pipe = CreateFileW(kPipeName, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                           SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
        if (pipe == INVALID_HANDLE_VALUE) {
            if (GetLastError() != ERROR_PIPE_BUSY || !WaitNamedPipeW(kPipeName, 2000)) break;
        }
    }
    if (pipe == INVALID_HANDLE_VALUE) {
        logf("ui access: service pipe not available (%lu)", GetLastError());
        return false;
    }
    // Only the service (session 0) may answer; anything else is an impostor.
    ULONG serverPid = 0;
    DWORD serverSession = 1;
    if (!GetNamedPipeServerProcessId(pipe, &serverPid) || !ProcessIdToSessionId(serverPid, &serverSession) ||
        serverSession != 0) {
        logf("ui access: pipe server is not the service");
        CloseHandle(pipe);
        return false;
    }
    DWORD readMode = PIPE_READMODE_MESSAGE;
    SetNamedPipeHandleState(pipe, &readMode, nullptr, nullptr);
    std::string req = "launch " + narrow(mode);
    DWORD n = 0;
    bool ok = WriteFile(pipe, req.data(), static_cast<DWORD>(req.size()), &n, nullptr) != FALSE;
    char reply[64] = {};
    ok = ok && ReadFile(pipe, reply, sizeof(reply) - 1, &n, nullptr) != FALSE;
    CloseHandle(pipe);
    std::string r(reply, ok ? n : 0);
    logf("ui access: service replied \"%s\"", r.c_str());
    return ok && r.rfind("ok", 0) == 0;
}

const wchar_t* describeExitCode(DWORD code) {
    switch (code) {
        case kOk: return tr(L"完了しました。");
        case kNotElevated: return tr(L"管理者権限がありません。");
        case kCopyFailed: return tr(L"プログラムを Program Files にコピーできませんでした。");
        case kExportFailed: return tr(L"設定または画像をコピーできませんでした。");
        case kServiceFailed: return tr(L"サービスを登録または開始できませんでした。");
        case kBadArguments: return tr(L"引数が正しくありません。");
        default: return tr(L"失敗しました。");
    }
}

// ====================================================================== elevated commands

DWORD install(const std::wstring& sourceConfig) {
    if (!isProcessElevated()) return kNotElevated;
    if (!ensureDirectory(installDir()) || !ensureDirectory(imageDir()) || !ensureDirectory(logDir())) return kCopyFailed;

    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ALL_ACCESS);
    if (!scm) return kServiceFailed;
    SC_HANDLE svc = OpenServiceW(scm, kServiceName, SERVICE_ALL_ACCESS);
    if (svc) stopService(svc);

    std::wstring self = exePath();
    std::wstring target = installedExe();
    // MultiMouse installed for all users by the setup lives in this very folder: the
    // service uses that program as it is (a copy of another version would replace it).
    bool setupManaged = GetFileAttributesW((installDir() + L"\\install.json").c_str()) != INVALID_FILE_ATTRIBUTES &&
                        GetFileAttributesW((installDir() + L"\\" + kMarkerFile).c_str()) == INVALID_FILE_ATTRIBUTES &&
                        GetFileAttributesW(target.c_str()) != INVALID_FILE_ATTRIBUTES;
    if (_wcsicmp(self.c_str(), target.c_str()) != 0 && !setupManaged) {
        if (!copyWithRetry(self, target)) {
            if (svc) CloseServiceHandle(svc);
            CloseServiceHandle(scm);
            return kCopyFailed;
        }
        writeFileAtomic(installDir() + L"\\" + kMarkerFile, "MultiMouse secure desktop service binary\r\n");
        // The English text for the helper (lock screen messages).
        size_t slash = self.find_last_of(L"\\/");
        std::wstring table = (slash == std::wstring::npos ? std::wstring(L".") : self.substr(0, slash)) + L"\\lang\\en.txt";
        std::wstring langDir = installDir() + L"\\lang";
        if (GetFileAttributesW(table.c_str()) != INVALID_FILE_ATTRIBUTES && ensureDirectory(langDir)) {
            CopyFileW(table.c_str(), (langDir + L"\\en.txt").c_str(), FALSE);
        }
    } else if (setupManaged) {
        logf("secure: using the program installed by the setup");
    }
    if (!exportConfig(sourceConfig)) {
        if (svc) CloseServiceHandle(svc);
        CloseServiceHandle(scm);
        return kExportFailed;
    }

    std::wstring bin = L"\"" + target + L"\" --service";
    if (!svc) {
        svc = CreateServiceW(scm, kServiceName, kDisplayName, SERVICE_ALL_ACCESS, SERVICE_WIN32_OWN_PROCESS,
                             SERVICE_AUTO_START, SERVICE_ERROR_NORMAL, bin.c_str(), nullptr, nullptr, nullptr,
                             nullptr /* LocalSystem */, nullptr);
    } else {
        ChangeServiceConfigW(svc, SERVICE_WIN32_OWN_PROCESS, SERVICE_AUTO_START, SERVICE_ERROR_NORMAL, bin.c_str(),
                             nullptr, nullptr, nullptr, nullptr, nullptr, kDisplayName);
    }
    if (!svc) {
        logf("secure: CreateService failed (%lu)", GetLastError());
        CloseServiceHandle(scm);
        return kServiceFailed;
    }
    SERVICE_DESCRIPTIONW desc{const_cast<LPWSTR>(kDescription)};
    ChangeServiceConfig2W(svc, SERVICE_CONFIG_DESCRIPTION, &desc);
    SC_ACTION actions[3] = {{SC_ACTION_RESTART, 5000}, {SC_ACTION_RESTART, 30000}, {SC_ACTION_NONE, 0}};
    SERVICE_FAILURE_ACTIONSW fa{};
    fa.dwResetPeriod = 24 * 3600;
    fa.cActions = 3;
    fa.lpsaActions = actions;
    ChangeServiceConfig2W(svc, SERVICE_CONFIG_FAILURE_ACTIONS, &fa);

    DWORD result = kOk;
    if (!StartServiceW(svc, 0, nullptr) && GetLastError() != ERROR_SERVICE_ALREADY_RUNNING) {
        logf("secure: StartService failed (%lu)", GetLastError());
        result = kServiceFailed;
    }
    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    logf("secure: install finished (%lu)", result);
    return result;
}

DWORD apply(const std::wstring& sourceConfig) {
    if (!isProcessElevated()) return kNotElevated;
    return exportConfig(sourceConfig) ? kOk : kExportFailed;
}

DWORD uninstall() {
    if (!isProcessElevated()) return kNotElevated;
    DWORD result = kOk;
    if (SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ALL_ACCESS)) {
        if (SC_HANDLE svc = OpenServiceW(scm, kServiceName, SERVICE_ALL_ACCESS)) {
            // Disabled first: while its deletion is pending (until it stops, or a
            // restart) it must not start again at boot or through its failure actions,
            // or the lock screen keeps behaving as if MultiMouse were installed.
            if (!ChangeServiceConfigW(svc, SERVICE_NO_CHANGE, SERVICE_DISABLED, SERVICE_NO_CHANGE, nullptr, nullptr,
                                      nullptr, nullptr, nullptr, nullptr, nullptr)) {
                logf("secure: disabling the service failed (%lu)", GetLastError());
            }
            SERVICE_FAILURE_ACTIONSW none{};
            ChangeServiceConfig2W(svc, SERVICE_CONFIG_FAILURE_ACTIONS, &none);
            if (!stopService(svc, 30000)) {
                // It did not stop in time: end its process (the helpers go below).
                SERVICE_STATUS_PROCESS sp{};
                DWORD n = 0;
                if (QueryServiceStatusEx(svc, SC_STATUS_PROCESS_INFO, reinterpret_cast<LPBYTE>(&sp), sizeof(sp), &n) &&
                    sp.dwProcessId != 0) {
                    // No debug privilege: this works where the process allows administrators
                    // to end it; otherwise the deletion waits for the next restart (it is
                    // disabled above, so it does not start again).
                    if (HANDLE h = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, sp.dwProcessId)) {
                        logf("secure: the service did not stop, ending it (pid %lu)", sp.dwProcessId);
                        TerminateProcess(h, 1);
                        WaitForSingleObject(h, 5000);
                        CloseHandle(h);
                    } else {
                        logf("secure: the service did not stop and cannot be ended (%lu); removed at the next restart",
                             GetLastError());
                    }
                }
            }
            if (!DeleteService(svc) && GetLastError() != ERROR_SERVICE_MARKED_FOR_DELETE) result = kServiceFailed;
            CloseServiceHandle(svc);
        }
        CloseServiceHandle(scm);
    } else {
        result = kServiceFailed;
    }
    // Helpers still running on the sign-in desktop (the service could not end them).
    endSystemCopies();
    // What a helper changed is session wide (system cursors, double-click time, click
    // lock ...): put back what it recorded in SYSTEM's hive, then the user's cursors.
    HKEY systemHive = nullptr;
    if (RegOpenKeyExW(HKEY_USERS, L"S-1-5-18", 0, KEY_READ | KEY_SET_VALUE | DELETE, &systemHive) == ERROR_SUCCESS) {
        restore_record::recoverFromPreviousRun(systemHive);
        RegDeleteTreeW(systemHive, L"Software\\MultiMouse");
        RegCloseKey(systemHive);
    }
    SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0);
    std::wstring dir = installDir();
    DeleteFileW(configPath().c_str());
    deleteFilesIn(imageDir());
    RemoveDirectoryW(imageDir().c_str());
    deleteFilesIn(logDir());
    RemoveDirectoryW(logDir().c_str());
    // The binary is removed only when this feature put it there.
    std::wstring marker = dir + L"\\" + kMarkerFile;
    if (GetFileAttributesW(marker.c_str()) != INVALID_FILE_ATTRIBUTES) {
        if (!DeleteFileW(installedExe().c_str())) MoveFileExW(installedExe().c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
        DeleteFileW((dir + L"\\lang\\en.txt").c_str());
        RemoveDirectoryW((dir + L"\\lang").c_str());
        DeleteFileW(marker.c_str());
        if (!RemoveDirectoryW(dir.c_str())) MoveFileExW(dir.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    }
    logf("secure: uninstall finished (%lu)", result);
    return result;
}

bool runElevated(HWND owner, const std::wstring& args, DWORD& exitCode) {
    std::wstring exe = exePath();
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    sei.hwnd = owner;
    sei.lpVerb = L"runas";
    sei.lpFile = exe.c_str();
    sei.lpParameters = args.c_str();
    sei.nShow = SW_HIDE;
    if (!ShellExecuteExW(&sei) || !sei.hProcess) return false;
    WaitForSingleObject(sei.hProcess, 120000);
    exitCode = 1;
    GetExitCodeProcess(sei.hProcess, &exitCode);
    CloseHandle(sei.hProcess);
    return true;
}

// ====================================================================== service

namespace {

SERVICE_STATUS_HANDLE g_statusHandle = nullptr;
SERVICE_STATUS g_status{};
HANDLE g_stopEvent = nullptr;
HANDLE g_wakeEvent = nullptr;

void report(DWORD state, DWORD exitCode = NO_ERROR) {
    g_status.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    g_status.dwCurrentState = state;
    g_status.dwWin32ExitCode = exitCode;
    g_status.dwControlsAccepted =
        state == SERVICE_RUNNING ? (SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN | SERVICE_ACCEPT_SESSIONCHANGE) : 0;
    g_status.dwWaitHint = state == SERVICE_RUNNING || state == SERVICE_STOPPED ? 0 : 10000;
    if (g_statusHandle) SetServiceStatus(g_statusHandle, &g_status);
}

DWORD WINAPI controlHandler(DWORD control, DWORD, LPVOID, LPVOID) {
    switch (control) {
        case SERVICE_CONTROL_STOP:
        case SERVICE_CONTROL_SHUTDOWN:
            report(SERVICE_STOP_PENDING);
            SetEvent(g_stopEvent);
            return NO_ERROR;
        case SERVICE_CONTROL_SESSIONCHANGE:
            SetEvent(g_wakeEvent);
            return NO_ERROR;
        case SERVICE_CONTROL_INTERROGATE:
            return NO_ERROR;
        default:
            return ERROR_CALL_NOT_IMPLEMENTED;
    }
}

// Starts this executable with `args` as SYSTEM in `session`, on the Winlogon desktop.
HANDLE launchInSession(DWORD session, const std::wstring& args) {
    HANDLE token = nullptr, primary = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ALL_ACCESS, &token)) return nullptr;
    BOOL ok = DuplicateTokenEx(token, MAXIMUM_ALLOWED, nullptr, SecurityImpersonation, TokenPrimary, &primary);
    CloseHandle(token);
    if (!ok) return nullptr;
    if (!SetTokenInformation(primary, TokenSessionId, &session, sizeof(session))) {
        logf("service: SetTokenInformation failed (%lu)", GetLastError());
        CloseHandle(primary);
        return nullptr;
    }
    // UI Access: the helper's pointers go into the z-band above the sign-in screen.
    DWORD uiAccess = 1;
    if (!SetTokenInformation(primary, TokenUIAccess, &uiAccess, sizeof(uiAccess))) {
        logf("service: TokenUIAccess for the helper failed (%lu)", GetLastError());
    }
    std::wstring exe = exePath();
    std::wstring cmd = L"\"" + exe + L"\" " + args;
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.lpDesktop = const_cast<LPWSTR>(kHelperDesktop);
    PROCESS_INFORMATION pi{};
    std::wstring dir = installDir();
    ok = CreateProcessAsUserW(primary, exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, NORMAL_PRIORITY_CLASS,
                              nullptr, dir.c_str(), &si, &pi);
    DWORD err = GetLastError();
    CloseHandle(primary);
    if (!ok) {
        logf("service: CreateProcessAsUser(%s) failed (%lu)", narrow(args).c_str(), err);
        return nullptr;
    }
    CloseHandle(pi.hThread);
    return pi.hProcess;
}

// Starts the installed MultiMouse as the user signed in to `session`, on that
// user's own desktop, with UI Access. Never elevated: the user's (filtered) token.
DWORD launchUiAccess(DWORD session, const std::wstring& mode) {
    HANDLE user = nullptr;
    if (!WTSQueryUserToken(session, &user)) {
        DWORD e = GetLastError();
        logf("service: WTSQueryUserToken(%lu) failed (%lu)", session, e);
        return 0;
    }
    HANDLE primary = nullptr;
    BOOL ok = DuplicateTokenEx(user, MAXIMUM_ALLOWED, nullptr, SecurityIdentification, TokenPrimary, &primary);
    CloseHandle(user);
    if (!ok) return 0;
    DWORD uiAccess = 1;
    if (!SetTokenInformation(primary, TokenUIAccess, &uiAccess, sizeof(uiAccess))) {
        logf("service: TokenUIAccess failed (%lu)", GetLastError());
        CloseHandle(primary);
        return 0;
    }
    LPVOID env = nullptr;
    if (!CreateEnvironmentBlock(&env, primary, FALSE)) env = nullptr;
    std::wstring exe = installedExe();
    std::wstring cmd = L"\"" + exe + L"\" --ui-access-child";
    if (mode == L"show") cmd += L" --show";
    else if (mode == L"autostart") cmd += L" --autostart";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.lpDesktop = const_cast<LPWSTR>(kUserDesktop);
    PROCESS_INFORMATION pi{};
    std::wstring dir = installDir();
    ok = CreateProcessAsUserW(primary, exe.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                              NORMAL_PRIORITY_CLASS | CREATE_UNICODE_ENVIRONMENT, env, dir.c_str(), &si, &pi);
    DWORD err = GetLastError();
    if (env) DestroyEnvironmentBlock(env);
    CloseHandle(primary);
    if (!ok) {
        logf("service: starting MultiMouse with UI Access failed (%lu)", err);
        return 0;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    logf("service: MultiMouse started with UI Access in session %lu (pid %lu)", session, pi.dwProcessId);
    return pi.dwProcessId;
}

// One request per connection: "launch <mode>" -> "ok <pid>" / "fail".
void servePipe(HANDLE stop) {
    // Signed-in users may connect (read / write, but not create pipe instances).
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;GA;;;SY)(A;;0x12019b;;;IU)", SDDL_REVISION_1,
                                                              &sd, nullptr)) {
        logf("service: pipe security descriptor failed (%lu)", GetLastError());
        return;
    }
    sa.lpSecurityDescriptor = sd;
    HANDLE pipe = CreateNamedPipeW(kPipeName, PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                   PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
                                   256, 256, 0, &sa);
    LocalFree(sd);
    if (pipe == INVALID_HANDLE_VALUE) {
        logf("service: CreateNamedPipe failed (%lu)", GetLastError());
        return;
    }
    HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::deque<uint64_t> recent;  // rate limit
    for (;;) {
        OVERLAPPED ov{};
        ov.hEvent = ev;
        ResetEvent(ev);
        BOOL connected = ConnectNamedPipe(pipe, &ov);
        DWORD err = connected ? ERROR_PIPE_CONNECTED : GetLastError();
        if (err == ERROR_IO_PENDING) {
            HANDLE waits[2] = {stop, ev};
            DWORD r = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
            if (r != WAIT_OBJECT_0 + 1) {
                CancelIo(pipe);
                break;
            }
            DWORD n = 0;
            err = GetOverlappedResult(pipe, &ov, &n, FALSE) ? ERROR_PIPE_CONNECTED : GetLastError();
        }
        if (err != ERROR_PIPE_CONNECTED) {
            DisconnectNamedPipe(pipe);
            if (WaitForSingleObject(stop, 200) == WAIT_OBJECT_0) break;
            continue;
        }
        char buf[128] = {};
        DWORD n = 0;
        OVERLAPPED rov{};
        rov.hEvent = ev;
        ResetEvent(ev);
        bool got = ReadFile(pipe, buf, sizeof(buf) - 1, &n, &rov) != FALSE;
        if (!got && GetLastError() == ERROR_IO_PENDING) {
            if (WaitForSingleObject(ev, 2000) == WAIT_OBJECT_0) got = GetOverlappedResult(pipe, &rov, &n, FALSE) != FALSE;
            else CancelIo(pipe);
        }
        std::string reply = "fail";
        ULONG pid = 0;
        DWORD session = 0;
        uint64_t now = nowMs();
        while (!recent.empty() && now - recent.front() > 60000) recent.pop_front();
        if (got && GetNamedPipeClientProcessId(pipe, &pid) && ProcessIdToSessionId(pid, &session) && session != 0 &&
            recent.size() < 10) {
            std::string req(buf, n);
            std::wstring mode;
            if (req == "launch show") mode = L"show";
            else if (req == "launch autostart") mode = L"autostart";
            if (req.rfind("launch", 0) == 0) {
                recent.push_back(now);
                logf("service: UI Access requested by pid %lu (session %lu, \"%s\")", pid, session, req.c_str());
                if (DWORD child = launchUiAccess(session, mode)) reply = "ok " + std::to_string(child);
            }
        }
        DWORD w = 0;
        OVERLAPPED wov{};
        wov.hEvent = ev;
        ResetEvent(ev);
        if (!WriteFile(pipe, reply.data(), static_cast<DWORD>(reply.size()), &w, &wov) &&
            GetLastError() == ERROR_IO_PENDING) {
            if (WaitForSingleObject(ev, 2000) != WAIT_OBJECT_0) CancelIo(pipe);
        }
        FlushFileBuffers(pipe);
        DisconnectNamedPipe(pipe);
    }
    CloseHandle(ev);
    CloseHandle(pipe);
}

struct Helper {
    HANDLE process = nullptr;
    HANDLE stopEvent = nullptr;
    DWORD session = 0;
};

HANDLE createStopEvent(DWORD session) {
    // SYSTEM (the helper) may wait for it; administrators may also set it (the
    // uninstall asks a helper that outlived its service to end).
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;GA;;;SY)(A;;0x100002;;;BA)", SDDL_REVISION_1, &sd,
                                                              nullptr)) {
        sa.lpSecurityDescriptor = sd;
    }
    HANDLE e = CreateEventW(sd ? &sa : nullptr, TRUE, FALSE, stopEventName(session).c_str());
    if (sd) LocalFree(sd);
    return e;
}

void stopHelper(Helper& h) {
    if (!h.process) return;
    if (h.stopEvent) SetEvent(h.stopEvent);
    if (WaitForSingleObject(h.process, 5000) != WAIT_OBJECT_0) {
        logf("service: helper did not exit, terminating");
        TerminateProcess(h.process, 1);
        WaitForSingleObject(h.process, 2000);
        // It may have left the system cursors hidden: put them back.
        if (HANDLE r = launchInSession(h.session, L"--secure-restore")) {
            WaitForSingleObject(r, 5000);
            CloseHandle(r);
        }
    }
    CloseHandle(h.process);
    if (h.stopEvent) CloseHandle(h.stopEvent);
    h = Helper{};
}

void WINAPI serviceMain(DWORD, LPWSTR*) {
    g_statusHandle = RegisterServiceCtrlHandlerExW(kServiceName, controlHandler, nullptr);
    if (!g_statusHandle) return;
    report(SERVICE_START_PENDING);
    g_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_wakeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    report(SERVICE_RUNNING);
    logf("service: running");
    std::thread pipeThread(servePipe, g_stopEvent);

    Helper helper;
    std::deque<uint64_t> launches;  // crash loop protection
    for (;;) {
        DWORD session = WTSGetActiveConsoleSessionId();
        if (helper.process) {
            DWORD code = STILL_ACTIVE;
            GetExitCodeProcess(helper.process, &code);
            if (code != STILL_ACTIVE) {
                logf("service: helper in session %lu exited (%lu)", helper.session, code);
                DWORD crashedSession = helper.session;
                CloseHandle(helper.process);
                helper.process = nullptr;
                if (helper.stopEvent) CloseHandle(helper.stopEvent);
                helper = Helper{};
                if (code != 0) {
                    if (HANDLE r = launchInSession(crashedSession, L"--secure-restore")) {
                        WaitForSingleObject(r, 5000);
                        CloseHandle(r);
                    }
                }
            } else if (helper.session != session) {
                logf("service: console session changed %lu -> %lu", helper.session, session);
                stopHelper(helper);
            }
        }
        uint64_t now = nowMs();
        while (!launches.empty() && now - launches.front() > 60000) launches.pop_front();
        if (!helper.process && session != 0xFFFFFFFF && launches.size() < 5) {
            helper.stopEvent = createStopEvent(session);
            helper.session = session;
            helper.process = launchInSession(session, L"--secure-desktop");
            launches.push_back(now);
            if (helper.process) {
                logf("service: helper started in session %lu", session);
            } else if (helper.stopEvent) {
                CloseHandle(helper.stopEvent);
                helper = Helper{};
            }
        }
        HANDLE waits[3] = {g_stopEvent, g_wakeEvent, helper.process};
        DWORD r = WaitForMultipleObjects(helper.process ? 3 : 2, waits, FALSE, 2000);
        if (r == WAIT_OBJECT_0) break;
    }
    stopHelper(helper);
    if (pipeThread.joinable()) pipeThread.join();
    logf("service: stopped");
    report(SERVICE_STOPPED);
}

}  // namespace

int runService() {
    CreateDirectoryW(logDir().c_str(), nullptr);
    logInit(logDir() + L"\\service.log");
    SERVICE_TABLE_ENTRYW table[] = {{const_cast<LPWSTR>(kServiceName), serviceMain}, {nullptr, nullptr}};
    if (!StartServiceCtrlDispatcherW(table)) {
        logf("service: StartServiceCtrlDispatcher failed (%lu) - not started by the SCM?", GetLastError());
        logShutdown();
        return 1;
    }
    logShutdown();
    return 0;
}

}  // namespace mm::secure_desktop
