// Screen geometry helpers (platform independent).
// All coordinates are physical pixels in the virtual-desktop coordinate space.
#pragma once

#include <vector>

namespace mm {

struct PointD {
    double x = 0.0;
    double y = 0.0;
};

// Half-open rectangle: [left, right) x [top, bottom), like Win32 RECT.
struct RectI {
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;

    int width() const { return right - left; }
    int height() const { return bottom - top; }
    bool empty() const { return right <= left || bottom <= top; }
    bool contains(double x, double y) const {
        return x >= left && x < right && y >= top && y < bottom;
    }
    bool contains(PointD p) const { return contains(p.x, p.y); }
    bool operator==(const RectI& o) const {
        return left == o.left && top == o.top && right == o.right && bottom == o.bottom;
    }
};

// Clamps p into r. The maximum is right-1 / bottom-1 (the last addressable pixel).
PointD clampToRect(PointD p, const RectI& r);

// Euclidean distance from p to the closest point of r (0 when inside).
double distanceToRect(PointD p, const RectI& r);

RectI unionRect(const std::vector<RectI>& rects);

// Index of the rectangle containing p, or -1.
int findContaining(PointD p, const std::vector<RectI>& rects);

// Index of the rectangle nearest to p (containing => distance 0), or -1 when empty.
int findNearest(PointD p, const std::vector<RectI>& rects);

// Moves a pointer from `from` to `to` while keeping it on the allowed rectangles,
// mimicking how Windows confines the system cursor to the monitor layout:
//  * if `to` lies on any allowed rectangle it is accepted as is;
//  * otherwise it is clamped to the rectangle the pointer currently is on
//    (so it slides along the edge instead of jumping across gaps);
//  * if `from` is not on any rectangle (e.g. after a layout change) the nearest
//    rectangle to `to` is used.
// An empty rectangle list means "no restriction".
PointD confinePoint(PointD from, PointD to, const std::vector<RectI>& rects);

// Maps a normalized absolute coordinate (0..65535 as delivered by absolute pointing
// devices and SendInput) onto a target rectangle.
PointD mapAbsolute(double nx, double ny, const RectI& target);

// Inverse of the mapping SendInput performs for MOUSEEVENTF_ABSOLUTE|VIRTUALDESK:
// returns the normalized value that lands exactly on pixel `px` of an axis
// starting at `origin` with `extent` pixels.
int toNormalizedAbsolute(int px, int origin, int extent);

}  // namespace mm
