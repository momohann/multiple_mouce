#include "platform/FileRemoval.h"

#include <sddl.h>
#include <shellapi.h>

#include <cwctype>
#include <iterator>
#include <vector>

#include "platform/Log.h"

namespace mm::file_removal {

namespace {

bool exists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

std::wstring tempDir() {
    wchar_t buf[MAX_PATH + 2] = {};
    DWORD n = GetTempPathW(MAX_PATH + 1, buf);
    std::wstring dir = n && n <= MAX_PATH + 1 ? std::wstring(buf, n) : std::wstring(L"C:\\Windows\\Temp\\");
    if (dir.back() != L'\\') dir += L'\\';
    return dir;
}

std::wstring fileName(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

// While this handle is open the folder cannot be renamed, deleted or replaced by a
// link (no FILE_SHARE_DELETE), and a link is opened as itself, not followed.
HANDLE openDirNoFollow(const std::wstring& dir) {
    return CreateFileW(dir.c_str(), FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES | READ_CONTROL | SYNCHRONIZE,
                       FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                       FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
}

bool removeTreeAt(const std::wstring& dir, int depth) {
    if (depth > 64) return false;
    HANDLE h = openDirNoFollow(dir);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND;
    }
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(h, &info) || !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
        CloseHandle(h);
        return false;
    }
    if (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
        // A junction or a link to a folder: remove the link only.
        CloseHandle(h);
        return RemoveDirectoryW(dir.c_str()) != FALSE;
    }
    bool ok = true;
    WIN32_FIND_DATAW fd{};
    HANDLE f = FindFirstFileExW((dir + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
    if (f != INVALID_HANDLE_VALUE) {
        do {
            std::wstring name = fd.cFileName;
            if (name == L"." || name == L"..") continue;
            std::wstring path = dir + L"\\" + name;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ok = RemoveDirectoryW(path.c_str()) && ok;
                else ok = removeTreeAt(path, depth + 1) && ok;
            } else {
                // DeleteFile removes a symbolic link itself, never its target.
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_READONLY) {
                    SetFileAttributesW(path.c_str(), fd.dwFileAttributes & ~FILE_ATTRIBUTE_READONLY);
                }
                if (!DeleteFileW(path.c_str()) && exists(path)) ok = false;
            }
        } while (FindNextFileW(f, &fd));
        FindClose(f);
    }
    CloseHandle(h);
    if (RemoveDirectoryW(dir.c_str())) return ok;
    return ok && !exists(dir);
}

// The folder at `dir` is a real folder reached without any link on the way (the
// path Windows resolves it to is the path itself).
bool realFolderAt(const std::wstring& dir) {
    HANDLE h = openDirNoFollow(dir);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool ok = false;
    BY_HANDLE_FILE_INFORMATION info{};
    wchar_t real[MAX_PATH * 2] = {};
    DWORD n = 0;
    if (GetFileInformationByHandle(h, &info) && (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
        !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
        (n = GetFinalPathNameByHandleW(h, real, static_cast<DWORD>(std::size(real)), FILE_NAME_NORMALIZED)) > 0 &&
        n < std::size(real)) {
        std::wstring path(real, n);
        if (path.rfind(L"\\\\?\\", 0) == 0 && path.rfind(L"\\\\?\\UNC\\", 0) != 0) path = path.substr(4);
        // Compare with the long form of the expected path (%TEMP% may be a short name).
        wchar_t longer[MAX_PATH * 2] = {};
        DWORD m = GetLongPathNameW(dir.c_str(), longer, static_cast<DWORD>(std::size(longer)));
        std::wstring expected = m > 0 && m < std::size(longer) ? std::wstring(longer, m) : dir;
        while (expected.size() > 3 && (expected.back() == L'\\' || expected.back() == L'/')) expected.pop_back();
        ok = _wcsicmp(path.c_str(), expected.c_str()) == 0;
        if (!ok) logf("removal: %s resolves to %s - not used", narrow(dir).c_str(), narrow(path).c_str());
    }
    CloseHandle(h);
    return ok;
}

// The folder this process just created at that path (see realFolderAt).
bool verifiedNewDir(const std::wstring& dir) { return realFolderAt(dir); }

// Writes a copy of this program to `path` (a new file). Elevated, only administrators
// and SYSTEM may change the copy.
bool writeProgramCopy(const std::wstring& path, bool elevated) {
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    if (elevated && !ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;FA;;;SY)(A;;FA;;;BA)", SDDL_REVISION_1,
                                                                          &sa.lpSecurityDescriptor, nullptr)) {
        return false;
    }
    HANDLE in = CreateFileW(exePath().c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                            FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    HANDLE out = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE,
                             elevated ? &sa : nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (sa.lpSecurityDescriptor) LocalFree(sa.lpSecurityDescriptor);
    bool ok = in != INVALID_HANDLE_VALUE && out != INVALID_HANDLE_VALUE;
    std::vector<char> buf(1 << 16);
    while (ok) {
        DWORD got = 0, put = 0;
        if (!ReadFile(in, buf.data(), static_cast<DWORD>(buf.size()), &got, nullptr)) ok = false;
        else if (got == 0) break;
        else if (!WriteFile(out, buf.data(), got, &put, nullptr) || put != got) ok = false;
    }
    if (in != INVALID_HANDLE_VALUE) CloseHandle(in);
    if (out != INVALID_HANDLE_VALUE) {
        if (ok) ok = FlushFileBuffers(out) != FALSE;
        CloseHandle(out);
        if (!ok) DeleteFileW(path.c_str());
    }
    return ok;
}

// "MultiMouse-Uninstall-<tag>-<pid>-..." or "MultiMouse-Uninstall-<pid>-...": the pid,
// 0 when there is none.
DWORD pidInName(const std::wstring& name, size_t prefixLen) {
    size_t i = prefixLen;
    while (i < name.size() && !std::iswdigit(name[i])) {
        if (name[i] == L'.') return 0;
        ++i;
    }
    DWORD pid = 0;
    while (i < name.size() && std::iswdigit(name[i]) && pid < 0x10000000u) pid = pid * 10 + (name[i++] - L'0');
    return pid;
}

bool processAlive(DWORD pid) {
    if (pid == 0) return false;
    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!h) return GetLastError() == ERROR_ACCESS_DENIED;  // exists, belongs to someone else
    bool alive = WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
    CloseHandle(h);
    return alive;
}

}  // namespace

bool removeTree(const std::wstring& dir) {
    if (dir.size() < 4) return false;  // never a drive root
    return removeTreeAt(dir, 0);
}

bool removeTreeIfReal(const std::wstring& dir) {
    if (dir.size() < 4) return false;
    if (GetFileAttributesW(dir.c_str()) == INVALID_FILE_ATTRIBUTES) return true;
    if (!realFolderAt(dir)) return false;
    return removeTreeAt(dir, 0);
}

std::wstring newTempDir(const wchar_t* tag) {
    std::wstring base = tempDir() + kTempPrefix + tag + L"-" + std::to_wstring(GetCurrentProcessId()) + L"-";
    for (int i = 0; i < 20; ++i) {
        std::wstring d = base + std::to_wstring(GetTickCount64() % 100000) + std::to_wstring(i);
        if (CreateDirectoryW(d.c_str(), nullptr) && verifiedNewDir(d)) return d;
    }
    return {};
}

bool removeOrPark(const std::wstring& path, std::wstring& parkDir) {
    DWORD a = GetFileAttributesW(path.c_str());
    if (a == INVALID_FILE_ATTRIBUTES) return true;
    if (a & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(path.c_str(), a & ~FILE_ATTRIBUTE_READONLY);
    if (DeleteFileW(path.c_str()) || !exists(path)) return true;
    const bool elevated = isProcessElevated();
    // In use (a running program): it can still be renamed, out of the folder.
    if (parkDir.empty()) parkDir = newTempDir(L"park");
    if (!parkDir.empty()) {
        std::wstring target = parkDir + L"\\" + std::to_wstring(GetTickCount64()) + L"-" + fileName(path);
        if (MoveFileExW(path.c_str(), target.c_str(), 0)) {
            logf("removal: %s is in use - moved to %s", narrow(path).c_str(), narrow(target).c_str());
            if (elevated) {
                MoveFileExW(target.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
                MoveFileExW(parkDir.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
            }
            return true;
        }
    }
    logf("removal: %s is in use and cannot be moved (%lu)", narrow(path).c_str(), GetLastError());
    if (elevated) MoveFileExW(path.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    return false;
}

bool startSelfDeletingCopy(const std::wstring& args, HANDLE inheritExtra, PROCESS_INFORMATION& pi) {
    pi = {};
    const bool elevated = isProcessElevated();
    const std::wstring dir = tempDir();
    std::wstring copy;
    for (int i = 0; i < 10 && copy.empty(); ++i) {
        std::wstring c = dir + kTempPrefix + std::to_wstring(GetCurrentProcessId()) + L"-" +
                         std::to_wstring(GetTickCount64() % 1000000) + std::to_wstring(i) + L".exe";
        if (writeProgramCopy(c, elevated)) copy = c;
    }
    if (copy.empty()) {
        logf("removal: cannot copy the program to %s (%lu)", narrow(dir).c_str(), GetLastError());
        return false;
    }
    // Windows deletes the copy when the last handle of this open closes and the copy no
    // longer runs: the copy inherits it and hands it on as it exits (see
    // finishSelfDeletingCopy). While it is open nobody can delete,
    // rename or replace the file (no FILE_SHARE_DELETE) - elevated, nobody but
    // administrators can change it either - so what starts is what was written.
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE del = CreateFileW(copy.c_str(), DELETE | SYNCHRONIZE | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                             OPEN_EXISTING, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (del == INVALID_HANDLE_VALUE) {
        logf("removal: no delete-on-close handle for the copy (%lu)", GetLastError());
        DeleteFileW(copy.c_str());
        return false;
    }

    HANDLE list[2];
    DWORD count = 0;
    list[count++] = del;
    if (inheritExtra) list[count++] = inheritExtra;
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<BYTE> buf(size ? size : 64);
    auto* attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(buf.data());
    bool haveList = InitializeProcThreadAttributeList(attrs, 1, 0, &size) &&
                    UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, list, count * sizeof(HANDLE),
                                              nullptr, nullptr);
    BOOL ok = FALSE;
    DWORD err = 0;
    if (haveList) {
        STARTUPINFOEXW si{};
        si.StartupInfo.cb = sizeof(si);
        si.lpAttributeList = attrs;
        std::wstring cmd = L"\"" + copy + L"\" " + args + L" --self-handle " +
                           std::to_wstring(reinterpret_cast<uintptr_t>(del));
        ok = CreateProcessW(copy.c_str(), cmd.data(), nullptr, nullptr, TRUE, EXTENDED_STARTUPINFO_PRESENT, nullptr,
                            dir.c_str(), &si.StartupInfo, &pi);
        err = GetLastError();
        DeleteProcThreadAttributeList(attrs);
    }
    CloseHandle(del);  // the copy holds its own; without a copy the file goes now
    if (!ok) {
        logf("removal: cannot start %s (%lu)", narrow(copy).c_str(), err);
        return false;
    }
    if (elevated) MoveFileExW(copy.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);  // in case it is still there then
    return true;
}

void sweepTemp(bool keepLogs) {
    const std::wstring temp = tempDir();
    const DWORD self = GetCurrentProcessId();
    struct Pattern {
        const wchar_t* glob;
        size_t prefixLen;
    };
    const std::wstring uninstallGlob = std::wstring(kTempPrefix) + L"*";
    const size_t uninstallLen = wcslen(kTempPrefix);
    for (const Pattern& p : {Pattern{uninstallGlob.c_str(), uninstallLen}, Pattern{L"MultiMouse-Setup-*", 17}}) {
        WIN32_FIND_DATAW fd{};
        HANDLE f = FindFirstFileExW((temp + p.glob).c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
        if (f == INVALID_HANDLE_VALUE) continue;
        std::vector<WIN32_FIND_DATAW> found;
        do {
            found.push_back(fd);
        } while (FindNextFileW(f, &fd));
        FindClose(f);
        for (const auto& e : found) {
            std::wstring name = e.cFileName;
            DWORD pid = pidInName(name, p.prefixLen);
            if (pid != self && processAlive(pid)) continue;  // another setup still working
            std::wstring path = temp + name;
            if (e.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (!(e.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) removeTree(path);
            } else if (name.find(L".log") == std::wstring::npos) {
                DeleteFileW(path.c_str());  // a copy that is still running stays (and goes when it exits)
            }
        }
    }
    if (!keepLogs) {
        for (const wchar_t* log : {L"MultiMouse-Setup.log", L"MultiMouse-Setup-admin.log", L"MultiMouse-Setup-continued.log"}) {
            DeleteFileW((temp + log).c_str());
            DeleteFileW((temp + log + L".old").c_str());  // the run before
        }
    }
}

void finishSelfDeletingCopy() {
    // The handle value startSelfDeletingCopy put on the command line.
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return;
    HANDLE h = nullptr;
    for (int i = 1; i + 1 < argc; ++i) {
        if (_wcsicmp(argv[i], L"--self-handle") == 0) {
            h = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(_wcstoui64(argv[i + 1], nullptr, 10)));
        }
    }
    LocalFree(argv);
    if (!h || GetFileType(h) != FILE_TYPE_DISK) return;
    // Only that handle: it must be open on this program's own file.
    BY_HANDLE_FILE_INFORMATION mine{}, given{};
    HANDLE self = CreateFileW(exePath().c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, 0, nullptr);
    if (self == INVALID_HANDLE_VALUE) return;
    bool same = GetFileInformationByHandle(self, &mine) && GetFileInformationByHandle(h, &given) &&
                mine.dwVolumeSerialNumber == given.dwVolumeSerialNumber && mine.nFileIndexHigh == given.nFileIndexHigh &&
                mine.nFileIndexLow == given.nFileIndexLow;
    CloseHandle(self);
    if (!same) return;
    // This program's file is deleted when the last handle of that open closes, but not
    // while the program still runs from it. A program of Windows that only waits a few
    // seconds (timeout.exe) keeps a copy of the handle until this process is gone; when
    // it ends, Windows deletes the file.
    wchar_t sys[MAX_PATH] = {};
    UINT n = GetSystemDirectoryW(sys, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return;
    std::wstring exe = std::wstring(sys) + L"\\timeout.exe";
    std::wstring cmd = L"\"" + exe + L"\" /t 5 /nobreak";
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<BYTE> buf(size ? size : 64);
    auto* attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(buf.data());
    if (!InitializeProcThreadAttributeList(attrs, 1, 0, &size)) return;
    if (UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &h, sizeof(HANDLE), nullptr, nullptr)) {
        STARTUPINFOEXW si{};
        si.StartupInfo.cb = sizeof(si);
        si.lpAttributeList = attrs;
        PROCESS_INFORMATION pi{};
        if (CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE, EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW,
                           nullptr, sys, &si.StartupInfo, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        } else {
            logf("removal: could not hand over the copy's removal (%lu)", GetLastError());
        }
    }
    DeleteProcThreadAttributeList(attrs);
}

void waitForProcess(DWORD pid, DWORD timeoutMs) {
    if (pid == 0 || pid == GetCurrentProcessId()) return;
    if (HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid)) {
        WaitForSingleObject(h, timeoutMs);
        CloseHandle(h);
    }
}

}  // namespace mm::file_removal
