// Pointer movement, real-mouse arbitration and visuals.
#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "core/Lang.h"
#include "engine/EngineImpl.h"
#include "platform/CursorImages.h"
#include "platform/InputHook.h"
#include "platform/AppWindows.h"
#include "platform/Log.h"
#include "platform/SystemCursor.h"

#ifndef CURSOR_SUPPRESSED
#define CURSOR_SUPPRESSED 0x00000002
#endif

namespace mm {

namespace {
int roundi(double v) { return static_cast<int>(std::lround(v)); }

constexpr const char* kNativePenGroup = "native-pen";
bool isNativePen(const Pointer& p) { return p.group == kNativePenGroup; }

bool isModifierKey(USHORT vk) {
    switch (vk) {
        case VK_SHIFT: case VK_CONTROL: case VK_MENU: case VK_LWIN: case VK_RWIN:
        case VK_LSHIFT: case VK_RSHIFT: case VK_LCONTROL: case VK_RCONTROL: case VK_LMENU: case VK_RMENU:
        case VK_CAPITAL: case VK_NUMLOCK: case VK_SCROLL:
            return true;
        default:
            return false;
    }
}
// Keys that type text. Enter, Tab, Esc, arrows, function keys, shortcuts and the
// like do not count as "typing" for hide-while-typing (Windows itself hides the
// pointer on any key, which is what made it vanish on Enter).
bool isTypingKey(USHORT vk) {
    if (vk == VK_SPACE || vk == VK_BACK) return true;
    if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z')) return true;
    if (vk >= VK_NUMPAD0 && vk <= VK_DIVIDE) return true;
    if ((vk >= VK_OEM_1 && vk <= VK_OEM_3) || (vk >= VK_OEM_4 && vk <= VK_OEM_8) || vk == VK_OEM_102) return true;
    return false;
}

// True when the foreground window has a text caret, i.e. the user is typing into a
// text field rather than e.g. pressing keys in a game or a file list.
bool foregroundHasCaret() {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    GUITHREADINFO gti{};
    gti.cbSize = sizeof(gti);
    if (!GetGUIThreadInfo(GetWindowThreadProcessId(fg, nullptr), &gti)) return false;
    return gti.hwndCaret != nullptr || (gti.flags & GUI_CARETBLINKING) != 0;
}
}  // namespace

// ====================================================================== settings

PointerSettings Engine::Impl::settingsFor(const std::string& key, DeviceKind kind, const std::string& product) {
    auto it = config_.pointers.find(key);
    if (it != config_.pointers.end()) {
        PointerSettings s = it->second;
        if (s.product != product || s.kind != kind) {
            // Keep the informational fields current.
            s.product = product;
            s.kind = kind;
            config_.pointers[key] = s;
            store_.modify([&](AppConfig& c) {
                auto& e = c.pointers[key];
                e.product = product;
                e.kind = kind;
            }, hwnd_);
        }
        return s;
    }
    int index = static_cast<int>(config_.pointers.size());
    PointerSettings s = makeDefaultPointer(index, kind, product);
    config_.pointers[key] = s;
    store_.modify([&](AppConfig& c) {
        if (!c.pointers.count(key)) c.pointers[key] = s;
    }, hwnd_);
    logf("new pointer settings for %s", key.c_str());
    return s;
}

std::vector<RectI> Engine::Impl::allowedRects(const PointerSettings& s) const {
    std::vector<RectI> rects;
    // Limits lifted from the tray menu, or while the settings window is open: every display.
    if (!limitsLifted()) for (const auto& id : s.display.monitors) {
        if (const MonitorInfo* m = findMonitorById(monitors_, id)) rects.push_back(m->rect);
    }
    if (rects.empty()) {
        for (const auto& m : monitors_) rects.push_back(m.rect);
    }
    return rects;
}

namespace {
bool sameTarget(const WindowTargetSettings& a, const WindowTargetSettings& b) {
    return a.mode == b.mode && a.process == b.process && a.titleContains == b.titleContains &&
           a.tabContains == b.tabContains;
}
}  // namespace

void Engine::Impl::refreshAllowed(Pointer& p) {
    std::vector<RectI> rects = allowedRects(p.settings);
    if (p.windowConfined && !p.windowRect.empty() && !p.digitizer && !limitsLifted()) {
        // Fixed window: the part of the allowed displays covered by the window.
        std::vector<RectI> clipped;
        for (const auto& r : rects) {
            RectI c{std::max(r.left, p.windowRect.left), std::max(r.top, p.windowRect.top),
                    std::min(r.right, p.windowRect.right), std::min(r.bottom, p.windowRect.bottom)};
            if (!c.empty()) clipped.push_back(c);
        }
        if (!clipped.empty()) rects = std::move(clipped);
    }
    p.allowed = std::move(rects);
    PointD c = confinePoint(p.pos, p.pos, p.allowed);
    if (!p.digitizer && (c.x != p.pos.x || c.y != p.pos.y)) setPosition(p, c);
}

void Engine::Impl::applySettings(Pointer& p, const PointerSettings& s) {
    bool trailsBefore = p.mouse.trails > 1;
    bool targetChanged = !sameTarget(p.settings.target, s.target);
    // A running macro is known by its index; macros before it may have been deleted
    // or added, or it may have been edited or deleted itself.
    MacroDef runningMacro;
    const bool macroRunning = p.run == Pointer::Run::Macro && p.runMacro >= 0 &&
                              p.runMacro < static_cast<int>(p.settings.macro.macros.size());
    if (macroRunning) runningMacro = p.settings.macro.macros[static_cast<size_t>(p.runMacro)];
    p.settings = s;
    if (macroRunning) {
        int found = -1;
        const auto& list = p.settings.macro.macros;
        for (size_t i = 0; i < list.size() && found < 0; ++i) {
            if (list[i].name == runningMacro.name && list[i].script == runningMacro.script) found = static_cast<int>(i);
        }
        if (found < 0) {
            stopRun(p, "the macro was changed or deleted");
        } else if (found != p.runMacro) {
            p.runMacro = found;
            publishMacroState();
        }
    } else if (p.run == Pointer::Run::Macro) {
        stopRun(p, "the macro was deleted");
    }
    for (auto& img : p.settings.appearance.images) {
        // Secure desktop: only images copied into the protected folder are drawn.
        if (!img.empty() && !imageAllowed(img.path)) img = CursorImage{};
    }
    p.mouse = resolve(s.windows, guard_.original());
    p.motion.movement = s.movement;
    // A curve drawn with the curve editor counts only while that feature is on.
    if (p.motion.movement.mode == MovementMode::Curve && !on(Feature::CurveEditor)) {
        p.motion.movement.mode = MovementMode::Windows;
    }
    p.motion.pointerSpeed = p.mouse.pointerSpeed;
    p.motion.enhancePrecision = p.mouse.enhancePrecision;
    p.motion.curve = curve_;
    p.motion.screenDpi = systemDpi_;
    if (targetChanged) {
        p.lastWindowSearch = 0;
        p.tabSettledTitle.clear();
        p.windowFound = true;
        if (s.target.mode == WindowTargetMode::Fixed) {
            p.usingWnd = nullptr;
            p.usingText.clear();
            if (active_) updateWindowTargets();
        } else {
            p.windowConfined = false;
            p.windowRect = {};
            publishPointerInfo();
        }
    }
    if (!s.target.confine || s.target.mode != WindowTargetMode::Fixed) {
        p.windowConfined = false;
        p.windowRect = {};
    }
    refreshAllowed(p);
    if (!p.mouse.clickLock && p.clickLocked) {
        p.clickLocked = false;
        p.releaseOnNextUp = false;
        releaseLogical(p, MouseButton::Left);
    }
    if (p.window) {
        int trails = p.mouse.trails > 1 ? p.mouse.trails - 1 : 0;
        p.window->setTrailCount(trails);
        if (!trailsBefore || trails == 0) p.trail.clear();
        p.window->setExcludeFromCapture(on(Feature::CaptureHide) && s.appearance.hideInCapture);
    }
    // Visual refresh only: flagging the pointer as moved would run the hover
    // arbitration for every pointer and pull the real cursor over to another pointer
    // (e.g. in the middle of dragging a slider in the settings window).
    p.visualDirty = true;
    updateVisibility(p);
    ensureAnimTimer();
}

// ====================================================================== pointer objects

Pointer* Engine::Impl::findPointer(uint32_t id) {
    if (id == 0) return nullptr;
    auto it = pointers_.find(id);
    return it == pointers_.end() ? nullptr : it->second.get();
}

// One pointer per physical device (group): the collections of a pen display or a
// gaming mouse share it. Mouse-class collections and digitizer collections of the
// same device still get separate pointers (they behave differently).
Pointer* Engine::Impl::pointerForDevice(DeviceRuntime& d, int slot, bool create) {
    bool synthetic = d.info.kind == DeviceKind::Synthetic;
    bool digitizer = isDigitizer(d.info.kind);
    for (auto& [id, p] : pointers_) {
        if (synthetic) {
            if (p->kind == DeviceKind::Synthetic) return p.get();
            continue;
        }
        if (p->kind == DeviceKind::Synthetic || p->group != d.group || p->digitizer != digitizer || p->slot != slot) continue;
        if (digitizer && p->kind != d.info.kind) continue;  // pen and touch of one display
        if (p->device != d.info.handle && p->device != nullptr) {
            // Input now arrives through this collection.
            p->device = d.info.handle;
        }
        if (p->detached) {
            p->detached = false;
            p->device = d.info.handle;
            logf("pointer %u: device back", p->id);
            updateVisibility(*p);
            publishStatuses();
        }
        return p.get();
    }
    if (!synthetic) {
        // A device that came back under another group (Windows did not report its
        // container this time) is still the same device: same settings key.
        std::string base = groupConfigKey(d);
        std::string key = slot >= 0 ? makeSlotKey(base, slot) : base;
        for (auto& [id, p] : pointers_) {
            if (!p->detached || p->key != key || p->digitizer != digitizer || p->slot != slot) continue;
            if (digitizer && p->kind != d.info.kind) continue;
            p->detached = false;
            p->group = d.group;
            p->device = d.info.handle;
            logf("pointer %u: device back (new group %s)", p->id, d.group.c_str());
            updateVisibility(*p);
            publishStatuses();
            return p.get();
        }
    }
    if (!create) return nullptr;

    auto p = std::make_unique<Pointer>();
    p->id = nextPointerId_++;
    p->device = d.info.handle;
    p->group = d.group;
    p->slot = slot;
    p->kind = d.info.kind == DeviceKind::Mouse && d.absolute ? DeviceKind::AbsoluteMouse : d.info.kind;
    p->digitizer = digitizer;
    std::string base = synthetic ? d.configKey : groupConfigKey(d);
    p->key = slot >= 0 ? makeSlotKey(base, slot) : base;
    PointerSettings s = settingsFor(p->key, p->kind, d.info.product);

    // Start where the real cursor is so the first pointer continues seamlessly.
    POINT cp{};
    GetCursorPos(&cp);
    p->pos = {static_cast<double>(cp.x), static_cast<double>(cp.y)};
    if (const MonitorInfo* m = monitorAt(monitors_, p->pos.x, p->pos.y)) p->dpi = m->dpi;
    // A pen / touch pointer appears once its own position is known: created at the
    // real cursor, it would flash over the mouse pointer that holds it.
    if (digitizer) p->present = false;
    p->window = std::make_unique<CursorWindow>();
    p->window->create();
    Pointer* raw = p.get();
    pointers_[p->id] = std::move(p);
    applySettings(*raw, s);
    raw->pos = confinePoint(raw->pos, raw->pos, raw->allowed);
    raw->lastMoveTick = nowMs();
    logf("pointer %u created for %s (%s)", raw->id, raw->key.c_str(), toString(raw->kind));
    publishStatuses();
    publishPointerInfo();
    return raw;
}

void Engine::Impl::detachPointer(Pointer& p) {
    if (p.detached) return;
    stopRun(p, "device gone");
    if (recordingPointer_ == p.id) finishRecording();
    p.dragLocked = false;
    p.precisionHeld = 0;
    for (int b = 0; b < static_cast<int>(MouseButton::Count); ++b) {
        if (p.logicalDown & buttonBit(static_cast<MouseButton>(b))) {
            injector_.button(toPhysicalInjected(static_cast<MouseButton>(b)), false);
        }
    }
    p.logicalDown = 0;
    p.physicalDown = 0;
    p.droppedDown = 0;
    p.clickLocked = false;
    p.releaseOnNextUp = false;
    if (p.touchContact >= 0) injector_.touchUp(p.touchContact);
    p.touchContact = -1;
    if (p.autoscroll) stopAutoscroll(p);
    if (buttonOwner_ == p.id) buttonOwner_ = 0;
    if (hoverOwner_ == p.id) hoverOwner_ = 0;
    if (priorityPointer_ == p.id) priorityPointer_ = 0;
    if (lockOwner_ == p.id) lockOwner_ = 0;
    p.device = nullptr;
    p.detached = true;
    if (p.digitizer) penGone(p);
    updatePromotionBlock();
    updateVisibility(p);
    logf("pointer %u: device gone, kept for its return", p.id);
}

void Engine::Impl::removePointer(uint32_t id) {
    Pointer* p = findPointer(id);
    if (!p) return;
    stopRun(*p, "pointer removed");
    if (recordingPointer_ == id) finishRecording();
    // Release anything it still holds.
    for (int b = 0; b < static_cast<int>(MouseButton::Count); ++b) {
        if (p->logicalDown & buttonBit(static_cast<MouseButton>(b))) {
            injector_.button(toPhysicalInjected(static_cast<MouseButton>(b)), false);
        }
    }
    if (p->touchContact >= 0) injector_.touchUp(p->touchContact);
    if (buttonOwner_ == id) buttonOwner_ = 0;
    if (hoverOwner_ == id) hoverOwner_ = 0;
    if (priorityPointer_ == id) priorityPointer_ = 0;
    if (lockOwner_ == id) lockOwner_ = 0;
    if (drawnOwner_ == id) drawnOwner_ = 0;
    pointers_.erase(id);
    updateMacroTimer();
    publishStatuses();
    publishPointerInfo();
}

// ====================================================================== input

void Engine::Impl::onMouse(DeviceRuntime& d, const RAWMOUSE& m) {
    bool absolute = (m.usFlags & MOUSE_MOVE_ABSOLUTE) != 0;
    bool hasMove = absolute || m.lLastX != 0 || m.lLastY != 0;
    if (!hasMove && m.usButtonFlags == 0) return;
    if (absolute && !d.absolute) {
        d.absolute = true;
        publishStatuses();
    }
    if (m.usButtonFlags & (RI_MOUSE_BUTTON_1_DOWN | RI_MOUSE_BUTTON_2_DOWN | RI_MOUSE_BUTTON_3_DOWN |
                           RI_MOUSE_BUTTON_4_DOWN | RI_MOUSE_BUTTON_5_DOWN | RI_MOUSE_WHEEL | RI_MOUSE_HWHEEL)) {
        ctrlTap_ = false;  // Ctrl+click / Ctrl+wheel is not a "show location" tap
    }
    // The mouse collection of a pen tablet / pen display moves and clicks for the pen.
    if (isPenMouseCollection(d)) {
        onPenDriverMouse(m, input_hook::isBlocking());
        return;
    }
    // A collection that only ever sends buttons or the wheel (the side / macro
    // buttons of a pen or tablet, a keyboard's mouse keys...) gets no pointer of its
    // own: it acts on the pointer the user is working with.
    Pointer* p = pointerForDevice(d, -1, hasMove);
    if (!p) {
        routeButtonsWithoutPointer(d, m);
        return;
    }
    if (!p->settings.enabled) return;

    if (absolute) {
        RectI target;
        const MonitorInfo* mon = p->settings.display.absoluteMonitor.empty()
                                     ? nullptr
                                     : findMonitorById(monitors_, p->settings.display.absoluteMonitor);
        if (mon) target = mon->rect;
        else if (m.usFlags & MOUSE_VIRTUAL_DESKTOP) target = virtualScreen_;
        else if (const MonitorInfo* prim = primaryMonitor(monitors_)) target = prim->rect;
        else target = virtualScreen_;
        PointD np = mapAbsolute(m.lLastX, m.lLastY, target);
        setPosition(*p, confinePoint(p->pos, np, p->allowed));
    } else if (hasMove) {
        PointD delta = computeMotion(m.lLastX, m.lLastY, p->motion);
        if (p->precisionHeld) {
            // "Precision" button held: slower, for exact positioning.
            double f = std::clamp(p->settings.macro.precisionPercent, 5, 100) / 100.0;
            delta.x *= f;
            delta.y *= f;
        }
        macroMouseMoved(*p, delta);
        moveRelative(*p, delta);
    }

    USHORT f = m.usButtonFlags;
    if (f) {
        // Deliver pending movement first so the press happens at the right place.
        if (p->moved) arbitrateMove(*p);
        static const USHORT kDown[5] = {RI_MOUSE_BUTTON_1_DOWN, RI_MOUSE_BUTTON_2_DOWN, RI_MOUSE_BUTTON_3_DOWN,
                                        RI_MOUSE_BUTTON_4_DOWN, RI_MOUSE_BUTTON_5_DOWN};
        static const USHORT kUp[5] = {RI_MOUSE_BUTTON_1_UP, RI_MOUSE_BUTTON_2_UP, RI_MOUSE_BUTTON_3_UP,
                                      RI_MOUSE_BUTTON_4_UP, RI_MOUSE_BUTTON_5_UP};
        for (int b = 0; b < 5; ++b) {
            if (f & kDown[b]) onButton(*p, b, true);
            if (f & kUp[b]) onButton(*p, b, false);
        }
        if (f & RI_MOUSE_WHEEL) onWheel(*p, static_cast<short>(m.usButtonData), false);
        if (f & RI_MOUSE_HWHEEL) onWheel(*p, static_cast<short>(m.usButtonData), true);
    }
}

void Engine::Impl::onDigitizer(DeviceRuntime& d, const std::vector<DigitizerContact>& contacts) {
    uint64_t now = nowMs();
    bool changed = false;
    if (d.reportsLogged < 3) {
        ++d.reportsLogged;
        logf("digitizer report from %s: %zu contacts%s", d.info.product.c_str(), contacts.size(),
             contacts.empty() ? "" : (contacts[0].inRange ? " (in range)" : " (out of range)"));
    }
    if (d.info.kind == DeviceKind::Pen && !contacts.empty()) {
        lastPenTick_ = now;
        input_hook::notePenActivity();
        if (!penActive_) updatePenState(now);
    }
    if (d.info.kind == DeviceKind::Touchscreen &&
        std::any_of(contacts.begin(), contacts.end(), [](const DigitizerContact& c) { return c.tip; })) {
        lastTouchTick_ = now;
    }
    for (const auto& c : contacts) {
        bool present = d.info.kind == DeviceKind::Pen ? c.inRange : c.tip;
        auto it = d.contacts.find(c.id);
        if (!present) {
            if (it != d.contacts.end()) {
                if (Pointer* p = pointerForDevice(d, it->second.slot, false)) penGone(*p);
                d.contacts.erase(it);
                changed = true;
            }
            continue;
        }
        if (it == d.contacts.end() && d.info.kind == DeviceKind::Pen) {
            // A pen has one pointer: the eraser end or a barrel / macro button can
            // report under another contact id, which must not become a new pointer.
            if (!d.contacts.empty()) {
                DeviceRuntime::Contact keep = d.contacts.begin()->second;
                d.contacts.clear();
                it = d.contacts.emplace(c.id, DeviceRuntime::Contact{keep.slot, now}).first;
            } else {
                it = d.contacts.emplace(c.id, DeviceRuntime::Contact{0, now}).first;
                changed = true;
            }
        }
        if (it == d.contacts.end()) {
            int slot = 0;
            while (std::any_of(d.contacts.begin(), d.contacts.end(),
                               [&](const auto& kv) { return kv.second.slot == slot; })) {
                ++slot;
            }
            it = d.contacts.emplace(c.id, DeviceRuntime::Contact{slot, now}).first;
            changed = true;
        }
        it->second.lastSeen = now;
        if (touchFiltered(d, it->second.slot, now)) {
            // Extra fingers / the palm while the pen is in use: no pointer.
            if (Pointer* hidden = pointerForDevice(d, it->second.slot, false); hidden && hidden->present) {
                hidden->present = false;
                hidden->digitizerTip = false;
                updateVisibility(*hidden);
            }
            continue;
        }
        Pointer* p = pointerForDevice(d, it->second.slot, true);
        if (!p) continue;
        RectI target = d.targetValid ? d.windowsTarget : RectI{};
        if (const MonitorInfo* mon = p->settings.display.absoluteMonitor.empty()
                                         ? nullptr
                                         : findMonitorById(monitors_, p->settings.display.absoluteMonitor)) {
            target = mon->rect;
        }
        if (target.empty()) {
            const MonitorInfo* prim = primaryMonitor(monitors_);
            target = prim ? prim->rect : virtualScreen_;
        }
        PointD np{target.left + c.x * (target.width() - 1), target.top + c.y * (target.height() - 1)};
        bool wasPresent = p->present;
        p->present = true;
        p->lastHidTick = now;
        setPosition(*p, np);
        if (d.info.kind == DeviceKind::Pen) {
            notePenHover(*p, c.tip, now);
            notePenIntent(np, c.tip || c.barrel, now);
        }
        if (c.tip && !p->digitizerTip) {
            onPointerClick(*p);  // pen / finger touched a window
            p->pressPos = np;
        }
        if (!c.tip && p->dragging) {
            p->dragging = false;
            p->visualDirty = true;
        }
        bool tipChanged = p->digitizerTip != c.tip;
        p->digitizerTip = c.tip;
        if (d.info.kind == DeviceKind::Pen) {
            double pressure = c.tip ? c.pressure : -1.0;
            bool eraserChanged = p->eraser != c.eraser;
            p->pressure = pressure;
            p->eraser = c.eraser;
            if (on(Feature::PenPressure)) {
                bool sized = p->settings.pen.pressureSize &&
                             (tipChanged || std::abs(pressure - p->pressureShown) >= 0.04);
                bool look = p->settings.pen.eraserLook && eraserChanged;
                if (sized || look) {
                    p->visualDirty = true;
                    if (p->window && p->window->visible()) renderPointer(*p);
                }
            }
        }
        if (!wasPresent) updateVisibility(*p);
    }
    if (changed) publishStatuses();
}

// A pen moved the real cursor through Windows Ink (pen-promoted mouse input). Pens
// whose own reports we can read are drawn from those; for the others (vendor drivers,
// pens we cannot parse) the pointer follows the real cursor.
void Engine::Impl::onNativePen(int x, int y) {
    if (!active_ || yielding_) return;
    uint64_t now = nowMs();
    for (auto& [id, p] : pointers_) {
        if (p->digitizer && !isNativePen(*p) && p->kind == DeviceKind::Pen && p->present && now - p->lastHidTick < 500) {
            return;
        }
    }
    Pointer* p = nativePenPointer(true);
    if (!p) return;
    bool wasPresent = p->present;
    p->present = true;
    p->nativeTick = now;
    lastPenTick_ = now;
    input_hook::notePenActivity();
    if (!penActive_) updatePenState(now);
    setPosition(*p, PointD{static_cast<double>(x), static_cast<double>(y)});
    notePenIntent(p->pos, penTipDown_, now);
    notePenHover(*p, penTipDown_, now);
    if (!wasPresent) {
        updateVisibility(*p);
        publishStatuses();
    }
    // The pen moved the real cursor: the next injected move must not be skipped.
    injector_.invalidatePosition();
}

bool Engine::Impl::penPossible() const {
    if (nativePen_) return true;
    if (systemHasPen_) return true;
    for (const auto& [h, d] : devices_) {
        if (d->info.kind == DeviceKind::Pen) return true;
    }
    return false;
}

// Windows turns pen input into mouse input (which the hook sees) only for windows
// that do not handle WM_POINTER themselves - our own window, title bars, windows that
// are still loading. Over every other window the pen still moves the real cursor, so
// watch the cursor: a move that neither we nor a mouse made comes from the pen.
void Engine::Impl::pollPenCursor() {
    if (!active_ || yielding_) return;
    uint64_t now = nowMs();
    revealPens(now);
    POINT cp{};
    if (!GetCursorPos(&cp)) return;
    if (cp.x == lastPolledCursor_.x && cp.y == lastPolledCursor_.y) return;
    lastPolledCursor_ = cp;
    if (injector_.cursorAt(cp.x, cp.y)) return;           // where we put it
    if (now - injector_.lastMoveTick() < 80) return;     // our own move may still be landing
    if (now - lastForeignTick_ < 100) return;            // other software / touchpad moved it
    // Touch moves the real cursor as well: a finger on the screen, or the synthetic
    // touch a second mouse clicks with (that drew a pen pointer over the mouse pointer).
    if (touchMovedCursor(now)) return;
    // An application that confines the cursor (ClipCursor) stops our move at the edge.
    RECT clip{};
    if (GetClipCursor(&clip) && (clip.left > virtualScreen_.left || clip.top > virtualScreen_.top ||
                                 clip.right < virtualScreen_.right || clip.bottom < virtualScreen_.bottom)) {
        if (cp.x <= clip.left || cp.y <= clip.top || cp.x >= clip.right - 1 || cp.y >= clip.bottom - 1) return;
    }
    for (const auto& [id, p] : pointers_) {
        // A pen parsed from its own reports is drawn from those.
        if (p->digitizer && p->kind == DeviceKind::Pen && p->present && now - p->lastHidTick < 500) return;
    }
    // Only the pen: Windows stops drawing the cursor while the pen is used. A game
    // re-centering the cursor or a program moving it is not the pen.
    CURSORINFO ci{};
    ci.cbSize = sizeof(ci);
    bool suppressed = GetCursorInfo(&ci) && (ci.flags & CURSOR_SUPPRESSED) != 0;
    bool penSeen = penTipDown_ || now - input_hook::lastPenPromotedTick() < 2000;
    if (!suppressed && !penSeen) return;
    // A mouse holds a button of the real cursor: the pen (over a window that takes pen
    // input itself, which the hook cannot hold back) must not drag that press away -
    // the cursor goes straight back to the mouse.
    if (Pointer* o = findPointer(buttonOwner_); o && !o->digitizer && o->logicalDown != 0) {
        int x = roundi(o->pos.x);
        int y = roundi(o->pos.y);
        injector_.moveTo(x, y);
        lastPolledCursor_ = POINT{x, y};
        return;
    }
    onNativePen(cp.x, cp.y);
}

Pointer* Engine::Impl::nativePenPointer(bool create) {
    // A pen whose reports we read is drawn from those, but when its reports stop (or
    // before the first one) only the real cursor shows where it is. Both must move the
    // same pointer, or the pen turns into another pointer midway.
    DeviceRuntime* only = nullptr;
    int pens = 0;
    for (auto& [h, d] : devices_) {
        if (d->info.kind != DeviceKind::Pen || !d->digitizer) continue;
        if (only && only->group == d->group) continue;
        only = d.get();
        ++pens;
    }
    if (pens == 1) {
        if (nativePen_) {
            if (Pointer* old = pointerForDevice(*nativePen_, 0, false); old && old->present) penGone(*old);
        }
        return pointerForDevice(*only, 0, create);
    }
    return pointerForDevice(*nativePenDevice(), 0, create);
}

void Engine::Impl::penGone(Pointer& p) {
    p.penHoverStart = 0;
    p.penRevealed = false;
    p.digitizerTip = false;
    if (!p.present) return;
    p.present = false;
    updateVisibility(p);
}

namespace {
constexpr uint64_t kPenRevealMs = 150;        // hover before a pen pointer appears
constexpr uint64_t kPenRevealNativeMs = 250;  // tip often unknown through the real cursor
}  // namespace

// Windows shows nothing for a pen that taps quickly; neither do we. The pointer
// appears once the pen has hovered for a moment and stays until it leaves.
void Engine::Impl::notePenHover(Pointer& p, bool tip, uint64_t now) {
    if (tip) {
        p.penHoverStart = 0;
        return;
    }
    if (p.penHoverStart == 0) p.penHoverStart = now;
    if (!p.penRevealed) revealPens(now);
}

void Engine::Impl::revealPens(uint64_t now) {
    for (auto& [id, ptr] : pointers_) {
        Pointer& p = *ptr;
        if (p.kind != DeviceKind::Pen || !p.digitizer || p.penRevealed || !p.present || p.penHoverStart == 0) continue;
        bool hid = p.lastHidTick >= p.nativeTick;
        uint64_t last = std::max(p.lastHidTick, p.nativeTick);
        // Through the real cursor a pen that left keeps its last position: only a pen
        // that still moves counts as hovering.
        if (!hid && now - last > 120) continue;
        if (now - p.penHoverStart < (hid ? kPenRevealMs : kPenRevealNativeMs)) continue;
        p.penRevealed = true;
        updateVisibility(p);
    }
}

bool Engine::Impl::touchMovedCursor(uint64_t now) const {
    if (injector_.hasTouchContacts() || now - injector_.lastTouchTick() < 500) return true;
    if (now - input_hook::lastTouchPromotedTick() < 500) return true;
    return lastTouchTick_ != 0 && now - lastTouchTick_ < 500;
}

bool Engine::Impl::fromPenDriver(const RAWMOUSE& m, uint64_t now) const {
    if (!penPossible()) return false;
    // While the pen is in use, its side buttons ("right click", "double click") arrive
    // as input the pen's driver sends.
    if (penTipDown_ || (lastPenTick_ != 0 && now - lastPenTick_ < 1500)) return true;
    // Absolute positions without a device: a pen driver that moves the cursor itself
    // (Windows Ink turned off, or off for this application).
    return (m.usFlags & MOUSE_MOVE_ABSOLUTE) != 0;
}

const DeviceRuntime* Engine::Impl::penSibling(const DeviceRuntime& d) const {
    if (d.info.kind != DeviceKind::Mouse || d.group.empty()) return nullptr;
    for (const auto& [h, other] : devices_) {
        if (other.get() != &d && other->group == d.group && other->info.kind == DeviceKind::Pen) return other.get();
    }
    return nullptr;
}

void Engine::Impl::onPenDriverMouse(const RAWMOUSE& m, bool swallowed) {
    const uint64_t now = nowMs();
    // A mouse holds a button of the real cursor: the pen must not drag its press away
    // (pen input Windows makes into mouse input is held back the same way). Releases
    // of the pen's own presses still go through.
    bool mouseHolds = false;
    if (Pointer* o = findPointer(buttonOwner_); o && !o->digitizer && o->logicalDown != 0) mouseHolds = true;
    Pointer* pen = activePenPointer(now);
    bool absolute = (m.usFlags & MOUSE_MOVE_ABSOLUTE) != 0;
    bool hasMove = absolute || m.lLastX != 0 || m.lLastY != 0;
    if (hasMove && !mouseHolds) {
        PointD at;
        if (absolute) {
            RectI target = virtualScreen_;
            if (!(m.usFlags & MOUSE_VIRTUAL_DESKTOP)) {
                if (const MonitorInfo* prim = primaryMonitor(monitors_)) target = prim->rect;
            }
            at = mapAbsolute(m.lLastX, m.lLastY, target);
        } else {
            POINT cp{};
            GetCursorPos(&cp);
            at = PointD{static_cast<double>(cp.x), static_cast<double>(cp.y)};
            if (swallowed) {
                // From where the pen is - not from wherever a mouse left the real cursor.
                if (pen) at = pen->pos;
                at.x += m.lLastX;
                at.y += m.lLastY;
            }
        }
        int x = roundi(at.x);
        int y = roundi(at.y);
        if (swallowed && !injector_.cursorAt(x, y)) injector_.moveTo(x, y);
        lastPolledCursor_ = POINT{x, y};
        onNativePen(x, y);
        pen = activePenPointer(now);
    } else if (!hasMove) {
        lastPenTick_ = now;
        input_hook::notePenActivity();
    }
    if (!swallowed) return;
    static const USHORT kDown[5] = {RI_MOUSE_BUTTON_1_DOWN, RI_MOUSE_BUTTON_2_DOWN, RI_MOUSE_BUTTON_3_DOWN,
                                    RI_MOUSE_BUTTON_4_DOWN, RI_MOUSE_BUTTON_5_DOWN};
    static const USHORT kUp[5] = {RI_MOUSE_BUTTON_1_UP, RI_MOUSE_BUTTON_2_UP, RI_MOUSE_BUTTON_3_UP,
                                  RI_MOUSE_BUTTON_4_UP, RI_MOUSE_BUTTON_5_UP};
    USHORT f = m.usButtonFlags;
    if (!f) return;
    lastPenIntentTick_ = now;
    // The buttons are physical ones (the pen's own report): sent on unchanged, where the
    // pen is - in one event with the move, so they cannot land at another pointer.
    for (int b = 0; b < 5; ++b) {
        auto mb = static_cast<MouseButton>(b);
        uint32_t bit = 1u << b;
        if ((f & kDown[b]) && !mouseHolds && !(penDriverHeld_ & bit)) {
            if (pen) injector_.buttonAt(mb, true, roundi(pen->pos.x), roundi(pen->pos.y));
            else injector_.button(mb, true);
            penDriverHeld_ |= bit;
        }
        if ((f & kUp[b]) && (penDriverHeld_ & bit)) {
            if (pen) injector_.buttonAt(mb, false, roundi(pen->pos.x), roundi(pen->pos.y));
            else injector_.button(mb, false);
            penDriverHeld_ &= ~bit;
        }
    }
    if (mouseHolds) return;
    for (bool horizontal : {false, true}) {
        if (!(f & (horizontal ? RI_MOUSE_HWHEEL : RI_MOUSE_WHEEL))) continue;
        int delta = static_cast<short>(m.usButtonData);
        if (pen) injector_.wheelAt(delta, horizontal, roundi(pen->pos.x), roundi(pen->pos.y));
        else injector_.wheel(delta, horizontal);
    }
}

void Engine::Impl::expireContacts() {
    uint64_t now = nowMs();
    if (penTipDown_ && now - lastPenTick_ > 3000) penTipDown_ = false;  // missed the tip-up
    // A pen followed through the real cursor stays where the pen left it until a mouse
    // takes the real cursor elsewhere, or the pen's own reports take over.
    for (auto& [id, ptr] : pointers_) {
        Pointer& p = *ptr;
        if (p.kind != DeviceKind::Pen || !p.digitizer || !p.present || p.nativeTick == 0) continue;
        if (p.lastHidTick > p.nativeTick || now - p.nativeTick <= 300) continue;
        POINT cp{};
        bool away = GetCursorPos(&cp) && (std::abs(cp.x - roundi(p.pos.x)) > 2 || std::abs(cp.y - roundi(p.pos.y)) > 2);
        if (away) {
            penGone(p);
            publishStatuses();
        }
    }
    revealPens(now);
    for (auto& [h, d] : devices_) {
        bool changed = false;
        for (auto it = d->contacts.begin(); it != d->contacts.end();) {
            if (now - it->second.lastSeen > 300) {
                if (Pointer* p = pointerForDevice(*d, it->second.slot, false)) penGone(*p);
                it = d->contacts.erase(it);
                changed = true;
            } else {
                ++it;
            }
        }
        if (changed) publishStatuses();
    }
}

void Engine::Impl::onKeyboard(const RAWKEYBOARD& k) {
    bool up = (k.Flags & RI_KEY_BREAK) != 0;
    USHORT vk = k.VKey;
    uint64_t now = nowMs();
    if (!up && vk == VK_ESCAPE && annotating_) setAnnotating(false);
    if (vk == VK_CONTROL) {
        if (!up) {
            if (!ctrlDown_) {
                ctrlDown_ = true;
                ctrlTap_ = true;
                ctrlDownTick_ = now;
            }
        } else {
            if (ctrlDown_ && ctrlTap_ && now - ctrlDownTick_ < 600) triggerLocate();
            ctrlDown_ = false;
        }
        return;
    }
    if (up) return;
    ctrlTap_ = false;
    if (!active_ || isModifierKey(vk)) return;
    bool caret = foregroundHasCaret();
    if (caret) lastTypingTick_ = now;
    if (ctrlDown_ || GetKeyState(VK_MENU) < 0 || GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0) return;
    if (!isTypingKey(vk) || !caret) return;
    // "Hide pointer while typing" applies to the pointer that owns the real mouse.
    if (Pointer* p = findPointer(hoverOwner_)) {
        if (p->mouse.hideWhileTyping && !p->hiddenByTyping) {
            p->hiddenByTyping = true;
            updateVisibility(*p);
        }
    }
}

void Engine::Impl::triggerLocate() {
    if (!active_) return;
    for (auto& [id, p] : pointers_) {
        if (p->mouse.showLocationOnCtrl && shouldShow(*p)) {
            startAnim(*p, HighlightAnim::Locate, static_cast<uint64_t>(p->settings.highlight.durationMs));
        }
    }
}

// ====================================================================== movement

void Engine::Impl::setPosition(Pointer& p, PointD np) {
    if (np.x == p.pos.x && np.y == p.pos.y) return;
    uint64_t now = nowMs();
    if (p.settings.highlight.onMoveAfterIdle && now - p.lastMoveTick > static_cast<uint64_t>(p.settings.highlight.idleMs)) {
        startAnim(p, HighlightAnim::Flash, static_cast<uint64_t>(p.settings.highlight.durationMs));
    }
    p.pos = np;
    p.moved = true;
    p.lastMoveTick = now;
    p.lastActivityTick = now;
    bool held = (p.logicalDown & buttonBit(MouseButton::Left)) || p.touchContact >= 0 || p.digitizerTip;
    if (held && !p.dragging &&
        (std::abs(np.x - p.pressPos.x) > GetSystemMetrics(SM_CXDRAG) ||
         std::abs(np.y - p.pressPos.y) > GetSystemMetrics(SM_CYDRAG))) {
        p.dragging = true;
        p.visualDirty = true;
    }
    if (p.hiddenByTyping) {
        p.hiddenByTyping = false;
        updateVisibility(p);
    }
    if (p.idleHidden) {
        p.idleHidden = false;
        updateVisibility(p);
    }
    if (p.gestureButton >= 0) gestureMove(p);
    if (p.drawing) annotateMove(p);
    if (recordingPointer_ == p.id) recordMove(p);
}

void Engine::Impl::moveRelative(Pointer& p, PointD delta) {
    PointD np{p.pos.x + delta.x, p.pos.y + delta.y};
    const EdgeSettings& edges = p.settings.display.edges;
    if (on(Feature::ScreenEdges) && edges.mode != EdgeMode::Normal && !p.windowConfined && !limitsLifted()) {
        setPosition(p, moveWithEdges(p.pos, np, p.allowed, edges, p.dpi / 96.0, p.edge, nowMs()));
    } else {
        setPosition(p, confinePoint(p.pos, np, p.allowed));
    }
}

void Engine::Impl::placePointer(Pointer& p, PointD pos) {
    p.pos = pos;
    p.lastMoveTick = p.lastActivityTick = nowMs();
    p.edge = {};
    p.idleHidden = false;
    p.hiddenByTyping = false;
    if (const MonitorInfo* m = monitorAt(monitors_, pos.x, pos.y); m && m->dpi != p.dpi) {
        p.dpi = m->dpi;
        p.visualDirty = true;
    }
    updateVisibility(p);
}

bool Engine::Impl::priorityHolds(const Pointer& p, uint64_t now) const {
    if (!on(Feature::Priority)) return false;
    auto it = pointers_.find(priorityPointer_);
    if (it == pointers_.end() || it->second.get() == &p || !it->second->settings.assist.priority) return false;
    return it->second->physicalDown != 0 || now - priorityTick_ < static_cast<uint64_t>(config_.global.priorityHoldMs);
}

void Engine::Impl::arbitrateMove(Pointer& p) {
    if (p.digitizer || !active_) return;
    // Autoscroll keeps the real cursor at its origin; view-only pointers never take it.
    if (p.autoscroll) return;
    if (viewOnlyHere(p)) return;
    int x = roundi(p.pos.x);
    int y = roundi(p.pos.y);
    if (buttonOwner_ != 0 && findPointer(buttonOwner_) == nullptr) buttonOwner_ = 0;
    if (buttonOwner_ != 0) {
        if (buttonOwner_ == p.id) {
            if (!injector_.cursorAt(x, y)) injector_.moveTo(x, y);
        } else if (p.touchContact >= 0) {
            injector_.touchMove(p.touchContact, x, y);
        }
        return;
    }
    if (p.touchContact >= 0) {
        injector_.touchMove(p.touchContact, x, y);
        return;
    }
    uint64_t now = nowMs();
    // While the pen is in use the real cursor is the pen's: a mouse that merely
    // moves must not pull the cursor away, or the pen's tap could land at the
    // mouse. A click of the mouse still takes the cursor (pressLogical).
    if (now - lastPenTick_ < 300) return;
    bool ownerGone = findPointer(hoverOwner_) == nullptr;
    // The priority pointer takes the real cursor at once; the others leave it alone
    // while the priority pointer is demonstrating something.
    bool prio = on(Feature::Priority) && p.settings.assist.priority;
    if (!prio && hoverOwner_ != p.id && priorityHolds(p, now)) return;
    if (hoverOwner_ == p.id || ownerGone || prio ||
        now - hoverOwnerTick_ > static_cast<uint64_t>(config_.global.hoverStickyMs)) {
        if (hoverOwner_ != p.id && hoverOwner_ != 0) {
            if (Pointer* old = findPointer(hoverOwner_); old && old->hiddenByTyping) {
                old->hiddenByTyping = false;
                updateVisibility(*old);
            }
        }
        hoverOwner_ = p.id;
        hoverOwnerTick_ = now;
        if (!injector_.cursorAt(x, y)) {
            injector_.moveTo(x, y);
            releaseAppCursor(p.id);
            // The real cursor left the pen: its pointer goes (like a pen out of range).
            for (auto& [pid, pen] : pointers_) {
                if (pen->kind == DeviceKind::Pen && pen->digitizer && pen->present && pen->nativeTick != 0 &&
                    pen->nativeTick >= pen->lastHidTick && now - pen->nativeTick > 100) {
                    penGone(*pen);
                }
            }
        }
    }
}

MouseButton Engine::Impl::toPhysicalInjected(MouseButton logical) const {
    // Windows applies its global "switch primary and secondary buttons" to injected
    // input too, so undo it to deliver exactly the logical button we want.
    bool systemSwap = GetSystemMetrics(SM_SWAPBUTTON) != 0;
    if (systemSwap) {
        if (logical == MouseButton::Left) return MouseButton::Right;
        if (logical == MouseButton::Right) return MouseButton::Left;
    }
    return logical;
}

// ====================================================================== buttons

// Input from software (no device) must not reach administrator windows through the
// UI Access right the service gave us: another program could otherwise click there.
bool Engine::Impl::relayBlocked(const Pointer& p, HWND target) {
    if (p.kind != DeviceKind::Synthetic || isProcessElevated() || !hasUiAccess()) return false;
    return higherIntegrity(target);
}

void Engine::Impl::onButton(Pointer& p, int physical, bool down) {
    if (physical < 0 || physical >= kMouseButtonCount) return;
    const uint32_t bit = 1u << physical;
    if (down == ((p.physicalDown & bit) != 0)) return;  // repeated press, or a release we never saw pressed
    if (down) p.physicalDown |= bit;
    else p.physicalDown &= ~bit;
    uint64_t now = nowMs();
    p.lastActivityTick = now;
    if (p.idleHidden) {
        p.idleHidden = false;
        updateVisibility(p);
    }
    if (on(Feature::Priority) && p.settings.assist.priority) {
        priorityPointer_ = p.id;
        priorityTick_ = now;
    }

    // Another button of a mouse whose auto clicker / macro runs stops it (and does
    // nothing else).
    if (macroStopByButton(p, physical, down)) {
        p.heldAction[physical] = ButtonAction::Disabled;
        return;
    }

    // The button as Windows' "switch primary and secondary buttons" delivers it.
    MouseButton plain = static_cast<MouseButton>(physical);
    if (p.mouse.swapButtons) {
        if (plain == MouseButton::Left) plain = MouseButton::Right;
        else if (plain == MouseButton::Right) plain = MouseButton::Left;
    }
    recordButton(p, plain, physical, down);

    // Drawing on the screen: the buttons draw instead of clicking.
    if (annotating_ && !p.digitizer) {
        p.heldAction[physical] = down ? ButtonAction::Disabled : ButtonAction::Default;
        annotateButton(p, plain, down);
        return;
    }

    // Autoscroll: any press ends it (and is not delivered). Releasing the button that
    // started it ends it as well, unless it was only a click (then it stays on).
    if (p.autoscroll) {
        if (down) {
            stopAutoscroll(p);
            p.heldAction[physical] = ButtonAction::Disabled;
            return;
        }
        if (physical == p.autoscrollButton) {
            p.autoscrollButton = -1;
            double moved = std::hypot(p.pos.x - p.autoscrollOrigin.x, p.pos.y - p.autoscrollOrigin.y);
            if (now - p.autoscrollStart > 400 || moved > 16.0 * p.dpi / 96.0) stopAutoscroll(p);
            p.heldAction[physical] = ButtonAction::Default;
            return;
        }
    }

    // Button mapping: the action chosen when the button went down also handles its release.
    ButtonBinding binding;
    if (down) {
        binding = bindingFor(p, physical);
        p.heldAction[physical] = binding.action;
    } else {
        binding.action = p.heldAction[physical];
        p.heldAction[physical] = ButtonAction::Default;
    }
    MouseButton logical = plain;
    switch (binding.action) {
        case ButtonAction::Default: break;
        case ButtonAction::Left: logical = MouseButton::Left; break;
        case ButtonAction::Right: logical = MouseButton::Right; break;
        case ButtonAction::Middle: logical = MouseButton::Middle; break;
        case ButtonAction::Back: logical = MouseButton::X1; break;
        case ButtonAction::Forward: logical = MouseButton::X2; break;
        case ButtonAction::Disabled: return;
        case ButtonAction::DoubleClick:
            if (down && clickAllowed(p)) {
                playClick(p);
                for (int i = 0; i < 2; ++i) {
                    pressLogical(p, MouseButton::Left);
                    releaseLogical(p, MouseButton::Left);
                }
            }
            return;
        case ButtonAction::Copy:
        case ButtonAction::Paste:
        case ButtonAction::Cut:
        case ButtonAction::Undo:
        case ButtonAction::Redo:
        case ButtonAction::Keys:
            if (down && clickAllowed(p)) runButtonAction(p, binding.action, binding.keys);
            return;
        case ButtonAction::Autoscroll:
            if (down && clickAllowed(p)) startAutoscroll(p, physical);
            return;
        case ButtonAction::Gesture:
            if (down) beginGesture(p, physical);
            else if (p.gestureButton == physical) endGesture(p, plain);
            return;
        case ButtonAction::AutoClickHold:
        case ButtonAction::AutoClickToggle:
        case ButtonAction::Macro:
        case ButtonAction::DragLock:
        case ButtonAction::Precision:
            macroButtonAction(p, binding, physical, down);
            return;
    }
    if (down) p.heldLogical[physical] = logical;
    else logical = p.heldLogical[physical];
    bool primary = logical == MouseButton::Left;

    // View-only pointers, the priority pointer's turn, pen first.
    if (down && !clickAllowed(p)) {
        p.droppedDown |= buttonBit(logical);
        return;
    }

    // Fixed window / tab: a click into the window while another tab is active only
    // switches the tab.
    if (down && !(p.logicalDown & buttonBit(logical)) && maybeSwitchTab(p)) {
        p.swallowed |= buttonBit(logical);
        return;
    }
    if (!down && (p.swallowed & buttonBit(logical))) {
        p.swallowed &= ~buttonBit(logical);
        return;
    }

    if (down) {
        if (primary && p.mouse.clickLock) {
            if (p.clickLocked) {
                // Second click releases the lock on its button-up.
                p.releaseOnNextUp = true;
                return;
            }
            p.primaryDownTick = now;
        }
        playClick(p);
        pressLogical(p, logical);
        return;
    }

    if (primary && p.mouse.clickLock) {
        if (p.releaseOnNextUp) {
            p.releaseOnNextUp = false;
            p.clickLocked = false;
            p.visualDirty = true;
            if (p.window && p.window->visible()) renderPointer(p);
            releaseLogical(p, logical);
            return;
        }
        bool held = (p.logicalDown & buttonBit(MouseButton::Left)) || p.touchContact >= 0;
        if (held && now - p.primaryDownTick >= static_cast<uint64_t>(p.mouse.clickLockTime)) {
            p.clickLocked = true;  // keep the button held
            p.visualDirty = true;
            if (p.window && p.window->visible()) renderPointer(p);
            return;
        }
    }
    releaseLogical(p, logical);
}

void Engine::Impl::pressLogical(Pointer& p, MouseButton b) {
    uint64_t now = nowMs();
    onPointerClick(p);
    if (buttonOwner_ != 0 && findPointer(buttonOwner_) == nullptr) buttonOwner_ = 0;
    // The priority pointer takes the real mouse over from a pointer holding a button.
    if (buttonOwner_ != 0 && buttonOwner_ != p.id && on(Feature::Priority) && p.settings.assist.priority) {
        if (Pointer* o = findPointer(buttonOwner_); o && !o->settings.assist.priority) {
            for (int i = 0; i < static_cast<int>(MouseButton::Count); ++i) {
                auto ob = static_cast<MouseButton>(i);
                if (o->logicalDown & buttonBit(ob)) releaseLogical(*o, ob);
            }
            o->clickLocked = false;
            o->releaseOnNextUp = false;
            markPointer(*o, 2);
        }
    }
    // While the pen is pressed, the real cursor (and its button) belongs to the pen:
    // the mouse clicks through a synthetic touch instead, so both work at once. The
    // same while Windows holds this button for a finger or another program: pressing
    // it again would only reach the window they pressed on.
    const MouseButton phys = toPhysicalInjected(b);
    const bool othersHold = (input_hook::othersHeld() & buttonBit(phys)) != 0 && systemButtonDown(phys);
    bool penHolds = (buttonOwner_ != p.id && penHoldsButton()) || othersHold;
    if ((buttonOwner_ == 0 || buttonOwner_ == p.id) && !penHolds) {
        hoverOwner_ = p.id;
        hoverOwnerTick_ = now;
        releaseAppCursor(p.id);
        int x = roundi(p.pos.x);
        int y = roundi(p.pos.y);

        // Per pointer double-click time; a quick click by a *different* pointer close
        // to the previous one must not turn into a double click.
        int dbl = p.mouse.doubleClickTime;
        if (config_.global.crossPointerDoubleClickGuard && lastClick_.pointer != 0 && lastClick_.pointer != p.id &&
            lastClick_.button == b && now - lastClick_.tick < 5000) {
            double dx = lastClick_.pos.x - p.pos.x;
            double dy = lastClick_.pos.y - p.pos.y;
            double lim = std::max(GetSystemMetrics(SM_CXDOUBLECLK), GetSystemMetrics(SM_CYDOUBLECLK));
            if (std::sqrt(dx * dx + dy * dy) <= lim) dbl = 1;
        }
        if (useGuard()) guard_.applyDoubleClickTime(dbl);

        if (!canDriveElevated_ && higherIntegrity(WindowFromPoint(POINT{x, y}))) {
            // Windows would drop our click on an administrator window: hand the mouse
            // back to Windows instead (the next click reaches the window).
            startYield("click");
            return;
        }
        if (relayBlocked(p, WindowFromPoint(POINT{x, y}))) {
            p.droppedDown |= buttonBit(b);
            markPointer(p, 2);
            return;
        }

        if (b == MouseButton::Left) {
            p.pressPos = p.pos;
            p.dragging = false;
        }
        if (!(p.logicalDown & buttonBit(b))) releaseStaleSystemButton(phys, x, y);
        injector_.buttonAt(phys, true, x, y);
        p.logicalDown |= buttonBit(b);
        buttonOwner_ = p.id;
        updatePromotionBlock();
        lastClick_ = {p.id, b, now, p.pos};
        if (p.settings.highlight.onClick) {
            startAnim(p, HighlightAnim::Ripple, static_cast<uint64_t>(p.settings.highlight.durationMs));
        }
        return;
    }
    // Someone else holds the real mouse.
    if (b == MouseButton::Left && (config_.global.interaction == InteractionMode::Hybrid || penHolds) &&
        injector_.touchAvailable() && p.touchContact < 0) {
        if (!touchPromotionBlocked_) {
            touchPromotionBlocked_ = true;
            input_hook::setBlockTouchPromotion(true);
        }
        p.touchContact = injector_.touchDown(roundi(p.pos.x), roundi(p.pos.y));
        if (p.touchContact >= 0) {
            p.pressPos = p.pos;
            p.dragging = false;
            markPointer(p, 1);
            ensureAnimTimer();  // keeps the contact alive
            if (p.settings.highlight.onClick) {
                startAnim(p, HighlightAnim::Ripple, static_cast<uint64_t>(p.settings.highlight.durationMs));
            }
            return;
        }
    }
    p.droppedDown |= buttonBit(b);
    markPointer(p, 2);
}

void Engine::Impl::releaseLogical(Pointer& p, MouseButton b) {
    if (b == MouseButton::Left && p.dragging) {
        p.dragging = false;
        p.visualDirty = true;
        if (p.window && p.window->visible()) renderPointer(p);
    }
    p.foreignDown &= ~buttonBit(b);
    if (p.logicalDown & buttonBit(b)) {
        if (buttonOwner_ == p.id) {
            injector_.buttonAt(toPhysicalInjected(b), false, roundi(p.pos.x), roundi(p.pos.y));
        } else {
            injector_.button(toPhysicalInjected(b), false);
        }
        p.logicalDown &= ~buttonBit(b);
        if (p.logicalDown == 0 && buttonOwner_ == p.id) buttonOwner_ = 0;
        updatePromotionBlock();
    } else if (b == MouseButton::Left && p.touchContact >= 0) {
        injector_.touchUp(p.touchContact);
        p.touchContact = -1;
    } else {
        p.droppedDown &= ~buttonBit(b);
    }
}

void Engine::Impl::onWheel(Pointer& p, int delta, bool horizontal) {
    if (annotating_ && !p.digitizer) return;
    if (viewOnlyHere(p)) return;
    p.lastActivityTick = nowMs();
    if (p.idleHidden) {
        p.idleHidden = false;
        updateVisibility(p);
    }
    if (p.autoscroll) stopAutoscroll(p);
    if (on(Feature::ScrollInvert) && (horizontal ? p.settings.buttons.invertHWheel : p.settings.buttons.invertWheel)) {
        delta = -delta;
    }
    recordWheel(p, delta, horizontal);
    const MouseValues& sys = guard_.original();
    int out = delta;
    if (!horizontal) {
        int mine = p.mouse.wheelScrollLines;
        int base = sys.wheelScrollLines;
        if (mine < 0 || base <= 0) {
            // Page scrolling cannot be expressed by scaling: switch the setting.
            if (useGuard()) guard_.applyWheelScrollLines(mine);
        } else {
            if (useGuard()) guard_.applyWheelScrollLines(base);
            if (mine != base) {
                p.wheelAccum += static_cast<double>(delta) * mine / base;
                out = static_cast<int>(p.wheelAccum);
                p.wheelAccum -= out;
            }
        }
    } else {
        int mine = p.mouse.wheelScrollChars;
        int base = sys.wheelScrollChars;
        if (base > 0 && mine != base) {
            p.hwheelAccum += static_cast<double>(delta) * mine / base;
            out = static_cast<int>(p.hwheelAccum);
            p.hwheelAccum -= out;
        }
    }
    if (out == 0) return;
    deliverWheel(p, out, horizontal, p.pos);
}

void Engine::Impl::deliverWheel(Pointer& p, int delta, bool horizontal, PointD at) {
    int x = roundi(at.x);
    int y = roundi(at.y);
    if (buttonOwner_ != 0 && findPointer(buttonOwner_) == nullptr) buttonOwner_ = 0;
    if (relayBlocked(p, WindowFromPoint(POINT{x, y}))) return;
    if ((buttonOwner_ == 0 || buttonOwner_ == p.id) && !penHoldsButton()) {
        hoverOwner_ = p.id;
        hoverOwnerTick_ = nowMs();
        releaseAppCursor(p.id);
        injector_.wheelAt(delta, horizontal, x, y);
    } else {
        Injector::postWheel(x, y, delta, horizontal);
    }
}

// Pen / touch input that Windows turns into mouse input is held back while
//  - our synthetic touch contacts are down (Windows would turn them into mouse
//    input that moves the real cursor), and
//  - a mouse holds a button of the real cursor: a pen moving the cursor in the
//    middle would drag the mouse's press to the pen and release it there.
void Engine::Impl::updatePromotionBlock() {
    bool mouseHolding = false;
    if (Pointer* o = findPointer(buttonOwner_)) mouseHolding = !o->digitizer && o->logicalDown != 0;
    // Palm rejection: touch does not move the real cursor while the pen is in use.
    bool touching = injector_.hasTouchContacts() ||
                    (penActive_ && on(Feature::TouchOptions) && config_.global.palmRejection);
    if (touching != touchPromotionBlocked_) {
        touchPromotionBlocked_ = touching;
        input_hook::setBlockTouchPromotion(touching);
    }
    if (mouseHolding != penPromotionBlocked_) {
        penPromotionBlocked_ = mouseHolding;
        input_hook::setBlockPenPromotion(mouseHolding);
    }
}

// True while a pen presses on the screen: the native pen's tip (seen through the
// mouse input Windows makes from it) or the tip of a pen we parse ourselves.
bool Engine::Impl::penHoldsButton() const {
    uint64_t now = nowMs();
    if (penTipDown_ && now - lastPenTick_ < 3000) return true;
    for (const auto& [id, p] : pointers_) {
        if (p->kind == DeviceKind::Pen && p->digitizer && !isNativePen(*p) && p->digitizerTip && p->present &&
            now - p->lastHidTick < 500) {
            return true;
        }
    }
    return false;
}

void Engine::Impl::onNativePenTip(bool down) {
    penTipDown_ = down;
    lastPenTick_ = nowMs();
    lastPenIntentTick_ = lastPenTick_;
    input_hook::notePenActivity();
    if (!penActive_) updatePenState(lastPenTick_);
}

void Engine::Impl::releaseAll() {
    releaseForeignAll();
    for (int b = 0; b < kMouseButtonCount; ++b) {
        if (penDriverHeld_ & (1u << b)) injector_.button(static_cast<MouseButton>(b), false);
    }
    penDriverHeld_ = 0;
    for (auto& [id, p] : pointers_) {
        p->foreignDown = 0;
        p->staleTicks = 0;
        for (int b = 0; b < static_cast<int>(MouseButton::Count); ++b) {
            if (p->logicalDown & buttonBit(static_cast<MouseButton>(b))) {
                injector_.button(toPhysicalInjected(static_cast<MouseButton>(b)), false);
            }
        }
        p->logicalDown = 0;
        p->droppedDown = 0;
        p->runDown = 0;
        p->dragLocked = false;
        p->precisionHeld = 0;
        p->touchContact = -1;
        p->clickLocked = false;
        p->releaseOnNextUp = false;
        p->swallowed = 0;
        p->physicalDown = 0;
        for (auto& a : p->heldAction) a = ButtonAction::Default;
        p->autoscroll = false;
        p->autoscrollButton = -1;
        p->drawing = 0;
        if (p->gestureButton >= 0) {
            p->gesture.end();
            p->gestureButton = -1;
            p->gestureShown.clear();
            p->visualDirty = true;
        }
        if (p->dragging) {
            p->dragging = false;
            p->visualDirty = true;
        }
    }
    injector_.touchCancelAll();
    buttonOwner_ = 0;
    penTipDown_ = false;
    updatePromotionBlock();
}

// ====================================================================== visuals

bool Engine::Impl::shouldShow(const Pointer& p) const {
    if (!active_ || yielding_ || !p.settings.enabled || p.hiddenByTyping || p.idleHidden) return false;
    if (p.digitizer && (!p.present || !config_.global.showDigitizerPointers)) return false;
    if (p.kind == DeviceKind::Pen && p.digitizer && !p.penRevealed) return false;  // a quick tap shows nothing
    if (p.detached) return false;     // its device is gone for now
    if (p.hiddenByApp) return false;  // a game / video hid the cursor (HiddenCursorRule)
    if (p.appCursorShown) return false;  // the application's own cursor marks it
    return true;
}

void Engine::Impl::setAppCursorShown(Pointer& p, bool shown) {
    if (p.appCursorShown == shown) return;
    p.appCursorShown = shown;
    updateVisibility(p);
}

void Engine::Impl::releaseAppCursor(uint32_t holder) {
    for (auto& [id, p] : pointers_) {
        if (id != holder) setAppCursorShown(*p, false);
    }
}

void Engine::Impl::updateVisibility(Pointer& p) {
    if (!p.window) return;
    bool show = shouldShow(p);
    if (show && p.visualDirty) renderPointer(p);
    if (show) p.window->moveTo(roundi(p.pos.x), roundi(p.pos.y));
    bool was = p.window->visible();
    p.window->setVisible(show);
    if (show && !was) raiseAll(true);
    if (was != show) publishStatuses();
}

void Engine::Impl::renderPointer(Pointer& p) {
    if (!p.window) return;
    CursorVisual v;
    v.appearance = p.settings.appearance;
    v.highlight = p.settings.highlight;
    v.label = widen(p.settings.name);
    v.showLabel = config_.global.alwaysShowNames || p.settings.appearance.showLabel || identifying();
    v.role = effectiveRole(p);
    v.baseSize = baseSize_;
    v.dpi = p.dpi;
    v.clickLocked = p.clickLocked;
    v.anim = p.anim;
    uint64_t now = nowMs();
    if (p.anim != HighlightAnim::None && p.animDuration > 0) {
        v.animProgress = static_cast<double>(now - p.animStart) / static_cast<double>(p.animDuration);
    }
    // Pens: size by pressure, eraser look.
    if (p.kind == DeviceKind::Pen && on(Feature::PenPressure)) {
        const PenSettings& pen = p.settings.pen;
        if (pen.pressureSize && p.digitizerTip && p.pressure >= 0) {
            v.appearance.size *= pen.pressureMin + (pen.pressureMax - pen.pressureMin) * p.pressure;
        }
        if (pen.eraserLook && p.eraser) v.appearance.fill = pen.eraserColor;
    }
    p.pressureShown = p.digitizerTip ? p.pressure : -1.0;
    // Pen first: mice fade while the pen is in use.
    if (!p.digitizer && penActive_ && on(Feature::PenPriority) && config_.global.penDimsMice) {
        v.appearance.opacity = std::min(v.appearance.opacity, std::clamp(config_.global.penDimOpacity, 5, 100) / 100.0);
    }
    v.ownerBadge = drawnOwner_ != 0 && p.id == drawnOwner_;
    v.mark = p.mark != 0 && now < p.markUntil ? p.mark : 0;
    v.dwellProgress = p.dwellShown;
    if (p.gestureButton >= 0 && !p.gestureShown.empty()) {
        std::string text = gestureArrows(p.gestureShown);
        std::string action = p.settings.gestures.actionFor(p.gestureShown);
        if (!action.empty()) text += "  " + gestureActionName(action, lang::english());
        v.label = widen(text);
        v.showLabel = true;
    }
    if (p.run != Pointer::Run::None) {
        v.label = L"\u25B6 " + widen(p.runName);  // "▶ auto click" / the macro's name
        v.showLabel = true;
    } else if (recordingPointer_ != 0 && recordingPointer_ == p.id) {
        v.label = lang::english() ? L"\u25CF Recording" : L"\u25CF 記録中";
        v.showLabel = true;
    }
    p.window->render(v);
    p.visualDirty = false;
}

void Engine::Impl::startAnim(Pointer& p, HighlightAnim a, uint64_t durationMs) {
    p.anim = a;
    p.animStart = nowMs();
    p.animDuration = std::max<uint64_t>(durationMs, 50);
    p.visualDirty = true;
    ensureAnimTimer();
}

void Engine::Impl::ensureAnimTimer() {
    if (animTimer_) return;
    SetTimer(hwnd_, kTimerAnim, 16, nullptr);
    animTimer_ = true;
}

void Engine::Impl::flushVisuals() {
    if (annotation_) annotation_->flush();
    if (pointers_.empty()) return;
    // Movement in the order it happened so the hover arbitration is fair.
    std::vector<Pointer*> moved;
    for (auto& [id, p] : pointers_) {
        if (p->moved) moved.push_back(p.get());
    }
    if (moved.empty()) {
        refreshOwnerBadge();
        return;
    }
    std::sort(moved.begin(), moved.end(), [](Pointer* a, Pointer* b) { return a->lastMoveTick < b->lastMoveTick; });
    for (Pointer* p : moved) {
        arbitrateMove(*p);
        p->moved = false;
        if (const MonitorInfo* m = monitorAt(monitors_, p->pos.x, p->pos.y)) {
            if (m->dpi != p->dpi) {
                p->dpi = m->dpi;
                p->visualDirty = true;
            }
        }
        if (p->window && shouldShow(*p)) {
            if (p->visualDirty) renderPointer(*p);
            p->window->moveTo(roundi(p->pos.x), roundi(p->pos.y));
            if (!p->window->visible()) updateVisibility(*p);
        }
    }
    raiseAll(false);
    refreshOwnerBadge();
}

void Engine::Impl::animationTick() {
    uint64_t now = nowMs();
    bool keep = false;
    for (auto& [id, p] : pointers_) {
        if (p->anim != HighlightAnim::None) {
            if (now - p->animStart >= p->animDuration) {
                p->anim = HighlightAnim::None;
            } else {
                keep = true;
            }
            p->visualDirty = true;
            if (p->window && p->window->visible()) {
                renderPointer(*p);
            }
        }
        int trails = p->mouse.trails > 1 ? p->mouse.trails - 1 : 0;
        if (trails > 0 && p->window && p->window->visible()) {
            keep = true;
            POINT cur{roundi(p->pos.x), roundi(p->pos.y)};
            p->trail.push_back(cur);
            while (static_cast<int>(p->trail.size()) > trails * 2) p->trail.pop_front();
            std::vector<POINT> ghosts;
            for (int i = 0; i < trails; ++i) {
                size_t idx = std::min(p->trail.size() - 1, static_cast<size_t>(i * 2));
                ghosts.push_back(p->trail[idx]);
            }
            p->window->updateTrail(ghosts);
        }
    }
    if (autoscrollTickAll(now)) keep = true;
    if (overlayTick(now)) keep = true;
    bool touching = injector_.hasTouchContacts();
    updatePromotionBlock();
    if (touching) {
        keep = true;
        static uint64_t lastKeepAlive = 0;
        if (now - lastKeepAlive >= 100) {
            injector_.touchKeepAlive();
            lastKeepAlive = now;
        }
    }
    if (!keep) {
        KillTimer(hwnd_, kTimerAnim);
        animTimer_ = false;
    }
}

// ====================================================================== cursor state

CursorRole Engine::Impl::effectiveRole(const Pointer& p) const {
    if (p.autoscroll) return CursorRole::Move;
    if (annotating_ && !p.digitizer) return CursorRole::Precision;
    // Dragging something with the normal arrow: the drag image (if one was chosen).
    if (p.dragging && p.role == CursorRole::Normal) return CursorRole::Drag;
    return p.role;
}

void Engine::Impl::setRole(Pointer& p, CursorRole r, HWND over) {
    p.roleWnd = over;
    p.rolePos = p.pos;
    p.pendingRoleTick = 0;
    if (p.role == r) return;
    p.role = r;
    p.visualDirty = true;
    if (p.window && p.window->visible()) renderPointer(p);
}

namespace {
// After the real cursor moves to another pointer, its shape still belongs to the
// place it came from until the application there answers (WM_SETCURSOR).
constexpr uint64_t kShapeSettleMs = 120;
// A pointer that does not move changes its look only when the new shape stays this
// long: applications flip the cursor for a moment (typing, Backspace, repainting).
constexpr uint64_t kShapeSteadyMs = 180;
}  // namespace

// The real (hidden) cursor shows what the application under it asks for: text
// I-beam, link hand, resize arrows ... That shape belongs to the pointer at the
// real cursor only; the other pointers keep theirs while they stay where it was seen.
void Engine::Impl::sampleCursorShape() {
    if (!active_ || yielding_ || pointers_.empty()) return;
    CURSORINFO ci{};
    ci.cbSize = sizeof(ci);
    if (!GetCursorInfo(&ci)) return;
    uint64_t now = nowMs();

    Pointer* holder = nullptr;
    uint64_t newest = 0;
    // A pen that moved the real cursor more recently than any mouse.
    for (auto& [id, p] : pointers_) {
        if (p->kind != DeviceKind::Pen || !p->present) continue;
        uint64_t t = std::max(p->nativeTick, p->lastHidTick);
        if (t > hoverOwnerTick_ && t > newest && now - t < 2000) {
            holder = p.get();
            newest = t;
        }
    }
    if (!holder) holder = findPointer(buttonOwner_ != 0 ? buttonOwner_ : hoverOwner_);
    if (!holder) {
        shapeHolder_ = 0;
        releaseAppCursor(0);
        return;
    }
    releaseAppCursor(holder->id);
    const PointD last = holder->shapeSamplePos;
    holder->shapeSamplePos = holder->pos;
    if (holder->id != shapeHolder_) {
        shapeHolder_ = holder->id;
        shapeHolderTick_ = now;
        holder->pendingRoleTick = 0;
        return;
    }
    if (now - shapeHolderTick_ < kShapeSettleMs) return;
    int dist = std::max(std::abs(ci.ptScreenPos.x - roundi(holder->pos.x)), std::abs(ci.ptScreenPos.y - roundi(holder->pos.y)));
    if (dist > 2) {
        // The real cursor is somewhere else (just moving, or another program moved
        // it). Far away, the application's cursor no longer marks this pointer.
        if (dist > 48) setAppCursorShown(*holder, false);
        return;
    }
    HWND under = WindowFromPoint(ci.ptScreenPos);
    // An application that sets a cursor of its own (games, paint programs) shows it:
    // hiding the system cursors leaves those visible. Drawing the pointer as well
    // would show two cursors, so the pointer holding the real cursor steps aside.
    bool appCursor = false;
    if (config_.global.hideForAppCursor && system_cursor::isHidden() && !(ci.flags & CURSOR_SUPPRESSED) && under &&
        !app_windows::isOwnWindow(under)) {
        appCursor = system_cursor::classify((ci.flags & CURSOR_SHOWING) != 0, ci.hCursor) == system_cursor::Shown::Custom;
    }
    setAppCursorShown(*holder, appCursor);
    // Windows hides the cursor while typing; hidden or none, its shape says nothing.
    if (!(ci.flags & CURSOR_SHOWING) || !ci.hCursor) return;
    CursorRole r = cursor_images::roleOf(ci.hCursor);
    const bool still = std::abs(last.x - holder->pos.x) < 1.0 && std::abs(last.y - holder->pos.y) < 1.0;
    if (r != holder->role && still) {
        if (holder->pendingRoleTick == 0 || holder->pendingRole != r) {
            holder->pendingRole = r;
            holder->pendingRoleTick = now;
            return;
        }
        if (now - holder->pendingRoleTick < kShapeSteadyMs) return;
    }
    holder->standardRole = false;
    setRole(*holder, r, under);
}

namespace {
Engine::Impl* g_shapeEngine = nullptr;  // the engine thread's, for the answers below

void CALLBACK onHitTestAnswer(HWND hwnd, UINT, ULONG_PTR data, LRESULT result) {
    if (g_shapeEngine) {
        g_shapeEngine->onStandardShape(static_cast<uint32_t>(data & 0xFFFFFFFFu), static_cast<uint32_t>(data >> 32),
                                       hwnd, result);
    }
}
}  // namespace

// Pointers away from the real cursor: the shape Windows itself would show there,
// where Windows decides it without the application - resize arrows on a window's
// borders, the arrow on its title bar, and in the client area the cursor of the
// window's class (the text I-beam of an edit box). The window is asked with
// WM_NCHITTEST as Windows does on every mouse move; the answer arrives later, so
// a slow application never holds up the pointers. Where the application chooses
// the cursor itself, the estimate stays (sampleCursorShape / expireRoles).
void Engine::Impl::queryStandardShapes() {
    if (!active_ || yielding_) return;
    g_shapeEngine = this;
    const uint64_t now = nowMs();
    for (auto& [id, p] : pointers_) {
        Pointer& q = *p;
        if (q.digitizer || !q.window || !q.window->visible()) continue;
        if (q.id == shapeHolder_ && (q.id == hoverOwner_ || q.id == buttonOwner_)) continue;
        if (q.shapeQueryTick != 0 && now - q.shapeQueryTick < 500) continue;  // still waiting
        if (q.shapeQueried && std::abs(q.pos.x - q.shapeQueryPos.x) < 1.0 && std::abs(q.pos.y - q.shapeQueryPos.y) < 1.0) {
            continue;
        }
        const POINT pt{roundi(q.pos.x), roundi(q.pos.y)};
        HWND w = WindowFromPoint(pt);
        q.shapeQueried = true;
        q.shapeQueryPos = q.pos;
        if (!w || GetWindowThreadProcessId(w, nullptr) == GetCurrentThreadId()) continue;
        ++q.shapeQuerySeq;
        const ULONG_PTR data = (static_cast<ULONG_PTR>(q.shapeQuerySeq) << 32) | q.id;
        const LPARAM lp = MAKELPARAM(static_cast<WORD>(pt.x), static_cast<WORD>(pt.y));
        if (SendMessageCallbackW(w, WM_NCHITTEST, 0, lp, onHitTestAnswer, data)) q.shapeQueryTick = now;
    }
}

void Engine::Impl::stopShapeQueries() {
    if (g_shapeEngine == this) g_shapeEngine = nullptr;
}

void Engine::Impl::onStandardShape(uint32_t pointerId, uint32_t seq, HWND hwnd, LRESULT hitTest) {
    Pointer* p = findPointer(pointerId);
    if (!p || seq != p->shapeQuerySeq) return;
    p->shapeQueryTick = 0;
    if (!active_ || (p->id == shapeHolder_ && (p->id == hoverOwner_ || p->id == buttonOwner_))) return;
    // Moved on meanwhile: the next question answers for the new place.
    const double reach = 4.0 * p->dpi / 96.0;
    if (std::abs(p->pos.x - p->shapeQueryPos.x) > reach || std::abs(p->pos.y - p->shapeQueryPos.y) > reach) return;
    CursorRole r = CursorRole::Normal;
    bool decided = hitTestRole(static_cast<int>(hitTest), r);
    if (!decided && static_cast<int>(hitTest) == HTCLIENT) {
        HCURSOR c = reinterpret_cast<HCURSOR>(GetClassLongPtrW(hwnd, GCLP_HCURSOR));
        // None, or the application's own: unknown. Nor does the arrow tell: it is every
        // window's default, also of those that choose their cursor themselves (a
        // browser page) - their text and link shapes would be undone.
        decided = cursor_images::systemRoleOf(c, r) && r != CursorRole::Normal;
    }
    if (!decided) {
        // Off the place Windows' rules decided: what the application shows is unknown.
        if (p->standardRole) {
            p->standardRole = false;
            setRole(*p, CursorRole::Normal, nullptr);
        }
        return;
    }
    p->standardRole = true;
    setRole(*p, r, hwnd);
}

// Pointers away from the real cursor cannot know the shape: back to normal once
// they leave the window the shape was seen over, or move away from where it was
// seen (a browser page is one window, with text fields and links all over it).
void Engine::Impl::expireRoles() {
    for (auto& [id, p] : pointers_) {
        if (p->role == CursorRole::Normal || p->standardRole) continue;  // standard: queryStandardShapes
        if (p->id == shapeHolder_ && (p->id == hoverOwner_ || p->id == buttonOwner_)) continue;
        const double reach = 12.0 * p->dpi / 96.0;
        HWND w = WindowFromPoint(POINT{roundi(p->pos.x), roundi(p->pos.y)});
        if (w != p->roleWnd || std::abs(p->pos.x - p->rolePos.x) > reach || std::abs(p->pos.y - p->rolePos.y) > reach) {
            setRole(*p, CursorRole::Normal, nullptr);
        }
    }
}

// ====================================================================== identify

void Engine::Impl::setIdentify(bool on) {
    if (on == identifying()) {
        if (!on) return;
    }
    if (on) {
        identifyUntil_ = nowMs() + kIdentifyMs;
        SetTimer(hwnd_, kTimerIdentify, static_cast<UINT>(kIdentifyMs), nullptr);
    } else {
        identifyUntil_ = 0;
        KillTimer(hwnd_, kTimerIdentify);
    }
    for (auto& [id, p] : pointers_) {
        p->visualDirty = true;
        if (p->window && p->window->visible()) {
            renderPointer(*p);
        }
    }
}

}  // namespace mm
