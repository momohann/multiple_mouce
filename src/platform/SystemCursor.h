// Hiding / restoring the real Windows cursor.
//
// The real cursor is still used to deliver clicks (it is warped to whichever
// pointer is acting), but it must not be visible: every system cursor shape is
// replaced by a transparent one with SetSystemCursor and put back with
// SPI_SETCURSORS. Safe to call from any thread.
#pragma once

namespace mm::system_cursor {

void hide();
void restore();
bool isHidden();

}  // namespace mm::system_cursor
