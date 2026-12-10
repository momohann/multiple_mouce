#include "core/Acceleration.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace mm {

namespace {
// Windows divides the per-report magnitude by 3.5 to get the curve's X, and turns
// the curve's Y into pixels with screen DPI / 120 (Windows 8 and later; 150 on
// Windows 7). With these, the well known "MarkC" curve for 100 % scaling
// (X 12.8 -> Y 56) moves 1:1 at the default slider position.
constexpr double kCountsPerCurveX = 3.5;
constexpr double kCurveYPerInch = 120.0;
}  // namespace

WindowsCurve WindowsCurve::defaults() {
    // HKCU\Control Panel\Mouse SmoothMouseXCurve / SmoothMouseYCurve defaults.
    WindowsCurve c;
    c.pts = {{{0.0, 0.0},
              {0x6E15 / 65536.0, 0x111FD / 65536.0},
              {0x14000 / 65536.0, 0x42400 / 65536.0},
              {0x3DC29 / 65536.0, 0x12FC00 / 65536.0},
              {0x280000 / 65536.0, 0x1BBC000 / 65536.0}}};
    return c;
}

WindowsCurve WindowsCurve::fromRegistry(const std::vector<unsigned char>& xc,
                                        const std::vector<unsigned char>& yc) {
    if (xc.size() < 40 || yc.size() < 40) return defaults();
    auto fixed = [](const std::vector<unsigned char>& b, size_t i) {
        uint64_t v = 0;
        for (int k = 7; k >= 0; --k) v = (v << 8) | b[i * 8 + static_cast<size_t>(k)];
        return static_cast<double>(static_cast<int64_t>(v)) / 65536.0;
    };
    WindowsCurve c;
    for (size_t i = 0; i < 5; ++i) c.pts[i] = {fixed(xc, i), fixed(yc, i)};
    for (size_t i = 1; i < 5; ++i) {
        if (!(c.pts[i].x > c.pts[i - 1].x)) return defaults();  // must be increasing
    }
    return c;
}

double WindowsCurve::evaluate(double x) const {
    if (x <= pts[0].x) return pts[0].y;
    for (size_t i = 1; i < pts.size(); ++i) {
        if (x <= pts[i].x || i == pts.size() - 1) {
            const auto& a = pts[i - 1];
            const auto& b = pts[i];
            double dx = b.x - a.x;
            if (dx <= 0) return b.y;
            return a.y + (x - a.x) * (b.y - a.y) / dx;
        }
    }
    return pts.back().y;
}

double windowsSliderMultiplier(int speed) {
    static const double kTable[20] = {0.03125, 0.0625, 0.125, 0.25,  0.375, 0.5,  0.625,
                                      0.75,    0.875,  1.0,   1.25,  1.5,   1.75, 2.0,
                                      2.25,    2.5,    2.75,  3.0,   3.25,  3.5};
    speed = std::clamp(speed, 1, 20);
    return kTable[speed - 1];
}

double windowsMagnitude(double dx, double dy) {
    double ax = std::fabs(dx);
    double ay = std::fabs(dy);
    return std::max(ax, ay) + std::min(ax, ay) / 2.0;
}

double windowsEppGain(double magnitude, int speed, const WindowsCurve& curve, double screenDpi) {
    double x = magnitude / kCountsPerCurveX;
    double ratio;  // Y / X of the curve at this speed
    if (x <= 1e-9) {
        // Slope of the first segment for tiny movements.
        const auto& a = curve.pts[0];
        const auto& b = curve.pts[1];
        ratio = (b.x - a.x) > 0 ? (b.y - a.y) / (b.x - a.x) : 1.0;
    } else {
        ratio = curve.evaluate(x) / x;
    }
    if (!(screenDpi > 0)) screenDpi = 96.0;
    // With EPP on, the slider scales linearly (10 = 1.0); the table is for EPP off.
    double sliderFactor = std::clamp(speed, 1, 20) / 10.0;
    return ratio * screenDpi / (kCountsPerCurveX * kCurveYPerInch) * sliderFactor;
}

double evaluateSpeedCurve(const std::vector<SpeedPoint>& pts, double in) {
    if (pts.empty()) return 1.0;
    if (in <= pts.front().in) return pts.front().out;
    for (size_t i = 1; i < pts.size(); ++i) {
        const SpeedPoint& a = pts[i - 1];
        const SpeedPoint& b = pts[i];
        if (in <= b.in) {
            double span = b.in - a.in;
            if (span <= 0.0) return b.out;
            return a.out + (b.out - a.out) * (in - a.in) / span;
        }
    }
    return pts.back().out;  // flat beyond the last point
}

PointD computeMotion(int dx, int dy, const MotionParams& p) {
    const MovementSettings& m = p.movement;
    double fx = dx;
    double fy = dy;
    PointD out;
    switch (m.mode) {
        case MovementMode::Hardware:
            out = {fx, fy};
            break;
        case MovementMode::Windows: {
            double gain = p.enhancePrecision
                              ? windowsEppGain(windowsMagnitude(fx, fy), p.pointerSpeed, p.curve, p.screenDpi)
                              : windowsSliderMultiplier(p.pointerSpeed);
            out = {fx * gain, fy * gain};
            break;
        }
        case MovementMode::Custom: {
            double mag = windowsMagnitude(fx, fy);
            double gain = 1.0 + m.acceleration * std::max(0.0, mag - m.accelOffset);
            if (m.accelCap > 0) gain = std::min(gain, m.accelCap);
            gain *= m.sensitivity;
            out = {fx * gain * m.xScale, fy * gain * m.yScale};
            break;
        }
        case MovementMode::Curve: {
            // Speed = length of this report's movement; separate gains per axis.
            double mag = std::sqrt(fx * fx + fy * fy);
            double gx = evaluateSpeedCurve(m.curveX, mag);
            double gy = m.curveSeparateY ? evaluateSpeedCurve(m.curveY, mag) : gx;
            out = {fx * gx, fy * gy};
            break;
        }
    }
    if (m.invertX) out.x = -out.x;
    if (m.invertY) out.y = -out.y;
    return out;
}

}  // namespace mm
