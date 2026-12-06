// Optional features of the engine: button mapping, gestures, autoscroll, dwell
// clicking, click sounds, the priority pointer, auto-hide, gathering pointers, the
// screen tools (drawing, spotlight, magnifier), gamepads, keyboard pairing and the
// device test. Every feature checks Engine::Impl::on(Feature) so that features
// the user did not install (or turned off) cost nothing.
#include "engine/EngineImpl.h"  // windows.h first

#include <mmsystem.h>
#include <xinput.h>

#include <algorithm>
#include <cmath>
#include <functional>

#include "core/Lang.h"
#include "core/Wav.h"
#include "platform/AppWindows.h"
#include "platform/InputHook.h"
#include "platform/Log.h"

namespace mm {

namespace {
int roundi(double v) { return static_cast<int>(std::lround(v)); }

void post(Engine::Impl* d, std::function<void()> f) {
    {
        std::lock_guard<std::mutex> lock(d->commandMutex_);
        d->commands_.push_back(std::move(f));
    }
    if (d->hwnd_) PostMessageW(d->hwnd_, WM_MM_ENGINE_COMMAND, 0, 0);
}

Color strokeColor(const Pointer& p) {
    Color c = p.settings.appearance.fill;
    c.a = 255;
    return c;
}

constexpr unsigned kStateAnnotating = 1;
constexpr unsigned kStateAnnotationShown = 2;
constexpr unsigned kStateSpotlight = 4;
constexpr unsigned kStateMagnifier = 8;
constexpr unsigned kStateLocked = 16;
}  // namespace

// ====================================================================== public API

void Engine::gather(const std::string& key) {
    Impl* d = impl_.get();
    post(d, [d, key] { d->gatherPointers(key); });
}

void Engine::toggleAnnotation() {
    Impl* d = impl_.get();
    post(d, [d] { d->setAnnotating(!d->annotating_); });
}

void Engine::clearAnnotation() {
    Impl* d = impl_.get();
    post(d, [d] { d->clearAnnotation(); });
}

void Engine::toggleSpotlight() {
    Impl* d = impl_.get();
    post(d, [d] { d->setSpotlight(d->spotlight_ == nullptr); });
}

void Engine::toggleMagnifier() {
    Impl* d = impl_.get();
    post(d, [d] { d->setMagnifier(d->magnifier_ == nullptr); });
}

void Engine::toggleLockOthers() {
    Impl* d = impl_.get();
    post(d, [d] { d->toggleLockOthers(); });
}

FeatureState Engine::featureState() const {
    unsigned f = impl_->featureFlags_.load();
    FeatureState s;
    s.annotating = (f & kStateAnnotating) != 0;
    s.annotationShown = (f & kStateAnnotationShown) != 0;
    s.spotlight = (f & kStateSpotlight) != 0;
    s.magnifier = (f & kStateMagnifier) != 0;
    s.othersLocked = (f & kStateLocked) != 0;
    return s;
}

std::vector<KeyboardInfo> Engine::keyboards() const {
    std::lock_guard<std::mutex> lock(impl_->statusMutex_);
    return impl_->keyboardInfos_;
}

void Engine::setDeviceTest(bool on) {
    impl_->deviceTestOn_ = on;
    if (!on) {
        std::lock_guard<std::mutex> lock(impl_->statusMutex_);
        impl_->testInfo_.clear();
    }
}

std::vector<DeviceTestInfo> Engine::deviceTest() const {
    std::lock_guard<std::mutex> lock(impl_->statusMutex_);
    std::vector<DeviceTestInfo> list;
    list.reserve(impl_->testInfo_.size());
    for (const auto& [key, info] : impl_->testInfo_) list.push_back(info);
    return list;
}

// ====================================================================== clicks

ButtonBinding Engine::Impl::bindingFor(const Pointer& p, int physical) const {
    if (physical < 0 || physical >= kMouseButtonCount) return {};
    ButtonBinding b = p.settings.buttons.map[physical];
    bool allowed = false;
    switch (b.action) {
        case ButtonAction::Default: return b;
        case ButtonAction::Autoscroll: allowed = on(Feature::Autoscroll); break;
        case ButtonAction::Gesture: allowed = on(Feature::Gestures); break;
        case ButtonAction::AutoClickHold:
        case ButtonAction::AutoClickToggle:
        case ButtonAction::Macro:
        case ButtonAction::DragLock:
        case ButtonAction::Precision: allowed = on(Feature::Macros); break;
        default: allowed = on(Feature::ButtonMapping); break;
    }
    return allowed ? b : ButtonBinding{};
}

// A window of MultiMouse itself (the settings window, its dialogs, the tray menu) under
// the pointer. Every pointer may always use those: no setting (view only, priority,
// the pen first, limits) can leave the user without a mouse for MultiMouse.
bool Engine::Impl::ownWindowAt(PointD pos) const {
    HWND w = WindowFromPoint(POINT{static_cast<LONG>(std::lround(pos.x)), static_cast<LONG>(std::lround(pos.y))});
    if (!w) return false;
    HWND root = GetAncestor(w, GA_ROOT);
    if (!root) root = w;
    DWORD pid = 0;
    GetWindowThreadProcessId(root, &pid);
    if (pid != GetCurrentProcessId()) return false;
    // Pointer and overlay windows let clicks through; they are not "using" MultiMouse.
    return (GetWindowLongPtrW(root, GWL_EXSTYLE) & WS_EX_TRANSPARENT) == 0;
}

bool Engine::Impl::viewOnlyHere(const Pointer& p) const {
    return on(Feature::ViewOnly) && p.settings.assist.viewOnly && !ownWindowAt(p.pos);
}

bool Engine::Impl::clickAllowed(Pointer& p) {
    if (ownWindowAt(p.pos)) return true;
    if (on(Feature::ViewOnly) && p.settings.assist.viewOnly) return false;
    uint64_t now = nowMs();
    if (on(Feature::Priority) && !p.settings.assist.priority) {
        if ((othersLocked_ && p.id != lockOwner_) || priorityHolds(p, now)) {
            markPointer(p, 2);
            return false;
        }
    }
    if (on(Feature::PenPriority) && config_.global.penBlocksMouseClicks && !p.digitizer && penActive(now)) {
        markPointer(p, 2);
        return false;
    }
    return true;
}

bool Engine::Impl::ownerIndicatorOn() const {
    return on(Feature::OwnerIndicator) && config_.global.ownerIndicator;
}

void Engine::Impl::markPointer(Pointer& p, int mark) {
    if (!ownerIndicatorOn()) return;
    p.mark = mark;
    p.markUntil = nowMs() + 1200;
    p.visualDirty = true;
    if (p.window && p.window->visible()) renderPointer(p);
}

void Engine::Impl::expireMarks(uint64_t now) {
    for (auto& [id, p] : pointers_) {
        if (p->mark == 0 || now < p->markUntil) continue;
        p->mark = 0;
        p->visualDirty = true;
        if (p->window && p->window->visible()) renderPointer(*p);
    }
}

// The pointer the real cursor (keyboard focus, hover effects) currently belongs to.
uint32_t Engine::Impl::realCursorOwner() const {
    if (buttonOwner_ != 0) return buttonOwner_;
    uint32_t pen = 0;
    uint64_t newest = hoverOwnerTick_;
    for (const auto& [id, p] : pointers_) {
        if (p->kind != DeviceKind::Pen || !p->present) continue;
        uint64_t t = std::max(p->nativeTick, p->lastHidTick);
        if (t > newest) {
            newest = t;
            pen = id;
        }
    }
    return pen != 0 ? pen : hoverOwner_;
}

void Engine::Impl::refreshOwnerBadge() {
    uint32_t owner = 0;
    if (ownerIndicatorOn() && active_) {
        int shown = 0;
        for (const auto& [id, p] : pointers_) {
            if (p->window && p->window->visible()) ++shown;
        }
        if (shown > 1) owner = realCursorOwner();
    }
    if (owner == drawnOwner_) return;
    uint32_t old = drawnOwner_;
    drawnOwner_ = owner;
    for (uint32_t id : {old, owner}) {
        if (Pointer* p = findPointer(id)) {
            p->visualDirty = true;
            if (p->window && p->window->visible()) renderPointer(*p);
        }
    }
}

void Engine::Impl::playClick(const Pointer& p) {
    if (!on(Feature::ClickSounds)) return;
    const AssistSettings& a = p.settings.assist;
    if (a.sound == ClickSound::Off) return;
    if (a.sound == ClickSound::File) {
        // The secure desktop helper runs as SYSTEM: it never opens the user's files.
        if (opts_.secureDesktop || a.soundFile.empty()) return;
        PlaySoundW(widen(a.soundFile).c_str(), nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT);
        return;
    }
    int variant = static_cast<int>(std::hash<std::string>{}(p.key) % 6);
    int volume = std::clamp(a.soundVolume, 0, 100);
    int key = (static_cast<int>(a.sound) * 1000 + volume) * 10 + variant;
    // PlaySound(SND_MEMORY | SND_ASYNC) reads the buffer while playing: keep them.
    static std::map<int, std::string> cache;
    auto it = cache.find(key);
    if (it == cache.end()) {
        if (cache.size() >= 64) {
            PlaySoundW(nullptr, nullptr, 0);  // stop before the buffers go away
            cache.clear();
        }
        it = cache.emplace(key, makeClickWav(a.sound, volume, variant)).first;
    }
    if (it->second.empty()) return;
    PlaySoundW(reinterpret_cast<LPCWSTR>(it->second.data()), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
}

// ====================================================================== key actions

void Engine::Impl::runKeys(Pointer& p, const std::string& keys, HWND target) {
    Hotkey h = parseHotkey(keys);
    if (!h.valid()) return;
    if (target && IsWindow(target) && !app_windows::isOwnWindow(target)) {
        // Software input (the synthetic pointer) must not reach administrator windows.
        if (relayBlocked(p, target)) return;
        bringToFront(target);
    }
    if (relayBlocked(p, GetForegroundWindow())) return;
    Injector::keys(h);
}

void Engine::Impl::runButtonAction(Pointer& p, ButtonAction a, const std::string& keys) {
    std::string combo;
    switch (a) {
        case ButtonAction::Copy: combo = "Ctrl+C"; break;
        case ButtonAction::Paste: combo = "Ctrl+V"; break;
        case ButtonAction::Cut: combo = "Ctrl+X"; break;
        case ButtonAction::Undo: combo = "Ctrl+Z"; break;
        case ButtonAction::Redo: combo = "Ctrl+Y"; break;
        case ButtonAction::Keys: combo = keys; break;
        default: return;
    }
    // The keys go to the window this pointer works in (clicked last), else the one under it.
    HWND target = p.usingWnd;
    if (!target || !IsWindow(target)) target = app_windows::appWindowAt(roundi(p.pos.x), roundi(p.pos.y));
    playClick(p);
    runKeys(p, combo, target);
}

// ====================================================================== gestures

void Engine::Impl::beginGesture(Pointer& p, int physical) {
    p.gestureButton = physical;
    p.gestureStart = p.pos;
    p.gesture.begin(p.pos);
    p.gestureShown.clear();
}

void Engine::Impl::gestureMove(Pointer& p) {
    double scale = p.dpi / 96.0;
    if (!p.gesture.add(p.pos, std::max(8, p.settings.gestures.minStroke) * scale)) return;
    if (!p.settings.gestures.showTrail) return;
    p.gestureShown = p.gesture.strokes();
    p.visualDirty = true;
    if (p.window && p.window->visible()) renderPointer(p);
}

void Engine::Impl::endGesture(Pointer& p, MouseButton fallback) {
    std::string pattern = p.gesture.strokes();
    p.gesture.end();
    p.gestureButton = -1;
    if (!p.gestureShown.empty()) {
        p.gestureShown.clear();
        p.visualDirty = true;
        if (p.window && p.window->visible()) renderPointer(p);
    }
    if (!clickAllowed(p)) return;
    if (pattern.empty()) {
        // Nothing drawn: an ordinary click of the button.
        playClick(p);
        pressLogical(p, fallback);
        releaseLogical(p, fallback);
        return;
    }
    std::string action = p.settings.gestures.actionFor(pattern);
    if (action.empty()) return;
    logf("gesture %s -> %s", pattern.c_str(), action.c_str());
    HWND target = app_windows::appWindowAt(roundi(p.gestureStart.x), roundi(p.gestureStart.y));
    if (target && relayBlocked(p, target)) return;
    runGestureAction(action, p.gestureStart);
}

void Engine::Impl::runGestureAction(const std::string& action, PointD at) {
    HWND target = app_windows::appWindowAt(roundi(at.x), roundi(at.y));
    if (action == "!minimize") {
        if (target) ShowWindowAsync(target, SW_MINIMIZE);
        return;
    }
    if (action == "!maximize") {
        if (target) ShowWindowAsync(target, IsZoomed(target) ? SW_RESTORE : SW_MAXIMIZE);
        return;
    }
    if (action == "!close") {
        if (target) PostMessageW(target, WM_SYSCOMMAND, SC_CLOSE, 0);
        return;
    }
    if (action == "!desktop") {
        Hotkey h;
        h.win = true;
        h.vk = 'D';
        Injector::keys(h);
        return;
    }
    if (action == "!switch") {
        Hotkey h;
        h.alt = true;
        h.vk = VK_TAB;
        Injector::keys(h);
        return;
    }
    Hotkey h = parseHotkey(action);
    if (!h.valid()) return;
    if (target) bringToFront(target);
    Injector::keys(h);
}

// ====================================================================== autoscroll

void Engine::Impl::startAutoscroll(Pointer& p, int physical) {
    p.autoscroll = true;
    p.autoscrollButton = physical;
    p.autoscrollOrigin = p.pos;
    p.autoscrollStart = p.autoscrollTick = nowMs();
    p.autoscrollAccum = p.autoscrollAccumH = 0.0;
    p.visualDirty = true;
    if (p.window && p.window->visible()) renderPointer(p);
    ensureAnimTimer();
}

void Engine::Impl::stopAutoscroll(Pointer& p) {
    if (!p.autoscroll) return;
    p.autoscroll = false;
    p.autoscrollButton = -1;
    p.visualDirty = true;
    p.moved = true;  // the real cursor follows the pointer again
    if (p.window && p.window->visible()) renderPointer(p);
}

bool Engine::Impl::autoscrollTickAll(uint64_t now) {
    bool any = false;
    for (auto& [id, ptr] : pointers_) {
        Pointer& p = *ptr;
        if (!p.autoscroll) continue;
        any = true;
        double dt = std::clamp(static_cast<double>(now - p.autoscrollTick) / 1000.0, 0.0, 0.1);
        p.autoscrollTick = now;
        double scale = p.dpi / 96.0;
        double speed = std::clamp(p.settings.buttons.autoscrollSpeed, 10, 400) / 100.0;
        // Wheel units per second: grows with the distance from the origin, with a
        // small dead zone around it.
        auto rate = [&](double d) {
            double m = std::abs(d) / scale - 10.0;
            if (m <= 0) return 0.0;
            return std::copysign(std::pow(m, 1.3) * 2.5 * speed, d);
        };
        p.autoscrollAccum -= rate(p.pos.y - p.autoscrollOrigin.y) * dt;  // below the origin: scroll down
        p.autoscrollAccumH += rate(p.pos.x - p.autoscrollOrigin.x) * dt;
        if (std::abs(p.autoscrollAccum) >= 15.0) {
            int d = static_cast<int>(p.autoscrollAccum);
            p.autoscrollAccum -= d;
            deliverWheel(p, d, false, p.autoscrollOrigin);
        }
        if (std::abs(p.autoscrollAccumH) >= 15.0) {
            int d = static_cast<int>(p.autoscrollAccumH);
            p.autoscrollAccumH -= d;
            deliverWheel(p, d, true, p.autoscrollOrigin);
        }
    }
    return any;
}

// ====================================================================== dwell / idle

void Engine::Impl::updateDwellTimer() {
    bool want = false;
    if (active_ && on(Feature::DwellClick)) {
        for (const auto& [id, p] : pointers_) {
            if (p->settings.assist.dwellClick && !p->digitizer) want = true;
        }
    }
    if (want == dwellTimer_) return;
    dwellTimer_ = want;
    if (want) {
        SetTimer(hwnd_, kTimerDwell, 50, nullptr);
        return;
    }
    KillTimer(hwnd_, kTimerDwell);
    for (auto& [id, p] : pointers_) {
        if (p->dwellShown < 0) continue;
        p->dwellShown = -1.0;
        p->visualDirty = true;
        if (p->window && p->window->visible()) renderPointer(*p);
    }
}

void Engine::Impl::dwellTick() {
    uint64_t now = nowMs();
    for (auto& [id, ptr] : pointers_) {
        Pointer& p = *ptr;
        if (p.digitizer) continue;
        double progress = -1.0;
        if (p.settings.assist.dwellClick) {
            bool busy = !shouldShow(p) || p.physicalDown != 0 || p.logicalDown != 0 || p.touchContact >= 0 ||
                        p.autoscroll || p.gestureButton >= 0 || annotating_;
            int ms = std::clamp(p.settings.assist.dwellMs, 200, 5000);
            if (busy) {
                p.dwell.reset(p.pos, now);
            } else {
                double radius = std::max(2, p.settings.assist.dwellRadius) * p.dpi / 96.0;
                bool fire = p.dwell.update(p.pos, now, ms, radius);
                progress = p.dwell.progress(now, ms);
                if (fire) {
                    progress = -1.0;
                    if (clickAllowed(p)) {
                        playClick(p);
                        pressLogical(p, MouseButton::Left);
                        releaseLogical(p, MouseButton::Left);
                    }
                }
            }
        }
        bool changed = (progress < 0) != (p.dwellShown < 0) || std::abs(progress - p.dwellShown) >= 0.04;
        if (!changed) continue;
        p.dwellShown = progress;
        p.visualDirty = true;
        if (p.window && p.window->visible()) renderPointer(p);
    }
}

void Engine::Impl::idleTick(uint64_t now) {
    bool feature = on(Feature::AutoHide);
    for (auto& [id, ptr] : pointers_) {
        Pointer& p = *ptr;
        int ms = feature && !p.digitizer ? p.settings.assist.autoHideMs : 0;
        uint64_t last = std::max(p.lastActivityTick, p.lastMoveTick);
        bool idle = ms > 0 && now - last >= static_cast<uint64_t>(ms) && p.physicalDown == 0 && p.logicalDown == 0 &&
                    p.touchContact < 0 && !p.autoscroll;
        if (idle == p.idleHidden) continue;
        p.idleHidden = idle;
        updateVisibility(p);
    }
}

// ====================================================================== gather

void Engine::Impl::gatherPointers(const std::string& key) {
    if (!active_ || !on(Feature::Gather)) return;
    POINT cp{};
    if (!GetCursorPos(&cp)) return;
    PointD center{static_cast<double>(cp.x), static_cast<double>(cp.y)};
    std::vector<Pointer*> others;
    Pointer* owner = nullptr;
    for (auto& [id, p] : pointers_) {
        if (p->digitizer || !p->settings.enabled) continue;
        if (!key.empty() && p->key != key) continue;
        if (id == hoverOwner_ && key.empty()) owner = p.get();
        else others.push_back(p.get());
    }
    double ds = 1.0;
    if (const MonitorInfo* m = monitorAt(monitors_, center.x, center.y)) ds = m->dpi / 96.0;
    // The pointer at the real cursor stays; the others gather around it.
    const double kPi = 3.14159265358979323846;
    size_t n = others.size();
    for (size_t i = 0; i < n; ++i) {
        Pointer& p = *others[i];
        PointD target = center;
        if (p.id != hoverOwner_) {
            double r = (key.empty() ? 56.0 + 6.0 * static_cast<double>(n) : 48.0) * ds;
            double a = key.empty() && n > 1 ? -kPi / 2 + 2 * kPi * static_cast<double>(i) / static_cast<double>(n) : kPi / 4;
            target = {center.x + std::cos(a) * r, center.y + std::sin(a) * r};
        }
        placePointer(p, confinePoint(target, target, p.allowed));
        startAnim(p, HighlightAnim::Locate, static_cast<uint64_t>(p.settings.highlight.durationMs));
    }
    if (owner) startAnim(*owner, HighlightAnim::Locate, static_cast<uint64_t>(owner->settings.highlight.durationMs));
    raiseAll(true);
}

// ====================================================================== pen / touch

bool Engine::Impl::penActive(uint64_t now) const {
    if (lastPenTick_ != 0 && now - lastPenTick_ < 1500) return true;
    return penHoldsButton();
}

void Engine::Impl::updatePenState(uint64_t now) {
    bool activeNow = active_ && penActive(now);
    if (activeNow == penActive_) return;
    penActive_ = activeNow;
    if (on(Feature::PenPriority) && config_.global.penDimsMice) {
        for (auto& [id, p] : pointers_) {
            if (p->digitizer) continue;
            p->visualDirty = true;
            if (p->window && p->window->visible()) renderPointer(*p);
        }
    }
    updatePromotionBlock();
}

bool Engine::Impl::touchFiltered(const DeviceRuntime& d, int slot, uint64_t now) const {
    if (d.info.kind != DeviceKind::Touchscreen || !on(Feature::TouchOptions)) return false;
    if (!config_.global.touchAllFingers && slot > 0) return true;
    return config_.global.palmRejection && penActive(now);
}

// ====================================================================== drawing on the screen

void Engine::Impl::setAnnotating(bool enable) {
    if (enable == annotating_) return;
    if (enable) {
        if (!active_ || !on(Feature::Annotation)) return;
        if (!annotation_) {
            annotation_ = std::make_unique<AnnotationOverlay>();
            annotation_->onNative = [this](const AnnotationOverlay::NativeStroke& s) { onNativeStroke(s); };
        }
        if (!annotation_->exists() && !annotation_->create(monitors_)) {
            annotation_.reset();
            logf("drawing: overlay creation failed");
            publishFeatureState();
            return;
        }
        releaseAll();  // buttons held now would stay pressed underneath
        annotating_ = true;
        annotation_->setInteractive(true);
        annotation_->show(true);
        raiseAll(true);
        for (auto& [id, p] : pointers_) {
            p->visualDirty = true;
            if (p->window && p->window->visible()) renderPointer(*p);
        }
        if (ui_) PostMessageW(ui_, WM_MM_NOTIFY, static_cast<WPARAM>(NotifyCode::AnnotationOn), 0);
        logf("drawing mode on");
    } else {
        annotating_ = false;
        for (auto& [id, p] : pointers_) {
            p->drawing = 0;
            p->visualDirty = true;
            if (p->window && p->window->visible()) renderPointer(*p);
        }
        nativeStrokes_.clear();
        if (annotation_ && config_.global.annotateKeep && !annotation_->empty()) {
            annotation_->setInteractive(false);  // the drawings stay, clicks go through
        } else {
            annotation_.reset();
        }
        logf("drawing mode off");
    }
    publishFeatureState();
}

void Engine::Impl::clearAnnotation() {
    if (!annotation_) return;
    if (annotating_) annotation_->clear();
    else annotation_.reset();
    publishFeatureState();
}

bool Engine::Impl::annotateButton(Pointer& p, MouseButton logical, bool down) {
    if (!annotation_) return false;
    float width = static_cast<float>(std::clamp(config_.global.annotateWidth, 1, 60) * p.dpi / 96.0);
    switch (logical) {
        case MouseButton::Left:
            if (down) {
                p.drawing = 1;
                p.drawLast = p.pos;
                annotation_->dot(p.pos, strokeColor(p), width);
            } else if (p.drawing == 1) {
                p.drawing = 0;
            }
            break;
        case MouseButton::Right:
            if (down) {
                p.drawing = 2;
                p.drawLast = p.pos;
                annotation_->line(p.pos, p.pos, strokeColor(p), width * 3.0f, true);
            } else if (p.drawing == 2) {
                p.drawing = 0;
            }
            break;
        case MouseButton::Middle:
            if (down) annotation_->clear();
            break;
        default:
            break;
    }
    return true;
}

void Engine::Impl::annotateMove(Pointer& p) {
    if (!annotation_ || p.drawing == 0) return;
    float width = static_cast<float>(std::clamp(config_.global.annotateWidth, 1, 60) * p.dpi / 96.0);
    bool erase = p.drawing == 2;
    annotation_->line(p.drawLast, p.pos, strokeColor(p), erase ? width * 3.0f : width, erase);
    p.drawLast = p.pos;
}

// Pen / finger drawing straight on the overlay (Windows delivers it as pointer input).
void Engine::Impl::onNativeStroke(const AnnotationOverlay::NativeStroke& s) {
    if (!annotating_ || !annotation_) return;
    Color c{230, 30, 30, 255};
    for (const auto& [id, p] : pointers_) {
        if (s.pen ? p->kind == DeviceKind::Pen : p->kind == DeviceKind::Touchscreen) {
            c = strokeColor(*p);
            break;
        }
    }
    double ds = 1.0;
    if (const MonitorInfo* m = monitorAt(monitors_, s.pos.x, s.pos.y)) ds = m->dpi / 96.0;
    float width = static_cast<float>(std::clamp(config_.global.annotateWidth, 1, 60) * ds);
    if (s.pressure >= 0) width *= static_cast<float>(0.4 + s.pressure * 1.2);
    if (s.erase) width *= 3.0f;
    using Phase = AnnotationOverlay::NativeStroke::Phase;
    auto it = nativeStrokes_.find(s.id);
    if (s.phase == Phase::Up) {
        if (it != nativeStrokes_.end()) {
            annotation_->line(it->second, s.pos, c, width, s.erase);
            nativeStrokes_.erase(it);
        }
    } else if (s.phase == Phase::Down || it == nativeStrokes_.end()) {
        annotation_->line(s.pos, s.pos, c, width, s.erase);
        nativeStrokes_[s.id] = s.pos;
    } else {
        annotation_->line(it->second, s.pos, c, width, s.erase);
        it->second = s.pos;
    }
    annotation_->flush();
}

// ====================================================================== spotlight / magnifier

void Engine::Impl::setSpotlight(bool enable) {
    if (enable == (spotlight_ != nullptr)) return;
    if (enable) {
        if (!active_ || !on(Feature::Spotlight)) return;
        spotlight_ = std::make_unique<SpotlightOverlay>();
        if (!spotlight_->create(monitors_, config_.global.spotlightDim)) {
            spotlight_.reset();
            publishFeatureState();
            return;
        }
        overlayTick(nowMs());
        raiseAll(true);
        ensureAnimTimer();
    } else {
        spotlight_.reset();
    }
    publishFeatureState();
}

void Engine::Impl::setMagnifier(bool enable) {
    if (enable == (magnifier_ != nullptr)) return;
    if (enable) {
        if (!active_ || !on(Feature::Spotlight)) return;
        magnifier_ = std::make_unique<Magnifier>();
        if (!magnifier_->create(config_.global.magnifierSize, config_.global.magnifierZoom)) {
            magnifier_.reset();
            publishFeatureState();
            return;
        }
        lastMagnifierTick_ = 0;
        overlayTick(nowMs());
        ensureAnimTimer();
    } else {
        magnifier_.reset();
    }
    publishFeatureState();
}

bool Engine::Impl::overlayTick(uint64_t now) {
    bool any = false;
    if (spotlight_) {
        any = true;
        std::vector<PointD> centers;
        double ds = 1.0;
        for (const auto& [id, p] : pointers_) {
            if (!p->window || !p->window->visible()) continue;
            centers.push_back(p->pos);
            ds = std::max(ds, p->dpi / 96.0);
        }
        spotlight_->update(centers, roundi(std::clamp(config_.global.spotlightRadius, 40, 600) * ds));
    }
    if (magnifier_) {
        any = true;
        if (now - lastMagnifierTick_ >= 33) {
            lastMagnifierTick_ = now;
            Pointer* target = findPointer(realCursorOwner());
            if (!target || !target->window || !target->window->visible()) {
                target = nullptr;
                for (auto& [id, p] : pointers_) {
                    if (p->window && p->window->visible() && (!target || p->lastMoveTick > target->lastMoveTick)) {
                        target = p.get();
                    }
                }
            }
            if (target) {
                if (const MonitorInfo* m = monitorAt(monitors_, target->pos.x, target->pos.y)) {
                    magnifier_->update(target->pos, m->rect);
                }
            }
        }
    }
    return any;
}

void Engine::Impl::raiseOverlays() {
    if (spotlight_) spotlight_->raise();
    if (annotation_) annotation_->raise();
    if (magnifier_) magnifier_->raise();
}

void Engine::Impl::dropOverlays() {
    if (annotating_) setAnnotating(false);
    annotation_.reset();
    spotlight_.reset();
    magnifier_.reset();
    nativeStrokes_.clear();
    publishFeatureState();
}

void Engine::Impl::toggleLockOthers() {
    if (!on(Feature::Priority)) return;
    othersLocked_ = !othersLocked_;
    lockOwner_ = 0;
    if (othersLocked_) {
        bool anyPriority = false;
        for (const auto& [id, p] : pointers_) {
            if (p->settings.assist.priority) anyPriority = true;
        }
        // Nobody marked as priority: the pointer working right now keeps clicking.
        if (!anyPriority) lockOwner_ = realCursorOwner();
        for (auto& [id, p] : pointers_) {
            if (p->settings.assist.priority || id == lockOwner_) continue;
            for (int b = 0; b < static_cast<int>(MouseButton::Count); ++b) {
                auto mb = static_cast<MouseButton>(b);
                if (p->logicalDown & buttonBit(mb)) releaseLogical(*p, mb);
            }
            if (p->touchContact >= 0) releaseLogical(*p, MouseButton::Left);
            p->clickLocked = false;
            p->releaseOnNextUp = false;
        }
    }
    logf("other pointers %s", othersLocked_ ? "locked" : "unlocked");
    publishFeatureState();
}

void Engine::Impl::publishFeatureState() {
    unsigned f = 0;
    if (annotating_) f |= kStateAnnotating;
    if (annotation_ && annotation_->visible()) f |= kStateAnnotationShown;
    if (spotlight_) f |= kStateSpotlight;
    if (magnifier_) f |= kStateMagnifier;
    if (othersLocked_) f |= kStateLocked;
    if (featureFlags_.exchange(f) != f && ui_) PostMessageW(ui_, WM_MM_FEATURE_STATE, f, 0);
}

// ====================================================================== gamepads

namespace {
using XInputGetStateFn = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);

XInputGetStateFn xinputGetState() {
    static XInputGetStateFn fn = nullptr;
    static bool tried = false;
    if (!tried) {
        tried = true;
        for (const wchar_t* dll : {L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll"}) {
            HMODULE m = LoadLibraryExW(dll, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (!m) continue;
            fn = reinterpret_cast<XInputGetStateFn>(reinterpret_cast<void*>(GetProcAddress(m, "XInputGetState")));
            if (fn) break;
        }
        logf("XInput %s", fn ? "available" : "not available");
    }
    return fn;
}

// Gamepad buttons used as mouse buttons (physical button numbers as for a mouse).
struct PadButton {
    unsigned mask;
    int physical;
};
constexpr PadButton kPadButtons[] = {
    {XINPUT_GAMEPAD_A, 0},              // left
    {XINPUT_GAMEPAD_B, 1},              // right
    {XINPUT_GAMEPAD_X, 2},              // middle
    {XINPUT_GAMEPAD_LEFT_SHOULDER, 3},  // back
    {XINPUT_GAMEPAD_RIGHT_SHOULDER, 4}, // forward
};
}  // namespace

void Engine::Impl::updateGamepadTimer() {
    bool want = active_ && !yielding_ && !opts_.secureDesktop && on(Feature::Gamepad) && config_.global.gamepadEnabled;
    if (want && !xinputGetState()) want = false;
    if (want == gamepadTimer_) return;
    gamepadTimer_ = want;
    if (want) {
        lastGamepadTick_ = nowMs();
        SetTimer(hwnd_, kTimerGamepad, 10, nullptr);
    } else {
        KillTimer(hwnd_, kTimerGamepad);
        dropGamepads();
    }
}

void Engine::Impl::dropGamepads() {
    bool changed = false;
    for (auto& g : gamepads_) {
        if (!g.connected) continue;
        g.connected = false;
        g.buttons = 0;
        g.lastProbe = 0;
        if (g.device) {
            if (Pointer* p = pointerForDevice(*g.device, -1, false)) removePointer(p->id);
        }
        changed = true;
    }
    if (changed) publishStatuses();
}

void Engine::Impl::pollGamepads() {
    XInputGetStateFn get = xinputGetState();
    if (!get) return;
    uint64_t now = nowMs();
    double dt = std::clamp(static_cast<double>(now - lastGamepadTick_) / 1000.0, 0.0, 0.05);
    lastGamepadTick_ = now;
    bool changed = false;
    for (DWORD i = 0; i < 4; ++i) {
        Gamepad& g = gamepads_[i];
        // Asking a slot without a controller is slow: only every 2 s.
        if (!g.connected && now - g.lastProbe < 2000) continue;
        XINPUT_STATE st{};
        if (get(i, &st) != ERROR_SUCCESS) {
            g.lastProbe = now;
            if (g.connected) {
                g.connected = false;
                g.buttons = 0;
                if (g.device) {
                    if (Pointer* p = pointerForDevice(*g.device, -1, false)) removePointer(p->id);
                }
                logf("gamepad %lu disconnected", static_cast<unsigned long>(i + 1));
                changed = true;
            }
            continue;
        }
        if (!g.connected) {
            g.connected = true;
            if (!g.device) {
                g.device = std::make_unique<DeviceRuntime>();
                std::string key = "gamepad:" + std::to_string(i + 1);
                g.device->info.kind = DeviceKind::Gamepad;
                g.device->info.product = (lang::english() ? "Gamepad " : "\xE3\x82\xB2\xE3\x83\xBC\xE3\x83\xA0\xE3\x83\x91\xE3\x83\x83\xE3\x83\x89 ") +
                                         std::to_string(i + 1);
                g.device->info.groupName = g.device->info.product;
                g.device->info.identity.key = key;
                g.device->info.group = key;
                g.device->group = key;
                g.device->configKey = key;
            }
            logf("gamepad %lu connected", static_cast<unsigned long>(i + 1));
            changed = true;
        }
        const XINPUT_GAMEPAD& pad = st.Gamepad;
        double dz = std::clamp(config_.global.gamepadDeadzone, 0, 60) / 100.0 * 32767.0;
        auto axis = [&](SHORT v) {
            double a = std::abs(static_cast<double>(v));
            if (a <= dz) return 0.0;
            double n = std::min(1.0, (a - dz) / (32767.0 - dz));
            return std::copysign(n * n, static_cast<double>(v));
        };
        double lx = axis(pad.sThumbLX);
        double ly = -axis(pad.sThumbLY);  // stick up = screen up
        double rx = axis(pad.sThumbRX);
        double ry = axis(pad.sThumbRY);
        unsigned buttons = pad.wButtons;
        bool idle = lx == 0 && ly == 0 && rx == 0 && ry == 0 && buttons == g.buttons;
        if (!idle && deviceTestOn_.load(std::memory_order_relaxed)) {
            unsigned mouseBits = 0;
            for (const auto& b : kPadButtons) {
                if (buttons & b.mask) mouseBits |= 1u << b.physical;
            }
            testGamepad(static_cast<int>(i), *g.device, lx, ly, mouseBits);
        }
        Pointer* p = pointerForDevice(*g.device, -1, !idle);
        if (!p || !p->settings.enabled) {
            g.buttons = buttons;
            continue;
        }
        double speed = 1500.0 * std::clamp(config_.global.gamepadSpeed, 0.1, 5.0) * p->dpi / 96.0;
        if (lx != 0 || ly != 0) moveRelative(*p, PointD{lx * speed * dt, ly * speed * dt});
        // Right stick: scrolling (up = scroll up).
        g.wheel += ry * 1500.0 * dt;
        g.hwheel += rx * 1500.0 * dt;
        if (std::abs(g.wheel) >= 30.0) {
            int d = static_cast<int>(g.wheel);
            g.wheel -= d;
            onWheel(*p, d, false);
        }
        if (std::abs(g.hwheel) >= 30.0) {
            int d = static_cast<int>(g.hwheel);
            g.hwheel -= d;
            onWheel(*p, d, true);
        }
        unsigned diff = buttons ^ g.buttons;
        if (diff) {
            if (p->moved) arbitrateMove(*p);
            for (const auto& b : kPadButtons) {
                if (diff & b.mask) onButton(*p, b.physical, (buttons & b.mask) != 0);
            }
        }
        g.buttons = buttons;
    }
    if (changed) publishStatuses();
}

// ====================================================================== keyboards

void Engine::Impl::addKeyboard(const RawDeviceInfo& info) { keyboards_[info.handle] = info; }

void Engine::Impl::publishKeyboards() {
    std::vector<KeyboardInfo> list;
    for (const auto& [h, k] : keyboards_) {
        bool known = std::any_of(list.begin(), list.end(), [&](const KeyboardInfo& e) { return e.key == k.group; });
        if (known) continue;
        list.push_back({k.group, k.groupName.empty() ? k.product : k.groupName});
    }
    std::lock_guard<std::mutex> lock(statusMutex_);
    keyboardInfos_ = std::move(list);
}

void Engine::Impl::updateKeyboardCapture() {
    bool want = active_ && !yielding_ && !opts_.secureDesktop && on(Feature::KeyboardPairing) &&
                config_.global.keyboardPairing;
    if (want) {
        want = false;
        for (const auto& [key, s] : config_.pointers) {
            if (!s.assist.pairedKeyboard.empty()) want = true;
        }
    }
    if (want == keyboardCaptureOn_) return;
    keyboardCaptureOn_ = want;
    input_hook::setKeyboardCapture(want);
}

// Keyboard pairing: physical keys are held back by the hook and sent again here,
// after the window of the pointer paired with that keyboard came to the front.
void Engine::Impl::onKeyboardDevice(HANDLE h, const RAWKEYBOARD& k) {
    if (deviceTestOn_.load(std::memory_order_relaxed) && k.ExtraInformation != input_hook::kInjectedTag) {
        testKeyboard(h, k);
    }
    if (!keyboardCaptureOn_ || h == nullptr || !input_hook::keyboardCapture()) return;
    bool down = (k.Flags & RI_KEY_BREAK) == 0;
    if (down) {
        auto it = keyboards_.find(h);
        if (it == keyboards_.end()) {
            RawDeviceInfo info;
            if (queryRawDevice(h, info) && info.keyboard) {
                addKeyboard(info);
                publishKeyboards();
                it = keyboards_.find(h);
            }
        }
        if (it != keyboards_.end()) {
            for (auto& [id, p] : pointers_) {
                if (p->settings.assist.pairedKeyboard != it->second.group) continue;
                HWND target = p->usingWnd;
                if (target && IsWindow(target) && !IsIconic(target) && GetForegroundWindow() != target) {
                    bringToFront(target);
                }
                break;
            }
        }
        // Windows ignores an injected Win+L: lock directly.
        if (k.VKey == 'L' && (GetAsyncKeyState(VK_LWIN) < 0 || GetAsyncKeyState(VK_RWIN) < 0)) {
            LockWorkStation();
            return;
        }
    }
    Injector::rawKey(k.VKey, k.MakeCode, k.Flags);
}

// ====================================================================== device test

DeviceTestInfo& Engine::Impl::testEntry(const std::string& key, const std::string& name, DeviceKind kind,
                                        uint64_t now) {
    DeviceTestInfo& t = testInfo_[key];
    if (t.key.empty()) {
        t.key = key;
        t.name = name;
        t.kind = kind;
        t.secondStart = now;
    }
    ++t.events;
    ++t.secondCount;
    if (now - t.secondStart >= 1000) {
        t.rate = static_cast<int>(static_cast<uint64_t>(t.secondCount) * 1000 / (now - t.secondStart));
        t.secondCount = 0;
        t.secondStart = now;
    }
    t.lastTick = now;
    return t;
}

void Engine::Impl::testMouse(const DeviceRuntime* d, const RAWMOUSE& m) {
    static const USHORT kDown[5] = {RI_MOUSE_BUTTON_1_DOWN, RI_MOUSE_BUTTON_2_DOWN, RI_MOUSE_BUTTON_3_DOWN,
                                    RI_MOUSE_BUTTON_4_DOWN, RI_MOUSE_BUTTON_5_DOWN};
    static const USHORT kUp[5] = {RI_MOUSE_BUTTON_1_UP, RI_MOUSE_BUTTON_2_UP, RI_MOUSE_BUTTON_3_UP,
                                  RI_MOUSE_BUTTON_4_UP, RI_MOUSE_BUTTON_5_UP};
    uint64_t now = nowMs();
    std::string key = d ? d->configKey : std::string(kSyntheticDeviceKey);
    std::string name = d ? (d->info.groupName.empty() ? d->info.product : d->info.groupName)
                         : std::string(lang::english() ? "Synthetic input" : "\xE5\x90\x88\xE6\x88\x90\xE5\x85\xA5\xE5\x8A\x9B");
    std::lock_guard<std::mutex> lock(statusMutex_);
    DeviceTestInfo& t = testEntry(key, name, d ? d->info.kind : DeviceKind::Synthetic, now);
    if (m.usFlags & MOUSE_MOVE_ABSOLUTE) {
        t.x = m.lLastX / 65535.0;
        t.y = m.lLastY / 65535.0;
    } else if (m.lLastX != 0 || m.lLastY != 0) {
        t.lastDx = m.lLastX;
        t.lastDy = m.lLastY;
        t.sumX += m.lLastX;
        t.sumY += m.lLastY;
    }
    USHORT f = m.usButtonFlags;
    for (int b = 0; b < 5; ++b) {
        if (f & kDown[b]) {
            t.buttons |= 1u << b;
            t.pressedEver |= 1u << b;
        }
        if (f & kUp[b]) t.buttons &= ~(1u << b);
    }
    if (f & RI_MOUSE_WHEEL) t.wheel += static_cast<short>(m.usButtonData);
    if (f & RI_MOUSE_HWHEEL) t.hwheel += static_cast<short>(m.usButtonData);
}

void Engine::Impl::testDigitizer(const DeviceRuntime& d, const std::vector<DigitizerContact>& contacts) {
    uint64_t now = nowMs();
    std::lock_guard<std::mutex> lock(statusMutex_);
    DeviceTestInfo& t = testEntry(d.configKey, d.info.groupName.empty() ? d.info.product : d.info.groupName,
                                  d.info.kind, now);
    int n = 0;
    for (const auto& c : contacts) {
        if (d.info.kind == DeviceKind::Pen ? c.inRange : c.tip) ++n;
    }
    t.contacts = n;
    if (contacts.empty()) return;
    const DigitizerContact& c = contacts.front();
    t.x = c.x;
    t.y = c.y;
    t.pressure = c.pressure;
    t.tip = c.tip;
    t.inRange = c.inRange;
    t.eraser = c.eraser;
    t.barrel = c.barrel;
    t.buttons = c.tip ? 1u : 0u;
    if (c.tip) t.pressedEver |= 1u;
    if (c.barrel) t.pressedEver |= 2u;
}

void Engine::Impl::testKeyboard(HANDLE h, const RAWKEYBOARD& k) {
    uint64_t now = nowMs();
    std::string key = "keyboard";
    std::string name = lang::english() ? "Keyboard" : "\xE3\x82\xAD\xE3\x83\xBC\xE3\x83\x9C\xE3\x83\xBC\xE3\x83\x89";
    if (auto it = keyboards_.find(h); it != keyboards_.end()) {
        key = it->second.group;
        name = it->second.groupName.empty() ? it->second.product : it->second.groupName;
    } else if (h == nullptr) {
        key = "keyboard:software";
        name = lang::english() ? "Software keyboard input" : "\xE3\x82\xBD\xE3\x83\x95\xE3\x83\x88\xE3\x82\xA6\xE3\x82\xA7\xE3\x82\xA2\xE3\x81\xAE\xE3\x82\xAD\xE3\x83\xBC\xE5\x85\xA5\xE5\x8A\x9B";
    }
    std::lock_guard<std::mutex> lock(statusMutex_);
    DeviceTestInfo& t = testEntry(key, name, DeviceKind::Unknown, now);
    t.keyboard = true;
    if (!(k.Flags & RI_KEY_BREAK)) t.lastKey = k.VKey;
}

void Engine::Impl::testGamepad(int index, const DeviceRuntime& d, double lx, double ly, uint32_t buttons) {
    (void)index;
    uint64_t now = nowMs();
    std::lock_guard<std::mutex> lock(statusMutex_);
    DeviceTestInfo& t = testEntry(d.configKey, d.info.product, DeviceKind::Gamepad, now);
    t.x = (lx + 1.0) / 2.0;
    t.y = (ly + 1.0) / 2.0;
    t.buttons = buttons;
    t.pressedEver |= buttons;
}

}  // namespace mm
