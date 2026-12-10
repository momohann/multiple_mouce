#include "engine/Engine.h"

#include <wtsapi32.h>

#include <algorithm>
#include <cmath>
#include <set>

#include "engine/EngineImpl.h"

#include <mmsystem.h>
#include "platform/AppWindows.h"
#include "platform/CursorImages.h"
#include "platform/InputHook.h"
#include "platform/Log.h"
#include "platform/SystemCursor.h"

namespace mm {

namespace {
constexpr wchar_t kEngineClass[] = L"MultiMouseEngine";
Engine::Impl* g_impl = nullptr;  // for the WinEvent callback (one engine per process)

void CALLBACK desktopSwitchProc(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
    if (g_impl) g_impl->updateActive();
}

// Another window came to the front: the taskbar / Start / a menu may now be above
// our pointers, and administrator windows need the normal mouse (see checkElevated).
void CALLBACK foregroundProc(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
    if (!g_impl || !g_impl->active_) return;
    g_impl->raiseAll(true);
    if (!g_impl->canDriveElevated_) g_impl->checkElevated();
}
}  // namespace

// ====================================================================== Engine

Engine::Engine(ConfigStore& store, EngineOptions options)
    : impl_(std::make_unique<Impl>(store, std::move(options))) {}
Engine::~Engine() { stop(); }
bool Engine::start(HWND ui) { return impl_->start(ui); }
void Engine::stop() { impl_->stop(); }
bool Engine::active() const { return impl_->activeFlag_.load(); }

MouseValues Engine::systemMouseValues() const {
    std::lock_guard<std::mutex> lock(impl_->statusMutex_);
    return impl_->systemValues_;
}

std::vector<DeviceStatus> Engine::deviceStatuses() const {
    std::lock_guard<std::mutex> lock(impl_->statusMutex_);
    return impl_->statuses_;
}

std::vector<PointerInfo> Engine::pointerInfos() const {
    std::lock_guard<std::mutex> lock(impl_->statusMutex_);
    return impl_->pointerInfos_;
}

void Engine::highlight(const std::vector<std::string>& keys) {
    Impl* d = impl_.get();
    {
        std::lock_guard<std::mutex> lock(d->commandMutex_);
        d->commands_.push_back([d, keys] {
            for (auto& [id, p] : d->pointers_) {
                bool match = keys.empty();
                for (const auto& k : keys) {
                    std::string base;
                    int slot = 0;
                    if (p->key == k || (splitSlotKey(p->key, base, slot) && base == k)) match = true;
                }
                if (match) {
                    d->startAnim(*p, HighlightAnim::Flash, static_cast<uint64_t>(p->settings.highlight.durationMs));
                }
            }
        });
    }
    if (d->hwnd_) PostMessageW(d->hwnd_, WM_MM_ENGINE_COMMAND, 0, 0);
}

void Engine::identify() {
    Impl* d = impl_.get();
    {
        std::lock_guard<std::mutex> lock(d->commandMutex_);
        d->commands_.push_back([d] { d->setIdentify(!d->identifying()); });
    }
    if (d->hwnd_) PostMessageW(d->hwnd_, WM_MM_ENGINE_COMMAND, 0, 0);
}

void Engine::setConfinementSuspended(bool suspended) {
    Impl* d = impl_.get();
    d->confineSuspendedFlag_ = suspended;
    {
        std::lock_guard<std::mutex> lock(d->commandMutex_);
        d->commands_.push_back([d, suspended] {
            if (d->confineSuspended_ == suspended) return;
            d->confineSuspended_ = suspended;
            logf("pointer limits %s", suspended ? "lifted" : "restored");
            for (auto& [id, p] : d->pointers_) d->refreshAllowed(*p);
        });
    }
    if (d->hwnd_) PostMessageW(d->hwnd_, WM_MM_ENGINE_COMMAND, 0, 0);
}

bool Engine::confinementSuspended() const { return impl_->confineSuspendedFlag_.load(); }

void Engine::setSettingsOpen(bool open) {
    Impl* d = impl_.get();
    {
        std::lock_guard<std::mutex> lock(d->commandMutex_);
        d->commands_.push_back([d, open] {
            if (d->uiOpen_ == open) return;
            d->uiOpen_ = open;
            logf("settings window %s - pointer limits %s", open ? "open" : "closed",
                 d->limitsLifted() ? "lifted" : "in effect");
            for (auto& [id, p] : d->pointers_) d->refreshAllowed(*p);
        });
    }
    if (d->hwnd_) PostMessageW(d->hwnd_, WM_MM_ENGINE_COMMAND, 0, 0);
}

// ====================================================================== lifecycle

bool Engine::Impl::start(HWND ui) {
    if (running_) return true;
    ui_ = ui;
    running_ = true;
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    thread_ = std::thread(&Impl::threadMain, this, ready);
    WaitForSingleObject(ready, 10000);
    CloseHandle(ready);
    return hwnd_ != nullptr;
}

void Engine::Impl::stop() {
    if (!running_) return;
    running_ = false;
    if (hwnd_) PostMessageW(hwnd_, WM_CLOSE, 0, 0);
    if (thread_.joinable()) thread_.join();
    hwnd_ = nullptr;
}

void Engine::Impl::threadMain(HANDLE ready) {
    g_impl = this;
    threadId_ = GetCurrentThreadId();
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &Impl::wndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kEngineClass;
    RegisterClassExW(&wc);
    // A hidden top-level window (not message-only) so that WM_DISPLAYCHANGE and
    // WM_SETTINGCHANGE broadcasts reach us.
    hwnd_ = CreateWindowExW(WS_EX_TOOLWINDOW, kEngineClass, L"MultiMouse Engine", WS_POPUP, 0, 0, 0, 0, nullptr,
                            nullptr, wc.hInstance, this);
    if (!hwnd_) {
        logf("engine window creation failed: %lu", GetLastError());
        SetEvent(ready);
        return;
    }

    config_ = store_.snapshot();
    store_.addListener(hwnd_, WM_MM_CONFIG_CHANGED);
    monitors_ = enumerateMonitors();
    virtualScreen_ = virtualScreenRect();
    curve_ = readSystemMouseCurve();
    systemDpi_ = GetDpiForSystem();
    guard_.refresh();
    publishSystemValues();
    injector_.init();
    injector_.setVirtualScreen(virtualScreen_);
    CursorWindow::registerClass();
    // Before anything hides the system cursor: copies of the Windows pointers.
    cursor_images::init();
    baseSize_ = cursor_images::baseSize();
    canDriveElevated_ = isProcessElevated() || hasUiAccess();

    if (!registerRawInput(hwnd_)) logf("raw input registration failed: %lu", GetLastError());
    WTSRegisterSessionNotification(hwnd_, NOTIFY_FOR_THIS_SESSION);
    desktopHook_ = SetWinEventHook(EVENT_SYSTEM_DESKTOPSWITCH, EVENT_SYSTEM_DESKTOPSWITCH, nullptr,
                                   desktopSwitchProc, 0, 0, WINEVENT_OUTOFCONTEXT);
    foregroundHook_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, foregroundProc, 0, 0,
                                      WINEVENT_OUTOFCONTEXT);
    if (!input_hook::start()) {
        if (ui_) PostMessageW(ui_, WM_MM_NOTIFY, static_cast<WPARAM>(NotifyCode::HookFailed), 0);
    }
    input_hook::setNotifyWindow(hwnd_);
    tabWorker_.start();
    enumerateDevices();
    publishKeyboards();
    SetTimer(hwnd_, kTimerSlow, 250, nullptr);
    SetTimer(hwnd_, kTimerTopmost, 250, nullptr);
    updateActive();
    publishStatuses();
    SetEvent(ready);

    logf("engine started: %zu monitors, %zu devices, touch injection %s%s, elevated=%d uiAccess=%d pointerSize=%d",
         monitors_.size(), devices_.size(), injector_.touchAvailable() ? "available" : "unavailable",
         opts_.secureDesktop ? " (secure desktop)" : "", isProcessElevated(), hasUiAccess(), baseSize_);

    MSG msg;
    bool quit = false;
    while (!quit) {
        MsgWaitForMultipleObjectsEx(0, nullptr, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        // Drain what is queued (bounded so visuals keep up under heavy input), then
        // inject / draw once for the whole batch.
        uint64_t start = nowMs();
        int count = 0;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                quit = true;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (++count >= 512 || nowMs() - start > 4) break;
        }
        if (!quit) flushVisuals();
        input_hook::heartbeat();
    }

    // Shutdown.
    deactivate();
    dropOverlays();
    dropGamepads();
    tabWorker_.stop();
    input_hook::setNotifyWindow(nullptr);
    input_hook::stop();
    if (desktopHook_) UnhookWinEvent(desktopHook_);
    if (foregroundHook_) UnhookWinEvent(foregroundHook_);
    foregroundHook_ = nullptr;
    WTSUnRegisterSessionNotification(hwnd_);
    unregisterRawInput();
    store_.removeListener(hwnd_);
    pointers_.clear();
    devices_.clear();
    synthetic_.reset();
    nativePen_.reset();
    buttonOwner_ = hoverOwner_ = 0;
    injector_.shutdown();
    g_impl = nullptr;
    logf("engine stopped");
}

LRESULT CALLBACK Engine::Impl::wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    Impl* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<Impl*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (self && self->hwnd_ == hwnd) return self->handle(msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT Engine::Impl::handle(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_INPUT:
            onRawInput(reinterpret_cast<HRAWINPUT>(lp));
            return DefWindowProcW(hwnd_, msg, wp, lp);  // required cleanup for RIM_INPUT
        case WM_INPUT_DEVICE_CHANGE:
            if (wp == GIDC_ARRIVAL) addDevice(reinterpret_cast<HANDLE>(lp));
            else if (wp == GIDC_REMOVAL) removeDevice(reinterpret_cast<HANDLE>(lp));
            refreshSystemPen();
            publishStatuses();
            updateActive();
            return 0;
        case WM_MM_CONFIG_CHANGED:
            onConfigChanged();
            return 0;
        case WM_MM_ENGINE_COMMAND:
            processCommands();
            return 0;
        case WM_MM_TAB_RESULT:
            onTabResult(reinterpret_cast<TabResult*>(lp));
            return 0;
        case WM_MM_NATIVE_PEN:
            onNativePen(static_cast<int>(static_cast<LONG_PTR>(wp)), static_cast<int>(lp));
            return 0;
        case WM_MM_NATIVE_PEN_TIP:
            onNativePenTip(wp != 0);
            return 0;
        case WM_MM_FOREIGN_MOUSE:
            onForeignMouse(static_cast<UINT>(wp), static_cast<DWORD>(lp));
            return 0;
        case WM_DISPLAYCHANGE:
        case WM_DPICHANGED:
            onDisplayChange();
            return 0;
        case WM_SETTINGCHANGE:
            if (wp == SPI_SETCURSORS) {
                // Pointer scheme / size changed in Windows.
                cursor_images::refresh();
                baseSize_ = cursor_images::baseSize();
                for (auto& [id, p] : pointers_) {
                    p->visualDirty = true;
                    updateVisibility(*p);
                }
            }
            onSystemSettingsChanged();
            return 0;
        case WM_WTSSESSION_CHANGE:
            if (wp == WTS_SESSION_LOCK) sessionLocked_ = true;
            else if (wp == WTS_SESSION_UNLOCK) sessionLocked_ = false;
            if (wp == WTS_SESSION_LOCK || wp == WTS_SESSION_UNLOCK) {
                lockCovered_ = false;
                lockCoveredSince_ = 0;
            }
            logf("session %s", wp == WTS_SESSION_LOCK ? "locked" : wp == WTS_SESSION_UNLOCK ? "unlocked" : "changed");
            updateActive();
            if (wp == WTS_SESSION_LOCK) {
                // The lock screen opens above everything: put the pointers back on top
                // right away (again by the slow timer while it settles).
                if (active_) raiseAll(true);
                lockLogPending_ = true;
                SetTimer(hwnd_, kTimerLockLog, 1500, nullptr);
            }
            return 0;
        case WM_POWERBROADCAST:
            if (wp == PBT_APMRESUMEAUTOMATIC || wp == PBT_APMRESUMESUSPEND) {
                // Windows may have dropped the hook while the system slept.
                input_hook::reinstall();
            }
            if (wp == PBT_APMRESUMEAUTOMATIC) {
                onDisplayChange();
                updateActive();
            }
            return TRUE;
        case WM_TIMER:
            switch (wp) {
                case kTimerSlow: {
                    input_hook::heartbeat();
                    if (input_hook::watchdogTripped()) {
                        // While the engine did not respond the mouse worked as usual (clicks
                        // went to the real cursor); its presses are not delivered again.
                        uint64_t now = nowMs();
                        logf("engine responds again after the watchdog let the input through");
                        if (active_ && config_.global.hideSystemCursor) system_cursor::hide();
                        if (ui_ && (lastWatchdogNotify_ == 0 || now - lastWatchdogNotify_ > 10 * 60 * 1000)) {
                            lastWatchdogNotify_ = now;
                            PostMessageW(ui_, WM_MM_NOTIFY, static_cast<WPARAM>(NotifyCode::WatchdogTripped), 0);
                        }
                    }
                    // The process on the other desktop (user app / secure desktop helper)
                    // may have restored the cursors right after we hid them.
                    if (active_ && config_.global.hideSystemCursor) system_cursor::ensureHidden();
                    expireContacts();
                    // On the lock screen (user app with UI Access): give up when the
                    // lock screen turns out to be above our pointers.
                    // It opens above the pointers for a moment: they are raised again, and
                    // only when it stays above them for 2 seconds does the engine pause
                    // (giving the real cursor back), instead of leaving no pointer at all.
                    if (active_ && sessionLocked_ && !opts_.secureDesktop) {
                        if (!lockScreenCovers()) {
                            lockCoveredSince_ = 0;
                        } else {
                            uint64_t now = nowMs();
                            if (lockCoveredSince_ == 0) lockCoveredSince_ = now;
                            if (now - lockCoveredSince_ >= 2000) {
                                lockCovered_ = true;
                                logf("lock screen stays above the pointers - pausing until unlocked");
                            } else {
                                raiseAll(true);
                            }
                        }
                    }
                    updateActive();
                    checkRawInputHealth();
                    {
                        uint64_t now = nowMs();
                        checkHookHealth(now);
                        sweepStaleButtons(now);
                        updatePenState(now);
                        idleTick(now);
                        expireMarks(now);
                    }
                    {
                        bool want = active_ && penPossible();
                        if (want != penPollRunning_) {
                            penPollRunning_ = want;
                            if (want) SetTimer(hwnd_, kTimerPenPoll, 15, nullptr);
                            else KillTimer(hwnd_, kTimerPenPoll);
                        }
                    }
                    if (active_) {
                        if (!canDriveElevated_) checkElevated();
                        updateWindowTargets();
                        refreshHiddenByApp();
                        expireRoles();
                    }
                    break;
                }
                case kTimerTopmost:
                    if (active_) raiseAll(false);
                    break;
                case kTimerAnim:
                    animationTick();
                    break;
                case kTimerShape:
                    if (active_ && !yielding_ && sampleHiddenCursor()) refreshHiddenByApp();
                    sampleCursorShape();
                    queryStandardShapes();
                    break;
                case kTimerYield:
                    checkElevated();
                    break;
                case kTimerIdentify:
                    setIdentify(false);
                    break;
                case kTimerLockLog:
                    KillTimer(hwnd_, kTimerLockLog);
                    if (lockLogPending_ && sessionLocked_) {
                        lockLogPending_ = false;
                        logTopWindows("locked");
                        logf("lock screen check: uiAccessBand=%d covers=%d active=%d", CursorWindow::inUiAccessBand(),
                             active_ ? lockScreenCovers() : -1, active_);
                    }
                    break;
                case kTimerPenPoll:
                    pollPenCursor();
                    break;
                case kTimerDwell:
                    dwellTick();
                    break;
                case kTimerGamepad:
                    pollGamepads();
                    break;
                case kTimerMacro:
                    macroTick();
                    break;
            }
            return 0;
        case WM_CLOSE:
            DestroyWindow(hwnd_);
            return 0;
        case WM_DESTROY:
            stopShapeQueries();
            KillTimer(hwnd_, kTimerSlow);
            KillTimer(hwnd_, kTimerTopmost);
            KillTimer(hwnd_, kTimerAnim);
            KillTimer(hwnd_, kTimerShape);
            KillTimer(hwnd_, kTimerYield);
            KillTimer(hwnd_, kTimerIdentify);
            KillTimer(hwnd_, kTimerPenPoll);
            KillTimer(hwnd_, kTimerLockLog);
            KillTimer(hwnd_, kTimerDwell);
            KillTimer(hwnd_, kTimerGamepad);
            KillTimer(hwnd_, kTimerMacro);
            if (macroTimer_) {
                timeEndPeriod(1);
                macroTimer_ = false;
            }
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

// ====================================================================== devices

std::unique_ptr<DeviceRuntime> Engine::Impl::makeDevice(RawDeviceInfo info) {
    auto d = std::make_unique<DeviceRuntime>();
    d->info = std::move(info);
    d->group = d->info.group.empty() ? d->info.identity.key : d->info.group;
    if (isDigitizer(d->info.kind) || d->info.kind == DeviceKind::Touchpad) {
        d->digitizer = std::make_unique<HidDigitizerParser>();
        if (!d->digitizer->init(d->info.handle)) {
            d->digitizer.reset();
        } else if (d->info.kind == DeviceKind::Touchscreen && d->digitizer->looksLikePen()) {
            // Pen displays often call themselves touch screens.
            d->info.kind = DeviceKind::Pen;
        }
    }
    attachSoftwareDevice(*d);
    resolveConfigKey(*d);
    refreshDigitizerTarget(*d);
    logf("device: %s kind=%s key=%s group=%s (%s)%s", d->info.product.c_str(), toString(d->info.kind),
         d->configKey.c_str(), d->group.c_str(), d->info.groupName.c_str(),
         d->info.kind != DeviceKind::Mouse ? ""
         : d->info.motion == 0              ? " buttons only"
         : d->info.motion < 0               ? " position unknown"
                                            : "");
    return d;
}

// Whether Windows has a pen (Windows Ink) attached: then the pen pointer is followed
// through the real cursor from the start, before the pen has produced any mouse
// input we could see.
void Engine::Impl::refreshSystemPen() {
    UINT32 count = 0;
    bool pen = false;
    if (GetPointerDevices(&count, nullptr) && count > 0) {
        std::vector<POINTER_DEVICE_INFO> list(count);
        if (GetPointerDevices(&count, list.data())) {
            for (UINT32 i = 0; i < count; ++i) {
                if (list[i].pointerDeviceType == POINTER_DEVICE_TYPE_INTEGRATED_PEN ||
                    list[i].pointerDeviceType == POINTER_DEVICE_TYPE_EXTERNAL_PEN) {
                    pen = true;
                }
            }
        }
    }
    if (pen != systemHasPen_) logf("Windows Ink pen device %s", pen ? "present" : "absent");
    systemHasPen_ = pen;
}

void Engine::Impl::enumerateDevices() {
    refreshSystemPen();
    for (auto& info : enumerateRawDevices()) {
        if (info.keyboard) {
            addKeyboard(info);
            continue;
        }
        HANDLE h = info.handle;
        if (devices_.count(h)) continue;
        devices_[h] = makeDevice(std::move(info));
    }
}

void Engine::Impl::resolveConfigKey(DeviceRuntime& d) {
    // Keys already claimed by other connected devices.
    std::set<std::string> inUse;
    for (const auto& [h, other] : devices_) {
        if (other.get() != &d && !other->configKey.empty()) inUse.insert(other->configKey);
    }
    std::vector<std::string> stored;
    bool digitizer = isDigitizer(d.info.kind);
    for (const auto& [key, settings] : config_.pointers) {
        std::string base;
        int slot = 0;
        bool isSlot = splitSlotKey(key, base, slot);
        if (digitizer && isSlot) {
            if (std::find(stored.begin(), stored.end(), base) == stored.end()) stored.push_back(base);
        } else if (!digitizer && !isSlot) {
            stored.push_back(key);
        }
    }
    auto match = matchStoredKey(d.info.identity, stored, inUse);
    d.configKey = match ? *match : d.info.identity.key;
}

void Engine::Impl::refreshDigitizerTarget(DeviceRuntime& d) {
    d.targetValid = false;
    if (!isDigitizer(d.info.kind)) return;
    UINT32 count = 0;
    if (!GetPointerDevices(&count, nullptr) || count == 0) return;
    std::vector<POINTER_DEVICE_INFO> infos(count);
    if (!GetPointerDevices(&count, infos.data())) return;
    std::wstring product = widen(d.info.product);
    const POINTER_DEVICE_INFO* match = nullptr;
    for (const auto& pi : infos) {
        if (pi.device == d.info.handle) match = &pi;
    }
    if (!match) {
        for (const auto& pi : infos) {
            if (!product.empty() && product == pi.productString) match = &pi;
        }
    }
    if (!match) return;
    RECT deviceRect{}, displayRect{};
    if (GetPointerDeviceRects(match->device, &deviceRect, &displayRect)) {
        d.windowsTarget = {displayRect.left, displayRect.top, displayRect.right, displayRect.bottom};
        d.targetValid = !d.windowsTarget.empty();
    }
}

DeviceRuntime* Engine::Impl::deviceFor(HANDLE h) {
    auto it = devices_.find(h);
    if (it != devices_.end()) return it->second.get();
    addDevice(h);
    it = devices_.find(h);
    if (it == devices_.end()) return nullptr;
    publishStatuses();
    return it->second.get();
}

DeviceRuntime* Engine::Impl::syntheticDevice() {
    if (!synthetic_) {
        synthetic_ = std::make_unique<DeviceRuntime>();
        synthetic_->info.kind = DeviceKind::Synthetic;
        synthetic_->info.product = "合成入力 (リモート操作・他ソフトの入力)";
        synthetic_->info.identity.key = kSyntheticDeviceKey;
        synthetic_->configKey = kSyntheticDeviceKey;
        publishStatuses();
    }
    return synthetic_.get();
}

void Engine::Impl::onTouchpadReport(DeviceRuntime& d, const std::vector<DigitizerContact>& contacts, uint64_t now) {
    touchpad_ = d.info.handle;
    touchpadTick_ = now;
    // Without readable contacts every report counts as a finger on the pad.
    touchpadTouched_ = !d.digitizer || std::any_of(contacts.begin(), contacts.end(),
                                                   [](const DigitizerContact& c) { return c.tip; });
    if (d.reportsLogged < 3) {
        ++d.reportsLogged;
        logf("touch pad report from %s: %zu contacts, touched=%d", d.info.product.c_str(), contacts.size(),
             touchpadTouched_);
    }
}

DeviceRuntime* Engine::Impl::touchpadInput(const RAWMOUSE& m, uint64_t now) {
    if (!touchpad_ || touchpadTick_ == 0 || now < touchpadTick_) return nullptr;
    // Windows sends a tap's click just after the finger lifts, and goes on scrolling
    // for a moment after a flick (the wheel): both still belong to the pad.
    const bool wheel = (m.usButtonFlags & (RI_MOUSE_WHEEL | RI_MOUSE_HWHEEL)) != 0;
    const uint64_t after = wheel ? kTouchpadWheelMs : kTouchpadAfterMs;
    if (!touchpadTouched_ && now - touchpadTick_ > after) return nullptr;
    auto it = devices_.find(touchpad_);
    if (it == devices_.end()) {
        touchpad_ = nullptr;
        return nullptr;
    }
    return it->second.get();
}

DeviceRuntime* Engine::Impl::nativePenDevice() {
    if (!nativePen_) {
        nativePen_ = std::make_unique<DeviceRuntime>();
        nativePen_->info.kind = DeviceKind::Pen;
        nativePen_->info.product = "ペン (Windows Ink)";
        nativePen_->info.groupName = nativePen_->info.product;
        nativePen_->info.identity.key = "native-pen";
        nativePen_->group = "native-pen";
        nativePen_->configKey = "native-pen";
    }
    return nativePen_.get();
}

// Settings key used by the pointer of d's physical device: a key that already has
// settings wins (sorted, so it is the same one every time), else d's own key.
std::string Engine::Impl::groupConfigKey(const DeviceRuntime& d) const {
    bool digitizer = isDigitizer(d.info.kind);
    auto hasSettings = [&](const std::string& key) {
        if (!digitizer) return config_.pointers.count(key) != 0;
        for (const auto& [k, s] : config_.pointers) {
            std::string base;
            int slot = 0;
            if (splitSlotKey(k, base, slot) && base == key) return true;
        }
        return false;
    };
    std::string best;
    for (const auto& [h, other] : devices_) {
        if (other->group != d.group || isDigitizer(other->info.kind) != digitizer || other->configKey.empty()) continue;
        if (hasSettings(other->configKey) && (best.empty() || other->configKey < best)) best = other->configKey;
    }
    return best.empty() ? d.configKey : best;
}

void Engine::Impl::addDevice(HANDLE h) {
    if (devices_.count(h)) return;
    RawDeviceInfo info;
    if (!queryRawDevice(h, info)) return;
    if (info.keyboard) {
        if (!keyboards_.count(h)) {
            addKeyboard(info);
            publishKeyboards();
        }
        return;
    }
    devices_[h] = makeDevice(std::move(info));
    // A vendor's virtual mouse that appeared before the vendor's mouse joins it now.
    const DeviceRuntime& added = *devices_[h];
    if (!added.info.software && added.info.kind == DeviceKind::Mouse) {
        for (auto& [oh, other] : devices_) {
            if (other->info.software && other->group == other->info.group) attachSoftwareDevice(*other);
        }
    }
}

// The macros of a gaming mouse often come from its vendor's virtual device (a
// software-enumerated mouse with the vendor's id): they belong to the vendor's physical
// mouse - the one used last when there are several - not to a pointer of their own.
void Engine::Impl::attachSoftwareDevice(DeviceRuntime& d) {
    if (!d.info.software || d.info.kind != DeviceKind::Mouse || d.info.identity.vid == 0) return;
    const DeviceRuntime* best = nullptr;
    uint64_t bestTick = 0;
    for (const auto& [h, other] : devices_) {
        if (other.get() == &d || other->info.software || other->info.kind != DeviceKind::Mouse ||
            other->info.identity.vid != d.info.identity.vid) {
            continue;
        }
        uint64_t tick = 0;
        for (const auto& [id, p] : pointers_) {
            if (p->group == other->group) tick = std::max(tick, p->lastActivityTick);
        }
        if (!best || tick > bestTick) {
            best = other.get();
            bestTick = tick;
        }
    }
    if (!best || best->group == d.group) return;
    logf("device: %s is software of %s - it acts for that mouse", d.info.product.c_str(), best->info.product.c_str());
    d.group = best->group;
}

void Engine::Impl::removeDevice(HANDLE h) {
    if (keyboards_.erase(h)) {
        publishKeyboards();
        return;
    }
    auto it = devices_.find(h);
    if (it == devices_.end()) return;
    logf("device removed: %s", it->second->info.product.c_str());
    std::string group = it->second->group;
    HANDLE successor = nullptr;  // another collection of the same physical device
    for (const auto& [other, d] : devices_) {
        if (other != h && d->group == group) successor = other;
    }
    for (auto& [id, p] : pointers_) {
        if (p->group != group || p->kind == DeviceKind::Synthetic) continue;
        if (successor) {
            if (p->device == h) p->device = successor;
        } else {
            // Kept (hidden) for when the device returns: a wireless mouse waking up
            // must carry on where it was, not start over as a new pointer at the cursor.
            detachPointer(*p);
        }
    }
    if (touchpad_ == h) touchpad_ = nullptr;
    devices_.erase(it);
    publishStatuses();
}

void Engine::Impl::onRawInput(HRAWINPUT h) {
    UINT size = 0;
    if (GetRawInputData(h, RID_INPUT, nullptr, &size, sizeof(RAWINPUTHEADER)) != 0 || size == 0) return;
    if (rawBuffer_.size() < size) rawBuffer_.resize(size);
    if (GetRawInputData(h, RID_INPUT, rawBuffer_.data(), &size, sizeof(RAWINPUTHEADER)) != size) return;
    const auto* ri = reinterpret_cast<const RAWINPUT*>(rawBuffer_.data());

    switch (ri->header.dwType) {
        case RIM_TYPEKEYBOARD: {
            const RAWKEYBOARD& k = ri->data.keyboard;
            onKeyboardDevice(ri->header.hDevice, k);
            // Keys we sent ourselves (gestures, button actions, keyboard pairing) are not typing.
            if (k.ExtraInformation != input_hook::kInjectedTag) onKeyboard(k);
            break;
        }
        case RIM_TYPEMOUSE: {
            RAWMOUSE m = ri->data.mouse;
            if (ri->header.hDevice != nullptr || m.ulExtraInformation != input_hook::kInjectedTag) ++rawMouseCount_;
            if (ri->header.hDevice != nullptr &&
                ((m.usFlags & MOUSE_MOVE_ABSOLUTE) || m.lLastX != 0 || m.lLastY != 0 || m.usButtonFlags != 0)) {
                ++rawPhysicalCount_;  // compared with what the hook sees (checkHookHealth)
                // Input the watchdog let through to the windows while the engine did not
                // respond: its buttons were delivered there already, at the real cursor.
                if (m.usButtonFlags && input_hook::passedByWatchdog(static_cast<uint32_t>(GetMessageTime()))) {
                    m.usButtonFlags = 0;
                }
            }
            if (deviceTestOn_.load(std::memory_order_relaxed) && m.ulExtraInformation != input_hook::kInjectedTag &&
                !input_hook::isPenOrTouchPromoted(m.ulExtraInformation)) {
                testMouse(ri->header.hDevice ? deviceFor(ri->header.hDevice) : nullptr, m);
            }
            if (!active_ || yielding_) break;  // yielding: the mouse moves the real cursor itself
            DeviceRuntime* d = nullptr;
            if (ri->header.hDevice == nullptr) {
                if (m.ulExtraInformation == input_hook::kInjectedTag) break;  // our own
                if (input_hook::isPenOrTouchPromoted(m.ulExtraInformation)) break;
                uint64_t now = nowMs();
                // A precision touch pad: Windows turns its contacts into this input. It
                // moves the pad's own pointer (the hook holds it back from the real
                // cursor while software input is a pointer of its own).
                if (config_.global.syntheticAsPointer) {
                    if (DeviceRuntime* pad = touchpadInput(m, now)) {
                        lastForeignTick_ = now;
                        onMouse(*pad, m);
                        break;
                    }
                }
                if (fromPenDriver(m, now)) {
                    // The pen's side buttons are the pen, not another pointer - unless a
                    // mouse was used after the pen (its software re-sending a button).
                    if (config_.global.syntheticAsPointer && !(m.usFlags & MOUSE_MOVE_ABSOLUTE) && m.lLastX == 0 &&
                        m.lLastY == 0 && m.usButtonFlags) {
                        m.usButtonFlags = routeForeignRaw(m, now);
                        if (!m.usButtonFlags) break;
                    }
                    onPenDriverMouse(m, config_.global.syntheticAsPointer);
                    break;
                }
                lastForeignTick_ = now;
                if (!config_.global.syntheticAsPointer) break;  // the hook hands over what needs it
                if ((m.usFlags & MOUSE_MOVE_ABSOLUTE) || m.lLastX != 0 || m.lLastY != 0) {
                    lastForeignMoveTick_ = now;
                } else if (m.usButtonFlags) {
                    // A press another program sends for a mouse goes to that mouse's pointer.
                    m.usButtonFlags = routeForeignRaw(m, now);
                    if (!m.usButtonFlags) break;
                }
                d = syntheticDevice();
            } else {
                d = deviceFor(ri->header.hDevice);
            }
            if (d) onMouse(*d, m);
            break;
        }
        case RIM_TYPEHID: {
            bool testing = deviceTestOn_.load(std::memory_order_relaxed);
            bool live = active_ && !yielding_;
            if (!live && !testing) break;
            DeviceRuntime* d = deviceFor(ri->header.hDevice);
            if (!d) break;
            const RAWHID& hid = ri->data.hid;
            std::vector<DigitizerContact> contacts;
            if (d->digitizer) {
                for (DWORD i = 0; i < hid.dwCount; ++i) {
                    d->digitizer->parse(hid.bRawData + static_cast<size_t>(i) * hid.dwSizeHid, hid.dwSizeHid,
                                        contacts);
                }
            }
            if (d->info.kind == DeviceKind::Touchpad) {
                if (live) onTouchpadReport(*d, contacts, nowMs());
                break;
            }
            if (!d->digitizer) break;
            if (testing) testDigitizer(*d, contacts);
            if (live) onDigitizer(*d, contacts);
            break;
        }
    }
}

void Engine::Impl::onConfigChanged() {
    AppConfig fresh = store_.snapshot();
    const GlobalSettings before = config_.global;
    if (fresh.global.enabled && !config_.global.enabled) {
        rawInputBroken_ = false;  // user retries
        hookBroken_ = false;
        hookTrouble_ = 0;
    }
    bool syntheticChanged = fresh.global.syntheticAsPointer != config_.global.syntheticAsPointer;
    config_ = std::move(fresh);
    CursorWindow::clearImageCache();
    input_hook::setBlockForeignInjected(config_.global.syntheticAsPointer);
    updateForeignRedirect();
    for (auto& [id, p] : pointers_) {
        auto it = config_.pointers.find(p->key);
        if (it != config_.pointers.end()) applySettings(*p, it->second);
    }
    if (syntheticChanged && !config_.global.syntheticAsPointer) {
        std::vector<uint32_t> doomed;
        for (const auto& [id, p] : pointers_) {
            if (p->kind == DeviceKind::Synthetic) doomed.push_back(id);
        }
        for (uint32_t id : doomed) removePointer(id);
    }
    updateActive();
    if (active_) {
        if (config_.global.hideSystemCursor) system_cursor::hide();
        else system_cursor::restore();
    }
    // Optional features turned off / changed.
    if (!on(Feature::Macros)) {
        stopAllRuns("feature off");
        finishRecording();
        for (auto& [id, p] : pointers_) {
            if (p->dragLocked && (p->logicalDown & buttonBit(MouseButton::Left))) releaseLogical(*p, MouseButton::Left);
            p->dragLocked = false;
            p->precisionHeld = 0;
        }
    }
    if (!on(Feature::Annotation) && (annotating_ || annotation_)) {
        setAnnotating(false);
        annotation_.reset();
    }
    if (!on(Feature::Spotlight)) {
        setSpotlight(false);
        setMagnifier(false);
    } else {
        if (spotlight_ && before.spotlightDim != config_.global.spotlightDim) {
            spotlight_.reset();
            setSpotlight(true);
        }
        if (magnifier_ && (before.magnifierSize != config_.global.magnifierSize ||
                           before.magnifierZoom != config_.global.magnifierZoom)) {
            magnifier_.reset();
            setMagnifier(true);
        }
    }
    if (!on(Feature::Priority)) othersLocked_ = false;
    if (!on(Feature::OwnerIndicator) || !config_.global.ownerIndicator) refreshOwnerBadge();
    updatePenState(nowMs());
    updateDwellTimer();
    updateGamepadTimer();
    updateKeyboardCapture();
    publishFeatureState();
}

void Engine::Impl::onDisplayChange() {
    monitors_ = enumerateMonitors();
    virtualScreen_ = virtualScreenRect();
    injector_.setVirtualScreen(virtualScreen_);
    injector_.invalidatePosition();
    for (auto& [h, d] : devices_) refreshDigitizerTarget(*d);
    for (auto& [id, p] : pointers_) {
        refreshAllowed(*p);
        p->visualDirty = true;
        p->moved = true;
    }
    // The screen tools cover the displays: lay them out again (drawings are lost).
    if (annotation_) {
        bool drawing = annotating_;
        setAnnotating(false);
        annotation_.reset();
        if (drawing) setAnnotating(true);
    }
    if (spotlight_) {
        spotlight_.reset();
        setSpotlight(true);
    }
    publishFeatureState();
    logf("display change: %zu monitors", monitors_.size());
}

void Engine::Impl::publishSystemValues() {
    std::lock_guard<std::mutex> lock(statusMutex_);
    systemValues_ = guard_.original();
}

void Engine::Impl::onSystemSettingsChanged() {
    guard_.refresh();
    publishSystemValues();
    curve_ = readSystemMouseCurve();
    systemDpi_ = GetDpiForSystem();
    for (auto& [id, p] : pointers_) applySettings(*p, p->settings);
}

void Engine::Impl::publishStatuses() {
    std::vector<DeviceStatus> list;
    auto add = [&](const DeviceRuntime& d) {
        DeviceStatus s;
        s.configKey = d.configKey;
        s.group = d.group;
        s.groupName = d.info.groupName.empty() ? d.info.product : d.info.groupName;
        s.pointerKey = groupConfigKey(d);
        // The mouse collection of a pen tablet acts as the pen: the pen's entry is its entry.
        if (const DeviceRuntime* pen = penSibling(d)) s.pointerKey = groupConfigKey(*pen);
        s.product = d.info.product;
        s.path = d.info.path;
        s.kind = d.absolute && d.info.kind == DeviceKind::Mouse ? DeviceKind::AbsoluteMouse : d.info.kind;
        s.connected = true;
        for (const auto& [id, p] : pointers_) {
            bool mine = d.info.kind == DeviceKind::Synthetic ? p->kind == DeviceKind::Synthetic
                                                             : p->group == d.group && p->kind != DeviceKind::Synthetic;
            if (mine && p->window && p->window->visible()) ++s.activePointers;
        }
        list.push_back(std::move(s));
    };
    for (const auto& [h, d] : devices_) add(*d);
    if (synthetic_) add(*synthetic_);
    if (nativePen_) add(*nativePen_);
    for (const auto& g : gamepads_) {
        if (g.connected && g.device) add(*g.device);
    }
    {
        std::lock_guard<std::mutex> lock(statusMutex_);
        statuses_ = std::move(list);
    }
    if (ui_) PostMessageW(ui_, WM_MM_DEVICES_CHANGED, 0, 0);
}

// ====================================================================== activation

void Engine::Impl::checkRawInputHealth() {
    uint64_t blocked = input_hook::blockedCount();
    uint64_t raw = rawMouseCount_;
    uint64_t dBlocked = blocked - lastBlockedSample_;
    uint64_t dRaw = raw - lastRawSample_;
    lastBlockedSample_ = blocked;
    lastRawSample_ = raw;
    if (!active_ || rawInputBroken_) return;
    // The hook swallowed plenty of input but Raw Input delivered none of it: the
    // design assumption does not hold on this system (or another program took raw
    // input away). Give the mouse back instead of leaving the user stuck.
    if (dBlocked >= 20 && dRaw == 0) {
        if (++starvedSamples_ >= 4) {
            rawInputBroken_ = true;
            logf("raw input starvation detected (%llu blocked, 0 raw) - disabling", static_cast<unsigned long long>(dBlocked));
            deactivate();
            if (ui_) PostMessageW(ui_, WM_MM_NOTIFY, static_cast<WPARAM>(NotifyCode::RawInputUnavailable), 0);
        }
    } else {
        starvedSamples_ = 0;
    }
}

namespace {
std::wstring desktopName(HDESK desk) {
    wchar_t name[128] = {};
    DWORD needed = 0;
    if (!desk || !GetUserObjectInformationW(desk, UOI_NAME, name, sizeof(name) - sizeof(wchar_t), &needed)) return {};
    return name;
}
}  // namespace

// True when the desktop receiving input is the one this engine lives on: "Default"
// for the user app, "Winlogon" for the secure desktop helper.
bool Engine::Impl::inputDesktopIsOwn() {
    HDESK input = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!input) return false;  // access denied => a desktop we may not use (secure desktop)
    std::wstring inputName = desktopName(input);
    CloseDesktop(input);
    std::wstring own = desktopName(GetThreadDesktop(GetCurrentThreadId()));
    return !inputName.empty() && _wcsicmp(inputName.c_str(), own.c_str()) == 0;
}

void Engine::Impl::updateActive() {
    bool own = inputDesktopIsOwn();
    uint64_t now = nowMs();
    if (!own) ownDesktopSince_ = 0;
    else if (ownDesktopSince_ == 0) ownDesktopSince_ = now;
    foreignDesktop_ = !own;
    // The secure desktop helper waits a moment after a desktop switch so the user
    // app has put the system cursor back before the helper hides it again.
    bool settled = own && (!opts_.secureDesktop || now - ownDesktopSince_ >= 300);
    // The Windows lock screen (LockApp) lives on our desktop in a z-band above
    // ordinary top-most windows. With UI Access our pointers are drawn above it, so
    // the user app keeps working there; otherwise it pauses (the secure desktop
    // helper takes over once the sign-in screen appears).
    bool lockOverlay = CursorWindow::inUiAccessBand() && !lockCovered_;
    bool locked = !opts_.secureDesktop && sessionLocked_ && !lockOverlay;
    // Every mouse switched off would leave no mouse at all - not even one to switch a
    // pointer on again in MultiMouse: the normal mouse works until one is on.
    bool miceOff = allMiceDisabled();
    if (miceOff != allMiceOff_) {
        allMiceOff_ = miceOff;
        logf("%s", miceOff ? "every mouse is switched off - the normal mouse works meanwhile" : "a mouse is switched on again");
        if (miceOff && ui_ && !opts_.secureDesktop) PostMessageW(ui_, WM_MM_NOTIFY, static_cast<WPARAM>(NotifyCode::AllMiceOff), 0);
    }
    bool want = config_.global.enabled && settled && !locked && !rawInputBroken_ && !hookBroken_ && !miceOff;
    if (want && !active_) activate();
    else if (!want && active_) deactivate();
}

bool Engine::Impl::allMiceDisabled() const {
    bool anyMouse = false;
    for (const auto& [h, d] : devices_) {
        const bool pad = d->info.kind == DeviceKind::Touchpad;
        if ((!pad && (d->info.kind != DeviceKind::Mouse || d->info.motion == 0)) || d->info.software ||
            isPenMouseCollection(*d)) {
            continue;
        }
        anyMouse = true;
        auto it = config_.pointers.find(groupConfigKey(*d));
        if (it == config_.pointers.end() || it->second.enabled) return false;
    }
    return anyMouse;
}

bool Engine::Impl::imageAllowed(const std::string& path) const {
    if (opts_.trustedImageDir.empty() || path.empty()) return true;
    wchar_t full[MAX_PATH * 2] = {};
    DWORD n = GetFullPathNameW(widen(path).c_str(), MAX_PATH * 2, full, nullptr);
    if (n == 0 || n >= MAX_PATH * 2) return false;
    std::wstring dir = opts_.trustedImageDir;
    if (!dir.empty() && dir.back() != L'\\') dir += L'\\';
    return _wcsnicmp(full, dir.c_str(), dir.size()) == 0;
}

void Engine::Impl::activate() {
    active_ = true;
    activeFlag_ = true;
    yielding_ = false;
    if (useGuard()) guard_.begin();
    publishSystemValues();
    input_hook::setBlockForeignInjected(config_.global.syntheticAsPointer);
    if (config_.global.hideSystemCursor) system_cursor::hide();
    input_hook::setBlocking(true);
    input_hook::reinstall();  // on top of other programs' hooks, fresh after a pause
    hookHealth_ = {};
    injector_.invalidatePosition();
    for (auto& [id, p] : pointers_) {
        p->visualDirty = true;
        updateVisibility(*p);
    }
    SetTimer(hwnd_, kTimerShape, 50, nullptr);
    updateDwellTimer();
    updateGamepadTimer();
    updateKeyboardCapture();
    logf("engine active");
    updateForeignRedirect();
    if (ui_) PostMessageW(ui_, WM_MM_ENGINE_STATE, 1, 0);
}

void Engine::Impl::deactivate() {
    if (!active_) return;
    KillTimer(hwnd_, kTimerShape);
    KillTimer(hwnd_, kTimerYield);
    dropOverlays();
    bool wasYielding = yielding_;
    yielding_ = false;
    stopAllRuns("paused");
    finishRecording();
    releaseAll();
    // Leave the real cursor where the user was working.
    if (Pointer* p = findPointer(hoverOwner_); p && !wasYielding) {
        SetCursorPos(static_cast<int>(p->pos.x), static_cast<int>(p->pos.y));
    }
    input_hook::setBlocking(false);
    system_cursor::restore();
    if (useGuard()) guard_.end();
    active_ = false;
    activeFlag_ = false;
    updateForeignRedirect();
    updateDwellTimer();
    updateGamepadTimer();
    updateKeyboardCapture();
    hidingWindows_.clear();
    for (auto& [id, p] : pointers_) {
        p->hiddenByApp = false;
        updateVisibility(*p);
    }
    logf("engine paused (enabled=%d locked=%d foreignDesktop=%d)", config_.global.enabled, sessionLocked_,
         foreignDesktop_);
    if (ui_) PostMessageW(ui_, WM_MM_ENGINE_STATE, 0, 0);
}

void Engine::Impl::processCommands() {
    std::vector<std::function<void()>> commands;
    {
        std::lock_guard<std::mutex> lock(commandMutex_);
        commands.swap(commands_);
    }
    for (auto& c : commands) c();
}

void Engine::Impl::raiseAll(bool force) {
    uint64_t now = nowMs();
    if (!force && now - lastRaise_ < 100) return;
    lastRaise_ = now;
    // pointers_ is ordered by id: raising in that order always leaves the same
    // pointer on top where pointers overlap.
    bool need = force;
    for (auto& [id, p] : pointers_) {
        if (!need && p->window && p->window->visible() && p->window->coveredByOther()) need = true;
    }
    if (!need) return;
    raiseOverlays();  // the screen tools first: the pointers stay above them
    for (auto& [id, p] : pointers_) {
        if (p->window && p->window->visible()) p->window->bringToTop();
    }
}

// ====================================================================== lock screen

// True when a window of the Windows lock screen (LockApp.exe) is above one of our
// visible pointers in the z-order, i.e. the pointers cannot be seen.
bool Engine::Impl::lockScreenCovers() {
    std::vector<HWND> ours;
    for (auto& [id, p] : pointers_) {
        if (p->window && p->window->visible()) ours.push_back(p->window->hwnd());
    }
    if (ours.empty()) return false;
    struct Ctx {
        const std::vector<HWND>* ours;
        std::map<DWORD, bool> lockApp;
        int result = -1;  // 1 = lock screen first, 0 = ours first
    } ctx{&ours, {}, -1};
    EnumWindows(
        [](HWND w, LPARAM lp) -> BOOL {
            auto* c = reinterpret_cast<Ctx*>(lp);
            if (std::find(c->ours->begin(), c->ours->end(), w) != c->ours->end()) {
                c->result = 0;
                return FALSE;
            }
            if (!IsWindowVisible(w) || isOverlayWindow(w)) return TRUE;
            DWORD pid = 0;
            GetWindowThreadProcessId(w, &pid);
            auto it = c->lockApp.find(pid);
            if (it == c->lockApp.end()) {
                it = c->lockApp.emplace(pid, _wcsicmp(processImageName(pid).c_str(), L"LockApp.exe") == 0).first;
            }
            if (!it->second) return TRUE;
            RECT r{};
            GetWindowRect(w, &r);
            if (r.right - r.left < 200 || r.bottom - r.top < 200) return TRUE;
            c->result = 1;
            return FALSE;
        },
        reinterpret_cast<LPARAM>(&ctx));
    if (ctx.result == 1) return true;
    // The lock screen is not always a window of LockApp.exe (it can be hosted by
    // another process): while locked, any large window above a pointer means the
    // pointers cannot be seen.
    for (HWND own : ours) {
        HMONITOR mon = MonitorFromWindow(own, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (!GetMonitorInfoW(mon, &mi)) continue;
        LONG mw = mi.rcMonitor.right - mi.rcMonitor.left;
        LONG mh = mi.rcMonitor.bottom - mi.rcMonitor.top;
        HWND above = GetWindow(own, GW_HWNDPREV);
        for (int i = 0; above && i < 256; ++i) {
            if (IsWindowVisible(above) && !CursorWindow::isPointer(above) && !isOverlayWindow(above)) {
                RECT r{};
                GetWindowRect(above, &r);
                if ((r.right - r.left) * 10 >= mw * 9 && (r.bottom - r.top) * 10 >= mh * 9) return true;
            }
            above = GetWindow(above, GW_HWNDPREV);
        }
    }
    return false;
}

// Diagnostics for the lock screen: the top of the z-order right after locking.
void Engine::Impl::logTopWindows(const char* why) {
    struct Ctx {
        int n = 0;
    } ctx;
    logf("top windows (%s):", why);
    EnumWindows(
        [](HWND w, LPARAM lp) -> BOOL {
            auto* c = reinterpret_cast<Ctx*>(lp);
            if (!IsWindowVisible(w)) return TRUE;
            wchar_t cls[96] = {};
            GetClassNameW(w, cls, 96);
            DWORD pid = 0;
            GetWindowThreadProcessId(w, &pid);
            RECT r{};
            GetWindowRect(w, &r);
            logf("  %p %s [%s] %ld,%ld %ldx%ld", static_cast<void*>(w), narrow(cls).c_str(),
                 narrow(processImageName(pid)).c_str(), r.left, r.top, r.right - r.left, r.bottom - r.top);
            return ++c->n < 15;
        },
        reinterpret_cast<LPARAM>(&ctx));
}

// ====================================================================== administrator windows

// Without UI Access or elevation Windows (UIPI) keeps our injected input away from
// windows of elevated programs (Task Manager, installers, ...), and the hook / Raw
// Input see nothing while such a window is in front. Instead of leaving the user with
// a frozen, invisible cursor, MultiMouse then hands the mouse back to Windows (normal
// single cursor) until the administrator window is left.

bool Engine::Impl::higherIntegrity(HWND w) {
    if (!w) return false;
    HWND root = GetAncestor(w, GA_ROOT);
    if (!root) root = w;
    uint64_t now = nowMs();
    auto it = integrityCache_.find(root);
    if (it != integrityCache_.end() && now - it->second.second < 3000) return it->second.first;
    if (integrityCache_.size() > 256) integrityCache_.clear();
    bool higher = isWindowHigherIntegrity(root);
    integrityCache_[root] = {higher, now};
    return higher;
}

void Engine::Impl::checkElevated() {
    if (!active_ || canDriveElevated_) return;
    lastElevatedCheck_ = nowMs();
    HWND fg = GetForegroundWindow();
    bool fgHigh = fg && higherIntegrity(fg);
    bool underHigh = false;
    POINT cp{};
    if (yielding_ && GetCursorPos(&cp)) {
        underHigh = higherIntegrity(WindowFromPoint(cp));
    } else if (Pointer* p = findPointer(hoverOwner_)) {
        underHigh = higherIntegrity(WindowFromPoint(POINT{static_cast<LONG>(p->pos.x), static_cast<LONG>(p->pos.y)}));
    }
    if (!yielding_ && (fgHigh || underHigh)) startYield(fgHigh ? "foreground" : "under pointer");
    else if (yielding_ && !fgHigh && !underHigh) endYield();
}

void Engine::Impl::startYield(const char* why) {
    if (yielding_) return;
    logf("administrator window (%s): normal mouse until it is left", why);
    releaseAll();
    yielding_ = true;
    updateForeignRedirect();
    updateKeyboardCapture();
    updateGamepadTimer();
    if (Pointer* p = findPointer(hoverOwner_)) {
        SetCursorPos(static_cast<int>(std::lround(p->pos.x)), static_cast<int>(std::lround(p->pos.y)));
    }
    input_hook::setBlocking(false);
    system_cursor::restore();
    for (auto& [id, p] : pointers_) updateVisibility(*p);
    SetTimer(hwnd_, kTimerYield, 100, nullptr);
    if (ui_ && lastElevatedNotify_ == 0) {  // once per run
        lastElevatedNotify_ = nowMs();
        PostMessageW(ui_, WM_MM_NOTIFY, static_cast<WPARAM>(NotifyCode::ElevatedYield), 0);
    }
}

void Engine::Impl::endYield() {
    if (!yielding_) return;
    KillTimer(hwnd_, kTimerYield);
    yielding_ = false;
    // Continue from where the normal cursor was left.
    POINT cp{};
    if (GetCursorPos(&cp)) {
        if (Pointer* p = findPointer(hoverOwner_)) {
            p->pos = confinePoint(PointD{static_cast<double>(cp.x), static_cast<double>(cp.y)},
                                  PointD{static_cast<double>(cp.x), static_cast<double>(cp.y)}, p->allowed);
            p->moved = true;
        }
    }
    injector_.invalidatePosition();
    if (config_.global.hideSystemCursor) system_cursor::hide();
    input_hook::setBlocking(true);
    input_hook::reinstall();
    hookHealth_ = {};
    updateForeignRedirect();
    updateKeyboardCapture();
    updateGamepadTimer();
    for (auto& [id, p] : pointers_) {
        p->visualDirty = true;
        updateVisibility(*p);
    }
    logf("administrator window left: multi pointer again");
}

}  // namespace mm
