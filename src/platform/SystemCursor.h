// Hiding / restoring the real Windows cursor.
//
// The real cursor is still used to deliver clicks (it is warped to whichever
// pointer is acting), but it must not be visible: every system cursor shape is
// replaced by a transparent one with SetSystemCursor. restore() puts back copies
// taken just before hiding (falling back to reloading the cursor scheme with
// SPI_SETCURSORS when no usable copy exists). Safe to call from any thread.
#pragma once

namespace mm::system_cursor {

void hide();
void restore();
bool isHidden();
// While hidden: hides again if another process put visible cursors back (the user
// app and the secure desktop helper hand the cursor over at every lock / unlock).
void ensureHidden();

}  // namespace mm::system_cursor
