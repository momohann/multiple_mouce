// Platform independent rules for the per pointer window / tab feature:
// matching a window against a pointer's rule and deciding whether a pointer stays
// visible while an application (game, video player) hides the cursor.
#pragma once

#include <string>

#include "core/Settings.h"

namespace mm {

// Case-insensitive (ASCII letters) substring test on UTF-8 text. An empty needle
// matches everything.
bool containsNoCase(const std::string& haystack, const std::string& needle);
bool equalsNoCase(const std::string& a, const std::string& b);

// True when a window (executable file name + title) satisfies the fixed-mode rule.
// A rule without process and title matches nothing (nothing has been chosen yet).
bool windowMatchesRule(const WindowTargetSettings& rule, const std::string& exeName, const std::string& title);

// Whether the active tab of a window can be assumed to be the rule's tab without
// asking the application: browsers, Explorer, Terminal, Notepad... put the name of
// the active tab into the window title.
bool titleShowsTab(const std::string& windowTitle, const std::string& tabContains);

// Facts about one pointer while at least one window has hidden the cursor.
struct HiddenCursorFacts {
    // The window this pointer uses (selected / assigned) exists, is shown and is
    // not covered by the window that hides the cursor.
    bool usingWindowVisible = false;
    // That window is one of the windows that hide the cursor.
    bool usingWindowHides = false;
    // The window under the pointer hides the cursor.
    bool underPointerHides = false;
};

// true => draw the pointer.
//  OtherWindow: shown only when the pointer uses a different window that is still
//               visible ("別ウィンドウがある場合に限り"). Without such a window the
//               pointer follows the window under it.
//  Always:      always shown.
//  Never:       hidden whenever its window or the window under it hides the cursor.
bool visibleWhileCursorHidden(HiddenCursorRule rule, const HiddenCursorFacts& f);

}  // namespace mm
