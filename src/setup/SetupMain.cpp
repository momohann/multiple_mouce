// Entry point of MultiMouse-Setup.exe (see setup/Setup.h for the design).
//
//   MultiMouse-Setup.exe                 install (wizard)
//   MultiMouse-Setup.exe --modify        add / remove features of the installation
//   MultiMouse-Setup.exe --update        update the installation, keeping its choices
//   MultiMouse-Setup.exe --uninstall     remove MultiMouse
// Options: --quiet (or /S) without windows; --scope=machine|user; --dir=PATH;
// --features=default|all|none|key,key...; --components=key,key...; --launch;
// --keep-settings (uninstall: keep the settings and logs, otherwise everything goes);
// --lang=ja|en.
#include "platform/Win.h"

#include <commctrl.h>
#include <objbase.h>
#include <shellapi.h>

#include <string>
#include <vector>

#include "core/Lang.h"
#include "platform/FileRemoval.h"
#include "platform/Log.h"
#include "platform/Tr.h"
#include "setup/PayloadIds.h"
#include "setup/Setup.h"
#include "setup/SetupWindow.h"

using namespace mm;
using namespace mm::setup;

namespace {

constexpr const wchar_t* kSetupMutex = L"Local\\MultiMouse.Setup";

struct Args {
    std::vector<std::wstring> list;

    bool has(const wchar_t* name) const {
        for (const auto& a : list) {
            if (_wcsicmp(a.c_str(), name) == 0) return true;
        }
        return false;
    }
    // "--name=value" or "--name value".
    std::wstring value(const wchar_t* name) const {
        std::wstring prefix = std::wstring(name) + L"=";
        for (size_t i = 0; i < list.size(); ++i) {
            if (_wcsnicmp(list[i].c_str(), prefix.c_str(), prefix.size()) == 0) return list[i].substr(prefix.size());
            if (_wcsicmp(list[i].c_str(), name) == 0 && i + 1 < list.size()) return list[i + 1];
        }
        return {};
    }
};

Args parseArgs() {
    Args a;
    int argc = 0;
    if (LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
        for (int i = 1; i < argc; ++i) a.list.emplace_back(argv[i]);
        LocalFree(argv);
    }
    return a;
}

std::string payloadText(int id) {
    HMODULE m = GetModuleHandleW(nullptr);
    HRSRC r = FindResourceW(m, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10) /* RT_RCDATA */);
    HGLOBAL g = r ? LoadResource(m, r) : nullptr;
    const char* data = g ? static_cast<const char*>(LockResource(g)) : nullptr;
    return data ? std::string(data, SizeofResource(m, r)) : std::string();
}

const wchar_t* title() { return tr(L"MultiMouse セットアップ"); }

bool insideDir(const std::wstring& file, const std::wstring& dir) {
    if (dir.empty() || file.size() <= dir.size()) return false;
    return _wcsnicmp(file.c_str(), dir.c_str(), dir.size()) == 0 && (file[dir.size()] == L'\\' || file[dir.size()] == L'/');
}

void logProgress(const std::wstring& text) { logf("setup: %s", narrow(text).c_str()); }

bool applyOptions(const Args& a, Plan& plan, bool existing) {
    std::wstring scope = a.value(L"--scope");
    if (a.has(L"--user")) scope = L"user";
    if (a.has(L"--machine")) scope = L"machine";
    if (!scope.empty() && !existing) {
        if (scope != L"user" && scope != L"machine") return false;
        bool machine = scope == L"machine";
        if (machine != plan.machine) {
            std::vector<Feature> features = plan.features;
            plan = defaultPlan(machine);
            plan.features = features;
        }
    }
    std::wstring dir = a.value(L"--dir");
    if (!dir.empty() && !existing) {
        while (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/')) dir.pop_back();
        plan.dir = dir;
    }
    std::wstring features = a.value(L"--features");
    if (features == L"default") plan.features = defaultFeatureSelection();
    else if (features == L"none") plan.features.clear();
    else if (!features.empty()) plan.features = parseFeatureList(narrow(features));
    std::wstring comps = a.value(L"--components");
    if (comps == L"none") plan.components.clear();
    else if (!comps.empty()) plan.components = splitComponents(narrow(comps));
    return true;
}

std::wstring usage() {
    return tr(L"使い方: MultiMouse-Setup.exe [--modify | --update | --uninstall] [オプション]\n\n"
              L"--quiet（/S）\t画面を表示せずに実行する\n"
              L"--scope=machine|user\tすべてのユーザー／自分だけ\n"
              L"--dir=フォルダ\tインストール先\n"
              L"--features=default|all|none|名前,...\tインストールする機能\n"
              L"--components=名前,...\tservice, english, cleanup, startmenu, desktop, autostart\n"
              L"--launch\t終わったら MultiMouse を起動する（--quiet のとき）\n"
              L"--keep-settings\tアンインストールで設定とログを残す（既定ではすべて削除）\n"
              L"--lang=ja|en\tセットアップの表示言語");
}

// The handle value a parent passed on the command line ("--result-pipe 1234"), if it
// is an inherited pipe.
HANDLE inheritedPipe(const Args& a) {
    std::wstring v = a.value(L"--result-pipe");
    if (v.empty()) return nullptr;
    auto h = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(_wcstoui64(v.c_str(), nullptr, 10)));
    return h && GetFileType(h) == FILE_TYPE_PIPE ? h : nullptr;
}

int uninstallMain(const Args& a, const Existing& e, bool quiet) {
    if (!e.found) {
        if (!quiet) MessageBoxW(nullptr, tr(L"MultiMouse はインストールされていません。"), title(), MB_ICONINFORMATION);
        // Leftovers of an earlier uninstall can still be removed.
        file_removal::sweepTemp(true);
        return kNotInstalled;
    }
    // Everything (settings and logs included) unless asked to keep the settings.
    bool removeSettings = !a.has(L"--keep-settings");
    // Started from the installation folder: the work goes on in a temporary copy that
    // Windows deletes when it exits; this process waits for its result (Windows and
    // scripts see the uninstall end when it has ended) while the copy removes the
    // folder - this file is moved out of it while it is in use.
    std::wstring self = exePath();
    if (!a.has(L"--temp-copy") && insideDir(self, e.dir)) {
        SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
        HANDLE rd = nullptr, wr = nullptr;
        if (CreatePipe(&rd, &wr, &sa, 0)) {
            SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
            std::wstring args = L"--uninstall --temp-copy --wait-pid " + std::to_wstring(GetCurrentProcessId()) +
                                L" --result-pipe " + std::to_wstring(reinterpret_cast<uintptr_t>(wr));
            if (quiet) args += L" --quiet";
            if (!removeSettings) args += L" --keep-settings";
            if (!a.value(L"--lang").empty()) args += L" --lang=" + a.value(L"--lang");
            logf("setup: continuing the uninstall from a temporary copy");
            logShutdown();  // the copy writes the same log
            PROCESS_INFORMATION pi{};
            if (file_removal::startSelfDeletingCopy(args, wr, pi)) {
                CloseHandle(wr);
                CloseHandle(pi.hThread);
                DWORD result = kFilesFailed;
                DWORD got = 0;
                if (!ReadFile(rd, &result, sizeof(result), &got, nullptr) || got != sizeof(result)) {
                    // The copy ended without a word: its exit code tells.
                    WaitForSingleObject(pi.hProcess, INFINITE);
                    if (!GetExitCodeProcess(pi.hProcess, &result)) result = kFilesFailed;
                }
                CloseHandle(rd);
                CloseHandle(pi.hProcess);
                return static_cast<int>(result);
            }
            CloseHandle(rd);
            CloseHandle(wr);
            logInit(tempDir() + L"MultiMouse-Setup-continued.log");
        }
        logf("setup: could not continue from a temporary copy; going on from the installation folder");
    }
    HANDLE resultPipe = inheritedPipe(a);
    DWORD starter = static_cast<DWORD>(_wtoi(a.value(L"--wait-pid").c_str()));

    DWORD result;
    if (quiet) {
        result = doUninstall(nullptr, e, removeSettings, logProgress);
    } else {
        std::wstring text =
            trf(L"MultiMouse %1 をアンインストールします。\n"
                L"プログラム・自動起動・補助サービス・ショートカット・一時ファイル・更新用にダウンロードしたファイルを"
                L"すべて削除し、Windows のマウスの設定を元に戻します。\n\n"
                L"設定とログも削除しますか？\n"
                L"［はい］すべて削除（おすすめ） ／ ［いいえ］設定とログは残す ／ ［キャンセル］中止",
                {e.version});
        int answer = MessageBoxW(nullptr, text.c_str(), tr(L"MultiMouse のアンインストール"),
                                 MB_ICONQUESTION | MB_YESNOCANCEL | MB_DEFBUTTON1 | MB_SETFOREGROUND);
        if (answer == IDCANCEL) {
            result = kCancelled;
        } else {
            removeSettings = answer == IDYES;
            SetupWindow window(Mode::Uninstall, e, planFor(e), removeSettings);
            result = window.run();
        }
    }
    // Report first: the process that started this copy then exits, and its file (moved
    // out of the installation folder while in use) can go as well.
    if (resultPipe) {
        DWORD written = 0;
        WriteFile(resultPipe, &result, sizeof(result), &written, nullptr);
        CloseHandle(resultPipe);
    }
    if (result != kCancelled) {
        file_removal::waitForProcess(starter, 30000);
        bool ok = result == kOk;
        if (ok) logShutdown();  // nothing to look into: the setup logs go as well
        file_removal::sweepTemp(!ok);
    }
    return static_cast<int>(result);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    // A setup usually runs from Downloads, with administrator rights: DLLs only from
    // System32, never one someone put next to it.
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    Args a = parseArgs();
    // Children must not keep the installation folder busy as their current folder.
    SetCurrentDirectoryW(tempDir().c_str());
    std::string table = payloadText(MM_PAYLOAD_ENGLISH);

    // ---- the elevated copy (machine wide steps)
    if (a.has(L"--elevated")) {
        logInit(tempDir() + L"MultiMouse-Setup-admin.log");
        initLanguageFromText(narrow(a.value(L"--lang")), table);
        HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        DWORD r = elevatedMain(a.list);
        cleanupTemp();
        if (SUCCEEDED(hr)) CoUninitialize();
        logShutdown();
        return static_cast<int>(r);
    }

    logInit(tempDir() + L"MultiMouse-Setup.log");
    initLanguageFromText(a.value(L"--lang").empty() ? std::string("auto") : narrow(a.value(L"--lang")), table);
    logf("MultiMouse setup %s, command line: %s", MM_VERSION, narrow(GetCommandLineW()).c_str());
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_TREEVIEW_CLASSES | ICC_PROGRESS_CLASS};
    InitCommonControlsEx(&icc);
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

    bool quiet = a.has(L"--quiet") || a.has(L"/S") || a.has(L"/quiet") || a.has(L"/silent") || a.has(L"-q");
    int result = kOk;
    if (a.has(L"--help") || a.has(L"/?") || a.has(L"-h")) {
        MessageBoxW(nullptr, usage().c_str(), title(), MB_ICONINFORMATION);
    } else {
        Existing existing = findExisting();
        if (a.has(L"--uninstall")) {
            result = uninstallMain(a, existing, quiet);
        } else {
            // One setup window at a time.
            HANDLE mutex = CreateMutexW(nullptr, TRUE, kSetupMutex);
            if (mutex && GetLastError() == ERROR_ALREADY_EXISTS && !quiet) {
                if (HWND other = FindWindowW(L"MultiMouseSetupWindow", nullptr)) {
                    ShowWindow(other, SW_RESTORE);
                    SetForegroundWindow(other);
                }
                result = kCancelled;
            } else if (a.has(L"--modify") && !existing.found) {
                if (!quiet) MessageBoxW(nullptr, tr(L"MultiMouse はインストールされていません。"), title(), MB_ICONINFORMATION);
                result = kNotInstalled;
            } else {
                Mode mode = a.has(L"--modify") ? Mode::Modify : a.has(L"--update") && existing.found ? Mode::Update
                                                                                                    : Mode::Install;
                Plan plan = existing.found ? planFor(existing) : defaultPlan(true);
                if (!applyOptions(a, plan, existing.found)) {
                    if (!quiet) MessageBoxW(nullptr, usage().c_str(), title(), MB_ICONWARNING);
                    result = kBadArguments;
                } else if (quiet) {
                    bool wasRunning = FindWindowW(L"MultiMouseMain", nullptr) != nullptr;
                    result = static_cast<int>(doInstall(nullptr, plan, existing, logProgress));
                    if ((result == kOk || result == kServiceFailed) && (a.has(L"--launch") || (wasRunning && existing.found))) {
                        launchApp(plan.dir);
                    }
                } else {
                    SetupWindow window(mode, existing, plan, false);
                    result = static_cast<int>(window.run());
                }
            }
            if (mutex) CloseHandle(mutex);
        }
    }
    cleanupTemp();
    if (SUCCEEDED(hr)) CoUninitialize();
    logf("setup: exit code %d", result);
    logShutdown();
    file_removal::finishSelfDeletingCopy();  // the temporary copy of an uninstall
    return result;
}
