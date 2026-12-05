#include "engine/Engine.h"

#include <wtsapi32.h>

#include <algorithm>
#include <set>

#include "engine/EngineImpl.h"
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
    {
        std::lock_guard<std::mutex> lock(impl_->commandMutex_);
        impl_->highlightRequests_.push_back(keys);
    }
    if (impl_->hwnd_) PostMessageW(impl_->hwnd_, WM_MM_ENGINE_COMMAND, 0, 0);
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
    guard_.refresh();
    publishSystemValues();
    injector_.init();
    injector_.setVirtualScreen(virtualScreen_);
    CursorWindow::registerClass();

    if (!registerRawInput(hwnd_)) logf("raw input registration failed: %lu", GetLastError());
    WTSRegisterSessionNotification(hwnd_, NOTIFY_FOR_THIS_SESSION);
    desktopHook_ = SetWinEventHook(EVENT_SYSTEM_DESKTOPSWITCH, EVENT_SYSTEM_DESKTOPSWITCH, nullptr,
                                   desktopSwitchProc, 0, 0, WINEVENT_OUTOFCONTEXT);
    if (!input_hook::start()) {
        if (ui_) PostMessageW(ui_, WM_MM_NOTIFY, static_cast<WPARAM>(NotifyCode::HookFailed), 0);
    }
    tabWorker_.start();
    enumerateDevices();
    SetTimer(hwnd_, kTimerSlow, 250, nullptr);
    SetTimer(hwnd_, kTimerTopmost, 1000, nullptr);
    updateActive();
    publishStatuses();
    SetEvent(ready);

    logf("engine started: %zu monitors, %zu devices, touch injection %s%s", monitors_.size(), devices_.size(),
         injector_.touchAvailable() ? "available" : "unavailable", opts_.secureDesktop ? " (secure desktop)" : "");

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
    tabWorker_.stop();
    input_hook::stop();
    if (desktopHook_) UnhookWinEvent(desktopHook_);
    WTSUnRegisterSessionNotification(hwnd_);
    unregisterRawInput();
    store_.removeListener(hwnd_);
    pointers_.clear();
    devices_.clear();
    synthetic_.reset();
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
            publishStatuses();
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
        case WM_DISPLAYCHANGE:
        case WM_DPICHANGED:
            onDisplayChange();
            return 0;
        case WM_SETTINGCHANGE:
            onSystemSettingsChanged();
            return 0;
        case WM_WTSSESSION_CHANGE:
            if (wp == WTS_SESSION_LOCK) sessionLocked_ = true;
            else if (wp == WTS_SESSION_UNLOCK) sessionLocked_ = false;
            updateActive();
            return 0;
        case WM_POWERBROADCAST:
            if (wp == PBT_APMRESUMEAUTOMATIC) {
                onDisplayChange();
                updateActive();
            }
            return TRUE;
        case WM_TIMER:
            switch (wp) {
                case kTimerSlow: {
                    input_hook::heartbeat();
                    if (input_hook::watchdogTripped() && active_ && config_.global.hideSystemCursor) {
                        system_cursor::hide();
                    }
                    // The process on the other desktop (user app / secure desktop helper)
                    // may have restored the cursors right after we hid them.
                    if (active_ && config_.global.hideSystemCursor) system_cursor::ensureHidden();
                    expireContacts();
                    updateActive();
                    checkRawInputHealth();
                    if (active_) {
                        updateWindowTargets();
                        sampleHiddenCursor();
                        refreshHiddenByApp();
                    }
                    break;
                }
                case kTimerTopmost:
                    if (active_) {
                        for (auto& [id, p] : pointers_) {
                            if (p->window) p->window->bringToTop();
                        }
                    }
                    break;
                case kTimerAnim:
                    animationTick();
                    break;
            }
            return 0;
        case WM_CLOSE:
            DestroyWindow(hwnd_);
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd_, kTimerSlow);
            KillTimer(hwnd_, kTimerTopmost);
            KillTimer(hwnd_, kTimerAnim);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

// ====================================================================== devices

void Engine::Impl::enumerateDevices() {
    for (auto& info : enumerateRawDevices()) {
        if (info.keyboard) continue;
        HANDLE h = info.handle;
        if (devices_.count(h)) continue;
        auto d = std::make_unique<DeviceRuntime>();
        d->info = std::move(info);
        if (isDigitizer(d->info.kind)) {
            d->digitizer = std::make_unique<HidDigitizerParser>();
            if (!d->digitizer->init(h)) d->digitizer.reset();
        }
        resolveConfigKey(*d);
        refreshDigitizerTarget(*d);
        logf("device: %s kind=%s key=%s", d->info.product.c_str(), toString(d->info.kind), d->configKey.c_str());
        devices_[h] = std::move(d);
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
        synthetic_->info.product = "合成入力 (タッチパッド・リモート操作・他ソフトの入力)";
        synthetic_->info.identity.key = kSyntheticDeviceKey;
        synthetic_->configKey = kSyntheticDeviceKey;
        publishStatuses();
    }
    return synthetic_.get();
}

void Engine::Impl::addDevice(HANDLE h) {
    if (devices_.count(h)) return;
    RawDeviceInfo info;
    if (!queryRawDevice(h, info) || info.keyboard) return;
    auto d = std::make_unique<DeviceRuntime>();
    d->info = std::move(info);
    if (isDigitizer(d->info.kind)) {
        d->digitizer = std::make_unique<HidDigitizerParser>();
        if (!d->digitizer->init(h)) d->digitizer.reset();
    }
    resolveConfigKey(*d);
    refreshDigitizerTarget(*d);
    logf("device arrived: %s key=%s", d->info.product.c_str(), d->configKey.c_str());
    devices_[h] = std::move(d);
}

void Engine::Impl::removeDevice(HANDLE h) {
    auto it = devices_.find(h);
    if (it == devices_.end()) return;
    logf("device removed: %s", it->second->info.product.c_str());
    std::vector<uint32_t> doomed;
    for (const auto& [id, p] : pointers_) {
        if (p->device == h) doomed.push_back(id);
    }
    for (uint32_t id : doomed) removePointer(id);
    devices_.erase(it);
}

void Engine::Impl::onRawInput(HRAWINPUT h) {
    UINT size = 0;
    if (GetRawInputData(h, RID_INPUT, nullptr, &size, sizeof(RAWINPUTHEADER)) != 0 || size == 0) return;
    if (rawBuffer_.size() < size) rawBuffer_.resize(size);
    if (GetRawInputData(h, RID_INPUT, rawBuffer_.data(), &size, sizeof(RAWINPUTHEADER)) != size) return;
    const auto* ri = reinterpret_cast<const RAWINPUT*>(rawBuffer_.data());

    switch (ri->header.dwType) {
        case RIM_TYPEKEYBOARD:
            onKeyboard(ri->data.keyboard);
            break;
        case RIM_TYPEMOUSE: {
            const RAWMOUSE& m = ri->data.mouse;
            if (ri->header.hDevice != nullptr || m.ulExtraInformation != input_hook::kInjectedTag) ++rawMouseCount_;
            if (!active_) break;
            DeviceRuntime* d = nullptr;
            if (ri->header.hDevice == nullptr) {
                if (m.ulExtraInformation == input_hook::kInjectedTag) break;  // our own
                if (input_hook::isPenOrTouchPromoted(m.ulExtraInformation)) break;
                if (!config_.global.syntheticAsPointer) break;
                d = syntheticDevice();
            } else {
                d = deviceFor(ri->header.hDevice);
            }
            if (d) onMouse(*d, m);
            break;
        }
        case RIM_TYPEHID: {
            if (!active_) break;
            DeviceRuntime* d = deviceFor(ri->header.hDevice);
            if (d && d->digitizer) onDigitizer(*d, ri->data.hid);
            break;
        }
    }
}

void Engine::Impl::onConfigChanged() {
    AppConfig fresh = store_.snapshot();
    if (fresh.global.enabled && !config_.global.enabled) rawInputBroken_ = false;  // user retries
    bool syntheticChanged = fresh.global.syntheticAsPointer != config_.global.syntheticAsPointer;
    config_ = std::move(fresh);
    CursorWindow::clearImageCache();
    input_hook::setBlockForeignInjected(config_.global.syntheticAsPointer);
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
    for (auto& [id, p] : pointers_) applySettings(*p, p->settings);
}

void Engine::Impl::publishStatuses() {
    std::vector<DeviceStatus> list;
    auto add = [&](const DeviceRuntime& d) {
        DeviceStatus s;
        s.configKey = d.configKey;
        s.product = d.info.product;
        s.path = d.info.path;
        s.kind = d.absolute && d.info.kind == DeviceKind::Mouse ? DeviceKind::AbsoluteMouse : d.info.kind;
        s.connected = true;
        for (const auto& [id, p] : pointers_) {
            if (p->device == d.info.handle && p->window && p->window->visible()) ++s.activePointers;
        }
        list.push_back(std::move(s));
    };
    for (const auto& [h, d] : devices_) add(*d);
    if (synthetic_) add(*synthetic_);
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
    bool locked = !opts_.secureDesktop && sessionLocked_;
    bool want = config_.global.enabled && settled && !locked && !rawInputBroken_;
    if (want && !active_) activate();
    else if (!want && active_) deactivate();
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
    if (useGuard()) guard_.begin();
    publishSystemValues();
    input_hook::setBlockForeignInjected(config_.global.syntheticAsPointer);
    if (config_.global.hideSystemCursor) system_cursor::hide();
    input_hook::setBlocking(true);
    injector_.invalidatePosition();
    for (auto& [id, p] : pointers_) {
        p->visualDirty = true;
        updateVisibility(*p);
    }
    logf("engine active");
    if (ui_) PostMessageW(ui_, WM_MM_ENGINE_STATE, 1, 0);
}

void Engine::Impl::deactivate() {
    if (!active_) return;
    releaseAll();
    // Leave the real cursor where the user was working.
    if (Pointer* p = findPointer(hoverOwner_)) {
        SetCursorPos(static_cast<int>(p->pos.x), static_cast<int>(p->pos.y));
    }
    input_hook::setBlocking(false);
    system_cursor::restore();
    if (useGuard()) guard_.end();
    active_ = false;
    activeFlag_ = false;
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
    std::vector<std::vector<std::string>> requests;
    {
        std::lock_guard<std::mutex> lock(commandMutex_);
        requests.swap(highlightRequests_);
    }
    for (const auto& keys : requests) {
        for (auto& [id, p] : pointers_) {
            bool match = keys.empty();
            for (const auto& k : keys) {
                std::string base;
                int slot = 0;
                if (p->key == k || (splitSlotKey(p->key, base, slot) && base == k)) match = true;
            }
            if (match) startAnim(*p, HighlightAnim::Flash, static_cast<uint64_t>(p->settings.highlight.durationMs) * 2);
        }
    }
}

}  // namespace mm
