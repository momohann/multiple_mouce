// Dwell click: clicking by resting the pointer (platform independent).
#pragma once

#include <cstdint>

#include "core/Geometry.h"

namespace mm {

class DwellDetector {
public:
    // Feed the pointer position (on every move and periodically). Returns true once
    // when the pointer has rested within `radius` px for `dwellMs` after moving. It
    // must move away (beyond the radius) before it can click again.
    bool update(PointD pos, uint64_t now, int dwellMs, double radius);
    // 0..1 while a dwell is running, -1 when idle (for the progress ring).
    double progress(uint64_t now, int dwellMs) const;
    void reset(PointD pos, uint64_t now);

private:
    PointD anchor_;
    uint64_t since_ = 0;
    bool armed_ = false;
    bool started_ = false;
};

}  // namespace mm
