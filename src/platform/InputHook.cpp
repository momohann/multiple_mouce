#include "platform/InputHook.h"

#include <atomic>
#include <climits>
#include <thread>

#include "platform/Log.h"
#include "platform/SystemCursor.h"

namespace mm::input_hook {

namespace {
std::atomic<bool> g_blocking{false};
std::atomic<bool> g_blockForeign{true};
std::atomic<uint64_t> g_lastHeartbeat{0};
std::atomic<bool> g_tripped{false};
std::atomic<bool> g_blockTouchPromotion{false};
std::atomic<bool> g_blockPenPromotion{false};
std::atomic<uint64_t> g_blockedCount{0};
std::atomic<DWORD> g_threadId{0};
std::atomic<HWND> g_notify{nullptr};
LONG g_lastPenX = LONG_MIN;
LONG g_lastPenY = LONG_MIN;
std::thread g_thread;
HHOOK g_hook = nullptr;

bool engineAlive() { return nowMs() - g_lastHeartbeat.load(std::memory_order_relaxed) < kWatchdogMs; }

LRESULT CALLBACK mouseProc(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION) {
        const auto* m = reinterpret_cast<const MSLLHOOKSTRUCT*>(lp);
        if (isPenPromoted(m->dwExtraInfo)) {
            HWND n = g_notify.load(std::memory_order_relaxed);
            if (n && (m->pt.x != g_lastPenX || m->pt.y != g_lastPenY || wp != WM_MOUSEMOVE)) {
                g_lastPenX = m->pt.x;
                g_lastPenY = m->pt.y;
                PostMessageW(n, WM_MM_NATIVE_PEN, static_cast<WPARAM>(static_cast<LONG_PTR>(m->pt.x)),
                             static_cast<LPARAM>(m->pt.y));
            }
            // Only a tip that actually reaches the windows counts as "pen pressed".
            if (n && !g_blockPenPromotion.load(std::memory_order_relaxed) &&
                (wp == WM_LBUTTONDOWN || wp == WM_LBUTTONUP)) {
                PostMessageW(n, WM_MM_NATIVE_PEN_TIP, wp == WM_LBUTTONDOWN ? 1 : 0, 0);
            }
        }
    }
    if (code == HC_ACTION && g_blocking.load(std::memory_order_relaxed)) {
        const auto* m = reinterpret_cast<const MSLLHOOKSTRUCT*>(lp);
        bool pass = false;
        if (m->dwExtraInfo == kInjectedTag) {
            pass = true;  // our own injection
        } else if (isPenPromoted(m->dwExtraInfo)) {
            // Pen / touch are handled natively by Windows.
            pass = !g_blockPenPromotion.load(std::memory_order_relaxed);
        } else if (isPenOrTouchPromoted(m->dwExtraInfo)) {
            pass = !g_blockTouchPromotion.load(std::memory_order_relaxed);
        } else if ((m->flags & LLMHF_INJECTED) && !g_blockForeign.load(std::memory_order_relaxed)) {
            pass = true;
        } else if (!engineAlive()) {
            pass = true;  // watchdog: never trap the user
        }
        if (!pass) {
            g_blockedCount.fetch_add(1, std::memory_order_relaxed);
            return 1;
        }
    }
    return CallNextHookEx(g_hook, code, wp, lp);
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

    UINT_PTR timer = SetTimer(nullptr, 0, 500, nullptr);
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_TIMER) {
            if (g_blocking.load() && !engineAlive() && !g_tripped.load()) {
                g_tripped = true;
                logf("watchdog: engine heartbeat lost, releasing input");
                system_cursor::restore();
            }
            continue;
        }
        DispatchMessageW(&msg);
    }
    KillTimer(nullptr, timer);
    if (g_hook) UnhookWindowsHookEx(g_hook);
    g_hook = nullptr;
}
}  // namespace

bool start() {
    if (g_thread.joinable()) return true;
    heartbeat();
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_thread = std::thread(threadMain, ready);
    WaitForSingleObject(ready, 5000);
    CloseHandle(ready);
    return g_hook != nullptr;
}

void stop() {
    g_blocking = false;
    if (!g_thread.joinable()) return;
    PostThreadMessageW(g_threadId.load(), WM_QUIT, 0, 0);
    g_thread.join();
}

void setNotifyWindow(HWND hwnd) { g_notify = hwnd; }

void setBlocking(bool b) {
    if (b) heartbeat();
    g_blocking = b;
}
bool isBlocking() { return g_blocking.load(); }
void setBlockForeignInjected(bool b) { g_blockForeign = b; }
void setBlockTouchPromotion(bool b) { g_blockTouchPromotion = b; }
void setBlockPenPromotion(bool b) { g_blockPenPromotion = b; }
uint64_t blockedCount() { return g_blockedCount.load(); }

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

}  // namespace mm::input_hook
