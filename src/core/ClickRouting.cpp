#include "core/ClickRouting.h"

#include <algorithm>
#include <cmath>

namespace mm::click_routing {

bool hookLost(HookHealth& h, uint64_t hookTotal, uint64_t rawTotal) {
    if (!h.started || hookTotal < h.hook || rawTotal < h.raw) {
        h = HookHealth{};
        h.started = true;
        h.hook = hookTotal;
        h.raw = rawTotal;
        return false;
    }
    uint64_t dHook = hookTotal - h.hook;
    uint64_t dRaw = rawTotal - h.raw;
    h.hook = hookTotal;
    h.raw = rawTotal;
    h.lastHook = dHook;
    h.lastRaw = dRaw;
    // A live hook sees (almost) every event Raw Input reports; a few may still be on
    // their way at the moment of the sample. Less than half, twice in a row: gone.
    if (dRaw >= 8 && dHook * 2 < dRaw) {
        if (++h.strikes >= 2) {
            h.strikes = 0;
            return true;
        }
        return false;
    }
    h.strikes = 0;
    return false;
}

bool redirectForeign(const ForeignInput& in) {
    auto within = [&](uint64_t tick, uint64_t ms) { return tick != 0 && in.now >= tick && in.now - tick < ms; };
    // A program that moved the cursor itself (remote control, automation, a pen driver
    // with Windows Ink off) clicks where it moved it.
    if (within(in.lastForeignMove, kForeignMoveMs)) return false;
    // Nobody uses a mouse: nothing it could belong to.
    if (!within(in.lastPhysical, kPhysicalRecentMs)) return false;
    // The cursor was put somewhere by a program (SetCursorPos) and not by us or the
    // pen / a finger: the click belongs there.
    if (!in.cursorAtOurs && !within(in.lastPenOrTouch, kPenRecentMs)) return false;
    return true;
}

uint32_t foreignTarget(const std::vector<Candidate>& mice, uint64_t penTick, uint64_t now, uint64_t maxAgeMs) {
    const Candidate* best = nullptr;
    for (const auto& c : mice) {
        if (c.id == 0 || c.lastActivity == 0) continue;
        if (!best || c.lastActivity > best->lastActivity) best = &c;
    }
    if (!best) return 0;
    if (now >= best->lastActivity && now - best->lastActivity > maxAgeMs) return 0;
    // The pen was used after that mouse: the real cursor is the pen's, and so is the click
    // (a pen driver's side button).
    if (penTick != 0 && penTick >= best->lastActivity) return 0;
    return best->id;
}

bool staleSystemButton(const ButtonState& s) { return s.systemDown && !s.pointerHolds && !s.othersHold; }

bool PressTracker::press(int button, bool wantPass) {
    if (button < 0 || button >= 5) return wantPass;
    if (wantPass) passed_ |= 1u << button;
    else passed_ &= ~(1u << button);
    return wantPass;
}

bool PressTracker::release(int button, bool wantPass) {
    if (button < 0 || button >= 5) return wantPass;
    bool wasPassed = (passed_ & (1u << button)) != 0;
    passed_ &= ~(1u << button);
    // A release whose press went through always follows it. A release on its own
    // (its press was swallowed) does no harm to Windows either way, so the rules
    // decide - but it must not be lost when its press reached the windows.
    return wasPassed || wantPass;
}

namespace {
bool insideAny(PointD p, const std::vector<RectI>& rects) {
    if (rects.empty()) return true;
    for (const auto& r : rects) {
        if (p.x >= r.left && p.x < r.right && p.y >= r.top && p.y < r.bottom) return true;
    }
    return false;
}
}  // namespace

PointD revealPosition(PointD cursor, const std::vector<PointD>& others, const std::vector<RectI>& allowed,
                      double scale) {
    if (scale <= 0) scale = 1.0;
    const double step = 48.0 * scale;
    const double clearance = 32.0 * scale;
    // Diagonals first (a pointer's arrow points up-left: down-right stays readable),
    // then further out.
    static const int kDirs[8][2] = {{1, 1}, {-1, 1}, {1, -1}, {-1, -1}, {1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    for (int ring = 1; ring <= 4; ++ring) {
        for (const auto& d : kDirs) {
            PointD p{cursor.x + d[0] * step * ring, cursor.y + d[1] * step * ring};
            if (!insideAny(p, allowed)) continue;
            bool clear = true;
            for (const auto& o : others) {
                if (std::hypot(o.x - p.x, o.y - p.y) < clearance) {
                    clear = false;
                    break;
                }
            }
            if (clear) return p;
        }
    }
    return cursor;
}

}  // namespace mm::click_routing
