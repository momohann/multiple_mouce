#include "platform/SecureDesktop.h"

#include <sddl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wtsapi32.h>

#include <deque>
#include <vector>

#include "core/Json.h"
#include "core/Settings.h"
#include "platform/ConfigStore.h"
#include "platform/Log.h"

namespace mm::secure_desktop {

namespace {

constexpr wchar_t kDisplayName[] = L"MultiMouse ロック画面ポインタ";
constexpr wchar_t kDescription[] =
    L"ロック画面・サインイン画面・UAC の画面に、入力デバイスごとの MultiMouse のポインタを表示します。";
constexpr wchar_t kMarkerFile[] = L"installed-by-multimouse.txt";
constexpr wchar_t kHelperDesktop[] = L"winsta0\\Winlogon";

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

bool exportConfig(const std::wstring& source) {
    std::string text;
    if (!readWholeFile(source, text)) {
        logf("secure: cannot read %s", narrow(source).c_str());
        return false;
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
    int n = 0;
    for (auto& [key, p] : cfg.pointers) {
        std::string& img = p.appearance.imagePath;
        if (img.empty()) continue;
        std::wstring src = widen(img);
        std::wstring ext = lowerExt(src);
        bool allowed = ext == L".cur" || ext == L".ani" || ext == L".ico" || ext == L".png" || ext == L".bmp" ||
                       ext == L".gif";
        std::wstring dst = imageDir() + L"\\image" + std::to_wstring(++n) + ext;
        if (allowed && CopyFileW(src.c_str(), dst.c_str(), FALSE)) {
            img = narrow(dst);
        } else {
            logf("secure: image for %s not copied", key.c_str());
            img.clear();
            if (p.appearance.shape == CursorShape::Image) p.appearance.shape = CursorShape::Arrow;
        }
    }
    // Settings that only make sense for the user's own session.
    cfg.global.startWithWindows = false;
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

void stopService(SC_HANDLE svc) {
    SERVICE_STATUS ss{};
    if (QueryServiceStatus(svc, &ss) && ss.dwCurrentState != SERVICE_STOPPED) {
        ControlService(svc, SERVICE_CONTROL_STOP, &ss);
        waitForState(svc, SERVICE_STOPPED, 15000);
    }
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
        case State::NotInstalled: return L"オフ";
        case State::Stopped: return L"停止中（サービスが動いていません）";
        case State::Starting: return L"開始中";
        case State::Running: return L"オン（サービス実行中）";
        default: return L"不明";
    }
}

const wchar_t* describeExitCode(DWORD code) {
    switch (code) {
        case kOk: return L"完了しました。";
        case kNotElevated: return L"管理者権限がありません。";
        case kCopyFailed: return L"プログラムを Program Files にコピーできませんでした。";
        case kExportFailed: return L"設定または画像をコピーできませんでした。";
        case kServiceFailed: return L"サービスを登録または開始できませんでした。";
        case kBadArguments: return L"引数が正しくありません。";
        default: return L"失敗しました。";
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
    if (_wcsicmp(self.c_str(), target.c_str()) != 0) {
        if (!copyWithRetry(self, target)) {
            if (svc) CloseServiceHandle(svc);
            CloseServiceHandle(scm);
            return kCopyFailed;
        }
        writeFileAtomic(installDir() + L"\\" + kMarkerFile, "MultiMouse secure desktop service binary\r\n");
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
            stopService(svc);
            if (!DeleteService(svc) && GetLastError() != ERROR_SERVICE_MARKED_FOR_DELETE) result = kServiceFailed;
            CloseServiceHandle(svc);
        }
        CloseServiceHandle(scm);
    } else {
        result = kServiceFailed;
    }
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

struct Helper {
    HANDLE process = nullptr;
    HANDLE stopEvent = nullptr;
    DWORD session = 0;
};

HANDLE createStopEvent(DWORD session) {
    // Only SYSTEM (the helper) may open it.
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;GA;;;SY)", SDDL_REVISION_1, &sd, nullptr)) {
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
