#include "setup/Setup.h"

// The COM base headers first: with WIN32_LEAN_AND_MEAN, windows.h leaves them out and
// the Windows SDK's exdisp.h / shldisp.h need them ("interface", IDispatch).
#include <objbase.h>
#include <ole2.h>
// shellapi.h before shldisp.h: both see ShellExecute as the same macro.
#include <shellapi.h>

#include <aclapi.h>
#include <exdisp.h>
#include <knownfolders.h>
#include <sddl.h>
#include <shldisp.h>
#include <shlguid.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cwchar>
#include <iterator>

#include "core/Lang.h"
#include "platform/ConfigStore.h"
#include "platform/FileRemoval.h"
#include "platform/Log.h"
#include "platform/Tr.h"
#include "setup/PayloadIds.h"

namespace mm::setup {

namespace {

constexpr const wchar_t* kUninstallKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\MultiMouse";
constexpr const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr const wchar_t* kAppKey = L"Software\\MultiMouse";
// Shared with the program (ui/MainWindow.h, app/App.cpp, platform/SecureDesktop.cpp).
constexpr const wchar_t* kMainWindowClass = L"MultiMouseMain";
constexpr const wchar_t* kMutexName = L"Local\\MultiMouse.SingleInstance";
constexpr const wchar_t* kServiceName = L"MultiMouseSecureDesktop";
constexpr const wchar_t* kServiceMarker = L"installed-by-multimouse.txt";

struct PayloadFile {
    int id;
    const wchar_t* path;    // relative to the installation folder
    const char* component;  // nullptr: always installed
};
constexpr PayloadFile kPayload[] = {
    {MM_PAYLOAD_APP, L"MultiMouse.exe", nullptr},
    {MM_PAYLOAD_ENGLISH, L"lang\\en.txt", kCompEnglish},
    {MM_PAYLOAD_README, L"README.md", nullptr},
    {MM_PAYLOAD_CLEANUP_BAT, L"tools\\MultiMouse-Cleanup.bat", kCompCleanup},
    {MM_PAYLOAD_CLEANUP_PS1, L"tools\\MultiMouse-Cleanup.ps1", kCompCleanup},
};

bool payloadData(int id, const void*& data, DWORD& size) {
    HMODULE m = GetModuleHandleW(nullptr);
    HRSRC r = FindResourceW(m, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10) /* RT_RCDATA */);
    if (!r) return false;
    HGLOBAL g = LoadResource(m, r);
    if (!g) return false;
    data = LockResource(g);
    size = SizeofResource(m, r);
    return data && size;
}

bool exists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

// Administrators and SYSTEM may change it; everyone may read and run (installation
// folders for all users outside Program Files, which would otherwise let every user
// replace the program an administrator runs).
constexpr wchar_t kMachineDirSddl[] = L"D:PAI(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1200a9;;;BU)";
// Administrators and SYSTEM only (programs an elevated setup extracts to run them).
constexpr wchar_t kAdminOnlySddl[] = L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)";

bool setDirSecurity(const std::wstring& dir, const wchar_t* sddl) {
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &sd, nullptr)) return false;
    BOOL present = FALSE, defaulted = FALSE;
    PACL dacl = nullptr;
    bool ok = GetSecurityDescriptorDacl(sd, &present, &dacl, &defaulted) && present &&
              SetNamedSecurityInfoW(const_cast<LPWSTR>(dir.c_str()), SE_FILE_OBJECT,
                                    DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, nullptr, nullptr,
                                    dacl, nullptr) == ERROR_SUCCESS;
    LocalFree(sd);
    if (!ok) logf("setup: cannot protect %s (%lu)", narrow(dir).c_str(), GetLastError());
    return ok;
}

// A new folder with that security from the start (fails when the name exists: nobody
// can have put files in it before).
bool createSecureDir(const std::wstring& dir, const wchar_t* sddl) {
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &sa.lpSecurityDescriptor, nullptr)) {
        return false;
    }
    bool ok = CreateDirectoryW(dir.c_str(), &sa) != FALSE;
    LocalFree(sa.lpSecurityDescriptor);
    return ok;
}

bool insideFolder(const std::wstring& path, const std::wstring& folder) {
    if (folder.empty() || path.size() <= folder.size()) return false;
    return _wcsnicmp(path.c_str(), folder.c_str(), folder.size()) == 0 && (path[folder.size()] == L'\\' || path[folder.size()] == L'/');
}

std::wstring parentDir(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash);
}

bool ensureDirTree(const std::wstring& dir) {
    if (dir.empty()) return false;
    DWORD a = GetFileAttributesW(dir.c_str());
    if (a != INVALID_FILE_ATTRIBUTES) return (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
    std::wstring parent = parentDir(dir);
    if (!parent.empty() && parent != dir && parent.back() != L':' && !ensureDirTree(parent)) return false;
    return CreateDirectoryW(dir.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
}

bool writeBytes(const std::wstring& path, const void* data, DWORD size) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool ok = WriteFile(h, data, size, &written, nullptr) && written == size && FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok) DeleteFileW(path.c_str());
    return ok;
}

// Puts `tmp` in place of `path`. A running program cannot be overwritten but can be
// renamed: the old file is then moved aside ("<name>.old") and deleted when possible
// (MultiMouse also deletes its ".old" file when it starts).
bool moveIntoPlace(const std::wstring& tmp, const std::wstring& path) {
    if (MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    std::wstring old = path + L".old";
    if (exists(old) && !DeleteFileW(old.c_str())) old = path + L".old" + std::to_wstring(GetTickCount64());
    if (MoveFileExW(path.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING) &&
        MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH)) {
        if (!DeleteFileW(old.c_str()) && isProcessElevated()) {
            MoveFileExW(old.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
        }
        logf("setup: %s was in use, replaced it by renaming", narrow(path).c_str());
        return true;
    }
    logf("setup: cannot replace %s (%lu)", narrow(path).c_str(), GetLastError());
    DeleteFileW(tmp.c_str());
    return false;
}

bool installPayload(int id, const std::wstring& path) {
    const void* data = nullptr;
    DWORD size = 0;
    if (!payloadData(id, data, size)) {
        logf("setup: payload %d missing", id);
        return false;
    }
    if (!ensureDirTree(parentDir(path))) return false;
    std::wstring tmp = path + L".new";
    if (!writeBytes(tmp, data, size)) {
        logf("setup: cannot write %s (%lu)", narrow(tmp).c_str(), GetLastError());
        return false;
    }
    return moveIntoPlace(tmp, path);
}

bool installCopyOf(const std::wstring& source, const std::wstring& path) {
    std::wstring tmp = path + L".new";
    if (!CopyFileW(source.c_str(), tmp.c_str(), FALSE)) {
        logf("setup: cannot copy %s (%lu)", narrow(source).c_str(), GetLastError());
        return false;
    }
    // A downloaded setup carries the "from the internet" mark; the installed copy is ours.
    DeleteFileW((tmp + L":Zone.Identifier").c_str());
    return moveIntoPlace(tmp, path);
}

void removeFile(const std::wstring& path) {
    if (!exists(path)) return;
    if (!DeleteFileW(path.c_str()) && isProcessElevated()) MoveFileExW(path.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
}

// Leftovers of replaced files ("MultiMouse.exe.old", "*.new").
void sweepLeftovers(const std::wstring& dir) {
    for (const wchar_t* pattern : {L"\\*.old*", L"\\*.new", L"\\*.tmp"}) {
        WIN32_FIND_DATAW fd{};
        HANDLE h = FindFirstFileW((dir + pattern).c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) DeleteFileW((dir + L"\\" + fd.cFileName).c_str());
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
}

uint64_t folderSize(const std::wstring& dir) {
    uint64_t total = 0;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            total += folderSize(dir + L"\\" + fd.cFileName);
        } else {
            total += (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return total;
}

std::wstring knownFolder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &p)) && p) out = p;
    CoTaskMemFree(p);
    return out;
}

std::wstring regString(HKEY root, const wchar_t* key, const wchar_t* value) {
    DWORD size = 0;
    if (RegGetValueW(root, key, value, RRF_RT_REG_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS || size < 2) return {};
    std::wstring buf(size / sizeof(wchar_t) + 1, L'\0');
    if (RegGetValueW(root, key, value, RRF_RT_REG_SZ, nullptr, buf.data(), &size) != ERROR_SUCCESS) return {};
    buf.resize(wcslen(buf.c_str()));
    return buf;
}

bool setString(HKEY key, const wchar_t* name, const std::wstring& value) {
    return RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                          static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

bool setDword(HKEY key, const wchar_t* name, DWORD value) {
    return RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value)) == ERROR_SUCCESS;
}

// Runs a program and waits for it; returns its exit code (or `failure`).
DWORD runAndWait(const std::wstring& exe, const std::wstring& args, DWORD timeoutMs, DWORD failure = 0xFFFFFFFF) {
    std::wstring cmd = L"\"" + exe + L"\" " + args;
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring dir = parentDir(exe);
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, dir.empty() ? nullptr : dir.c_str(),
                        &si, &pi)) {
        logf("setup: cannot start %s (%lu)", narrow(cmd).c_str(), GetLastError());
        return failure;
    }
    DWORD code = failure;
    if (WaitForSingleObject(pi.hProcess, timeoutMs) == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code);
    else logf("setup: %s did not finish in time", narrow(cmd).c_str());
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    logf("setup: %s -> %lu", narrow(cmd).c_str(), code);
    return code;
}

std::wstring g_extractDir;                        // created by extractAppToTemp()
HANDLE g_extractLock = INVALID_HANDLE_VALUE;      // keeps it from being renamed or replaced

// The folder was created by this process (not put there by someone else in between).
bool ownedByThisToken(HANDLE h) {
    PSID owner = nullptr;
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (GetSecurityInfo(h, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION, &owner, nullptr, nullptr, nullptr, &sd) !=
        ERROR_SUCCESS) {
        return false;
    }
    bool ok = false;
    HANDLE token = nullptr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        alignas(TOKEN_OWNER) BYTE buf[SECURITY_MAX_SID_SIZE + sizeof(TOKEN_OWNER)];
        DWORD n = 0;
        if (GetTokenInformation(token, TokenOwner, buf, sizeof(buf), &n)) {
            ok = owner && EqualSid(owner, reinterpret_cast<TOKEN_OWNER*>(buf)->Owner);
        }
        CloseHandle(token);
    }
    LocalFree(sd);
    return ok;
}

// Opens the new folder without sharing delete access, so that while this setup runs
// nobody can rename it, put another folder in its place or rename a folder above it,
// and returns its real path (no junction on the way that could be pointed elsewhere).
std::wstring lockNewDir(const std::wstring& dir) {
    HANDLE h = CreateFileW(dir.c_str(), FILE_READ_ATTRIBUTES | READ_CONTROL, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h == INVALID_HANDLE_VALUE) return {};
    BY_HANDLE_FILE_INFORMATION info{};
    wchar_t real[MAX_PATH * 2] = {};
    DWORD n = 0;
    if (GetFileInformationByHandle(h, &info) && (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
        !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && ownedByThisToken(h) &&
        (n = GetFinalPathNameByHandleW(h, real, static_cast<DWORD>(std::size(real)), FILE_NAME_NORMALIZED)) > 0 &&
        n < std::size(real)) {
        std::wstring path(real, n);
        if (path.rfind(L"\\\\?\\UNC\\", 0) == 0) {
            path.clear();  // a network folder: not used
        } else if (path.rfind(L"\\\\?\\", 0) == 0) {
            path = path.substr(4);
        }
        if (!path.empty()) {
            g_extractLock = h;
            return path;
        }
    }
    CloseHandle(h);
    return {};
}

// MultiMouse.exe from the payload in a temporary folder. With administrator rights
// the folder is new and only administrators may change it: a program (or a DLL next
// to it) the user's processes could swap must never run elevated.
std::wstring extractAppToTemp() {
    if (g_extractDir.empty()) {
        std::wstring base = tempDir() + L"MultiMouse-Setup-" + std::to_wstring(GetCurrentProcessId());
        if (!isProcessElevated()) {
            if (ensureDirTree(base)) g_extractDir = base;
        } else {
            for (int i = 0; i < 20 && g_extractDir.empty(); ++i) {
                std::wstring d = base + L"-" + std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(i);
                if (createSecureDir(d, kAdminOnlySddl)) g_extractDir = lockNewDir(d);
            }
        }
        if (g_extractDir.empty()) {
            logf("setup: no folder for a temporary copy of MultiMouse (%lu)", GetLastError());
            return {};
        }
    }
    std::wstring exe = g_extractDir + L"\\MultiMouse.exe";
    if (exists(exe)) return exe;
    return installPayload(MM_PAYLOAD_APP, exe) ? exe : std::wstring();
}

// The MultiMouse.exe to run for an installation. `trusted`: only administrators can
// change that folder (all users). Elevated, any other folder's copy is not used.
std::wstring appExeFor(const std::wstring& dir, bool trusted) {
    std::wstring exe = dir + L"\\" + kAppExe;
    if (isProcessElevated() && !trusted) return extractAppToTemp();
    return exists(exe) ? exe : extractAppToTemp();
}

bool sameUserAsUs(HANDLE process) {
    HANDLE a = nullptr, b = nullptr;
    bool same = false;
    if (OpenProcessToken(process, TOKEN_QUERY, &a) && OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &b)) {
        BYTE ba[256], bb[256];
        DWORD na = 0, nb = 0;
        if (GetTokenInformation(a, TokenUser, ba, sizeof(ba), &na) && GetTokenInformation(b, TokenUser, bb, sizeof(bb), &nb)) {
            same = EqualSid(reinterpret_cast<TOKEN_USER*>(ba)->User.Sid, reinterpret_cast<TOKEN_USER*>(bb)->User.Sid) != FALSE;
        }
    }
    if (a) CloseHandle(a);
    if (b) CloseHandle(b);
    return same;
}

// MultiMouse processes of this user in this session (never the service's).
int endUserCopies() {
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    int n = 0;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
        if (_wcsicmp(pe.szExeFile, kAppExe) != 0 || pe.th32ProcessID == GetCurrentProcessId()) continue;
        DWORD s = 0;
        if (!ProcessIdToSessionId(pe.th32ProcessID, &s) || s != session) continue;
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pe.th32ProcessID);
        if (!h) continue;
        if (sameUserAsUs(h) && TerminateProcess(h, 1)) {
            WaitForSingleObject(h, 3000);
            ++n;
        }
        CloseHandle(h);
    }
    CloseHandle(snap);
    return n;
}

bool appRunning() {
    HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, kMutexName);
    if (!m) return false;
    CloseHandle(m);
    return true;
}

bool stopServiceIfRunning() {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) return false;
    SC_HANDLE svc = OpenServiceW(scm, kServiceName, SERVICE_STOP | SERVICE_QUERY_STATUS);
    bool stopped = false;
    if (svc) {
        SERVICE_STATUS st{};
        if (ControlService(svc, SERVICE_CONTROL_STOP, &st) || GetLastError() == ERROR_SERVICE_NOT_ACTIVE) {
            for (int i = 0; i < 100 && QueryServiceStatus(svc, &st) && st.dwCurrentState != SERVICE_STOPPED; ++i) Sleep(100);
            stopped = true;
        }
        CloseServiceHandle(svc);
    }
    CloseServiceHandle(scm);
    if (stopped) logf("setup: helper service stopped");
    return stopped;
}

std::wstring linkPath(bool machine, bool desktop) {
    std::wstring dir = desktop ? knownFolder(machine ? FOLDERID_PublicDesktop : FOLDERID_Desktop)
                               : knownFolder(machine ? FOLDERID_CommonPrograms : FOLDERID_Programs);
    return dir.empty() ? std::wstring() : dir + L"\\MultiMouse.lnk";
}

bool createLink(const std::wstring& lnk, const std::wstring& target, const std::wstring& args, const std::wstring& desc) {
    IShellLinkW* link = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW,
                                reinterpret_cast<void**>(&link)))) {
        return false;
    }
    link->SetPath(target.c_str());
    link->SetArguments(args.c_str());
    link->SetWorkingDirectory(parentDir(target).c_str());
    link->SetDescription(desc.c_str());
    link->SetIconLocation(target.c_str(), 0);
    IPersistFile* file = nullptr;
    bool ok = SUCCEEDED(link->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&file))) &&
              SUCCEEDED(file->Save(lnk.c_str(), TRUE));
    if (file) file->Release();
    link->Release();
    if (!ok) logf("setup: cannot create %s", narrow(lnk).c_str());
    return ok;
}

struct ComScope {
    bool ok;
    ComScope() : ok(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) {}
    ~ComScope() {
        if (ok) CoUninitialize();
    }
};

// ShellExecute through Explorer, so the program runs with the user's normal rights
// even when the setup itself is elevated.
bool shellExecuteAsUser(const std::wstring& file, const std::wstring& args, const std::wstring& dir) {
    bool ok = false;
    IShellWindows* windows = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER, IID_IShellWindows,
                                reinterpret_cast<void**>(&windows)))) {
        return false;
    }
    VARIANT empty;
    VariantInit(&empty);
    long hwnd = 0;
    IDispatch* desktop = nullptr;
    if (SUCCEEDED(windows->FindWindowSW(&empty, &empty, SWC_DESKTOP, &hwnd, SWFO_NEEDDISPATCH, &desktop)) && desktop) {
        IServiceProvider* sp = nullptr;
        IShellBrowser* browser = nullptr;
        IShellView* view = nullptr;
        IDispatch* background = nullptr;
        IShellFolderViewDual* folderView = nullptr;
        IDispatch* app = nullptr;
        IShellDispatch2* shell = nullptr;
        if (SUCCEEDED(desktop->QueryInterface(IID_IServiceProvider, reinterpret_cast<void**>(&sp))) &&
            SUCCEEDED(sp->QueryService(SID_STopLevelBrowser, IID_IShellBrowser, reinterpret_cast<void**>(&browser))) &&
            SUCCEEDED(browser->QueryActiveShellView(&view)) &&
            SUCCEEDED(view->GetItemObject(SVGIO_BACKGROUND, IID_IDispatch, reinterpret_cast<void**>(&background))) &&
            SUCCEEDED(background->QueryInterface(IID_IShellFolderViewDual, reinterpret_cast<void**>(&folderView))) &&
            SUCCEEDED(folderView->get_Application(&app)) &&
            SUCCEEDED(app->QueryInterface(IID_IShellDispatch2, reinterpret_cast<void**>(&shell)))) {
            BSTR bFile = SysAllocString(file.c_str());
            VARIANT vArgs, vDir, vOp, vShow;
            VariantInit(&vArgs);
            VariantInit(&vDir);
            VariantInit(&vOp);
            VariantInit(&vShow);
            vArgs.vt = VT_BSTR;
            vArgs.bstrVal = SysAllocString(args.c_str());
            vDir.vt = VT_BSTR;
            vDir.bstrVal = SysAllocString(dir.c_str());
            vOp.vt = VT_BSTR;
            vOp.bstrVal = SysAllocString(L"open");
            vShow.vt = VT_I4;
            vShow.lVal = SW_SHOWNORMAL;
            ok = SUCCEEDED(shell->ShellExecute(bFile, vArgs, vDir, vOp, vShow));
            SysFreeString(bFile);
            VariantClear(&vArgs);
            VariantClear(&vDir);
            VariantClear(&vOp);
        }
        if (shell) shell->Release();
        if (app) app->Release();
        if (folderView) folderView->Release();
        if (background) background->Release();
        if (view) view->Release();
        if (browser) browser->Release();
        if (sp) sp->Release();
        desktop->Release();
    }
    windows->Release();
    return ok;
}

std::wstring quoteArg(const std::wstring& s) { return L"\"" + s + L"\""; }

std::wstring todayYmd() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t buf[16];
    swprintf(buf, 16, L"%04u%02u%02u", static_cast<unsigned>(t.wYear), static_cast<unsigned>(t.wMonth),
             static_cast<unsigned>(t.wDay));
    return buf;
}

}  // namespace

// ====================================================================== plan

std::vector<ComponentInfo> components() {
    return {
        {kCompService, tr(L"補助サービス（ロック画面・管理者のウィンドウ・タスクバー）"),
         tr(L"ロック画面・サインイン画面・UAC の画面、タスクマネージャーなど管理者のウィンドウ、タスクバーの上でも、"
            L"ポインタを表示・操作できるようにする Windows のサービスです。インストールには管理者の確認が必要です。"),
         false, false},
        {kCompEnglish, tr(L"英語の表示（English UI）"),
         tr(L"設定画面を英語で表示するためのファイル（lang\\en.txt）です。Windows の表示言語が日本語以外のときは"
            L"自動で英語になります（設定の「基本」で切り替えられます）。"),
         true, false},
        {kCompCleanup, tr(L"クリーンアップツール"),
         tr(L"MultiMouse を削除した後に残った自動起動・補助サービス・記録を取り除き、Windows のマウスの設定を元に戻す"
            L"ツールです（インストール先の tools フォルダ）。"),
         false, false},
        {kCompStartMenu, tr(L"スタートメニューに登録する"), tr(L"スタートメニューに MultiMouse を追加します。"), true,
         true},
        {kCompDesktop, tr(L"デスクトップにショートカットを作る"),
         tr(L"デスクトップに MultiMouse のショートカットを作ります。"), false, true},
        {kCompAutostart, tr(L"Windows の起動時に開始する"),
         tr(L"サインインしたときに MultiMouse を自動で起動します（セットアップを実行したユーザーだけ）。"
            L"あとから設定画面でも変更できます。"),
         true, true},
    };
}

bool Plan::has(const char* component) const {
    return std::find(components.begin(), components.end(), component) != components.end();
}

void Plan::set(const char* component, bool on) {
    auto it = std::find(components.begin(), components.end(), component);
    if (on && it == components.end()) components.emplace_back(component);
    if (!on && it != components.end()) components.erase(it);
}

InstallManifest Plan::manifest() const {
    InstallManifest m;
    m.version = MM_VERSION;
    m.scope = machine ? "machine" : "user";
    m.features = features;
    m.components = components;
    m.offered = allFeatureKeys();
    return m;
}

std::wstring defaultDir(bool machine) {
    std::wstring base = knownFolder(machine ? FOLDERID_ProgramFiles : FOLDERID_UserProgramFiles);
    if (base.empty()) {
        wchar_t env[MAX_PATH] = {};
        DWORD n = GetEnvironmentVariableW(machine ? L"ProgramFiles" : L"LOCALAPPDATA", env, MAX_PATH);
        base = n && n < MAX_PATH ? std::wstring(env) + (machine ? L"" : L"\\Programs") : std::wstring(L"C:\\Program Files");
    }
    return base + L"\\MultiMouse";
}

Plan defaultPlan(bool machine) {
    Plan p;
    p.machine = machine;
    p.dir = defaultDir(machine);
    p.features = defaultFeatureSelection();
    for (const auto& c : components()) {
        if (c.defaultOn) p.components.emplace_back(c.key);
    }
    // For all users the service is part of the normal experience (the UAC prompt
    // appears anyway); a service set up earlier stays selected.
    if (machine || serviceInstalled()) p.set(kCompService, true);
    return p;
}

Existing findExisting() {
    Existing e;
    for (HKEY root : {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER}) {
        std::wstring dir = regString(root, kUninstallKey, L"InstallLocation");
        if (dir.empty()) continue;
        while (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/')) dir.pop_back();
        e.found = true;
        e.machine = root == HKEY_LOCAL_MACHINE;
        e.dir = dir;
        e.version = regString(root, kUninstallKey, L"DisplayVersion");
        break;
    }
    if (!e.found) {
        // Started from an installation whose registration is gone.
        std::wstring dir = parentDir(exePath());
        std::string text;
        InstallManifest m;
        if (readWholeFile(dir + L"\\" + kManifestFile, text) && parseInstallManifest(text, m)) {
            e.found = true;
            e.machine = m.scope != "user";
            e.dir = dir;
            e.version = widen(m.version);
        }
    }
    if (e.found) {
        std::string text;
        e.hasManifest = readWholeFile(e.dir + L"\\" + kManifestFile, text) && parseInstallManifest(text, e.manifest);
    }
    return e;
}

Plan planFor(const Existing& e) {
    Plan p = defaultPlan(e.machine);
    p.dir = e.dir;
    if (e.hasManifest) {
        p.features = featuresAfterUpdate(e.manifest);
        p.components = e.manifest.components;
    }
    return p;
}

std::wstring describe(DWORD result) {
    switch (result) {
        case kOk: return tr(L"完了しました。");
        case kCancelled: return tr(L"取り消しました。");
        case kFilesFailed: return tr(L"ファイルをコピー・削除できませんでした。ほかのプログラムが使っていないか確認してください。");
        case kRegistryFailed: return tr(L"「アプリと機能」への登録を変更できませんでした。");
        case kServiceFailed: return tr(L"補助サービスを設定できませんでした。");
        case kBadArguments: return tr(L"コマンドラインの指定が正しくありません。");
        case kNotElevated: return tr(L"管理者の権限がありません。");
        case kElevationRefused: return tr(L"管理者の確認が取り消されました。");
        case kAppStillRunning: return tr(L"MultiMouse を終了できませんでした。MultiMouse を終了してからもう一度実行してください。");
        case kNotInstalled: return tr(L"MultiMouse はインストールされていません。");
        case kServiceLeft:
            return tr(L"補助サービス（ロック画面のポインタ）を削除できませんでした。もう一度アンインストールを実行し、"
                      L"管理者の確認で「はい」を選んでください。");
        default: return trf(L"エラーが発生しました（コード %1）。", {std::to_wstring(result)});
    }
}

// ====================================================================== steps

DWORD closeRunningApp() {
    int asked = 0;
    for (HWND w = FindWindowExW(nullptr, nullptr, kMainWindowClass, nullptr); w;
         w = FindWindowExW(nullptr, w, kMainWindowClass, nullptr)) {
        PostMessageW(w, WM_MM_EXIT_FOR_UNINSTALL, 0, 0);
        ++asked;
    }
    for (int i = 0; i < 80 && appRunning(); ++i) Sleep(100);
    // Copies that did not quit (older versions, not responding): end them and put the
    // Windows pointers back (their mouse settings come back when MultiMouse starts).
    int ended = endUserCopies();
    if (ended) SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0);
    for (int i = 0; i < 20 && appRunning(); ++i) Sleep(100);
    logf("setup: asked %d MultiMouse windows to quit, ended %d processes", asked, ended);
    return appRunning() ? kAppStillRunning : kOk;
}

bool serviceInstalled() {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) return false;
    SC_HANDLE svc = OpenServiceW(scm, kServiceName, SERVICE_QUERY_STATUS);
    if (svc) CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return svc != nullptr;
}

DWORD installFiles(const Plan& plan, const Progress& progress) {
    bool created = !exists(plan.dir);
    if (!ensureDirTree(plan.dir)) {
        logf("setup: cannot create %s (%lu)", narrow(plan.dir).c_str(), GetLastError());
        return kFilesFailed;
    }
    if (plan.machine && !insideFolder(plan.dir, knownFolder(FOLDERID_ProgramFiles)) &&
        !insideFolder(plan.dir, knownFolder(FOLDERID_ProgramFilesX86))) {
        // Outside Program Files a new folder may inherit "every user may change" (in
        // the root of C: for instance). A folder of our own gets Program Files' kind
        // of protection.
        std::wstring leaf = plan.dir.substr(plan.dir.find_last_of(L"\\/") + 1);
        if (created || _wcsicmp(leaf.c_str(), L"MultiMouse") == 0) {
            if (!setDirSecurity(plan.dir, kMachineDirSddl)) return kFilesFailed;
        } else {
            logf("setup: %s existed before; its permissions are left as they are", narrow(plan.dir).c_str());
        }
    }
    sweepLeftovers(plan.dir);
    for (const auto& f : kPayload) {
        std::wstring target = plan.dir + L"\\" + f.path;
        if (f.component && !plan.has(f.component)) {
            removeFile(target);
            continue;
        }
        if (progress) progress(trf(L"コピーしています: %1", {f.path}));
        if (!installPayload(f.id, target)) return kFilesFailed;
    }
    RemoveDirectoryW((plan.dir + L"\\lang").c_str());   // only when empty
    RemoveDirectoryW((plan.dir + L"\\tools").c_str());
    // The setup itself, for "Modify" and "Uninstall" in Apps & features.
    std::wstring self = exePath();
    std::wstring copy = plan.dir + L"\\" + kSetupCopy;
    if (!sameFile(self, copy) && !installCopyOf(self, copy)) return kFilesFailed;
    if (!writeFileAtomic(plan.dir + L"\\" + kManifestFile, serializeInstallManifest(plan.manifest()))) {
        logf("setup: cannot write install.json (%lu)", GetLastError());
        return kFilesFailed;
    }
    // MultiMouse.exe belongs to the setup now: turning the helper service off must
    // not delete it (the service removes the program only when it put it there).
    DeleteFileW((plan.dir + L"\\" + kServiceMarker).c_str());
    logf("setup: files installed to %s", narrow(plan.dir).c_str());
    return kOk;
}

DWORD registerUninstall(const Plan& plan) {
    HKEY root = plan.machine ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
    HKEY key = nullptr;
    if (RegCreateKeyExW(root, kUninstallKey, 0, nullptr, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &key, nullptr) !=
        ERROR_SUCCESS) {
        logf("setup: cannot create the uninstall key (%lu)", GetLastError());
        return kRegistryFailed;
    }
    std::wstring setup = quoteArg(plan.dir + L"\\" + kSetupCopy);
    bool ok = setString(key, L"DisplayName", L"MultiMouse") && setString(key, L"DisplayVersion", widen(MM_VERSION)) &&
              setString(key, L"Publisher", L"MultiMouse") &&
              setString(key, L"DisplayIcon", plan.dir + L"\\" + kAppExe + L",0") &&
              setString(key, L"InstallLocation", plan.dir) &&
              setString(key, L"UninstallString", setup + L" --uninstall") &&
              setString(key, L"QuietUninstallString", setup + L" --uninstall --quiet") &&
              setString(key, L"ModifyPath", setup + L" --modify") && setString(key, L"InstallDate", todayYmd()) &&
              setString(key, L"Comments", tr(L"マウス・ペン・タッチごとに専用のポインタを表示します。")) &&
              setDword(key, L"NoRepair", 1) &&
              setDword(key, L"EstimatedSize", static_cast<DWORD>(folderSize(plan.dir) / 1024));
    RegCloseKey(key);
    return ok ? kOk : kRegistryFailed;
}

DWORD createShortcuts(const Plan& plan) {
    ComScope com;
    std::wstring exe = plan.dir + L"\\" + kAppExe;
    std::wstring desc = tr(L"マウス・ペン・タッチごとに専用のポインタを表示します。");
    bool ok = true;
    for (bool desktop : {false, true}) {
        std::wstring lnk = linkPath(plan.machine, desktop);
        if (lnk.empty()) continue;
        if (plan.has(desktop ? kCompDesktop : kCompStartMenu)) {
            ok = createLink(lnk, exe, L"--show", desc) && ok;
        } else {
            DeleteFileW(lnk.c_str());
        }
    }
    return ok ? kOk : kFilesFailed;
}

DWORD applyService(const Plan& plan, const std::wstring& userConfig) {
    if (!plan.has(kCompService)) {
        return serviceInstalled() ? removeService(plan.dir) : static_cast<DWORD>(kOk);
    }
    // The service runs C:\Program Files\MultiMouse\MultiMouse.exe as SYSTEM, and
    // "--secure-install" runs with administrator rights: both use a copy written from
    // this setup's own payload into Program Files, never the program of an "only me"
    // installation (the user's processes can change that one).
    std::wstring pf = defaultDir(true);
    std::wstring exe = pf + L"\\" + kAppExe;
    bool setupManaged = exists(pf + L"\\" + kManifestFile) && !exists(pf + L"\\" + kServiceMarker) && exists(exe);
    if (!setupManaged) {
        if (!ensureDirTree(pf) || !installPayload(MM_PAYLOAD_APP, exe)) return kServiceFailed;
        installPayload(MM_PAYLOAD_ENGLISH, pf + L"\\lang\\en.txt");
        // The service's own copy: turning the service off removes it again.
        writeFileAtomic(pf + L"\\" + kServiceMarker, "MultiMouse secure desktop service binary\r\n");
    }
    DWORD code = runAndWait(exe, L"--secure-install " + quoteArg(userConfig), 120000);
    return code == 0 ? kOk : kServiceFailed;
}

DWORD removeService(const std::wstring&) {
    std::wstring programFiles = defaultDir(true);
    if (!serviceInstalled() && !exists(programFiles + L"\\" + kServiceMarker)) return kOk;
    // This setup's own MultiMouse.exe (current version), from a folder only
    // administrators can change.
    std::wstring exe = extractAppToTemp();
    if (exe.empty()) return kServiceFailed;
    DWORD code = runAndWait(exe, L"--secure-uninstall", 60000);
    return code == 0 ? kOk : kServiceFailed;
}

DWORD removeInstallation(bool machine, const std::wstring& dir) {
    bool ok = true;
    // Files still in use (the installed setup that runs this, a MultiMouse.exe another
    // user still runs) are moved out of the folder, so the folder goes now.
    std::wstring park;
    for (const auto& f : kPayload) file_removal::removeOrPark(dir + L"\\" + f.path, park);
    file_removal::removeOrPark(dir + L"\\" + kManifestFile, park);
    file_removal::removeOrPark(dir + L"\\" + kSetupCopy, park);
    file_removal::removeOrPark(dir + L"\\" + kServiceMarker, park);
    sweepLeftovers(dir);
    for (const wchar_t* sub : {L"lang", L"tools", L"images", L"logs"}) RemoveDirectoryW((dir + L"\\" + sub).c_str());
    if (!RemoveDirectoryW(dir.c_str()) && exists(dir)) {
        logf("setup: %s is not empty or in use, left in place", narrow(dir).c_str());
        if (isProcessElevated()) MoveFileExW(dir.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
        ok = false;
    }
    {
        ComScope com;
        for (bool desktop : {false, true}) {
            std::wstring lnk = linkPath(machine, desktop);
            if (!lnk.empty()) DeleteFileW(lnk.c_str());
        }
    }
    LONG r = RegDeleteKeyExW(machine ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER, kUninstallKey, KEY_WOW64_64KEY, 0);
    if (r != ERROR_SUCCESS && r != ERROR_FILE_NOT_FOUND) {
        logf("setup: cannot delete the uninstall key (%ld)", r);
        ok = false;
    }
    logf("setup: removed the installation in %s (%s)", narrow(dir).c_str(), ok ? "ok" : "with problems");
    return ok ? kOk : kFilesFailed;
}

void applyAutostart(const Plan& plan) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) == ERROR_SUCCESS) {
        if (plan.has(kCompAutostart)) {
            setString(key, L"MultiMouse", quoteArg(plan.dir + L"\\" + kAppExe) + L" --autostart");
        } else {
            RegDeleteValueW(key, L"MultiMouse");
        }
        RegCloseKey(key);
    }
    // MultiMouse remembers the copy the user started before the service started its
    // own; autostart would prefer an old portable copy over the installed program.
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kAppKey, 0, KEY_SET_VALUE, &key) == ERROR_SUCCESS) {
        RegDeleteValueW(key, L"LauncherPath");
        RegCloseKey(key);
    }
}

namespace {

// The program a shortcut or a command line starts ("C:\...\MultiMouse.exe" --x).
std::wstring commandProgram(const std::wstring& cmd) {
    if (cmd.empty()) return {};
    if (cmd[0] == L'"') {
        size_t end = cmd.find(L'"', 1);
        return end == std::wstring::npos ? cmd.substr(1) : cmd.substr(1, end - 1);
    }
    size_t space = cmd.find(L' ');
    return space == std::wstring::npos ? cmd : cmd.substr(0, space);
}

std::wstring linkTarget(const std::wstring& lnk) {
    std::wstring out;
    IShellLinkW* link = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW,
                                reinterpret_cast<void**>(&link)))) {
        return out;
    }
    IPersistFile* file = nullptr;
    if (SUCCEEDED(link->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&file))) &&
        SUCCEEDED(file->Load(lnk.c_str(), STGM_READ))) {
        wchar_t path[MAX_PATH * 2] = {};
        if (SUCCEEDED(link->GetPath(path, static_cast<int>(std::size(path)), nullptr, SLGP_RAWPATH))) out = path;
    }
    if (file) file->Release();
    link->Release();
    return out;
}

// The autostart entry "MultiMouse" of a user's Run key, when the program it starts is
// gone (or lay in the removed folder).
void removeDeadAutostart(HKEY userRoot, const std::wstring& removedDir) {
    HKEY run = nullptr;
    if (RegOpenKeyExW(userRoot, kRunKey, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &run) != ERROR_SUCCESS) return;
    std::wstring exe = commandProgram(regString(run, nullptr, L"MultiMouse"));
    if (!exe.empty() && (!exists(exe) || insideFolder(exe, removedDir))) {
        RegDeleteValueW(run, L"MultiMouse");
        logf("setup: removed the autostart entry for %s", narrow(exe).c_str());
    }
    RegCloseKey(run);
}

// Every user's traces of an all users installation (elevated): the autostart entries
// and, with removeData, the settings and logs of each user on this PC (and of SYSTEM,
// which the helper service runs as).
void removeUsersLeftovers(const std::wstring& removedDir, bool removeData) {
    HKEY users = HKEY_USERS;
    wchar_t sid[256];
    for (DWORD i = 0;; ++i) {
        DWORD n = static_cast<DWORD>(std::size(sid));
        if (RegEnumKeyExW(users, i, sid, &n, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        std::wstring name(sid, n);
        if (name.size() > 8 && name.compare(name.size() - 8, 8, L"_Classes") == 0) continue;
        HKEY hive = nullptr;
        if (RegOpenKeyExW(users, name.c_str(), 0, KEY_READ | KEY_WRITE | DELETE, &hive) != ERROR_SUCCESS) continue;
        removeDeadAutostart(hive, removedDir);
        if (removeData) RegDeleteTreeW(hive, kAppKey);
        RegCloseKey(hive);
    }
    if (!removeData) return;
    HKEY list = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\ProfileList", 0,
                      KEY_READ | KEY_WOW64_64KEY, &list) != ERROR_SUCCESS) {
        return;
    }
    for (DWORD i = 0;; ++i) {
        DWORD n = static_cast<DWORD>(std::size(sid));
        if (RegEnumKeyExW(list, i, sid, &n, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        wchar_t raw[MAX_PATH] = {};
        DWORD size = sizeof(raw);
        if (RegGetValueW(list, sid, L"ProfileImagePath", RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, raw, &size) !=
            ERROR_SUCCESS) {
            continue;
        }
        wchar_t profile[MAX_PATH] = {};
        DWORD m = ExpandEnvironmentStringsW(raw, profile, static_cast<DWORD>(std::size(profile)));
        if (m == 0 || m > std::size(profile)) continue;
        for (const wchar_t* sub : {L"\\AppData\\Roaming\\MultiMouse", L"\\AppData\\Local\\MultiMouse"}) {
            std::wstring dir = std::wstring(profile) + sub;
            if (exists(dir) && !file_removal::removeTreeIfReal(dir)) logf("setup: %s could not be removed", narrow(dir).c_str());
        }
    }
    RegCloseKey(list);
}

// What the uninstall leaves of the current user (not elevated): the downloaded updates
// always, the settings and logs unless kept, autostart, shortcuts and an entry in
// "Apps & features" that point at the removed program.
void cleanupCurrentUser(const Existing& e, bool removeSettings) {
    std::wstring local = knownFolder(FOLDERID_LocalAppData);
    std::wstring roaming = knownFolder(FOLDERID_RoamingAppData);
    if (!local.empty()) {
        file_removal::removeTree(local + L"\\MultiMouse\\Updates");
        if (removeSettings) file_removal::removeTree(local + L"\\MultiMouse");
    }
    if (removeSettings && !roaming.empty()) file_removal::removeTree(roaming + L"\\MultiMouse");
    if (removeSettings) RegDeleteTreeW(HKEY_CURRENT_USER, kAppKey);
    removeDeadAutostart(HKEY_CURRENT_USER, e.dir);
    {
        ComScope com;
        for (bool machine : {false, true}) {
            for (bool desktop : {false, true}) {
                std::wstring lnk = linkPath(machine, desktop);
                if (lnk.empty() || !exists(lnk)) continue;
                std::wstring target = linkTarget(lnk);
                if (target.empty() || !exists(target) || insideFolder(target, e.dir)) {
                    if (DeleteFileW(lnk.c_str())) logf("setup: removed the shortcut %s", narrow(lnk).c_str());
                }
            }
        }
    }
    for (HKEY root : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {
        std::wstring loc = regString(root, kUninstallKey, L"InstallLocation");
        if (!loc.empty() && !exists(loc + L"\\" + kAppExe) && !exists(loc + L"\\" + kSetupCopy)) {
            if (RegDeleteKeyExW(root, kUninstallKey, KEY_WOW64_64KEY, 0) == ERROR_SUCCESS) {
                logf("setup: removed a stale entry in Apps & features");
            }
        }
    }
}

}  // namespace

DWORD runAppUninstall(const std::wstring& dir, bool machine, bool removeSettings) {
    std::wstring exe = appExeFor(dir, machine);
    if (exe.empty()) return kFilesFailed;
    std::wstring args = L"--uninstall --quiet --keep-service";
    if (removeSettings) args += L" --remove-settings";
    DWORD code = runAndWait(exe, args, 120000);
    return code == 0 ? kOk : kFilesFailed;
}

bool launchApp(const std::wstring& dir) {
    std::wstring exe = dir + L"\\" + kAppExe;
    if (isProcessElevated()) {
        ComScope com;
        if (shellExecuteAsUser(exe, L"--show", dir)) return true;
        logf("setup: could not start MultiMouse through Explorer, starting it directly");
    }
    return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", exe.c_str(), L"--show", dir.c_str(), SW_SHOWNORMAL)) > 32;
}

// ====================================================================== elevation

namespace {
DWORD runStep(const std::wstring& step, const Plan& plan, const std::wstring& userConfig) {
    logf("setup: step %s (%s, %s)", narrow(step).c_str(), plan.machine ? "all users" : "this user", narrow(plan.dir).c_str());
    if (step == L"install") {
        if (!plan.machine) return kBadArguments;
        stopServiceIfRunning();
        DWORD r = installFiles(plan, nullptr);
        if (r == kOk) r = registerUninstall(plan);
        if (r == kOk && createShortcuts(plan) != kOk) logf("setup: some shortcuts could not be created");
        if (r == kOk) r = applyService(plan, userConfig);
        return r;
    }
    if (step == L"service") return applyService(plan, userConfig);
    if (step == L"uninstall") {
        DWORD s = removeService(plan.dir);
        DWORD r = plan.machine ? removeInstallation(true, plan.dir) : static_cast<DWORD>(kOk);
        if (plan.machine) removeUsersLeftovers(plan.dir, plan.removeData);
        return r != kOk ? r : s;
    }
    return kBadArguments;
}

std::wstring argValue(const std::vector<std::wstring>& args, const wchar_t* name) {
    for (size_t i = 0; i + 1 < args.size(); ++i) {
        if (args[i] == name) return args[i + 1];
    }
    return {};
}
}  // namespace

DWORD runElevatedStep(HWND owner, const std::wstring& step, const Plan& plan, const std::wstring& userConfig) {
    if (isProcessElevated()) return runStep(step, plan, userConfig);
    std::wstring args = L"--elevated " + step + L" --scope " + (plan.machine ? L"machine" : L"user") + L" --dir " +
                        quoteArg(plan.dir) + L" --features " + quoteArg(widen(joinFeatureList(plan.features))) +
                        L" --components " + quoteArg(joinComponents(plan.components)) + L" --lang " +
                        (lang::english() ? L"en" : L"ja");
    if (!userConfig.empty()) args += L" --config " + quoteArg(userConfig);
    if (plan.removeData) args += L" --remove-data";
    std::wstring exe = exePath();
    // The uninstall goes on from a copy in %TEMP%, which the user's processes could
    // swap before it runs elevated: the setup in the installation folder (all users:
    // only administrators can change it) takes the elevated part.
    if (step == L"uninstall" && plan.machine) {
        std::wstring installed = plan.dir + L"\\" + kSetupCopy;
        if (exists(installed)) exe = installed;
    }
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    sei.hwnd = owner;
    sei.lpVerb = L"runas";
    sei.lpFile = exe.c_str();
    sei.lpParameters = args.c_str();
    sei.nShow = SW_HIDE;
    if (!ShellExecuteExW(&sei) || !sei.hProcess) {
        DWORD err = GetLastError();
        logf("setup: elevation for %s failed (%lu)", narrow(step).c_str(), err);
        return err == ERROR_CANCELLED ? kElevationRefused : kNotElevated;
    }
    WaitForSingleObject(sei.hProcess, INFINITE);
    DWORD code = kNotElevated;
    GetExitCodeProcess(sei.hProcess, &code);
    CloseHandle(sei.hProcess);
    logf("setup: elevated %s finished (%lu)", narrow(step).c_str(), code);
    return code;
}

DWORD elevatedMain(const std::vector<std::wstring>& args) {
    if (!isProcessElevated()) return kNotElevated;
    Plan plan;
    std::wstring scope = argValue(args, L"--scope");
    plan.machine = scope != L"user";
    plan.dir = argValue(args, L"--dir");
    plan.features = parseFeatureList(narrow(argValue(args, L"--features")));
    plan.components = splitComponents(narrow(argValue(args, L"--components")));
    plan.removeData = std::find(args.begin(), args.end(), std::wstring(L"--remove-data")) != args.end();
    std::wstring step = argValue(args, L"--elevated");
    if (plan.dir.empty() || step.empty() || (scope != L"user" && scope != L"machine")) return kBadArguments;
    return runStep(step, plan, argValue(args, L"--config"));
}

// ====================================================================== whole operations

DWORD doInstall(HWND owner, const Plan& plan, const Existing& existing, const Progress& progress) {
    logf("setup: installing %s for %s to %s; features %s; components %s", MM_VERSION,
         plan.machine ? "all users" : "this user", narrow(plan.dir).c_str(), joinFeatureList(plan.features).c_str(),
         narrow(joinComponents(plan.components)).c_str());
    if (existing.found) logf("setup: replacing %s in %s", narrow(existing.version).c_str(), narrow(existing.dir).c_str());
    progress(tr(L"実行中の MultiMouse を終了しています…"));
    if (closeRunningApp() != kOk) return kAppStillRunning;

    std::wstring config = userConfigPath();
    DWORD result = kOk;
    if (plan.machine) {
        progress(tr(L"ファイルをコピーしています…（管理者の確認が表示されたら「はい」を選んでください）"));
        result = runElevatedStep(owner, L"install", plan, config);
        if (result != kOk && result != kServiceFailed) return result;
    } else {
        result = installFiles(plan, progress);
        if (result == kOk) result = registerUninstall(plan);
        if (result != kOk) return result;
        progress(tr(L"ショートカットを作っています…"));
        if (createShortcuts(plan) != kOk) logf("setup: some shortcuts could not be created");
        if (plan.has(kCompService) || serviceInstalled()) {
            progress(tr(L"補助サービスを設定しています…（管理者の確認が表示されたら「はい」を選んでください）"));
            DWORD s = runElevatedStep(owner, L"service", plan, config);
            if (s != kOk) result = s == kElevationRefused ? static_cast<DWORD>(kServiceFailed) : s;
        }
    }
    progress(tr(L"自動起動を設定しています…"));
    applyAutostart(plan);
    logf("setup: install finished (%lu)", result);
    return result;
}

DWORD doUninstall(HWND owner, const Existing& existing, bool removeSettings, const Progress& progress) {
    if (!existing.found) return kNotInstalled;
    logf("setup: uninstalling %s from %s (settings %s)", narrow(existing.version).c_str(), narrow(existing.dir).c_str(),
         removeSettings ? "removed" : "kept");
    progress(tr(L"MultiMouse を終了して、マウスの設定を元に戻しています…"));
    closeRunningApp();
    if (runAppUninstall(existing.dir, existing.machine, removeSettings) != kOk) logf("setup: MultiMouse --uninstall reported a problem");

    Plan plan = planFor(existing);
    plan.removeData = removeSettings;
    DWORD result = kOk;
    if (existing.machine) {
        progress(tr(L"ファイルを削除しています…（管理者の確認が表示されたら「はい」を選んでください）"));
        result = runElevatedStep(owner, L"uninstall", plan, L"");
    } else {
        if (serviceInstalled()) {
            progress(tr(L"補助サービスを削除しています…（管理者の確認が表示されたら「はい」を選んでください）"));
            result = runElevatedStep(owner, L"uninstall", plan, L"");
        }
        progress(tr(L"ファイルを削除しています…"));
        DWORD files = removeInstallation(false, existing.dir);
        if (result == kOk) result = files;
    }
    progress(tr(L"残ったファイルと設定を片付けています…"));
    cleanupCurrentUser(existing, removeSettings);
    // The helper service would keep showing pointers on the lock screen: say so plainly.
    if (serviceInstalled()) {
        logf("setup: the helper service is still installed after the uninstall");
        if (result == kOk || result == kElevationRefused || result == kServiceFailed) result = kServiceLeft;
    }
    logf("setup: uninstall finished (%lu)", result);
    return result;
}

// ====================================================================== helpers

std::wstring userConfigPath() { return appDataDir() + L"\\config.json"; }

std::wstring joinComponents(const std::vector<std::string>& list) {
    std::string s;
    for (const auto& c : list) {
        if (!s.empty()) s += ',';
        s += c;
    }
    return widen(s);
}

std::vector<std::string> splitComponents(const std::string& list) {
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos <= list.size()) {
        size_t comma = list.find(',', pos);
        if (comma == std::string::npos) comma = list.size();
        std::string item = list.substr(pos, comma - pos);
        while (!item.empty() && item.front() == ' ') item.erase(item.begin());
        while (!item.empty() && item.back() == ' ') item.pop_back();
        bool known = false;
        for (const auto& c : components()) known = known || item == c.key;
        if (known && std::find(out.begin(), out.end(), item) == out.end()) out.push_back(item);
        pos = comma + 1;
    }
    return out;
}

bool sameFile(const std::wstring& a, const std::wstring& b) {
    wchar_t fa[MAX_PATH * 2] = {}, fb[MAX_PATH * 2] = {};
    if (!GetFullPathNameW(a.c_str(), MAX_PATH * 2, fa, nullptr) || !GetFullPathNameW(b.c_str(), MAX_PATH * 2, fb, nullptr)) {
        return _wcsicmp(a.c_str(), b.c_str()) == 0;
    }
    return _wcsicmp(fa, fb) == 0;
}

std::wstring tempDir() {
    wchar_t buf[MAX_PATH + 2] = {};
    DWORD n = GetTempPathW(MAX_PATH + 1, buf);
    std::wstring dir = n ? std::wstring(buf, n) : std::wstring(L"C:\\Windows\\Temp\\");
    if (dir.back() != L'\\') dir += L'\\';
    return dir;
}

void cleanupTemp() {
    if (g_extractDir.empty()) return;
    DeleteFileW((g_extractDir + L"\\MultiMouse.exe").c_str());
    if (g_extractLock != INVALID_HANDLE_VALUE) {
        CloseHandle(g_extractLock);
        g_extractLock = INVALID_HANDLE_VALUE;
    }
    RemoveDirectoryW(g_extractDir.c_str());
}

}  // namespace mm::setup
