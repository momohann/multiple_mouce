#include "platform/InputHook.h"

#include <algorithm>
#include <atomic>
#include <climits>
#include <thread>

#include "core/ClickRouting.h"
#include "platform/Log.h"
#include "platform/SystemCursor.h"

namespace mm::input_hook {

namespace {
std::atomic<bool> g_blocking{false};
std::atomic<bool> g_blockForeign{true};
std::atomic<bool> g_redirectForeign{false};
std::atomic<uint64_t> g_lastHeartbeat{0};
std::atomic<bool> g_tripped{false};
std::atomic<bool> g_blockTouchPromotion{false};
std::atomic<bool> g_blockPenPromotion{false};
std::atomic<uint64_t> g_blockedCount{0};
std::atomic<uint64_t> g_eventsSeen{0};
std::atomic<uint64_t> g_lastPhysical{0};
std::atomic<uint64_t> g_lastForeignMove{0};
std::atomic<uint64_t> g_lastTouchPromoted{0};
std::atomic<uint64_t> g_lastPenPromoted{0};
std::atomic<uint64_t> g_lastPenSeen{0};
std::atomic<bool> g_injectedValid{false};
std::atomic<int64_t> g_injectedPos{0};
std::atomic<unsigned> g_othersHeld{0};
std::atomic<unsigned> g_redirectedHeld{0};
// Event times (MSLLHOOKSTRUCT::time) of the physical input the watchdog let through.
std::atomic<bool> g_wdAny{false};
std::atomic<uint32_t> g_wdFirst{0};
std::atomic<uint32_t> g_wdLast{0};
std::atomic<DWORD> g_threadId{0};
std::atomic<HWND> g_notify{nullptr};
std::atomic<bool> g_keyboardCapture{false};

// Hook thread only.
LONG g_lastPenX = LONG_MIN;
LONG g_lastPenY = LONG_MIN;
click_routing::PressTracker g_presses;
bool g_wdActive = false;
int g_depth = 0;  // > 0 while the hooks after ours run (see mouseProc)
HHOOK g_hook = nullptr;
HHOOK g_keyboardHook = nullptr;

std::thread g_thread;
std::thread g_watchdog;
HANDLE g_stop = nullptr;

constexpr UINT kMsgKeyboardHook = WM_USER + 7;
constexpr UINT kMsgReinstall = WM_USER + 8;

int64_t packPos(int x, int y) { return (static_cast<int64_t>(x) << 32) | static_cast<uint32_t>(y); }

bool engineAlive() { return nowMs() - g_lastHeartbeat.load(std::memory_order_relaxed) < kWatchdogMs; }

bool wantRedirect(uint64_t now, POINT pt) {
    click_routing::ForeignInput in;
    in.now = now;
    in.lastForeignMove = g_lastForeignMove.load(std::memory_order_relaxed);
    in.lastPhysical = g_lastPhysical.load(std::memory_order_relaxed);
    in.lastPenOrTouch = std::max({g_lastPenPromoted.load(std::memory_order_relaxed),
                                  g_lastTouchPromoted.load(std::memory_order_relaxed),
                                  g_lastPenSeen.load(std::memory_order_relaxed)});
    in.cursorAtOurs = g_injectedValid.load(std::memory_order_relaxed) &&
                      g_injectedPos.load(std::memory_order_relaxed) == packPos(pt.x, pt.y);
    return click_routing::redirectForeign(in);
}

LRESULT CALLBACK mouseProc(int code, WPARAM wp, LPARAM lp) {
    // While the hook is installed again both copies are in the chain for a moment: the
    // second one (called from the first's CallNextHookEx) passes on what the first decided.
    if (code != HC_ACTION || g_depth > 0) return CallNextHookEx(g_hook, code, wp, lp);
    const auto* m = reinterpret_cast<const MSLLHOOKSTRUCT*>(lp);
    const uint64_t now = nowMs();
    const UINT msg = static_cast<UINT>(wp);
    const ULONG_PTR extra = m->dwExtraInfo;
    const bool ours = extra == kInjectedTag;
    const bool pen = isPenPromoted(extra);
    const bool touch = isPenOrTouchPromoted(extra) && !pen;
    const bool injected = !ours && !pen && !touch && (m->flags & LLMHF_INJECTED) != 0;
    const bool physical = !ours && !pen && !touch && !injected;
    bool down = false;
    const int button = buttonOfMessage(msg, m->mouseData, &down);
    const bool wheel = msg == WM_MOUSEWHEEL || msg == WM_MOUSEHWHEEL;
    HWND notify = g_notify.load(std::memory_order_relaxed);

    if (touch) g_lastTouchPromoted.store(now, std::memory_order_relaxed);
    if (pen) {
        g_lastPenPromoted.store(now, std::memory_order_relaxed);
        if (notify && (m->pt.x != g_lastPenX || m->pt.y != g_lastPenY || msg != WM_MOUSEMOVE)) {
            g_lastPenX = m->pt.x;
            g_lastPenY = m->pt.y;
            PostMessageW(notify, WM_MM_NATIVE_PEN, static_cast<WPARAM>(static_cast<LONG_PTR>(m->pt.x)),
                         static_cast<LPARAM>(m->pt.y));
        }
    }
    // Counted for the health check: everything but our own input (software input and
    // the pen only make the count larger, never smaller than Raw Input's).
    if (!ours) g_eventsSeen.fetch_add(1, std::memory_order_relaxed);
    if (physical) g_lastPhysical.store(now, std::memory_order_relaxed);
    if (injected && msg == WM_MOUSEMOVE) g_lastForeignMove.store(now, std::memory_order_relaxed);

    bool pass = true;
    bool redirect = false;
    bool byWatchdog = false;
    const bool alive = engineAlive();
    if (!ours && g_blocking.load(std::memory_order_relaxed)) {
        if (pen) pass = !g_blockPenPromotion.load(std::memory_order_relaxed);
        else if (touch) pass = !g_blockTouchPromotion.load(std::memory_order_relaxed);
        else if (injected) pass = !g_blockForeign.load(std::memory_order_relaxed);
        else pass = false;  // physical: the engine delivers it from Raw Input
        if (!pass && !alive) {
            pass = true;  // watchdog: never trap the user
            byWatchdog = physical;
        }
        if (injected && pass && alive && notify && g_redirectForeign.load(std::memory_order_relaxed) &&
            ((button >= 0 && down) || wheel)) {
            redirect = wantRedirect(now, m->pt);
        }
    }
    // The release of a press that was handed to the engine goes there as well.
    if (injected && button >= 0 && !down && notify &&
        (g_redirectedHeld.load(std::memory_order_relaxed) & (1u << button))) {
        redirect = true;
    }
    // A release whose press reached the windows must reach them too (else Windows keeps
    // the button held and the next clicks go to the window that has it).
    const bool follow = !ours && button >= 0 && !down && g_presses.held(button);
    if (redirect) {
        if (PostMessageW(notify, WM_MM_FOREIGN_MOUSE, wp, static_cast<LPARAM>(m->mouseData))) {
            if (button >= 0) {
                if (down) g_redirectedHeld.fetch_or(1u << button, std::memory_order_relaxed);
                else g_redirectedHeld.fetch_and(~(1u << button), std::memory_order_relaxed);
            }
        } else {
            redirect = false;  // could not hand it over: it goes on as it is
            pass = true;
            if (button >= 0 && !down) g_redirectedHeld.fetch_and(~(1u << button), std::memory_order_relaxed);
        }
    }
    const bool reaches = follow || (pass && !redirect);
    if (!ours && button >= 0) {
        if (down) g_presses.press(button, reaches);
        else g_presses.release(button, reaches);
        g_othersHeld.store(g_presses.heldMask(), std::memory_order_relaxed);
    }
    // The pen tip: a press counts only when it reaches the windows; leaving the screen
    // always counts (else the engine would think the pen still presses).
    if (pen && notify && button == 0 && (reaches || !down)) {
        PostMessageW(notify, WM_MM_NATIVE_PEN_TIP, down ? 1 : 0, 0);
    }
    if (byWatchdog) {
        if (!g_wdActive) {
            g_wdActive = true;
            g_wdFirst.store(m->time, std::memory_order_relaxed);
        }
        g_wdLast.store(m->time, std::memory_order_relaxed);
        g_wdAny.store(true, std::memory_order_relaxed);
    } else if (alive) {
        g_wdActive = false;
    }
    if (!reaches) {
        if (!redirect) g_blockedCount.fetch_add(1, std::memory_order_relaxed);
        return 1;
    }
    ++g_depth;
    LRESULT r = CallNextHookEx(g_hook, code, wp, lp);
    --g_depth;
    return r;
}

LRESULT CALLBACK keyboardProc(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION && g_keyboardCapture.load(std::memory_order_relaxed)) {
        const auto* k = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lp);
        // Injected keys (ours, the on-screen keyboard, remote control) pass; physical
        // ones are re-sent by the engine once it knows the keyboard.
        if (!(k->flags & LLKHF_INJECTED) && engineAlive()) return 1;
    }
    return CallNextHookEx(g_keyboardHook, code, wp, lp);
}

void updateKeyboardHook() {
    // Installed only while needed: a keyboard hook costs every key press a round trip.
    bool want = g_keyboardCapture.load();
    if (want && !g_keyboardHook) {
        g_keyboardHook = SetWindowsHookExW(WH_KEYBOARD_LL, keyboardProc, GetModuleHandleW(nullptr), 0);
        if (!g_keyboardHook) logf("SetWindowsHookEx(WH_KEYBOARD_LL) failed: %lu", GetLastError());
    } else if (!want && g_keyboardHook) {
        UnhookWindowsHookEx(g_keyboardHook);
        g_keyboardHook = nullptr;
    }
}

void reinstallHooks() {
    // The new hook first: no moment without one (the old one, if Windows still calls
    // it, sees g_depth > 0 and passes on).
    HHOOK fresh = SetWindowsHookExW(WH_MOUSE_LL, mouseProc, GetModuleHandleW(nullptr), 0);
    if (!fresh) {
        logf("input hook: installing again failed: %lu", GetLastError());
        return;
    }
    HHOOK old = g_hook;
    g_hook = fresh;
    if (old) UnhookWindowsHookEx(old);
    if (g_keyboardHook) {
        HHOOK k = SetWindowsHookExW(WH_KEYBOARD_LL, keyboardProc, GetModuleHandleW(nullptr), 0);
        if (k) {
            UnhookWindowsHookEx(g_keyboardHook);
            g_keyboardHook = k;
        }
    }
    logf("input hook installed again");
}

void threadMain(HANDLE ready) {
    g_threadId = GetCurrentThreadId();
    // Create the message queue before signalling so PostThreadMessage works.
    MSG msg;
    PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    g_hook = SetWindowsHookExW(WH_MOUSE_LL, mouseProc, GetModuleHandleW(nullptr), 0);
    if (!g_hook) logf("SetWindowsHookEx(WH_MOUSE_LL) failed: %lu", GetLastError());
    SetEvent(ready);

    // Nothing but the hooks runs on this thread: anything slow here could make Windows
    // drop the hook (see reinstall). The watchdog has a thread of its own.
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == kMsgKeyboardHook) {
            updateKeyboardHook();
            continue;
        }
        if (msg.message == kMsgReinstall) {
            reinstallHooks();
            continue;
        }
        DispatchMessageW(&msg);
    }
    if (g_keyboardHook) UnhookWindowsHookEx(g_keyboardHook);
    g_keyboardHook = nullptr;
    if (g_hook) UnhookWindowsHookEx(g_hook);
    g_hook = nullptr;
}

void watchdogMain(HANDLE stop) {
    while (WaitForSingleObject(stop, 250) == WAIT_TIMEOUT) {
        if (g_blocking.load() && !engineAlive() && !g_tripped.load()) {
            g_tripped = true;
            logf("watchdog: engine heartbeat lost, releasing input");
            system_cursor::restore();
        }
    }
}
}  // namespace

bool start() {
    if (g_thread.joinable()) return true;
    heartbeat();
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_thread = std::thread(threadMain, ready);
    WaitForSingleObject(ready, 5000);
    CloseHandle(ready);
    g_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (g_stop) g_watchdog = std::thread(watchdogMain, g_stop);
    return g_hook != nullptr;
}

void stop() {
    g_blocking = false;
    g_redirectForeign = false;
    g_keyboardCapture = false;
    if (g_stop) SetEvent(g_stop);
    if (g_watchdog.joinable()) g_watchdog.join();
    if (g_stop) CloseHandle(g_stop);
    g_stop = nullptr;
    if (!g_thread.joinable()) return;
    PostThreadMessageW(g_threadId.load(), WM_QUIT, 0, 0);
    g_thread.join();
}

void reinstall() {
    if (DWORD tid = g_threadId.load()) PostThreadMessageW(tid, kMsgReinstall, 0, 0);
}

void setNotifyWindow(HWND hwnd) { g_notify = hwnd; }

void setBlocking(bool b) {
    if (b) heartbeat();
    g_blocking = b;
}
bool isBlocking() { return g_blocking.load(); }
void setBlockForeignInjected(bool b) { g_blockForeign = b; }
void setRedirectForeign(bool on) { g_redirectForeign = on; }
void setKeyboardCapture(bool capture) {
    if (capture) heartbeat();
    if (g_keyboardCapture.exchange(capture) == capture) return;
    logf("keyboard pairing capture %s", capture ? "on" : "off");
    if (DWORD tid = g_threadId.load()) PostThreadMessageW(tid, kMsgKeyboardHook, 0, 0);
}
bool keyboardCapture() { return g_keyboardCapture.load(); }
void setBlockTouchPromotion(bool b) { g_blockTouchPromotion = b; }
void setBlockPenPromotion(bool b) { g_blockPenPromotion = b; }
uint64_t blockedCount() { return g_blockedCount.load(); }
uint64_t lastTouchPromotedTick() { return g_lastTouchPromoted.load(std::memory_order_relaxed); }
uint64_t lastPenPromotedTick() { return g_lastPenPromoted.load(std::memory_order_relaxed); }
uint64_t eventsSeen() { return g_eventsSeen.load(std::memory_order_relaxed); }
uint64_t lastPhysicalTick() { return g_lastPhysical.load(std::memory_order_relaxed); }

void noteInjectedPosition(int x, int y) {
    g_injectedPos.store(packPos(x, y), std::memory_order_relaxed);
    g_injectedValid.store(true, std::memory_order_relaxed);
}
void notePenActivity() { g_lastPenSeen.store(nowMs(), std::memory_order_relaxed); }
unsigned othersHeld() { return g_othersHeld.load(std::memory_order_relaxed); }
unsigned redirectedHeld() { return g_redirectedHeld.load(std::memory_order_relaxed); }

void heartbeat() {
    g_lastHeartbeat.store(nowMs(), std::memory_order_relaxed);
}

bool watchdogTripped() {
    if (g_tripped.load() && engineAlive()) {
        g_tripped = false;
        return true;
    }
    return false;
}

bool passedByWatchdog(uint32_t messageTime) {
    if (!g_wdAny.load(std::memory_order_relaxed)) return false;
    uint32_t first = g_wdFirst.load(std::memory_order_relaxed);
    uint32_t last = g_wdLast.load(std::memory_order_relaxed);
    // Tick counts wrap after 49.7 days: compare the differences.
    return static_cast<int32_t>(messageTime - first) >= 0 && static_cast<int32_t>(last - messageTime) >= 0;
}

}  // namespace mm::input_hook
