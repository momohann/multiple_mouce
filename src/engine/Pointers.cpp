// Pointer movement, real-mouse arbitration and visuals.
#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "core/Lang.h"
#include "engine/EngineImpl.h"
#include "platform/CursorImages.h"
#include "platform/InputHook.h"
#include "platform/Log.h"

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
    // Limits lifted from the tray menu: every display.
    if (!confineSuspended_) for (const auto& id : s.display.monitors) {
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
    if (p.windowConfined && !p.windowRect.empty() && !p.digitizer && !confineSuspended_) {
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
    p.settings = s;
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
        return p.get();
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

void Engine::Impl::removePointer(uint32_t id) {
    Pointer* p = findPointer(id);
    if (!p) return;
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
    // A collection that only ever sends buttons or the wheel (the side / macro
    // buttons of a pen or tablet, a keyboard's mouse keys...) gets no pointer of its
    // own: it acts on the pointer the user is working with.
    Pointer* p = pointerForDevice(d, -1, hasMove);
    if (!p) {
        routeButtonsWithoutPointer(m);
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
        moveRelative(*p, computeMotion(m.lLastX, m.lLastY, p->motion));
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

void Engine::Impl::routeButtonsWithoutPointer(const RAWMOUSE& m) {
    USHORT f = m.usButtonFlags;
    if (!f) return;
    static const USHORT kDown[5] = {RI_MOUSE_BUTTON_1_DOWN, RI_MOUSE_BUTTON_2_DOWN, RI_MOUSE_BUTTON_3_DOWN,
                                    RI_MOUSE_BUTTON_4_DOWN, RI_MOUSE_BUTTON_5_DOWN};
    static const USHORT kUp[5] = {RI_MOUSE_BUTTON_1_UP, RI_MOUSE_BUTTON_2_UP, RI_MOUSE_BUTTON_3_UP,
                                  RI_MOUSE_BUTTON_4_UP, RI_MOUSE_BUTTON_5_UP};
    uint64_t now = nowMs();
    // Right after the pen was used the real cursor is where the pen is: press there.
    if (now - lastPenTick_ < 3000) {
        for (int b = 0; b < 5; ++b) {
            if (f & kDown[b]) injector_.button(toPhysicalInjected(static_cast<MouseButton>(b)), true);
            if (f & kUp[b]) injector_.button(toPhysicalInjected(static_cast<MouseButton>(b)), false);
        }
        if (f & RI_MOUSE_WHEEL) injector_.wheel(static_cast<short>(m.usButtonData), false);
        if (f & RI_MOUSE_HWHEEL) injector_.wheel(static_cast<short>(m.usButtonData), true);
        return;
    }
    Pointer* p = findPointer(hoverOwner_);
    if (!p) {
        for (auto& [id, q] : pointers_) {
            if (q->settings.enabled && shouldShow(*q) && (!p || q->lastMoveTick > p->lastMoveTick)) p = q.get();
        }
    }
    if (!p || !p->settings.enabled) return;
    if (p->moved) arbitrateMove(*p);
    for (int b = 0; b < 5; ++b) {
        if (f & kDown[b]) onButton(*p, b, true);
        if (f & kUp[b]) onButton(*p, b, false);
    }
    if (f & RI_MOUSE_WHEEL) onWheel(*p, static_cast<short>(m.usButtonData), false);
    if (f & RI_MOUSE_HWHEEL) onWheel(*p, static_cast<short>(m.usButtonData), true);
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
        if (!penActive_) updatePenState(now);
    }
    for (const auto& c : contacts) {
        bool present = d.info.kind == DeviceKind::Pen ? c.inRange : c.tip;
        auto it = d.contacts.find(c.id);
        if (!present) {
            if (it != d.contacts.end()) {
                if (Pointer* p = pointerForDevice(d, it->second.slot, false)) {
                    p->present = false;
                    p->digitizerTip = false;
                    updateVisibility(*p);
                }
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
    DeviceRuntime* d = nativePenDevice();
    Pointer* p = pointerForDevice(*d, 0, true);
    if (!p) return;
    bool wasPresent = p->present;
    p->present = true;
    p->nativeTick = now;
    lastPenTick_ = now;
    if (!penActive_) updatePenState(now);
    setPosition(*p, PointD{static_cast<double>(x), static_cast<double>(y)});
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
    POINT cp{};
    if (!GetCursorPos(&cp)) return;
    if (cp.x == lastPolledCursor_.x && cp.y == lastPolledCursor_.y) return;
    lastPolledCursor_ = cp;
    uint64_t now = nowMs();
    if (injector_.cursorAt(cp.x, cp.y)) return;           // where we put it
    if (now - injector_.lastMoveTick() < 80) return;     // our own move may still be landing
    if (now - lastForeignTick_ < 100) return;            // other software / touchpad moved it
    for (const auto& [id, p] : pointers_) {
        // A pen parsed from its own reports is drawn from those.
        if (p->digitizer && !isNativePen(*p) && p->kind == DeviceKind::Pen && p->present && now - p->lastHidTick < 500) {
            return;
        }
    }
    onNativePen(cp.x, cp.y);
}

void Engine::Impl::expireContacts() {
    uint64_t now = nowMs();
    if (penTipDown_ && now - lastPenTick_ > 3000) penTipDown_ = false;  // missed the tip-up
    // The native pen pointer stays where the pen left the real cursor until a mouse
    // takes the real cursor elsewhere, or the pen of a parsed device shows up.
    if (nativePen_) {
        if (Pointer* p = pointerForDevice(*nativePen_, 0, false); p && p->present && now - p->nativeTick > 300) {
            POINT cp{};
            bool away = GetCursorPos(&cp) && (std::abs(cp.x - roundi(p->pos.x)) > 2 || std::abs(cp.y - roundi(p->pos.y)) > 2);
            if (away) {
                p->present = false;
                updateVisibility(*p);
                publishStatuses();
            }
        }
    }
    for (auto& [h, d] : devices_) {
        bool changed = false;
        for (auto it = d->contacts.begin(); it != d->contacts.end();) {
            if (now - it->second.lastSeen > 300) {
                if (Pointer* p = pointerForDevice(*d, it->second.slot, false)) {
                    p->present = false;
                    updateVisibility(*p);
                }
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
    lastKeyTick_ = now;
    if (ctrlDown_ || GetKeyState(VK_MENU) < 0 || GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0) return;
    if (!isTypingKey(vk) || !foregroundHasCaret()) return;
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
}

void Engine::Impl::moveRelative(Pointer& p, PointD delta) {
    PointD np{p.pos.x + delta.x, p.pos.y + delta.y};
    const EdgeSettings& edges = p.settings.display.edges;
    if (on(Feature::ScreenEdges) && edges.mode != EdgeMode::Normal && !p.windowConfined) {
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
    if (on(Feature::ViewOnly) && p.settings.assist.viewOnly) return;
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
            // The real cursor left the pen: its pointer goes (like a pen out of range).
            if (nativePen_) {
                if (Pointer* pen = pointerForDevice(*nativePen_, 0, false); pen && pen->present && now - pen->nativeTick > 100) {
                    pen->present = false;
                    updateVisibility(*pen);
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

    // The button as Windows' "switch primary and secondary buttons" delivers it.
    MouseButton plain = static_cast<MouseButton>(physical);
    if (p.mouse.swapButtons) {
        if (plain == MouseButton::Left) plain = MouseButton::Right;
        else if (plain == MouseButton::Right) plain = MouseButton::Left;
    }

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
    // the mouse clicks through a synthetic touch instead, so both work at once.
    bool penHolds = buttonOwner_ != p.id && penHoldsButton();
    if ((buttonOwner_ == 0 || buttonOwner_ == p.id) && !penHolds) {
        hoverOwner_ = p.id;
        hoverOwnerTick_ = now;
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
        injector_.buttonAt(toPhysicalInjected(b), true, x, y);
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
    if (on(Feature::ViewOnly) && p.settings.assist.viewOnly) return;
    p.lastActivityTick = nowMs();
    if (p.idleHidden) {
        p.idleHidden = false;
        updateVisibility(p);
    }
    if (p.autoscroll) stopAutoscroll(p);
    if (on(Feature::ScrollInvert) && (horizontal ? p.settings.buttons.invertHWheel : p.settings.buttons.invertWheel)) {
        delta = -delta;
    }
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
    if (!penActive_) updatePenState(lastPenTick_);
}

void Engine::Impl::releaseAll() {
    for (auto& [id, p] : pointers_) {
        for (int b = 0; b < static_cast<int>(MouseButton::Count); ++b) {
            if (p->logicalDown & buttonBit(static_cast<MouseButton>(b))) {
                injector_.button(toPhysicalInjected(static_cast<MouseButton>(b)), false);
            }
        }
        p->logicalDown = 0;
        p->droppedDown = 0;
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
    if (p.hiddenByApp) return false;  // a game / video hid the cursor (HiddenCursorRule)
    return true;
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
    if (p.role == r) return;
    p.role = r;
    p.visualDirty = true;
    if (p.window && p.window->visible()) renderPointer(p);
}

// The real (hidden) cursor shows what the application under it asks for: text
// I-beam, link hand, resize arrows ... That shape belongs to the pointer at the
// real cursor, and it keeps it while it stays over that window.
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
    if (!holder) return;
    if (std::abs(ci.ptScreenPos.x - roundi(holder->pos.x)) > 2 || std::abs(ci.ptScreenPos.y - roundi(holder->pos.y)) > 2) {
        return;  // the real cursor is somewhere else (just moving, or another program moved it)
    }
    CursorRole r = ci.hCursor ? cursor_images::roleOf(ci.hCursor) : CursorRole::Normal;
    setRole(*holder, r, WindowFromPoint(ci.ptScreenPos));
}

// Pointers away from the real cursor cannot know the shape: back to normal once
// they leave the window the shape was seen over.
void Engine::Impl::expireRoles() {
    for (auto& [id, p] : pointers_) {
        if (p->role == CursorRole::Normal) continue;
        if (p->id == hoverOwner_ || p->id == buttonOwner_) continue;
        HWND w = WindowFromPoint(POINT{roundi(p->pos.x), roundi(p->pos.y)});
        if (w != p->roleWnd) setRole(*p, CursorRole::Normal, nullptr);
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
