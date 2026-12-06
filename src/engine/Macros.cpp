// Auto clicker and macros (Feature::Macros): per pointer runs of a MacroPlayer, the
// button actions of the feature (auto click while held / on-off, run a macro, drag
// lock, precision) and recording what a pointer does into a script.
//
// Safety: what a macro or an auto clicker sends never reaches a window of a program
// with more rights than the user's (administrator, SYSTEM). Its script lives in the
// user's settings file and its hotkeys can be pressed by any program, so it must not
// become a way into such programs through MultiMouse's rights (UI Access, or running
// as administrator). On the secure desktop (lock screen) nothing of it runs.
#include "engine/EngineImpl.h"  // windows.h first

#include <mmsystem.h>

#include <algorithm>
#include <cmath>
#include <functional>

#include "core/Lang.h"
#include "platform/AppWindows.h"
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

const char* runName(Pointer::Run r) {
    switch (r) {
        case Pointer::Run::AutoClick: return "auto clicker";
        case Pointer::Run::Macro: return "macro";
        default: return "nothing";
    }
}

HWND windowAt(PointD pos) { return WindowFromPoint(POINT{roundi(pos.x), roundi(pos.y)}); }
}  // namespace

// ====================================================================== public API

void Engine::toggleAutoClick(const std::string& key) {
    Impl* d = impl_.get();
    post(d, [d, key] { d->toggleAutoClickFor(key); });
}

void Engine::toggleMacro(const std::string& key, int index) {
    Impl* d = impl_.get();
    post(d, [d, key, index] { d->toggleMacroFor(key, index); });
}

void Engine::stopMacros() {
    Impl* d = impl_.get();
    post(d, [d] {
        d->stopAllRuns("stop hotkey / menu");
        d->finishRecording();
    });
}

void Engine::startMacroRecording(const std::string& key, int macro) {
    Impl* d = impl_.get();
    post(d, [d, key, macro] { d->startRecording(key, macro); });
}

void Engine::stopMacroRecording() {
    Impl* d = impl_.get();
    post(d, [d] { d->finishRecording(); });
}

MacroState Engine::macroState() const {
    std::lock_guard<std::mutex> lock(impl_->statusMutex_);
    return impl_->macroState_;
}

// ====================================================================== runs

Pointer* Engine::Impl::mousePointerByKey(const std::string& key) {
    Pointer* found = nullptr;
    for (auto& [id, p] : pointers_) {
        if (p->key != key || p->digitizer) continue;
        if (!found || (found->detached && !p->detached)) found = p.get();
    }
    return found;
}

void Engine::Impl::toggleAutoClickFor(const std::string& key) {
    if (!on(Feature::Macros) || opts_.secureDesktop) return;
    Pointer* p = mousePointerByKey(key);
    if (!p || p->detached) {
        if (ui_) PostMessageW(ui_, WM_MM_NOTIFY, static_cast<WPARAM>(NotifyCode::MacroNoPointer), 0);
        return;
    }
    if (p->run == Pointer::Run::AutoClick) stopRun(*p, "turned off");
    else startRun(*p, Pointer::Run::AutoClick, -1, -1, false);
}

void Engine::Impl::toggleMacroFor(const std::string& key, int index) {
    if (!on(Feature::Macros) || opts_.secureDesktop) return;
    Pointer* p = mousePointerByKey(key);
    if (!p || p->detached) {
        if (ui_) PostMessageW(ui_, WM_MM_NOTIFY, static_cast<WPARAM>(NotifyCode::MacroNoPointer), 0);
        return;
    }
    if (p->run == Pointer::Run::Macro && p->runMacro == index) stopRun(*p, "stopped");
    else startRun(*p, Pointer::Run::Macro, index, -1, false);
}

void Engine::Impl::startRun(Pointer& p, Pointer::Run kind, int macro, int trigger, bool hold) {
    if (!active_ || !on(Feature::Macros) || opts_.secureDesktop || p.digitizer || kind == Pointer::Run::None) return;
    if (recordingPointer_ == p.id) return;  // it would record itself
    if (p.run != Pointer::Run::None) stopRun(p, "replaced");
    const MacroSettings& ms = p.settings.macro;
    std::vector<MacroStep> steps;
    int rounds = 1;
    int speed = 100;
    std::string name;
    if (kind == Pointer::Run::AutoClick) {
        steps = autoClickSteps(ms.autoClick);
        rounds = autoClickRounds(ms.autoClick);
        name = lang::english() ? "Auto click" : "オートクリック";
    } else {
        if (macro < 0 || macro >= static_cast<int>(ms.macros.size())) return;
        const MacroDef& m = ms.macros[static_cast<size_t>(macro)];
        MacroParseResult r = parseMacro(m.script);
        if (!r.ok) {
            logf("pointer %u: macro %d not run: error %d on line %d", p.id, macro, static_cast<int>(r.error), r.errorLine);
            return;
        }
        steps = std::move(r.steps);
        rounds = m.repeat;
        speed = m.speed;
        name = m.name.empty() ? (lang::english() ? "Macro " : "マクロ ") + std::to_string(macro + 1) : m.name;
    }
    uint64_t now = nowMs();
    p.player.start(std::move(steps), rounds, speed, now, static_cast<uint32_t>(now) ^ (p.id * 2654435761u));
    p.run = kind;
    p.runMacro = macro;
    p.runName = name;
    p.runTrigger = trigger;
    p.runHold = hold;
    p.runStart = p.pos;
    p.runMoved = 0.0;
    p.runDown = 0;
    logf("pointer %u: %s started (%s)", p.id, runName(kind), trigger >= 0 ? (hold ? "held button" : "button") : "hotkey / window");
    p.visualDirty = true;
    if (p.window && p.window->visible()) renderPointer(p);
    updateMacroTimer();
    publishMacroState();
    macroTick();  // the first step right away
}

void Engine::Impl::stopRun(Pointer& p, const char* why) {
    if (p.run == Pointer::Run::None) return;
    p.player.stop();
    // Let go of what it holds.
    for (int b = 0; b < static_cast<int>(MouseButton::Count); ++b) {
        auto mb = static_cast<MouseButton>(b);
        if ((p.runDown & buttonBit(mb)) && (p.logicalDown & buttonBit(mb))) releaseLogical(p, mb);
    }
    logf("pointer %u: %s stopped (%s)", p.id, runName(p.run), why);
    p.runDown = 0;
    p.run = Pointer::Run::None;
    p.runMacro = -1;
    p.runTrigger = -1;
    p.runHold = false;
    p.runName.clear();
    p.visualDirty = true;
    if (p.window && p.window->visible()) renderPointer(p);
    updateMacroTimer();
    publishMacroState();
}

void Engine::Impl::stopAllRuns(const char* why) {
    for (auto& [id, p] : pointers_) stopRun(*p, why);
}

void Engine::Impl::updateMacroTimer() {
    bool want = false;
    for (const auto& [id, p] : pointers_) want = want || p->run != Pointer::Run::None;
    if (want == macroTimer_ || !hwnd_) return;
    macroTimer_ = want;
    if (want) {
        timeBeginPeriod(1);  // clicks every 10 ms keep their rhythm (only while one runs)
        SetTimer(hwnd_, kTimerMacro, USER_TIMER_MINIMUM, nullptr);
    } else {
        KillTimer(hwnd_, kTimerMacro);
        timeEndPeriod(1);
    }
}

void Engine::Impl::macroTick() {
    const uint64_t now = nowMs();
    for (auto& [id, ptr] : pointers_) {
        Pointer& p = *ptr;
        if (p.run == Pointer::Run::None) continue;
        MacroAction a;
        for (int n = 0; n < 64 && p.run != Pointer::Run::None && p.player.next(now, a); ++n) performMacro(p, a);
        if (p.run != Pointer::Run::None && !p.player.running()) stopRun(p, "finished");
    }
}

bool Engine::Impl::macroBlocked(Pointer& p, HWND target) {
    if (!target) return false;
    if (app_windows::isOwnWindow(target)) return false;
    HWND root = GetAncestor(target, GA_ROOT);
    if (!root) root = target;
    // One look per window every few seconds (an auto clicker asks up to 100 times a second).
    static HWND lastRoot = nullptr;
    static bool lastAbove = false;
    static uint64_t lastTick = 0;
    uint64_t now = nowMs();
    if (root != lastRoot || now - lastTick > 2000) {
        lastRoot = root;
        lastAbove = isWindowAboveUser(root);
        lastTick = now;
    }
    if (!lastAbove) return false;
    markPointer(p, 2);
    if (now - lastMacroBlockedNotify_ > 30000) {
        lastMacroBlockedNotify_ = now;
        logf("pointer %u: macro input kept from an administrator window (%s)", p.id,
             narrow(processImageName([&] {
                 DWORD pid = 0;
                 GetWindowThreadProcessId(root, &pid);
                 return pid;
             }())).c_str());
        if (ui_) PostMessageW(ui_, WM_MM_NOTIFY, static_cast<WPARAM>(NotifyCode::MacroBlocked), 0);
    }
    return true;
}

void Engine::Impl::performMacro(Pointer& p, const MacroAction& a) {
    auto button = static_cast<MouseButton>(std::clamp(a.button, 0, 4));
    auto moveTo = [&](PointD to) { setPosition(p, confinePoint(p.pos, to, p.allowed)); };
    switch (a.op) {
        case MacroOp::Click:
        case MacroOp::Down: {
            if (p.moved) arbitrateMove(p);
            if (p.logicalDown & buttonBit(button)) return;  // already held (by the user or the macro)
            if (macroBlocked(p, windowAt(p.pos)) || !clickAllowed(p)) return;
            playClick(p);
            if (a.op == MacroOp::Down) {
                pressLogical(p, button);
                p.pressPos = p.pos;
                p.runDown |= buttonBit(button);
                return;
            }
            for (int i = 0; i < std::clamp(a.a, 1, 10); ++i) {
                pressLogical(p, button);
                releaseLogical(p, button);
            }
            return;
        }
        case MacroOp::Up:
            if (!(p.runDown & buttonBit(button))) return;
            if (p.moved) arbitrateMove(p);
            p.runDown &= ~buttonBit(button);
            if (p.logicalDown & buttonBit(button)) releaseLogical(p, button);
            return;
        case MacroOp::Move:
            moveTo(PointD{static_cast<double>(a.a), static_cast<double>(a.b)});
            return;
        case MacroOp::MoveBy:
            moveRelative(p, PointD{static_cast<double>(a.a), static_cast<double>(a.b)});
            return;
        case MacroOp::Center:
            if (const MonitorInfo* m = monitorAt(monitors_, p.pos.x, p.pos.y)) {
                moveTo(PointD{(m->rect.left + m->rect.right) / 2.0, (m->rect.top + m->rect.bottom) / 2.0});
            }
            return;
        case MacroOp::Back:
            moveTo(p.runStart);
            return;
        case MacroOp::Wheel:
        case MacroOp::HWheel:
            if (p.moved) arbitrateMove(p);
            if (viewOnlyHere(p) || macroBlocked(p, windowAt(p.pos))) return;
            deliverWheel(p, a.a * WHEEL_DELTA, a.op == MacroOp::HWheel, p.pos);
            return;
        case MacroOp::Keys:
        case MacroOp::Text: {
            if (on(Feature::ViewOnly) && p.settings.assist.viewOnly) return;
            if (macroBlocked(p, GetForegroundWindow())) return;
            if (a.op == MacroOp::Keys) Injector::keys(parseHotkey(a.text));
            else Injector::text(widen(a.text));
            return;
        }
        default:
            return;
    }
}

// ====================================================================== buttons and movement

bool Engine::Impl::macroButtonAction(Pointer& p, const ButtonBinding& b, int physical, bool down) {
    switch (b.action) {
        case ButtonAction::AutoClickHold:
            if (down) startRun(p, Pointer::Run::AutoClick, -1, physical, true);
            else if (p.run == Pointer::Run::AutoClick && p.runHold && p.runTrigger == physical) stopRun(p, "released");
            return true;
        case ButtonAction::AutoClickToggle:
            if (!down) return true;
            if (p.run == Pointer::Run::AutoClick) stopRun(p, "turned off");
            else startRun(p, Pointer::Run::AutoClick, -1, physical, false);
            return true;
        case ButtonAction::Macro: {
            if (!down) return true;
            int i = findMacro(p.settings.macro, b.keys);
            if (i < 0) {
                logf("pointer %u: no macro named \"%s\"", p.id, b.keys.c_str());
                markPointer(p, 2);
                return true;
            }
            if (p.run == Pointer::Run::Macro && p.runMacro == i) stopRun(p, "stopped");
            else startRun(p, Pointer::Run::Macro, i, physical, false);
            return true;
        }
        case ButtonAction::DragLock:
            if (!down) return true;
            if (p.dragLocked) {
                p.dragLocked = false;
                if (p.logicalDown & buttonBit(MouseButton::Left)) releaseLogical(p, MouseButton::Left);
            } else if (!(p.logicalDown & buttonBit(MouseButton::Left)) && clickAllowed(p)) {
                if (p.moved) arbitrateMove(p);
                playClick(p);
                pressLogical(p, MouseButton::Left);
                p.pressPos = p.pos;
                p.dragLocked = true;
            }
            p.visualDirty = true;
            if (p.window && p.window->visible()) renderPointer(p);
            return true;
        case ButtonAction::Precision:
            if (down) p.precisionHeld |= 1u << physical;
            else p.precisionHeld &= ~(1u << physical);
            return true;
        default:
            return false;
    }
}

bool Engine::Impl::macroStopByButton(Pointer& p, int physical, bool down) {
    if (!down || p.run == Pointer::Run::None || physical == p.runTrigger) return false;
    if (!p.settings.macro.stopOnButton) return false;
    stopRun(p, "another button");
    return true;
}

void Engine::Impl::macroMouseMoved(Pointer& p, PointD delta) {
    if (p.run != Pointer::Run::AutoClick || p.runHold || !p.settings.macro.autoClick.stopOnMove) return;
    p.runMoved += std::hypot(delta.x, delta.y);
    if (p.runMoved > 30.0 * p.dpi / 96.0) stopRun(p, "the mouse moved");
}

// ====================================================================== recording

void Engine::Impl::startRecording(const std::string& key, int macro) {
    if (!on(Feature::Macros) || opts_.secureDesktop) return;
    if (recordingPointer_ != 0) finishRecording();
    Pointer* p = active_ ? mousePointerByKey(key) : nullptr;
    if (!p || p->detached) {
        if (ui_) PostMessageW(ui_, WM_MM_NOTIFY, static_cast<WPARAM>(NotifyCode::MacroNoPointer), 0);
        publishMacroState();
        return;
    }
    stopRun(*p, "recording");
    recordingPointer_ = p->id;
    recordingKey_ = key;
    recordingMacro_ = macro;
    recordSkip_ = 0;
    recorder_.start(nowMs(), roundi(p->pos.x), roundi(p->pos.y));
    logf("pointer %u: recording a macro", p->id);
    p->visualDirty = true;
    if (p->window && p->window->visible()) renderPointer(*p);
    publishMacroState();
}

void Engine::Impl::finishRecording() {
    if (recordingPointer_ == 0) return;
    std::string script = recorder_.finish(nowMs());
    Pointer* p = findPointer(recordingPointer_);
    recordingPointer_ = 0;
    logf("macro recording ended (%zu bytes)", script.size());
    if (p) {
        p->visualDirty = true;
        if (p->window && p->window->visible()) renderPointer(*p);
    }
    if (ui_) {
        auto* r = new MacroRecording{recordingKey_, recordingMacro_, std::move(script)};
        if (!PostMessageW(ui_, WM_MM_MACRO_RECORDED, 0, reinterpret_cast<LPARAM>(r))) delete r;
    }
    recordingKey_.clear();
    recordingMacro_ = -1;
    publishMacroState();
}

void Engine::Impl::recordButton(Pointer& p, MouseButton plain, int physical, bool down) {
    if (recordingPointer_ != p.id) return;
    const uint32_t bit = 1u << physical;
    // Clicks on MultiMouse's own windows ("stop recording") are not part of the macro.
    if (down && ownWindowAt(p.pos)) {
        recordSkip_ |= bit;
        return;
    }
    if (!down && (recordSkip_ & bit)) {
        recordSkip_ &= ~bit;
        return;
    }
    recorder_.button(static_cast<int>(plain), down, roundi(p.pos.x), roundi(p.pos.y), nowMs());
    if (recorder_.full()) finishRecording();
}

void Engine::Impl::recordMove(Pointer& p) {
    if (recordingPointer_ == p.id) recorder_.move(roundi(p.pos.x), roundi(p.pos.y), nowMs());
}

void Engine::Impl::recordWheel(Pointer& p, int delta, bool horizontal) {
    if (recordingPointer_ != p.id || ownWindowAt(p.pos)) return;
    recorder_.wheel(delta, horizontal, roundi(p.pos.x), roundi(p.pos.y), nowMs());
}

void Engine::Impl::publishMacroState() {
    MacroState s;
    for (const auto& [id, p] : pointers_) {
        if (p->run == Pointer::Run::AutoClick) s.autoClicking.push_back(p->key);
        else if (p->run == Pointer::Run::Macro) s.macros.push_back({p->key, p->runMacro});
    }
    if (recordingPointer_ != 0) s.recording = recordingKey_;
    {
        std::lock_guard<std::mutex> lock(statusMutex_);
        macroState_ = std::move(s);
    }
    if (ui_) PostMessageW(ui_, WM_MM_MACRO_STATE, 0, 0);
}

}  // namespace mm
