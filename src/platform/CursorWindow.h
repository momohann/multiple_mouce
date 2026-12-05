// Visual representation of one pointer: a click-through, top-most, per-pixel-alpha
// layered window drawn with GDI+, plus optional ghost windows for pointer trails.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "core/Settings.h"
#include "platform/Win.h"

namespace mm {

enum class HighlightAnim {
    None,
    Ripple,  // expanding ring (click)
    Locate,  // shrinking rings (Ctrl / "find my pointer")
    Flash,   // pulsing ring (manual highlight from the UI / tag highlight / idle)
};

struct CursorVisual {
    AppearanceSettings appearance;
    HighlightSettings highlight;
    std::wstring label;
    bool showLabel = false;               // draw `label` next to the pointer
    CursorRole role = CursorRole::Normal; // state (text, link, resize, drag ...)
    int baseSize = 32;                    // Windows pointer size at 96 DPI
    UINT dpi = 96;
    bool clickLocked = false;
    HighlightAnim anim = HighlightAnim::None;
    double animProgress = 0.0;  // 0..1
};

class CursorWindow {
public:
    CursorWindow();
    ~CursorWindow();
    CursorWindow(const CursorWindow&) = delete;
    CursorWindow& operator=(const CursorWindow&) = delete;

    bool create();
    void destroy();

    // Re-renders the bitmap (call when settings, DPI or animation state change).
    void render(const CursorVisual& v);
    // Positions the hotspot at screen pixel (x, y).
    void moveTo(int x, int y);
    void setVisible(bool visible);
    bool visible() const { return visible_; }
    void bringToTop();
    // Puts the pointer back on top when another top-most window (the taskbar, a
    // menu ...) got above it. Cheap; rate limited unless `force`.
    void ensureTop(bool force = false);
    HWND hwnd() const { return hwnd_; }
    // True when the windows were created in the UI Access z-band (above the taskbar,
    // Start, the lock screen ...).
    static bool inUiAccessBand();

    // Pointer trails: ghost images at the given (older -> newer) hotspot positions.
    void setTrailCount(int count);
    void updateTrail(const std::vector<POINT>& positions);

    static void registerClass();
    // Drops cached custom cursor images (e.g. after the user picked a new file).
    static void clearImageCache();

private:
    struct Surface {
        HDC dc = nullptr;
        HBITMAP bmp = nullptr;
        HGDIOBJ old = nullptr;
        void* bits = nullptr;
        int w = 0;
        int h = 0;
        void reset();
        bool ensure(int w, int h);
    };

    void pushSurface(HWND hwnd, Surface& s, POINT topLeft, BYTE alpha);

    HWND hwnd_ = nullptr;
    Surface main_;
    Surface glyph_;          // cursor without highlight/label, for trails
    POINT hot_{0, 0};        // hotspot inside main_
    POINT glyphHot_{0, 0};   // hotspot inside glyph_
    BYTE alpha_ = 255;
    int x_ = 0;
    int y_ = 0;
    bool visible_ = false;
    bool hasContent_ = false;
    uint64_t lastTopCheck_ = 0;
    std::vector<HWND> trails_;
};

}  // namespace mm
