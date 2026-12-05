#include "app/App.h"

#include <commctrl.h>
#include <shellapi.h>

#include <vector>

#include "core/Settings.h"
#include "engine/Engine.h"
#include "platform/ConfigStore.h"
#include "platform/GdiPlus.h"
#include "platform/Log.h"
#include "platform/SecureDesktop.h"
#include "platform/SystemCursor.h"
#include "platform/SystemMouse.h"
#include "ui/MainWindow.h"

namespace mm {

namespace {
constexpr wchar_t kMutexName[] = L"Local\\MultiMouse.SingleInstance";
constexpr int kHotkeyToggle = ui::MainWindow::kHotkeyToggle;
constexpr int kHotkeyHighlight = ui::MainWindow::kHotkeyHighlight;
constexpr int kHotkeyIdentify = ui::MainWindow::kHotkeyIdentify;
constexpr int kHotkeyMenu = ui::MainWindow::kHotkeyMenu;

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

    if (hasArg(cmdLine, L"--restore") || argPresent(args, L"--secure-restore")) {
        // Manual recovery: put the cursor and mouse settings back and quit.
        SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0);
        restore_record::recoverFromPreviousRun();
        return 0;
    }

    // With the helper service installed, run as the copy it starts with UI Access
    // (pointers above the taskbar / lock screen, administrator windows usable).
    if (!argPresent(args, L"--ui-access-child") && !argPresent(args, L"--no-ui-access") && relaunchWithUiAccess(cmdLine)) {
        return 0;
    }

    mutex_ = CreateMutexW(nullptr, TRUE, kMutexName);
    bool already = GetLastError() == ERROR_ALREADY_EXISTS;
    // Started by the service: the copy that asked for us may still be exiting.
    for (int i = 0; already && argPresent(args, L"--ui-access-child") && i < 50; ++i) {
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
    logf("MultiMouse %s starting (elevated=%d, uiAccess=%d%s)", MM_VERSION, isProcessElevated(), hasUiAccess(),
         argPresent(args, L"--ui-access-child") ? ", started by the service" : "");
    SetUnhandledExceptionFilter(crashFilter);
    restore_record::recoverFromPreviousRun();

    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES | ICC_TAB_CLASSES | ICC_BAR_CLASSES};
    InitCommonControlsEx(&icc);
    Gdiplus::GdiplusStartupInput gsi;
    ULONG_PTR gdiplusToken = 0;
    Gdiplus::GdiplusStartup(&gdiplusToken, &gsi, nullptr);

    store_ = std::make_unique<ConfigStore>(appDataDir() + L"\\config.json");
    bool firstRun = !store_->load();
    if (firstRun) store_->save();

    engine_ = std::make_unique<Engine>(*store_);
    window_ = std::make_unique<ui::MainWindow>(*store_, *engine_);
    window_->onExit = [this] { exit(); };
    window_->onHotkeysChanged = [this] { registerHotkeys(); };
    window_->onRestartElevated = [this] { restartElevated(); };
    window_->onRestartUiAccess = [this] { restartWithUiAccess(); };
    if (!window_->create()) {
        logf("main window creation failed");
        return 1;
    }
    if (!engine_->start(window_->hwnd())) {
        MessageBoxW(window_->hwnd(), L"入力エンジンを開始できませんでした。", L"MultiMouse", MB_ICONERROR);
    }
    registerHotkeys();

    AppConfig cfg = store_->snapshot();
    bool show = firstRun || hasArg(cmdLine, L"--show") || (!cfg.global.startMinimized && !hasArg(cmdLine, L"--autostart"));
    if (show) window_->showWindow();
    window_->maybeOfferService();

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
    reg(kHotkeyToggle, cfg.global.toggleHotkey);
    reg(kHotkeyHighlight, cfg.global.highlightHotkey);
    reg(kHotkeyIdentify, cfg.global.identifyHotkey);
    reg(kHotkeyMenu, cfg.global.menuHotkey);
}

void App::unregisterHotkeys() {
    if (!window_ || !window_->hwnd()) return;
    UnregisterHotKey(window_->hwnd(), kHotkeyToggle);
    UnregisterHotKey(window_->hwnd(), kHotkeyHighlight);
    UnregisterHotKey(window_->hwnd(), kHotkeyIdentify);
    UnregisterHotKey(window_->hwnd(), kHotkeyMenu);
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
                L"補助サービスから再起動できませんでした。MultiMouse を終了してもう一度起動してください。",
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

void App::exit() {
    if (exiting_) return;
    exiting_ = true;
    engine_->stop();
    store_->saveIfDirty();
    PostQuitMessage(0);
}

}  // namespace mm
