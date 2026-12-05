#include "core/Geometry.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace mm {

PointD clampToRect(PointD p, const RectI& r) {
    if (r.empty()) return p;
    p.x = std::clamp(p.x, static_cast<double>(r.left), static_cast<double>(r.right - 1));
    p.y = std::clamp(p.y, static_cast<double>(r.top), static_cast<double>(r.bottom - 1));
    return p;
}

double distanceToRect(PointD p, const RectI& r) {
    PointD c = clampToRect(p, r);
    double dx = p.x - c.x;
    double dy = p.y - c.y;
    return std::sqrt(dx * dx + dy * dy);
}

RectI unionRect(const std::vector<RectI>& rects) {
    RectI u;
    bool first = true;
    for (const auto& r : rects) {
        if (r.empty()) continue;
        if (first) {
            u = r;
            first = false;
        } else {
            u.left = std::min(u.left, r.left);
            u.top = std::min(u.top, r.top);
            u.right = std::max(u.right, r.right);
            u.bottom = std::max(u.bottom, r.bottom);
        }
    }
    return u;
}

int findContaining(PointD p, const std::vector<RectI>& rects) {
    for (size_t i = 0; i < rects.size(); ++i) {
        if (rects[i].contains(p)) return static_cast<int>(i);
    }
    return -1;
}

int findNearest(PointD p, const std::vector<RectI>& rects) {
    int best = -1;
    double bestDist = std::numeric_limits<double>::max();
    for (size_t i = 0; i < rects.size(); ++i) {
        if (rects[i].empty()) continue;
        double d = distanceToRect(p, rects[i]);
        if (d < bestDist) {
            bestDist = d;
            best = static_cast<int>(i);
        }
    }
    return best;
}

PointD confinePoint(PointD from, PointD to, const std::vector<RectI>& rects) {
    if (rects.empty()) return to;
    if (findContaining(to, rects) >= 0) return to;
    int cur = findContaining(from, rects);
    if (cur < 0) cur = findNearest(to, rects);
    if (cur < 0) return to;
    return clampToRect(to, rects[static_cast<size_t>(cur)]);
}

PointD mapAbsolute(double nx, double ny, const RectI& target) {
    nx = std::clamp(nx, 0.0, 65535.0);
    ny = std::clamp(ny, 0.0, 65535.0);
    PointD p;
    p.x = target.left + nx * target.width() / 65536.0;
    p.y = target.top + ny * target.height() / 65536.0;
    return clampToRect(p, target);
}

int toNormalizedAbsolute(int px, int origin, int extent) {
    if (extent <= 0) return 0;
    long long rel = static_cast<long long>(px) - origin;
    if (rel <= 0) return 0;
    long long n = (rel * 65536 + extent - 1) / extent;
    return static_cast<int>(std::min<long long>(n, 65535));
}

}  // namespace mm
