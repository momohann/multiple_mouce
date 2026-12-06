// Keeping every click with the pointer it belongs to.
//
// The real Windows cursor is shared: whichever pointer acts takes it. A press that
// reaches Windows without its pointer's position - the first press of a mouse that has
// not moved yet, a button another program sends, the pen driver's side button, a
// button Windows still holds from before - would land wherever another pointer or the
// pen left the real cursor. The rules are in core/ClickRouting; this applies them.
#include <algorithm>
#include <cmath>

#include "engine/EngineImpl.h"
#include "platform/InputHook.h"
#include "platform/Log.h"

namespace mm {

namespace {
int roundi(double v) { return static_cast<int>(std::lround(v)); }

constexpr USHORT kDownFlags[5] = {RI_MOUSE_BUTTON_1_DOWN, RI_MOUSE_BUTTON_2_DOWN, RI_MOUSE_BUTTON_3_DOWN,
                                  RI_MOUSE_BUTTON_4_DOWN, RI_MOUSE_BUTTON_5_DOWN};
constexpr USHORT kUpFlags[5] = {RI_MOUSE_BUTTON_1_UP, RI_MOUSE_BUTTON_2_UP, RI_MOUSE_BUTTON_3_UP, RI_MOUSE_BUTTON_4_UP,
                                RI_MOUSE_BUTTON_5_UP};

USHORT pressFlags() {
    USHORT f = RI_MOUSE_WHEEL | RI_MOUSE_HWHEEL;
    for (USHORT d : kDownFlags) f |= d;
    return f;
}
}  // namespace

// ====================================================================== mice without a pointer

void Engine::Impl::routeButtonsWithoutPointer(DeviceRuntime& d, const RAWMOUSE& m) {
    const USHORT f = m.usButtonFlags;
    if (!f) return;
    const uint64_t now = nowMs();

    // The buttons-only collection of a mouse (its macro / extra buttons interface)
    // belongs to that mouse's pointer, like the mouse's own buttons.
    const bool ofAMouse = d.info.motion != 0 ||
                          std::any_of(devices_.begin(), devices_.end(), [&](const auto& kv) {
                              const DeviceRuntime& o = *kv.second;
                              return &o != &d && o.group == d.group && o.info.kind == DeviceKind::Mouse &&
                                     o.info.motion != 0 && !isPenMouseCollection(o);
                          });
    if (ofAMouse) {
        // A mouse that has not moved since MultiMouse started. The real cursor is where
        // another pointer or the pen left it: a press there would be theirs.
        if (!(f & pressFlags())) return;  // the release of a press that went nowhere
        bool otherMice = std::any_of(pointers_.begin(), pointers_.end(),
                                     [](const auto& kv) { return !kv.second->digitizer; });
        bool penOrTouch = (lastPenTick_ != 0 && now - lastPenTick_ < click_routing::kPhysicalRecentMs) ||
                          touchMovedCursor(now);
        Pointer* p = pointerForDevice(d, -1, true);
        if (!p || !p->settings.enabled) return;
        if (otherMice || penOrTouch) {
            revealPointer(*p, now);
            return;
        }
        // The very first pointer: nobody else has had the real cursor, so the press
        // belongs where it is (where the new pointer starts).
        for (int b = 0; b < 5; ++b) {
            if (f & kDownFlags[b]) onButton(*p, b, true);
            if (f & kUpFlags[b]) onButton(*p, b, false);
        }
        if (f & RI_MOUSE_WHEEL) onWheel(*p, static_cast<short>(m.usButtonData), false);
        if (f & RI_MOUSE_HWHEEL) onWheel(*p, static_cast<short>(m.usButtonData), true);
        return;
    }

    // A collection with only buttons / a wheel (the extra buttons of a tablet or a
    // keyboard, a foot switch): it has no position of its own and acts for the pointer
    // in use - the mouse pointer used last, or the pen when that was used after it.
    Pointer* target = foreignTargetPointer(now, UINT64_MAX);
    for (int b = 0; b < 5; ++b) {
        if (f & kDownFlags[b]) foreignButton(b, true, target, false);
        if (f & kUpFlags[b]) foreignButton(b, false, nullptr, false);
    }
    if (f & RI_MOUSE_WHEEL) foreignWheel(static_cast<short>(m.usButtonData), false, target);
    if (f & RI_MOUSE_HWHEEL) foreignWheel(static_cast<short>(m.usButtonData), true, target);
}

void Engine::Impl::revealPointer(Pointer& p, uint64_t now) {
    (void)now;
    POINT cp{};
    GetCursorPos(&cp);
    std::vector<PointD> others;
    for (const auto& [id, q] : pointers_) {
        if (q.get() != &p && q->window && q->window->visible()) others.push_back(q->pos);
    }
    PointD at = click_routing::revealPosition(PointD{static_cast<double>(cp.x), static_cast<double>(cp.y)}, others,
                                              p.allowed, p.dpi / 96.0);
    at = confinePoint(at, at, p.allowed);
    placePointer(p, at);
    p.moved = false;
    uint64_t ms = std::max<uint64_t>(static_cast<uint64_t>(std::max(p.settings.highlight.durationMs, 0)), 900);
    startAnim(p, HighlightAnim::Locate, ms);
    markPointer(p, 2);
    logf("pointer %u (%s): pressed before it moved - shown at %d,%d, the press is not delivered", p.id, p.key.c_str(),
         roundi(at.x), roundi(at.y));
}

// ====================================================================== input from software

void Engine::Impl::onForeignMouse(UINT msg, DWORD data) {
    const uint64_t now = nowMs();
    const bool live = active_ && !yielding_;
    if (msg == WM_MOUSEWHEEL || msg == WM_MOUSEHWHEEL) {
        int delta = static_cast<short>(HIWORD(data));
        bool horizontal = msg == WM_MOUSEHWHEEL;
        if (!live) {
            injector_.wheel(delta, horizontal);
            return;
        }
        foreignWheel(delta, horizontal, foreignTargetPointer(now, click_routing::kPhysicalRecentMs));
        return;
    }
    bool down = false;
    int b = input_hook::buttonOfMessage(msg, data, &down);
    if (b < 0) return;
    if (!down) {
        foreignButton(b, false, nullptr, true);
        return;
    }
    if (!live) {
        // Paused in the meantime: on as it is.
        releaseForeign(b);
        injector_.button(static_cast<MouseButton>(b), true);
        foreignHeld_[b] = ForeignHold{ForeignRoute::Cursor, 0, static_cast<MouseButton>(b), true, 0};
        return;
    }
    Pointer* target = foreignTargetPointer(now, click_routing::kPhysicalRecentMs);
    if (foreignLogged_ < 50) {
        ++foreignLogged_;
        if (target) logf("software button %d: delivered for pointer %u", b, target->id);
        else logf("software button %d: delivered at the pen / real cursor", b);
    }
    foreignButton(b, true, target, true);
}

void Engine::Impl::foreignButton(int physical, bool down, Pointer* target, bool fromHook) {
    if (physical < 0 || physical >= kMouseButtonCount) return;
    releaseForeign(physical);  // a release; or a press whose release never came
    if (!down) return;
    const uint64_t now = nowMs();
    const MouseButton phys = static_cast<MouseButton>(physical);
    ForeignHold& h = foreignHeld_[physical];
    h = ForeignHold{};
    h.fromHook = fromHook;
    h.logical = phys;
    if (!target) {
        // The pen's (its driver's side button) or nobody's: at the pen, else at the real
        // cursor - but never into a mouse's held press.
        Pointer* o = findPointer(buttonOwner_);
        if (o && !o->digitizer && o->logicalDown != 0) {
            h.route = ForeignRoute::Dropped;
            return;
        }
        h.route = ForeignRoute::Cursor;
        if (Pointer* pen = activePenPointer(now)) {
            h.pointer = pen->id;
            injector_.buttonAt(phys, true, roundi(pen->pos.x), roundi(pen->pos.y));
        } else {
            injector_.button(phys, true);
        }
        return;
    }
    Pointer& p = *target;
    h.pointer = p.id;
    p.lastActivityTick = now;
    if (p.moved) arbitrateMove(p);
    if (!clickAllowed(p)) {
        h.route = ForeignRoute::Dropped;
        return;
    }
    // The button as the program sent it (it applied its own mapping already): no
    // mapping of this pointer on top.
    h.route = ForeignRoute::Pointer;
    h.logical = toPhysicalInjected(phys);
    p.foreignDown |= buttonBit(h.logical);
    pressLogical(p, h.logical);
}

void Engine::Impl::releaseForeign(int physical) {
    if (physical < 0 || physical >= kMouseButtonCount) return;
    const ForeignHold h = foreignHeld_[physical];
    foreignHeld_[physical] = ForeignHold{};
    const MouseButton phys = static_cast<MouseButton>(physical);
    switch (h.route) {
        case ForeignRoute::Pointer:
            if (Pointer* p = findPointer(h.pointer)) {
                p->foreignDown &= ~buttonBit(h.logical);
                releaseLogical(*p, h.logical);
            }
            break;
        case ForeignRoute::Cursor:
            if (Pointer* pen = findPointer(h.pointer)) {
                injector_.buttonAt(phys, false, roundi(pen->pos.x), roundi(pen->pos.y));
            } else {
                injector_.button(phys, false);
            }
            break;
        case ForeignRoute::None:
        case ForeignRoute::Dropped:
            break;
    }
}

void Engine::Impl::releaseForeignAll() {
    for (int b = 0; b < kMouseButtonCount; ++b) releaseForeign(b);
}

void Engine::Impl::foreignWheel(int delta, bool horizontal, Pointer* target) {
    if (delta == 0) return;
    const uint64_t now = nowMs();
    if (!target) {
        Pointer* o = findPointer(buttonOwner_);
        bool mouseHolds = o && !o->digitizer && o->logicalDown != 0;
        if (Pointer* pen = activePenPointer(now)) {
            int x = roundi(pen->pos.x);
            int y = roundi(pen->pos.y);
            if (mouseHolds) Injector::postWheel(x, y, delta, horizontal);
            else injector_.wheelAt(delta, horizontal, x, y);
        } else if (!mouseHolds) {
            injector_.wheel(delta, horizontal);
        }
        return;
    }
    if (viewOnlyHere(*target)) return;
    target->lastActivityTick = now;
    if (target->moved) arbitrateMove(*target);
    deliverWheel(*target, delta, horizontal, target->pos);
}

Pointer* Engine::Impl::foreignTargetPointer(uint64_t now, uint64_t maxAgeMs) {
    std::vector<click_routing::Candidate> mice;
    for (const auto& [id, p] : pointers_) {
        if (p->digitizer || p->kind == DeviceKind::Synthetic || p->detached || !p->settings.enabled) continue;
        mice.push_back({id, p->lastActivityTick});
    }
    return findPointer(click_routing::foreignTarget(mice, lastPenIntentTick_, now, maxAgeMs));
}

Pointer* Engine::Impl::activePenPointer(uint64_t now) {
    Pointer* best = nullptr;
    uint64_t bestTick = 0;
    for (auto& [id, p] : pointers_) {
        if (p->kind != DeviceKind::Pen || !p->digitizer || !p->present) continue;
        uint64_t t = std::max(p->lastHidTick, p->nativeTick);
        if (t > bestTick) {
            best = p.get();
            bestTick = t;
        }
    }
    if (!best || now - bestTick > click_routing::kPenRecentMs) return nullptr;
    return best;
}

// "Software as a pointer": input without a device is a pointer of its own - except a
// press another program sends for a mouse (it moved nothing, and a mouse was used after
// the software pointer). Returns the button flags that stay with the software pointer.
USHORT Engine::Impl::routeForeignRaw(const RAWMOUSE& m, uint64_t now) {
    const USHORT f = m.usButtonFlags;
    USHORT rest = f;
    for (int b = 0; b < 5; ++b) {
        const ForeignHold& h = foreignHeld_[b];
        if ((f & kUpFlags[b]) && h.route != ForeignRoute::None && !h.fromHook) {
            releaseForeign(b);
            rest = static_cast<USHORT>(rest & ~kUpFlags[b]);
        }
    }
    if (!(f & pressFlags())) return rest;
    click_routing::ForeignInput in;
    in.now = now;
    in.lastForeignMove = lastForeignMoveTick_;
    in.lastPhysical = input_hook::lastPhysicalTick();
    in.lastPenOrTouch = std::max({lastPenTick_, input_hook::lastTouchPromotedTick(), lastTouchTick_, injector_.lastTouchTick()});
    POINT cp{};
    in.cursorAtOurs = GetCursorPos(&cp) && injector_.cursorAt(cp.x, cp.y);
    if (!click_routing::redirectForeign(in)) return rest;
    Pointer* target = foreignTargetPointer(now, click_routing::kPhysicalRecentMs);
    if (!target) return rest;
    if (Pointer* own = pointerForDevice(*syntheticDevice(), -1, false); own && own->lastActivityTick >= target->lastActivityTick) {
        return rest;
    }
    for (int b = 0; b < 5; ++b) {
        if (f & kDownFlags[b]) {
            foreignButton(b, true, target, false);
            rest = static_cast<USHORT>(rest & ~kDownFlags[b]);
        }
    }
    if (f & RI_MOUSE_WHEEL) {
        foreignWheel(static_cast<short>(m.usButtonData), false, target);
        rest = static_cast<USHORT>(rest & ~RI_MOUSE_WHEEL);
    }
    if (f & RI_MOUSE_HWHEEL) {
        foreignWheel(static_cast<short>(m.usButtonData), true, target);
        rest = static_cast<USHORT>(rest & ~RI_MOUSE_HWHEEL);
    }
    return rest;
}

void Engine::Impl::notePenIntent(PointD at, bool pressed, uint64_t now) {
    if (!pressed && std::hypot(at.x - penIntentAt_.x, at.y - penIntentAt_.y) < 4.0) return;
    penIntentAt_ = at;
    lastPenIntentTick_ = now;
}

void Engine::Impl::updateForeignRedirect() {
    input_hook::setRedirectForeign(active_ && !yielding_ && !config_.global.syntheticAsPointer);
}

// ====================================================================== the hook and the real buttons

void Engine::Impl::checkHookHealth(uint64_t now) {
    if (!active_ || yielding_ || !input_hook::isBlocking()) {
        hookHealth_ = {};
        return;
    }
    if (!click_routing::hookLost(hookHealth_, input_hook::eventsSeen(), rawPhysicalCount_)) return;
    if (now - lastHookReinstall_ > 10000) hookTrouble_ = 0;
    lastHookReinstall_ = now;
    ++hookTrouble_;
    logf("input hook: Raw Input reports %llu mouse events, the hook saw %llu - installing it again (%d)",
         static_cast<unsigned long long>(hookHealth_.lastRaw), static_cast<unsigned long long>(hookHealth_.lastHook),
         hookTrouble_);
    input_hook::reinstall();
    // Installing it again does not help (seen nothing at all, again and again): every
    // click of a mouse would also reach the windows where the real cursor is. Back to
    // the normal mouse rather than clicks in the wrong places.
    if (hookTrouble_ >= 6 && hookHealth_.lastHook == 0) {
        hookBroken_ = true;
        logf("input hook keeps getting lost - pausing so that no click goes astray");
        deactivate();
        if (ui_) PostMessageW(ui_, WM_MM_NOTIFY, static_cast<WPARAM>(NotifyCode::HookLost), 0);
    }
}

void Engine::Impl::sweepStaleButtons(uint64_t now) {
    (void)now;
    if (!active_ || yielding_) return;
    // A press the hook handed over whose release could not be handed over.
    const unsigned redirected = input_hook::redirectedHeld();
    for (int b = 0; b < kMouseButtonCount; ++b) {
        ForeignHold& h = foreignHeld_[b];
        if (h.route == ForeignRoute::None || !h.fromHook || (redirected & (1u << b))) {
            h.staleTicks = 0;
            continue;
        }
        if (++h.staleTicks < 2) continue;
        logf("software press of button %d: its release never came - released", b);
        releaseForeign(b);
    }
    if (buttonOwner_ != 0) {
        Pointer* o = findPointer(buttonOwner_);
        if (!o || o->logicalDown == 0) {
            buttonOwner_ = 0;
            updatePromotionBlock();
        }
    }
    // A pointer holding a button of the real cursor (or a touch contact) although
    // nothing presses it any more: it would keep every other pointer from clicking, and
    // Windows would keep sending clicks to the window it pressed on.
    for (auto& [id, p] : pointers_) {
        bool holds = p->logicalDown != 0 || p->touchContact >= 0;
        bool pressed = p->physicalDown != 0 || p->foreignDown != 0 || p->clickLocked;
        if (!holds || pressed) {
            p->staleTicks = 0;
            continue;
        }
        if (++p->staleTicks < 2) continue;
        p->staleTicks = 0;
        logf("pointer %u: buttons %#x held with nothing pressed - released", id, p->logicalDown);
        for (int i = 0; i < kMouseButtonCount; ++i) {
            auto mb = static_cast<MouseButton>(i);
            if (p->logicalDown & buttonBit(mb)) releaseLogical(*p, mb);
        }
        if (p->touchContact >= 0) releaseLogical(*p, MouseButton::Left);
    }
}

void Engine::Impl::releaseStaleSystemButton(MouseButton physical, int x, int y) {
    const uint32_t bit = buttonBit(physical);
    click_routing::ButtonState s;
    s.systemDown = systemButtonDown(physical);
    if (!s.systemDown) return;
    s.othersHold = (input_hook::othersHeld() & bit) != 0;
    s.pointerHolds = (penDriverHeld_ & bit) != 0 ||
                     foreignHeld_[static_cast<int>(physical)].route == ForeignRoute::Cursor;
    for (const auto& [id, p] : pointers_) {
        for (int i = 0; i < kMouseButtonCount && !s.pointerHolds; ++i) {
            auto mb = static_cast<MouseButton>(i);
            if ((p->logicalDown & buttonBit(mb)) && toPhysicalInjected(mb) == physical) s.pointerHolds = true;
        }
    }
    if (!click_routing::staleSystemButton(s)) return;
    logf("button %d of the real cursor was held with nothing pressing it - released before the press",
         static_cast<int>(physical));
    injector_.buttonAt(physical, false, x, y);
}

}  // namespace mm
