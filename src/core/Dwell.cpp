#include "core/Dwell.h"

#include <cmath>

namespace mm {

void DwellDetector::reset(PointD pos, uint64_t now) {
    anchor_ = pos;
    since_ = now;
    armed_ = false;
    started_ = true;
}

bool DwellDetector::update(PointD pos, uint64_t now, int dwellMs, double radius) {
    if (!started_) {
        reset(pos, now);
        return false;
    }
    double dx = pos.x - anchor_.x;
    double dy = pos.y - anchor_.y;
    if (std::sqrt(dx * dx + dy * dy) > radius) {
        anchor_ = pos;  // moved: wait for the next rest
        since_ = now;
        armed_ = true;
        return false;
    }
    if (armed_ && now - since_ >= static_cast<uint64_t>(dwellMs > 0 ? dwellMs : 1)) {
        armed_ = false;
        return true;
    }
    return false;
}

double DwellDetector::progress(uint64_t now, int dwellMs) const {
    if (!armed_ || dwellMs <= 0) return -1.0;
    double p = static_cast<double>(now - since_) / dwellMs;
    return p < 0.0 ? 0.0 : (p > 1.0 ? 1.0 : p);
}

}  // namespace mm
