// Per pointer window / tab ("使用するタブ") and the visibility rule for cursors
// hidden by games / video players.
//
//  * Standard mode: like Windows, the window (and therefore its active tab) a pointer
//    clicked becomes the window that pointer uses.
//  * Fixed mode: the pointer uses the window matching its rule. Clicking into that
//    window while another tab is active switches to the rule's tab first (the click
//    is consumed, like a click that only activates a window). Optionally the pointer
//    cannot leave the window.
//  * When an application hides the cursor, each pointer is shown or hidden according
//    to its HiddenCursorRule (core/WindowRules).
#include <cmath>

#include "core/WindowRules.h"
#include "engine/EngineImpl.h"
#include "platform/AppWindows.h"
#include "platform/Log.h"

#ifndef CURSOR_SUPPRESSED
#define CURSOR_SUPPRESSED 0x00000002
#endif

namespace mm {

namespace {
int roundi(double v) { return static_cast<int>(std::lround(v)); }

// The application window that controls the cursor at a point (root owner of the
// window under it), comparable with Pointer::usingWnd.
HWND cursorWindowAt(int x, int y) {
    HWND root = app_windows::rootWindowAt(x, y);
    if (!root) return nullptr;
    HWND owner = GetAncestor(root, GA_ROOTOWNER);
    return owner ? owner : root;
}
}  // namespace

void Engine::Impl::setUsingWindow(Pointer& p, HWND w) {
    p.usingWnd = w;
    std::string text;
    app_windows::WindowInfo info;
    if (w && app_windows::describe(w, info)) text = app_windows::shortDescription(info);
    if (text != p.usingText) {
        p.usingText = std::move(text);
        p.tabSettledTitle.clear();
        publishPointerInfo();
    }
}

void Engine::Impl::onPointerClick(Pointer& p) {
    if (p.settings.target.mode != WindowTargetMode::Standard) return;
    HWND w = app_windows::appWindowAt(roundi(p.pos.x), roundi(p.pos.y));
    if (w && w != p.usingWnd) {
        setUsingWindow(p, w);
        refreshHiddenByApp();
    }
}

void Engine::Impl::updateWindowTargets() {
    uint64_t now = nowMs();
    for (auto& [id, ptr] : pointers_) {
        Pointer& p = *ptr;
        const WindowTargetSettings& t = p.settings.target;
        if (t.mode == WindowTargetMode::Fixed && !p.digitizer) {
            // Once found, a window stays this pointer's window until it closes, even
            // though its title follows the active tab; the rule is for finding it.
            HWND w = p.usingWnd;
            app_windows::WindowInfo info;
            bool still = w && app_windows::describe(w, info) && (t.process.empty() || equalsNoCase(t.process, info.exe));
            if (!still) {
                w = nullptr;
                if (now - p.lastWindowSearch >= 1000) {
                    p.lastWindowSearch = now;
                    w = app_windows::findMatching(t, nullptr);
                }
            }
            bool found = w != nullptr;
            if (found != p.windowFound && (found || !still)) {
                p.windowFound = found;
                publishPointerInfo();
            }
            setUsingWindow(p, w);
            bool confine = t.confine && w && app_windows::isShown(w);
            RectI rect = confine ? app_windows::frameRect(w) : RectI{};
            if (confine != p.windowConfined || !(rect == p.windowRect)) {
                p.windowConfined = confine;
                p.windowRect = rect;
                refreshAllowed(p);
            }
        } else {
            if (p.windowConfined) {
                p.windowConfined = false;
                p.windowRect = {};
                refreshAllowed(p);
            }
            if (!p.windowFound) {
                p.windowFound = true;
                publishPointerInfo();
            }
            // Keep the description current (titles follow the active tab).
            setUsingWindow(p, p.usingWnd && IsWindow(p.usingWnd) ? p.usingWnd : nullptr);
        }
    }
}

bool Engine::Impl::maybeSwitchTab(Pointer& p) {
    const WindowTargetSettings& t = p.settings.target;
    if (p.digitizer || t.mode != WindowTargetMode::Fixed || t.tabContains.empty()) return false;
    HWND w = p.usingWnd;
    if (!w || !IsWindow(w)) return false;
    if (app_windows::appWindowAt(roundi(p.pos.x), roundi(p.pos.y)) != w) return false;
    app_windows::WindowInfo info;
    if (!app_windows::describe(w, info)) return false;
    if (titleShowsTab(info.title, t.tabContains)) return false;
    // Already asked for this state (tab not found, or the app does not show it in
    // its title): never swallow clicks over and over.
    if (!p.tabSettledTitle.empty() && p.tabSettledTitle == info.title) return false;
    uint64_t now = nowMs();
    if (now - p.lastTabSwitch < 1500 || tabWorker_.pending() > 4) return false;
    p.lastTabSwitch = now;

    std::wstring tab = widen(t.tabContains);
    HWND engine = hwnd_;
    uint32_t id = p.id;
    tabWorker_.post([engine, w, tab, id] {
        app_tabs::selectTab(w, tab);
        Sleep(250);  // give the application time to update its title
        auto* r = new TabResult;
        r->pointer = id;
        wchar_t buf[512] = {};
        GetWindowTextW(w, buf, 512);
        r->title = narrow(std::wstring(buf));
        if (!PostMessageW(engine, WM_MM_TAB_RESULT, 0, reinterpret_cast<LPARAM>(r))) delete r;
    });
    logf("pointer %u: switching to tab \"%s\"", p.id, t.tabContains.c_str());
    return true;
}

void Engine::Impl::onTabResult(TabResult* r) {
    if (!r) return;
    if (Pointer* p = findPointer(r->pointer)) p->tabSettledTitle = r->title;
    delete r;
}

void Engine::Impl::sampleHiddenCursor() {
    uint64_t now = nowMs();
    POINT cur{};
    HWND atCursor = GetCursorPos(&cur) ? cursorWindowAt(cur.x, cur.y) : nullptr;
    for (auto it = hidingWindows_.begin(); it != hidingWindows_.end();) {
        // A record that the real cursor has not re-confirmed for a while is stale:
        // otherwise a pointer that ended up hidden could never be shown again by
        // moving it.
        bool stale = it->first != atCursor && now - it->second > 4000;
        if (!app_windows::isShown(it->first) || stale) it = hidingWindows_.erase(it);
        else ++it;
    }
    // Right after we moved the real cursor the window under it may not have set
    // its cursor yet; wait for a stable sample.
    if (now - injector_.lastMoveTick() < 150) return;
    CURSORINFO ci{};
    ci.cbSize = sizeof(ci);
    if (!GetCursorInfo(&ci) || (ci.flags & CURSOR_SUPPRESSED)) return;
    bool hidden = !(ci.flags & CURSOR_SHOWING) || ci.hCursor == nullptr;
    HWND w = cursorWindowAt(ci.ptScreenPos.x, ci.ptScreenPos.y);
    if (!w || app_windows::isOwnWindow(w)) return;
    // Text editors hide the cursor while you type and show it again on the next
    // mouse move; that is not an app that wants no pointer at all.
    if (hidden && now - lastKeyTick_ < 1500) return;
    // While the pen is used Windows hides the cursor for the pen: that says nothing
    // about the app (and used to hide the mouse pointers until the next click).
    if (hidden && now - lastPenTick_ < 3000) return;
    if (hidden) hidingWindows_[w] = now;
    else hidingWindows_.erase(w);
}

void Engine::Impl::refreshHiddenByApp() {
    bool any = !hidingWindows_.empty();
    bool changed = false;
    for (auto& [id, ptr] : pointers_) {
        Pointer& p = *ptr;
        bool hide = false;
        if (any) {
            HiddenCursorFacts f;
            HWND u = p.usingWnd;
            if (u && app_windows::isShown(u)) {
                bool covered = false;
                for (const auto& [w, tick] : hidingWindows_) {
                    if (w != u && app_windows::covers(w, u)) {
                        covered = true;
                        break;
                    }
                }
                f.usingWindowVisible = !covered;
            }
            f.usingWindowHides = u && hidingWindows_.count(u) != 0;
            HWND under = cursorWindowAt(roundi(p.pos.x), roundi(p.pos.y));
            f.underPointerHides = under && hidingWindows_.count(under) != 0;
            hide = !visibleWhileCursorHidden(p.settings.target.hiddenCursor, f);
        }
        if (hide != p.hiddenByApp) {
            p.hiddenByApp = hide;
            updateVisibility(p);
            changed = true;
        }
    }
    if (changed) publishPointerInfo();
}

void Engine::Impl::publishPointerInfo() {
    std::vector<PointerInfo> list;
    for (const auto& [id, p] : pointers_) {
        PointerInfo i;
        i.key = p->key;
        i.usingWindow = p->usingText;
        i.windowFound = p->windowFound;
        i.hiddenByApp = p->hiddenByApp;
        list.push_back(std::move(i));
    }
    {
        std::lock_guard<std::mutex> lock(statusMutex_);
        pointerInfos_ = std::move(list);
    }
    if (ui_) PostMessageW(ui_, WM_MM_POINTER_INFO, 0, 0);
}

}  // namespace mm
