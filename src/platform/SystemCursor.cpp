#include "platform/SystemCursor.h"

#include <atomic>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>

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
    32631,  // IDC_PEN (handwriting)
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

constexpr size_t kCursorCount = sizeof(kCursorIds) / sizeof(kCursorIds[0]);
HCURSOR g_saved[kCursorCount] = {};
bool g_haveSaved = false;

HCURSOR makeTransparentCursor() {
    // AND mask all 1 (keep screen), XOR mask all 0 (no change) => invisible.
    BYTE andMask[32 * 32 / 8];
    BYTE xorMask[32 * 32 / 8];
    memset(andMask, 0xFF, sizeof(andMask));
    memset(xorMask, 0x00, sizeof(xorMask));
    return CreateCursor(GetModuleHandleW(nullptr), 0, 0, 32, 32, andMask, xorMask);
}

// True when the cursor draws nothing (e.g. our own blank one, left behind by another
// instance or the other desktop's process). Such a cursor must never be "restored".
bool isTransparent(HCURSOR c) {
    ICONINFO ii{};
    if (!GetIconInfo(c, &ii)) return false;
    bool transparent = true;
    HDC dc = GetDC(nullptr);
    auto scan = [&](HBITMAP bmp, bool isMask) {
        if (!bmp || !transparent) return;
        BITMAP bm{};
        GetObjectW(bmp, sizeof(bm), &bm);
        if (bm.bmWidth <= 0 || bm.bmHeight <= 0) return;
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = bm.bmWidth;
        bi.bmiHeader.biHeight = -bm.bmHeight;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        std::vector<uint32_t> px(static_cast<size_t>(bm.bmWidth) * static_cast<size_t>(bm.bmHeight));
        if (!GetDIBits(dc, bmp, 0, static_cast<UINT>(bm.bmHeight), px.data(), &bi, DIB_RGB_COLORS)) return;
        size_t half = px.size() / 2;
        for (size_t i = 0; i < px.size() && transparent; ++i) {
            uint32_t rgb = px[i] & 0x00FFFFFF;
            if (isMask) {
                // Monochrome: AND half must be white, XOR half black. Colour: mask white.
                bool andPart = ii.hbmColor != nullptr || i < half;
                if (andPart ? rgb != 0x00FFFFFF : rgb != 0) transparent = false;
            } else if (px[i] != 0) {
                transparent = false;
            }
        }
    };
    scan(ii.hbmMask, true);
    scan(ii.hbmColor, false);
    ReleaseDC(nullptr, dc);
    if (ii.hbmMask) DeleteObject(ii.hbmMask);
    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    return transparent;
}

void freeSaved() {
    for (auto& c : g_saved) {
        if (c) DestroyCursor(c);
        c = nullptr;
    }
    g_haveSaved = false;
}

// Copies of the current system cursors, so restore() puts back exactly what was
// there (the secure desktop helper runs as SYSTEM: reloading the scheme would load
// SYSTEM's cursors into the user's session).
void saveCurrent() {
    freeSaved();
    bool ok = true;
    for (size_t i = 0; i < kCursorCount && ok; ++i) {
        HCURSOR cur = LoadCursorW(nullptr, MAKEINTRESOURCEW(kCursorIds[i]));
        g_saved[i] = cur ? static_cast<HCURSOR>(CopyImage(cur, IMAGE_CURSOR, 0, 0, 0)) : nullptr;
        if (!g_saved[i] || (kCursorIds[i] == 32512 && isTransparent(g_saved[i]))) ok = false;
    }
    if (!ok) {
        freeSaved();
        logf("system cursor: current cursors unusable as restore copies, will reload the scheme");
        return;
    }
    g_haveSaved = true;
}
}  // namespace

void hide() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_hidden.load()) return;
    restore_record::setDword(L"CursorsHidden", 1);
    saveCurrent();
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
    int restored = 0;
    if (g_haveSaved) {
        for (size_t i = 0; i < kCursorCount; ++i) {
            if (g_saved[i] && SetSystemCursor(g_saved[i], kCursorIds[i])) {
                g_saved[i] = nullptr;  // owned by the system now
                ++restored;
            }
        }
        freeSaved();
    }
    if (restored != static_cast<int>(kCursorCount)) SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0);
    restore_record::remove(L"CursorsHidden");
    g_hidden = false;
    logf("system cursor restored");
}

bool isHidden() { return g_hidden.load(); }

void ensureHidden() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_hidden.load()) return;
    HCURSOR arrow = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    if (!arrow || isTransparent(arrow)) return;
    for (DWORD id : kCursorIds) {
        HCURSOR c = makeTransparentCursor();
        if (c && !SetSystemCursor(c, id)) DestroyCursor(c);
    }
    logf("system cursor hidden again (restored by another process)");
}

bool isSystemCursor(HCURSOR cursor) {
    if (!cursor) return false;
    for (DWORD id : kCursorIds) {
        // Shared handles: LoadCursor returns the same handle every time, and
        // SetSystemCursor changes the image behind it, not the handle.
        if (LoadCursorW(nullptr, MAKEINTRESOURCEW(id)) == cursor) return true;
    }
    return false;
}

Shown classify(bool showing, HCURSOR cursor) {
    if (!showing || !cursor) return Shown::Hidden;
    if (isSystemCursor(cursor)) return Shown::System;
    // Games often "hide" the cursor by setting an empty one of their own. Checking the
    // pixels costs a few GDI calls, so remember the answer per handle.
    static std::mutex cacheMutex;
    static std::map<HCURSOR, Shown> cache;
    {
        std::lock_guard<std::mutex> lock(cacheMutex);
        auto it = cache.find(cursor);
        if (it != cache.end()) return it->second;
    }
    Shown shown = Shown::Custom;
    if (isTransparent(cursor)) {
        // A copy an application took of a Windows cursor while we hide them looks like
        // our own blank cursor (monochrome, hotspot at the corner): that is a Windows
        // cursor, not a game hiding the cursor. Any other empty cursor is.
        ICONINFO ii{};
        bool ours = false;
        if (GetIconInfo(cursor, &ii)) {
            BITMAP bm{};
            ours = ii.hbmColor == nullptr && ii.xHotspot == 0 && ii.yHotspot == 0 &&
                   ii.hbmMask && GetObjectW(ii.hbmMask, sizeof(bm), &bm) &&
                   bm.bmWidth == 32 && bm.bmHeight == 64;  // AND + XOR masks of 32x32
            if (ii.hbmMask) DeleteObject(ii.hbmMask);
            if (ii.hbmColor) DeleteObject(ii.hbmColor);
        }
        shown = ours ? Shown::System : Shown::Hidden;
    }
    {
        std::lock_guard<std::mutex> lock(cacheMutex);
        if (cache.size() > 256) cache.clear();  // handles of destroyed cursors are reused
        cache[cursor] = shown;
    }
    return shown;
}

}  // namespace mm::system_cursor
