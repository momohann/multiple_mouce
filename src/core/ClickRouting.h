// Decisions that keep a click with the pointer it belongs to.
//
// MultiMouse moves the one real Windows cursor to whichever pointer acts. A click
// must never land where another pointer (another mouse, the pen) happens to have
// left the real cursor. These functions hold the rules, free of Windows calls, so
// that they can be tested on any system.
#pragma once

#include <cstdint>
#include <vector>

#include "core/Geometry.h"

namespace mm::click_routing {

// ---------------------------------------------------------------- the input hook

// Windows silently removes a low level hook that once answers too slowly. From then
// on the hardware moves and clicks the real cursor directly - wherever another
// pointer left it. The engine compares what Raw Input delivered from real devices
// with what the hook saw.
struct HookHealth {
    bool started = false;
    uint64_t hook = 0;  // counters at the previous sample
    uint64_t raw = 0;
    int strikes = 0;
    uint64_t lastHook = 0;  // events in the last sample (for the log)
    uint64_t lastRaw = 0;
};
// Called periodically with the running totals (hook: physical mouse events the hook
// saw; raw: Raw Input mouse events from real devices). True when the hook has to be
// installed again.
bool hookLost(HookHealth& h, uint64_t hookTotal, uint64_t rawTotal);

// ---------------------------------------------------------------- buttons other programs send

// Mouse software (Logicool Options+, Razer Synapse, X-Mouse Button Control ...) often
// takes a button away from the device and sends it again itself, without a position.
// Sent on as it is, such a click lands wherever the real cursor is - at another
// pointer, or at the pen. The hook hands these to the engine instead, which delivers
// them at the pointer that was used last.
struct ForeignInput {
    uint64_t now = 0;
    uint64_t lastForeignMove = 0;  // another program moved the cursor (injected move)
    uint64_t lastPhysical = 0;     // a real mouse sent input
    uint64_t lastPenOrTouch = 0;   // the pen or a finger moved the real cursor
    bool cursorAtOurs = false;     // the real cursor is where the engine put it last
};
inline constexpr uint64_t kForeignMoveMs = 300;    // a program that moves and clicks
inline constexpr uint64_t kPhysicalRecentMs = 10000;
inline constexpr uint64_t kPenRecentMs = 3000;
// For a button press or wheel turn another program sent: true = the engine delivers
// it (at the pointer used last), false = it goes on unchanged.
bool redirectForeign(const ForeignInput& in);

struct Candidate {
    uint32_t id = 0;
    uint64_t lastActivity = 0;  // movement, buttons, wheel of that pointer's device
};
// The pointer such a click belongs to: the mouse pointer used last. 0 = none, or the
// pen was used (moved, pressed) after it: then it is the pen's (its driver's side
// buttons). `maxAgeMs`: a mouse unused for longer does not count.
uint32_t foreignTarget(const std::vector<Candidate>& mice, uint64_t penTick, uint64_t now,
                       uint64_t maxAgeMs = kPhysicalRecentMs);

// ---------------------------------------------------------------- the real cursor's buttons

// Windows still thinks a button of the real cursor is held although none of our
// pointers holds it (a press got through without its release). Every click would go
// to the window that captured the mouse - where another pointer pressed. The engine
// releases such a button before pressing it again, unless something else really
// holds it right now (the pen tip, a finger, another program: the hook saw their
// press reach the windows and not yet its release).
struct ButtonState {
    bool systemDown = false;    // GetAsyncKeyState
    bool pointerHolds = false;  // one of our pointers pressed it
    bool othersHold = false;    // a press of the pen / a finger / a program is still held
};
bool staleSystemButton(const ButtonState& s);

// ---------------------------------------------------------------- presses that went through

// A release whose press reached the windows must reach them as well, whatever the
// rules say at that moment (the pen held back while a mouse presses, the hook blocking
// again after an administrator window): Windows would otherwise keep the button held
// and send every later click to the window it was pressed on - where the pen or
// another pointer pressed.
class PressTracker {
public:
    // `button` 0..4; returns whether the event goes through. `wantPass`: what the
    // rules decided for this event on its own.
    bool press(int button, bool wantPass);
    bool release(int button, bool wantPass);
    bool held(int button) const { return button >= 0 && button < 5 && (passed_ & (1u << button)) != 0; }
    unsigned heldMask() const { return passed_; }
    void clear() { passed_ = 0; }

private:
    unsigned passed_ = 0;
};

// ---------------------------------------------------------------- mice without a pointer yet

// A mouse that has not moved yet has no pointer. Its first press only makes its
// pointer appear (it would otherwise click where the real cursor is - at another
// pointer). The pointer is put next to the real cursor, not on top of another
// pointer, so the next click visibly belongs to it.
PointD revealPosition(PointD cursor, const std::vector<PointD>& others, const std::vector<RectI>& allowed,
                      double scale);

}  // namespace mm::click_routing
