// The look of the settings window: a light or a dark palette, thin flat borders and
// flat tabs. Only documented Windows calls are used (theme class names for the dark
// parts of the common controls are ignored by Windows versions without them).
#pragma once

#include <string>

#include "platform/Win.h"

#include <commctrl.h>

namespace mm::ui::theme {

struct Palette {
    bool dark = false;
    bool highContrast = false;  // Windows' high contrast: system colours, nothing custom
    COLORREF bg;        // window and page background
    COLORREF surface;   // edit boxes and lists
    COLORREF text;
    COLORREF note;      // explanations (still easy to read)
    COLORREF header;    // section headings
    COLORREF rule;      // thin lines under headings and tabs
    COLORREF border;    // frames of edit boxes and lists
    COLORREF accent;    // selected tab, the frame of the box being typed in
    COLORREF disabled;
    COLORREF tabHover;
    COLORREF tabSelected;
    COLORREF good;      // "in use" in the device list
    COLORREF faint;     // devices that are not connected
};

// Chooses the palette: "light" | "dark" | "system" (Windows' app mode).
void set(const std::string& setting);
const Palette& colors();
bool systemPrefersDark();
HBRUSH brush(COLORREF c);  // kept for the whole run

// The title bar follows the palette (Windows 10 2004 and later).
void titleBar(HWND top);
// Gives one control the look of the palette: a thin 1 px frame instead of the 3D edge
// for edit boxes and lists (those created with WS_BORDER), dark scroll bars, buttons
// and lists in the dark palette, flat tabs. Can be called again after a change.
void control(HWND h);
// NM_CUSTOMDRAW of a check box or radio button in the dark palette (Windows draws
// their text black): draws it and returns true with the result to return.
bool customDrawButton(const NMHDR* nm, LRESULT& result);

}  // namespace mm::ui::theme
