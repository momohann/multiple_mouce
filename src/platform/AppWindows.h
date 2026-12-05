// Queries about application windows (top-level windows as Windows' Alt+Tab knows
// them) used by the per pointer window / tab feature.
#pragma once

#include <string>
#include <vector>

#include "core/Geometry.h"
#include "core/Settings.h"
#include "platform/Win.h"

namespace mm::app_windows {

struct WindowInfo {
    HWND hwnd = nullptr;
    std::string exe;    // executable file name (UTF-8), e.g. "msedge.exe"
    std::string title;  // window title (UTF-8)
    RectI rect;         // visible frame
    bool minimized = false;
};

bool isOwnWindow(HWND hwnd);
bool isCloaked(HWND hwnd);

// The application window a click at (x, y) belongs to: the root owner of the window
// under the point, skipping this process' windows, transparent overlays, menus and
// tooltips. nullptr when there is none.
HWND appWindowAt(int x, int y);

// The window that currently controls the cursor at (x, y) (root of the window under
// the point), used to attribute a hidden cursor to a window.
HWND rootWindowAt(int x, int y);

bool describe(HWND hwnd, WindowInfo& out);
// Application windows in z-order (topmost first), like the Alt+Tab list.
std::vector<WindowInfo> enumerate();

// Visible, not minimised and not cloaked (e.g. on another virtual desktop).
bool isShown(HWND hwnd);
// `above` is above `below` in z-order and covers it completely.
bool covers(HWND above, HWND below);
RectI frameRect(HWND hwnd);

// A window satisfying the fixed-mode rule; `preferred` wins while it still matches.
HWND findMatching(const WindowTargetSettings& rule, HWND preferred);

// "msedge — YouTube - Microsoft Edge" (title shortened).
std::string shortDescription(const WindowInfo& w);

}  // namespace mm::app_windows
