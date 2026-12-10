#include "app/App.h"

#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>

#include <vector>

#include <psapi.h>

#include "core/Features.h"
#include "core/Settings.h"
#include "engine/Engine.h"
#include "platform/Autostart.h"
#include "platform/ConfigStore.h"
#include "platform/GdiPlus.h"
#include "platform/FileRemoval.h"
#include "platform/Log.h"
#include "platform/Maintenance.h"
#include "platform/SecureDesktop.h"
#include "platform/SystemCursor.h"
#include "platform/SystemMouse.h"
#include "platform/Tr.h"
#include "ui/HelpWindow.h"
#include "ui/MainWindow.h"
#include "ui/Theme.h"

namespace mm {

namespace {
constexpr wchar_t kMutexName[] = L"Local\\MultiMouse.SingleInstance";
constexpr int kHotkeyToggle = ui::MainWindow::kHotkeyToggle;
constexpr int kHotkeyHighlight = ui::MainWindow::kHotkeyHighlight;
constexpr int kHotkeyIdentify = ui::MainWindow::kHotkeyIdentify;
constexpr int kHotkeyMenu = ui::MainWindow::kHotkeyMenu;
constexpr int kFirstHotkey = ui::MainWindow::kHotkeyToggle;
constexpr int kLastHotkey = ui::MainWindow::kHotkeyMacroStop;

LONG WINAPI crashFilter(EXCEPTION_POINTERS*) {
    // Never leave the user with an invisible cursor or changed mouse settings.
    system_cursor::restore();
    restore_record::recoverFromPreviousRun();
    logf("unhandled exception - cursor and mouse settings restored");
    return EXCEPTION_CONTINUE_SEARCH;
}

bool hasArg(const std::wstring& cmd, const wchar_t* arg) { return cmd.find(arg) != std::wstring::npos; }

std::vector<std::wstring> arguments() {
    std::vector<std::wstring> out;
    int argc = 0;
    if (LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
        for (int i = 1; i < argc; ++i) out.emplace_back(argv[i]);
        LocalFree(argv);
    }
    return out;
}

// Value following `name` ("--secure-install C:\path\config.json").
std::wstring argValue(const std::vector<std::wstring>& args, const wchar_t* name) {
    for (size_t i = 0; i + 1 < args.size(); ++i) {
        if (args[i] == name) return args[i + 1];
    }
    return {};
}

bool argPresent(const std::vector<std::wstring>& args, const wchar_t* name) {
    for (const auto& a : args) {
        if (a == name) return true;
    }
    return false;
}

int removePortableFiles(const std::wstring& dir, DWORD waitPid);

// "--help-window [topic]" (the Start menu's help shortcut): only the help window, in
// the language and look of the settings; nothing else of MultiMouse starts.
int runHelpWindow(const std::string& topic) {
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);
    ConfigStore store(appDataDir() + L"\\config.json");
    store.load();
    const AppConfig cfg = store.snapshot();
    initLanguage(cfg.global.language);
    ui::theme::set(cfg.global.uiTheme);
    ui::HelpWindow help;
    help.setStandalone(true);
    help.show(nullptr, topic, {}, cfg.global.uiScale);
    if (!help.isOpen()) return 1;
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (help.preTranslate(&msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

constexpr int kSecureHotkeyToggle = 1;
constexpr int kSecureHotkeyHighlight = 2;
}  // namespace

App::App() = default;

App::~App() {
    window_.reset();
    engine_.reset();
    store_.reset();
    if (mutex_) CloseHandle(mutex_);
}

int App::run(const std::wstring& cmdLine) {
    std::vector<std::wstring> args = arguments();

    // ---- secure desktop (lock / sign-in screen) entry points
    if (argPresent(args, L"--service")) return secure_desktop::runService();
    if (argPresent(args, L"--secure-desktop")) return runSecureDesktop();
    if (argPresent(args, L"--secure-install") || argPresent(args, L"--secure-apply") ||
        argPresent(args, L"--secure-uninstall")) {
        logInit(localDataDir() + L"\\secure-setup.log");
        DWORD code = secure_desktop::kBadArguments;
        if (argPresent(args, L"--secure-uninstall")) {
            code = secure_desktop::uninstall();
        } else {
            std::wstring cfg = argValue(args, argPresent(args, L"--secure-install") ? L"--secure-install" : L"--secure-apply");
            if (!cfg.empty()) {
                code = argPresent(args, L"--secure-install") ? secure_desktop::install(cfg) : secure_desktop::apply(cfg);
            }
        }
        logShutdown();
        return static_cast<int>(code);
    }

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    if (argPresent(args, L"--remove-portable")) {
        return removePortableFiles(argValue(args, L"--remove-portable"),
                                   static_cast<DWORD>(_wtoi(argValue(args, L"--wait-pid").c_str())));
    }
    if (argPresent(args, L"--uninstall")) {
        // "--keep-service": the setup removes the helper service itself (one UAC prompt).
        return runUninstall(argPresent(args, L"--remove-settings"), argPresent(args, L"--quiet"),
                            argPresent(args, L"--keep-service"), argPresent(args, L"--remove-program"));
    }

    if (hasArg(cmdLine, L"--restore") || argPresent(args, L"--secure-restore")) {
        // Manual recovery: put the cursor and mouse settings back and quit.
        SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0);
        restore_record::recoverFromPreviousRun();
        return 0;
    }

    if (argPresent(args, L"--help-window")) {
        std::wstring topic = argValue(args, L"--help-window");
        return runHelpWindow(topic.rfind(L"--", 0) == 0 ? std::string() : narrow(topic));
    }

    // Safe mode (Shift held while starting, or --safe): nothing touches the input.
    safeMode_ = argPresent(args, L"--safe") || (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;

    // With the helper service installed, run as the copy it starts with UI Access
    // (pointers above the taskbar / lock screen, administrator windows usable).
    if (!safeMode_ && !argPresent(args, L"--ui-access-child") && !argPresent(args, L"--no-ui-access") &&
        relaunchWithUiAccess(cmdLine)) {
        return 0;
    }

    mutex_ = CreateMutexW(nullptr, TRUE, kMutexName);
    bool already = GetLastError() == ERROR_ALREADY_EXISTS;
    // Started by the service or restarted: the copy that asked for us may still be exiting.
    bool waitForOld = argPresent(args, L"--ui-access-child") || argPresent(args, L"--restarted");
    for (int i = 0; already && waitForOld && i < 50; ++i) {
        CloseHandle(mutex_);
        Sleep(100);
        mutex_ = CreateMutexW(nullptr, TRUE, kMutexName);
        already = GetLastError() == ERROR_ALREADY_EXISTS;
    }
    if (already) {
        if (HWND other = FindWindowW(ui::MainWindow::kClassName, nullptr)) {
            AllowSetForegroundWindow(ASFW_ANY);
            PostMessageW(other, WM_MM_SHOW_SETTINGS, 0, 0);
        }
        return 0;
    }

    logInit(localDataDir() + L"\\multimouse.log");
    logf("MultiMouse %s starting (elevated=%d, uiAccess=%d%s%s)", MM_VERSION, isProcessElevated(), hasUiAccess(),
         argPresent(args, L"--ui-access-child") ? ", started by the service" : "", safeMode_ ? ", SAFE MODE" : "");
    SetUnhandledExceptionFilter(crashFilter);
    restore_record::recoverFromPreviousRun();
    autostart::repairTarget();
    // Left behind by an update of the portable version.
    DeleteFileW((exePath() + L".old").c_str());
    maintenance::loadInstalledFeatures();

    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES | ICC_TAB_CLASSES | ICC_BAR_CLASSES};
    InitCommonControlsEx(&icc);
    Gdiplus::GdiplusStartupInput gsi;
    ULONG_PTR gdiplusToken = 0;
    Gdiplus::GdiplusStartup(&gdiplusToken, &gsi, nullptr);

    store_ = std::make_unique<ConfigStore>(appDataDir() + L"\\config.json");
    bool firstRun = !store_->load();
    if (firstRun) store_->save();
    if (!initLanguage(store_->snapshot().global.language)) logf("English UI selected but lang\\en.txt is missing");

    engine_ = std::make_unique<Engine>(*store_);
    window_ = std::make_unique<ui::MainWindow>(*store_, *engine_);
    window_->setSafeMode(safeMode_);
    window_->onExit = [this] { exit(); };
    window_->onUninstall = [this] { startUninstall(); };
    window_->onHotkeysChanged = [this] { registerHotkeys(); };
    window_->onRestartElevated = [this] { restartElevated(); };
    window_->onRestartUiAccess = [this] { restartWithUiAccess(); };
    window_->onRestart = [this](const std::wstring& a) { restart(a); };
    window_->onRestartAs = [this](const std::wstring& exe, const std::wstring& a) { restart(a, exe); };
    if (!window_->create()) {
        logf("main window creation failed");
        return 1;
    }
    if (!safeMode_ && !engine_->start(window_->hwnd())) {
        MessageBoxW(window_->hwnd(), tr(L"入力エンジンを開始できませんでした。"), L"MultiMouse", MB_ICONERROR);
    }
    registerHotkeys();

    AppConfig cfg = store_->snapshot();
    bool show = safeMode_ || firstRun || hasArg(cmdLine, L"--show") ||
                (!cfg.global.startMinimized && !hasArg(cmdLine, L"--autostart"));
    if (show) window_->showWindow();
    if (safeMode_) {
        MessageBoxW(window_->hwnd(),
                    tr(L"セーフモードで起動しました。ポインタの機能は動いていません（マウスは通常どおり使えます）。\n\n"
                       L"設定の確認・バックアップからの復元・診断情報の保存ができます。元に戻すには「全体設定」の"
                       L"「メンテナンス」で「通常モードで再起動」を押してください。"),
                    L"MultiMouse", MB_ICONINFORMATION);
    }
    window_->maybeOfferService();
    window_->startupTasks();

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!window_->preTranslate(&msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    unregisterHotkeys();
    engine_->stop();
    store_->saveIfDirty();
    window_.reset();
    Gdiplus::GdiplusShutdown(gdiplusToken);
    logf("MultiMouse exited");
    logShutdown();
    return 0;
}

int App::runSecureDesktop() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    // One helper per session (the service starts it; never run it twice).
    mutex_ = CreateMutexW(nullptr, TRUE, L"Local\\MultiMouse.SecureDesktop");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;

    CreateDirectoryW(secure_desktop::logDir().c_str(), nullptr);
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    logInit(secure_desktop::logDir() + L"\\secure-desktop-" + std::to_wstring(session) + L".log");
    logf("MultiMouse %s secure desktop helper starting (session %lu)", MM_VERSION, session);
    SetUnhandledExceptionFilter(crashFilter);
    restore_record::recoverFromPreviousRun();

    Gdiplus::GdiplusStartupInput gsi;
    ULONG_PTR gdiplusToken = 0;
    Gdiplus::GdiplusStartup(&gdiplusToken, &gsi, nullptr);

    // Settings exported by an administrator; never written back from here.
    store_ = std::make_unique<ConfigStore>(secure_desktop::configPath());
    store_->load();
    maintenance::loadInstalledFeatures();
    initLanguage(store_->snapshot().global.language);
    EngineOptions opts;
    opts.secureDesktop = true;
    opts.trustedImageDir = secure_desktop::imageDir();
    engine_ = std::make_unique<Engine>(*store_, opts);

    // Hidden window for the hotkeys (the toggle key must work here too).
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"MultiMouseSecureDesktop";
    RegisterClassExW(&wc);
    HWND hidden = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                                  wc.hInstance, nullptr);
    auto registerKeys = [&] {
        UnregisterHotKey(hidden, kSecureHotkeyToggle);
        UnregisterHotKey(hidden, kSecureHotkeyHighlight);
        AppConfig cfg = store_->snapshot();
        auto reg = [&](int id, const std::string& text) {
            Hotkey h = parseHotkey(text);
            if (!h.valid()) return;
            UINT mods = MOD_NOREPEAT | (h.ctrl ? MOD_CONTROL : 0) | (h.alt ? MOD_ALT : 0) | (h.shift ? MOD_SHIFT : 0) |
                        (h.win ? MOD_WIN : 0);
            RegisterHotKey(hidden, id, mods, h.vk);
        };
        reg(kSecureHotkeyToggle, cfg.global.toggleHotkey);
        reg(kSecureHotkeyHighlight, cfg.global.highlightHotkey);
    };
    registerKeys();

    if (!engine_->start(nullptr)) logf("secure desktop: engine failed to start");

    HANDLE stopEvent = OpenEventW(SYNCHRONIZE, FALSE, secure_desktop::stopEventName(session).c_str());
    HANDLE change = FindFirstChangeNotificationW(secure_desktop::installDir().c_str(), FALSE,
                                                 FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_FILE_NAME);
    std::vector<HANDLE> waits;
    if (stopEvent) waits.push_back(stopEvent);
    if (change != INVALID_HANDLE_VALUE) waits.push_back(change);

    auto configStamp = [] {
        WIN32_FILE_ATTRIBUTE_DATA a{};
        if (!GetFileAttributesExW(secure_desktop::configPath().c_str(), GetFileExInfoStandard, &a)) return 0ULL;
        return (static_cast<unsigned long long>(a.ftLastWriteTime.dwHighDateTime) << 32) | a.ftLastWriteTime.dwLowDateTime;
    };
    unsigned long long stamp = configStamp();
    bool quit = false;
    while (!quit) {
        DWORD r = MsgWaitForMultipleObjects(static_cast<DWORD>(waits.size()), waits.data(), FALSE, INFINITE,
                                            QS_ALLINPUT);
        if (r < WAIT_OBJECT_0 + waits.size()) {
            HANDLE h = waits[r - WAIT_OBJECT_0];
            if (h == stopEvent) break;
            if (h == change) {
                FindNextChangeNotification(change);
                Sleep(300);  // let the writer finish
                unsigned long long now = configStamp();
                if (now == stamp) continue;  // something else in the folder changed
                stamp = now;
                if (store_->reload()) {
                    logf("secure desktop: settings reloaded");
                    registerKeys();
                }
            }
            continue;
        }
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                quit = true;
                break;
            }
            if (msg.message == WM_HOTKEY && msg.hwnd == hidden) {
                if (msg.wParam == kSecureHotkeyToggle) {
                    store_->modify([](AppConfig& c) { c.global.enabled = !c.global.enabled; });
                } else if (msg.wParam == kSecureHotkeyHighlight) {
                    engine_->highlight({});
                }
                continue;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    engine_->stop();
    if (change != INVALID_HANDLE_VALUE) FindCloseChangeNotification(change);
    if (stopEvent) CloseHandle(stopEvent);
    DestroyWindow(hidden);
    engine_.reset();
    store_.reset();
    Gdiplus::GdiplusShutdown(gdiplusToken);
    logf("secure desktop helper exited");
    logShutdown();
    return 0;
}

void App::registerHotkeys() {
    unregisterHotkeys();
    AppConfig cfg = store_->snapshot();
    auto on = [&](Feature f) { return featureOn(cfg.global, f); };
    auto reg = [&](int id, const std::string& text) {
        Hotkey h = parseHotkey(text);
        if (!h.valid()) return;
        UINT mods = MOD_NOREPEAT;
        if (h.ctrl) mods |= MOD_CONTROL;
        if (h.alt) mods |= MOD_ALT;
        if (h.shift) mods |= MOD_SHIFT;
        if (h.win) mods |= MOD_WIN;
        if (!RegisterHotKey(window_->hwnd(), id, mods, h.vk)) {
            logf("RegisterHotKey(%s) failed: %lu", text.c_str(), GetLastError());
        }
    };
    reg(kHotkeyMenu, cfg.global.menuHotkey);
    if (safeMode_) {
        window_->setMacroHotkeys({});  // remembers what was registered
        return;
    }
    reg(kHotkeyToggle, cfg.global.toggleHotkey);
    reg(kHotkeyHighlight, cfg.global.highlightHotkey);
    reg(kHotkeyIdentify, cfg.global.identifyHotkey);
    if (on(Feature::Gather)) reg(ui::MainWindow::kHotkeyGather, cfg.global.gatherHotkey);
    if (on(Feature::Annotation)) reg(ui::MainWindow::kHotkeyAnnotate, cfg.global.annotateHotkey);
    if (on(Feature::Spotlight)) {
        reg(ui::MainWindow::kHotkeySpotlight, cfg.global.spotlightHotkey);
        reg(ui::MainWindow::kHotkeyMagnifier, cfg.global.magnifierHotkey);
    }
    if (on(Feature::Priority)) reg(ui::MainWindow::kHotkeyLockOthers, cfg.global.lockOthersHotkey);
    std::vector<MacroHotkey> macroKeys;
    if (on(Feature::Macros)) {
        reg(ui::MainWindow::kHotkeyMacroStop, cfg.global.macroStopHotkey);
        macroKeys = macroHotkeys(cfg);
        if (macroKeys.size() > static_cast<size_t>(ui::MainWindow::kMaxMacroHotkeys)) {
            macroKeys.resize(static_cast<size_t>(ui::MainWindow::kMaxMacroHotkeys));
        }
        for (size_t i = 0; i < macroKeys.size(); ++i) {
            reg(ui::MainWindow::kHotkeyMacroBase + static_cast<int>(i), macroKeys[i].hotkey);
        }
    }
    window_->setMacroHotkeys(std::move(macroKeys));
}

void App::unregisterHotkeys() {
    if (!window_ || !window_->hwnd()) return;
    for (int id = kFirstHotkey; id <= kLastHotkey; ++id) UnregisterHotKey(window_->hwnd(), id);
    for (int i = 0; i < ui::MainWindow::kMaxMacroHotkeys; ++i) {
        UnregisterHotKey(window_->hwnd(), ui::MainWindow::kHotkeyMacroBase + i);
    }
}

void App::restart(const std::wstring& args, const std::wstring& otherExe) {
    store_->saveIfDirty();
    engine_->stop();
    if (mutex_) {
        CloseHandle(mutex_);
        mutex_ = nullptr;
    }
    std::wstring exe = otherExe.empty() ? exePath() : otherExe;
    // The new copy waits for this one to release the single instance lock.
    std::wstring params = args + L" --restarted";
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.lpFile = exe.c_str();
    sei.lpParameters = params.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&sei)) {
        exit();
        return;
    }
    mutex_ = CreateMutexW(nullptr, TRUE, kMutexName);
    if (!safeMode_) engine_->start(window_->hwnd());
    MessageBoxW(window_->hwnd(), tr(L"再起動できませんでした。MultiMouse を終了してもう一度起動してください。"), L"MultiMouse",
                MB_ICONWARNING);
}

bool App::relaunchWithUiAccess(const std::wstring& cmdLine) {
    if (hasUiAccess() || isProcessElevated()) return false;
    // Another MultiMouse runs already: just show it (below).
    if (HANDLE other = OpenMutexW(SYNCHRONIZE, FALSE, kMutexName)) {
        CloseHandle(other);
        return false;
    }
    secure_desktop::State st = secure_desktop::queryState();
    if (st == secure_desktop::State::NotInstalled || st == secure_desktop::State::Unknown) return false;
    logInit(localDataDir() + L"\\launch.log");
    bool ok = false;
    if (!secure_desktop::installedCopyMatches()) {
        logf("ui access: the service's copy differs from this program - not used (update it in the settings)");
    } else {
        std::wstring mode = hasArg(cmdLine, L"--autostart") ? L"autostart" : hasArg(cmdLine, L"--show") ? L"show" : L"";
        // Autostart must keep pointing to this copy, not the service's.
        autostart::rememberLauncher(exePath());
        // At sign-in the service may still be starting.
        int attempts = mode == L"autostart" ? 15 : 2;
        for (int i = 0; i < attempts && !ok; ++i) {
            if (i > 0) Sleep(1000);
            ok = secure_desktop::requestUiAccessLaunch(mode);
        }
        logf("ui access: %s", ok ? "started by the service" : "not available, running without it");
    }
    logShutdown();
    return ok;
}

void App::restartWithUiAccess() {
    store_->saveIfDirty();
    engine_->stop();
    if (mutex_) {
        CloseHandle(mutex_);
        mutex_ = nullptr;
    }
    if (secure_desktop::installedCopyMatches() && secure_desktop::requestUiAccessLaunch(L"show")) {
        exit();
        return;
    }
    mutex_ = CreateMutexW(nullptr, TRUE, kMutexName);
    engine_->start(window_->hwnd());
    MessageBoxW(window_->hwnd(),
                tr(L"補助サービスから再起動できませんでした。MultiMouse を終了してもう一度起動してください。"),
                L"MultiMouse", MB_ICONWARNING);
}

void App::restartElevated() {
    store_->saveIfDirty();
    // Release the single instance lock first so the elevated copy can start.
    if (mutex_) {
        CloseHandle(mutex_);
        mutex_ = nullptr;
    }
    std::wstring exe = exePath();
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.lpVerb = L"runas";
    sei.lpFile = exe.c_str();
    sei.lpParameters = L"--show";
    sei.nShow = SW_SHOWNORMAL;
    // Stop our engine before the new one starts so they never fight over input.
    engine_->stop();
    if (ShellExecuteExW(&sei)) {
        exit();
        return;
    }
    // Cancelled: carry on as before.
    mutex_ = CreateMutexW(nullptr, TRUE, kMutexName);
    engine_->start(window_->hwnd());
}

// ---------------------------------------------------------------- uninstall

namespace {
// Other MultiMouse processes of this user (an old copy started by autostart, the
// service's copy...): asked to quit, terminated if they do not.
void stopOtherInstances() {
    for (HWND w = FindWindowW(ui::MainWindow::kClassName, nullptr); w;
         w = FindWindowExW(nullptr, w, ui::MainWindow::kClassName, nullptr)) {
        PostMessageW(w, WM_MM_EXIT_FOR_UNINSTALL, 0, 0);
    }
    for (int i = 0; i < 50; ++i) {
        HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, kMutexName);
        if (!m) return;
        CloseHandle(m);
        Sleep(100);
    }
    // Versions without the quit message: end them (the settings are put back below).
    DWORD self = GetCurrentProcessId();
    std::vector<DWORD> pids(4096);
    DWORD bytes = 0;
    if (!EnumProcesses(pids.data(), static_cast<DWORD>(pids.size() * sizeof(DWORD)), &bytes)) return;
    for (DWORD i = 0; i < bytes / sizeof(DWORD); ++i) {
        DWORD pid = pids[i];
        if (pid == 0 || pid == self) continue;
        std::wstring name = processImageName(pid);
        size_t slash = name.find_last_of(L"\\/");
        if (slash != std::wstring::npos) name = name.substr(slash + 1);
        if (_wcsicmp(name.c_str(), L"MultiMouse.exe") != 0) continue;
        if (HANDLE h = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid)) {
            TerminateProcess(h, 0);
            WaitForSingleObject(h, 2000);
            CloseHandle(h);
        }
    }
}

// The folder of a data directory without creating it (appDataDir() would).
std::wstring dataDirPath(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &p)) && p) dir = std::wstring(p) + L"\\MultiMouse";
    CoTaskMemFree(p);
    return dir;
}

// The files a portable copy consists of (MultiMouse-portable.zip).
constexpr const wchar_t* kPortableFiles[] = {L"MultiMouse.exe",
                                             L"lang\\en.txt",
                                             L"help\\MultiMouse-Help.html",
                                             L"help\\MultiMouse-Help-en.html",
                                             L"tools\\MultiMouse-Cleanup.bat",
                                             L"tools\\MultiMouse-Cleanup.ps1",
                                             L"README.md",
                                             L"LICENSE.txt"};

// "--remove-portable <folder> --wait-pid <pid>": run from a temporary copy that Windows
// deletes when it exits; removes the portable copy's files once the uninstall that
// started it has ended, and the folder when nothing else is in it.
int removePortableFiles(const std::wstring& dir, DWORD waitPid) {
    file_removal::waitForProcess(waitPid, 30000);
    if (dir.size() < 4 || GetFileAttributesW((dir + L"\\install.json").c_str()) != INVALID_FILE_ATTRIBUTES) return 1;
    std::wstring park;
    bool ok = true;
    for (const wchar_t* f : kPortableFiles) ok = file_removal::removeOrPark(dir + L"\\" + f, park) && ok;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((dir + L"\\MultiMouse.exe.*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            DeleteFileW((dir + L"\\" + fd.cFileName).c_str());
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    for (const wchar_t* sub : {L"\\lang", L"\\help", L"\\tools"}) RemoveDirectoryW((dir + sub).c_str());
    RemoveDirectoryW(dir.c_str());  // only when nothing of the user's is in it
    file_removal::sweepTemp(true);
    file_removal::finishSelfDeletingCopy();
    return ok ? 0 : 1;
}
}  // namespace

// Removes everything MultiMouse put on this PC: running copies, autostart, the helper
// service and its Program Files copy (UAC, unless keepService), the crash-restore
// record, downloaded updates, with removeSettings the settings and logs, and with
// removeProgram (a portable copy) this program's own files once it has exited.
int App::runUninstall(bool removeSettings, bool quiet, bool keepService, bool removeProgram) {
    stopOtherInstances();
    // Put the Windows pointers and mouse settings back (a copy that was terminated
    // could not do it itself).
    SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0);
    restore_record::recoverFromPreviousRun();
    bool autostartRemoved = autostart::remove();

    std::wstring problems;
    if (!autostartRemoved) problems += std::wstring(tr(L"・自動起動の登録を削除できませんでした。")) + L"\n";
    bool serviceThere = !keepService &&
                        (secure_desktop::queryState() != secure_desktop::State::NotInstalled ||
                         GetFileAttributesW(secure_desktop::installDir().c_str()) != INVALID_FILE_ATTRIBUTES);
    if (serviceThere) {
        DWORD code = 1;
        if (isProcessElevated()) {
            code = secure_desktop::uninstall();
            if (code != secure_desktop::kOk) {
                problems += trf(L"・補助サービス: %1", {secure_desktop::describeExitCode(code)}) + L"\n";
            }
        } else if (!secure_desktop::runElevated(nullptr, L"--secure-uninstall", code)) {
            problems += std::wstring(tr(L"・補助サービスを削除できませんでした（管理者の確認が取り消されました）。")) + L"\n";
        } else if (code != secure_desktop::kOk) {
            problems += trf(L"・補助サービス: %1", {secure_desktop::describeExitCode(code)}) + L"\n";
        }
    }
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\MultiMouse");
    const std::wstring roaming = dataDirPath(FOLDERID_RoamingAppData);
    const std::wstring local = dataDirPath(FOLDERID_LocalAppData);
    if (!local.empty()) file_removal::removeTree(local + L"\\Updates");  // downloaded setups: never kept
    if (removeSettings) {
        if (!roaming.empty() && !file_removal::removeTree(roaming)) {
            problems += trf(L"・削除できなかったファイルがあります: %1", {roaming}) + L"\n";
        }
        if (!local.empty()) file_removal::removeTree(local);
    }
    // A portable copy: its files go once this process has exited (a temporary copy of
    // the program, which Windows deletes when it ends, removes them).
    bool programRemoved = false;
    if (removeProgram) {
        std::wstring self = exePath();
        std::wstring dir = self.substr(0, self.find_last_of(L"\\/"));
        PROCESS_INFORMATION pi{};
        std::wstring a = L"--remove-portable \"" + dir + L"\" --wait-pid " + std::to_wstring(GetCurrentProcessId());
        if (file_removal::startSelfDeletingCopy(a, nullptr, pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            programRemoved = true;
        } else {
            problems += std::wstring(tr(L"・この MultiMouse のファイルを削除できませんでした。")) + L"\n";
        }
    }

    if (quiet) return problems.empty() ? 0 : 1;
    std::wstring text = problems.empty()
                            ? std::wstring(tr(L"MultiMouse をアンインストールしました。")) + L"\n\n"
                            : std::wstring(tr(L"MultiMouse をアンインストールしましたが、次の問題がありました。")) +
                                  L"\n\n" + problems + L"\n";
    if (programRemoved) {
        text += tr(L"このメッセージを閉じると、MultiMouse のファイルとフォルダも削除します。\n");
    } else {
        text += tr(L"残っている作業:\n・この MultiMouse.exe ファイルを削除してください。\n");
    }
    text += tr(L"サインアウトまたは再起動すると、Windows のマウスの設定が完全に元に戻ります。");
    if (!removeSettings) text += L"\n\n" + trf(L"設定とログは残しています: %1", {roaming});
    MessageBoxW(nullptr, text.c_str(), L"MultiMouse", problems.empty() ? MB_ICONINFORMATION : MB_ICONWARNING);
    return problems.empty() ? 0 : 1;
}

void App::startUninstall() {
    HWND owner = window_ ? window_->hwnd() : nullptr;
    int r = MessageBoxW(owner,
                        tr(L"MultiMouse をアンインストールします。\n"
                           L"この MultiMouse のファイル（フォルダ内の MultiMouse.exe など）・自動起動・補助サービス"
                           L"（Program Files 内のコピー）・復元用の記録・更新用にダウンロードしたファイルを削除し、"
                           L"Windows のマウスの設定を元に戻します。\n\n"
                           L"設定ファイルとログも削除しますか？\n"
                           L"［はい］すべて削除（おすすめ） ／ ［いいえ］設定とログは残す ／ ［キャンセル］中止"),
                        tr(L"MultiMouse のアンインストール"), MB_ICONQUESTION | MB_YESNOCANCEL | MB_DEFBUTTON1);
    if (r == IDCANCEL) return;
    std::wstring exe = exePath();
    std::wstring params = r == IDYES ? L"--uninstall --remove-program --remove-settings" : L"--uninstall --remove-program";
    store_->saveIfDirty();
    engine_->stop();
    if (mutex_) {
        CloseHandle(mutex_);
        mutex_ = nullptr;
    }
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.lpFile = exe.c_str();
    sei.lpParameters = params.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei)) {
        mutex_ = CreateMutexW(nullptr, TRUE, kMutexName);
        engine_->start(window_->hwnd());
        MessageBoxW(owner, tr(L"アンインストールを開始できませんでした。"), L"MultiMouse", MB_ICONWARNING);
        return;
    }
    exit();
}

void App::exit() {
    if (exiting_) return;
    exiting_ = true;
    engine_->stop();
    store_->saveIfDirty();
    PostQuitMessage(0);
}

}  // namespace mm
