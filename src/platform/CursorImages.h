// The Windows pointer scheme as images, so a pointer can look exactly like the
// Windows cursor in each state (only drawn in its own color), and the mapping from
// the cursor an application set to that state.
#pragma once

#include <cstdint>
#include <vector>

#include "core/Settings.h"
#include "platform/Win.h"

namespace mm::cursor_images {

// Straight (not premultiplied) 0xAARRGGBB pixels, top-down.
struct Image {
    int w = 0;
    int h = 0;
    int hotX = 0;
    int hotY = 0;
    bool inverting = false;  // monochrome cursor with screen-inverting pixels (I-beam)
    std::vector<uint32_t> px;
    bool valid() const { return w > 0 && h > 0 && px.size() == static_cast<size_t>(w) * static_cast<size_t>(h); }
};

// Call before the system cursor is hidden: remembers the shared system cursor
// handles and copies of their current images. Safe to call again.
void init();
// The pointer scheme or size changed (WM_SETTINGCHANGE): drop cached images.
void refresh();

// The state a cursor handle stands for (GetCursorInfo().hCursor); Normal when the
// cursor is not one of the Windows cursors (an application's own cursor).
CursorRole roleOf(HCURSOR cursor);
// Like roleOf, but false for a cursor that is none of the Windows cursors.
bool systemRoleOf(HCURSOR cursor, CursorRole& out);
// Windows pointer size in pixels at 96 DPI (Settings > Accessibility > Mouse pointer).
int baseSize();

// The Windows cursor for `role` (Drag uses Normal) at about `px` pixels. Cached.
bool windowsCursor(CursorRole role, int px, Image& out);

// Converts an icon / cursor to pixels at its own size.
bool iconToImage(HICON icon, Image& out);
// Scales with high quality (GDI+ must be running).
Image scaled(const Image& in, int w, int h);

// Duotone: dark parts become `dark`, light parts `light`; strongly colored parts
// (e.g. the busy ring) stay as they are. Inverting cursors get a dark outline.
void tint(Image& img, const Color& light, const Color& dark);

}  // namespace mm::cursor_images
