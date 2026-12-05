#include "platform/SystemCursor.h"

#include <atomic>
#include <mutex>

#include "platform/Log.h"
#include "platform/SystemMouse.h"
#include "platform/Win.h"

namespace mm::system_cursor {

namespace {
std::mutex g_mutex;
std::atomic<bool> g_hidden{false};

// OCR_* ids of every system cursor shape (including the Windows 10 pin/person ones).
const DWORD kCursorIds[] = {
    32512,  // OCR_NORMAL
    32513,  // OCR_IBEAM
    32514,  // OCR_WAIT
    32515,  // OCR_CROSS
    32516,  // OCR_UP
    32642,  // OCR_SIZENWSE
    32643,  // OCR_SIZENESW
    32644,  // OCR_SIZEWE
    32645,  // OCR_SIZENS
    32646,  // OCR_SIZEALL
    32648,  // OCR_NO
    32649,  // OCR_HAND
    32650,  // OCR_APPSTARTING
    32651,  // OCR_HELP
    32671,  // OCR_PIN
    32672,  // OCR_PERSON
};

HCURSOR makeTransparentCursor() {
    // AND mask all 1 (keep screen), XOR mask all 0 (no change) => invisible.
    BYTE andMask[32 * 32 / 8];
    BYTE xorMask[32 * 32 / 8];
    memset(andMask, 0xFF, sizeof(andMask));
    memset(xorMask, 0x00, sizeof(xorMask));
    return CreateCursor(GetModuleHandleW(nullptr), 0, 0, 32, 32, andMask, xorMask);
}
}  // namespace

void hide() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_hidden.load()) return;
    restore_record::setDword(L"CursorsHidden", 1);
    int ok = 0;
    for (DWORD id : kCursorIds) {
        HCURSOR c = makeTransparentCursor();  // SetSystemCursor takes ownership
        if (c && SetSystemCursor(c, id)) {
            ++ok;
        } else if (c) {
            DestroyCursor(c);
        }
    }
    g_hidden = true;
    logf("system cursor hidden (%d shapes)", ok);
}

void restore() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_hidden.load()) return;
    SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0);
    restore_record::remove(L"CursorsHidden");
    g_hidden = false;
    logf("system cursor restored");
}

bool isHidden() { return g_hidden.load(); }

}  // namespace mm::system_cursor
