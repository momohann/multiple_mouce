// Screen overlays drawn by the engine thread:
//  * AnnotationOverlay - per monitor per-pixel-alpha windows the pointers draw on.
//    While drawing it catches all input (pen / touch / the real cursor) so nothing
//    reaches the applications below; afterwards the drawings can stay visible as a
//    click-through layer.
//  * SpotlightOverlay  - darkens every monitor except circles around the pointers.
//  * Magnifier         - a round lens next to a pointer showing the area around it.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

#include "core/Geometry.h"
#include "core/Settings.h"
#include "platform/Monitors.h"
#include "platform/Win.h"

namespace mm {

// True for the windows of the overlays below (never "another application's window").
bool isOverlayWindow(HWND h);

class AnnotationOverlay {
public:
    // Pen / touch drawing straight on the overlay (Windows delivers it there as
    // pointer input while drawing mode is on).
    struct NativeStroke {
        enum class Phase { Down, Move, Up } phase = Phase::Move;
        uint32_t id = 0;  // Windows pointer id
        bool pen = false;
        bool erase = false;    // eraser end / barrel button
        PointD pos;
        double pressure = -1;  // 0..1, < 0: unknown
    };
    std::function<void(const NativeStroke&)> onNative;

    AnnotationOverlay();
    ~AnnotationOverlay();
    AnnotationOverlay(const AnnotationOverlay&) = delete;
    AnnotationOverlay& operator=(const AnnotationOverlay&) = delete;

    bool create(const std::vector<MonitorInfo>& monitors);
    void destroy();
    bool exists() const { return !surfaces_.empty(); }
    // Drawing mode: the overlay catches input. Off: click-through (drawings stay).
    void setInteractive(bool interactive);
    bool interactive() const { return interactive_; }
    void show(bool visible);
    bool visible() const { return visible_; }
    bool isOverlayWindow(HWND h) const;

    // Screen coordinates. `erase` clears along the line instead of drawing.
    void line(PointD a, PointD b, const Color& c, float width, bool erase);
    void dot(PointD p, const Color& c, float width);
    void clear();
    bool empty() const { return !drawn_; }
    // Pushes pending changes to the screen (cheap when nothing changed).
    void flush();
    HWND firstWindow() const;
    void raise();

    LRESULT handle(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

private:
    struct Surface;
    void fillBackground(Surface& s);
    std::vector<std::unique_ptr<Surface>> surfaces_;
    bool interactive_ = false;
    bool visible_ = false;
    bool drawn_ = false;
};

class SpotlightOverlay {
public:
    ~SpotlightOverlay();
    bool create(const std::vector<MonitorInfo>& monitors, int dimPercent);
    void destroy();
    bool exists() const { return !windows_.empty(); }
    // Circles (screen coordinates, radius in px) that stay bright.
    void update(const std::vector<PointD>& centers, int radius);
    bool isOverlayWindow(HWND h) const;
    void raise();

private:
    struct Win {
        HWND hwnd = nullptr;
        RectI rect;
    };
    std::vector<Win> windows_;
    std::vector<POINT> last_;
    int lastRadius_ = 0;
};

class Magnifier {
public:
    ~Magnifier();
    bool create(int size, int zoomPercent);
    void destroy();
    bool exists() const { return hwnd_ != nullptr; }
    // Shows the area around `center` (screen pixels) in the lens next to it.
    void update(PointD center, const RectI& monitor);
    bool isOverlayWindow(HWND h) const { return h && h == hwnd_; }
    void raise();

private:
    HWND hwnd_ = nullptr;
    int size_ = 260;
    int zoom_ = 200;
    bool excluded_ = false;  // excluded from capture: may overlap the captured area
};

}  // namespace mm
