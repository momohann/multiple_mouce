#include "app/App.h"

#include <commctrl.h>
#include <shellapi.h>

#include "core/Settings.h"
#include "engine/Engine.h"
#include "platform/ConfigStore.h"
#include "platform/GdiPlus.h"
#include "platform/Log.h"
#include "platform/SystemCursor.h"
#include "platform/SystemMouse.h"
#include "ui/MainWindow.h"

namespace mm {

namespace {
constexpr wchar_t kMutexName[] = L"Local\\MultiMouse.SingleInstance";
constexpr int kHotkeyToggle = 1;
constexpr int kHotkeyHighlight = 2;

LONG WINAPI crashFilter(EXCEPTION_POINTERS*) {
    // Never leave the user with an invisible cursor or changed mouse settings.
    system_cursor::restore();
    restore_record::recoverFromPreviousRun();
    logf("unhandled exception - cursor and mouse settings restored");
    return EXCEPTION_CONTINUE_SEARCH;
}

bool hasArg(const std::wstring& cmd, const wchar_t* arg) { return cmd.find(arg) != std::wstring::npos; }
}  // namespace

App::App() = default;

App::~App() {
    window_.reset();
    engine_.reset();
    store_.reset();
    if (mutex_) CloseHandle(mutex_);
}

int App::run(const std::wstring& cmdLine) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    if (hasArg(cmdLine, L"--restore")) {
        // Manual recovery: put the cursor and mouse settings back and quit.
        SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0);
        restore_record::recoverFromPreviousRun();
        return 0;
    }

    mutex_ = CreateMutexW(nullptr, TRUE, kMutexName);
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND other = FindWindowW(ui::MainWindow::kClassName, nullptr)) {
            AllowSetForegroundWindow(ASFW_ANY);
            PostMessageW(other, WM_MM_SHOW_SETTINGS, 0, 0);
        }
        return 0;
    }

    logInit(localDataDir() + L"\\multimouse.log");
    logf("MultiMouse %s starting (elevated=%d)", MM_VERSION, isProcessElevated());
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
}

void App::unregisterHotkeys() {
    if (!window_ || !window_->hwnd()) return;
    UnregisterHotKey(window_->hwnd(), kHotkeyToggle);
    UnregisterHotKey(window_->hwnd(), kHotkeyHighlight);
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
