// Hiding / restoring the real Windows cursor.
//
// The real cursor is still used to deliver clicks (it is warped to whichever
// pointer is acting), but it must not be visible: every system cursor shape is
// replaced by a transparent one with SetSystemCursor. restore() puts back copies
// taken just before hiding (falling back to reloading the cursor scheme with
// SPI_SETCURSORS when no usable copy exists). Safe to call from any thread.
#pragma once

#include "platform/Win.h"

namespace mm::system_cursor {

void hide();
void restore();
bool isHidden();
// While hidden: hides again if another process put visible cursors back (the user
// app and the secure desktop helper hand the cursor over at every lock / unlock).
void ensureHidden();

// What the real cursor shows at the moment (GetCursorInfo).
enum class Shown {
    System,  // one of Windows' cursor shapes (drawn by our pointers while hidden), or a
             // copy of one taken while hidden
    Custom,  // the application's own cursor: never hidden by hide(), so it is visible
    Hidden,  // no cursor (hidden, or the application's own cursor draws nothing)
};
// `showing` / `cursor`: CURSORINFO::flags & CURSOR_SHOWING, CURSORINFO::hCursor.
Shown classify(bool showing, HCURSOR cursor);
// True for the shared handle of a Windows cursor shape (IDC_ARROW, IDC_IBEAM ...).
bool isSystemCursor(HCURSOR cursor);

}  // namespace mm::system_cursor
