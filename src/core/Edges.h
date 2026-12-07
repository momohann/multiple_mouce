// Behaviour at the edges of the displays a pointer may use (platform independent).
#pragma once

#include <cstdint>
#include <vector>

#include "core/Geometry.h"
#include "core/Settings.h"

namespace mm {

struct EdgeState {
    double push = 0.0;      // movement pushed against a sticky border so far
    uint64_t lastTick = 0;  // last push
};

// Moves from `from` to `to` on the allowed rectangles like confinePoint, plus:
//  * Wrap: leaving the outer border of the layout continues on the opposite side;
//  * Sticky: crossing from one display to another needs `stickyDistance * scale`
//    pixels of extra push (accumulated within 500 ms).
PointD moveWithEdges(PointD from, PointD to, const std::vector<RectI>& rects, const EdgeSettings& edges, double scale,
                     EdgeState& state, uint64_t now);

}  // namespace mm
