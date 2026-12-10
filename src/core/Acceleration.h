// Pointer ballistics (platform independent).
//
// Because the app blocks the OS from moving the cursor and positions every pointer
// itself, it has to reproduce the pointer speed behavior on its own:
//  * MovementMode::Windows  - the Windows pointer speed slider (1..20) and
//    "Enhance pointer precision" (EPP) using the SmoothMouseX/YCurve registry
//    curves, computed the way Windows 8 and later do (see windowsEppGain).
//  * MovementMode::Hardware - counts are used 1:1 so the speed is purely decided by
//    the DPI stored in the mouse (onboard memory) / its vendor driver.
//  * MovementMode::Custom   - linear sensitivity with optional linear acceleration.
//  * MovementMode::Curve    - a gain curve drawn by the user (X / Y separately).
#pragma once

#include <array>
#include <vector>

#include "core/Geometry.h"
#include "core/Settings.h"

namespace mm {

struct CurvePoint {
    double x = 0.0;  // mouse speed (Windows "inches per second" units)
    double y = 0.0;  // pointer speed
};

struct WindowsCurve {
    std::array<CurvePoint, 5> pts{};
    static WindowsCurve defaults();
    // Builds a curve from the two 40 byte REG_BINARY values (5 x 16.16 fixed point,
    // each stored in 8 bytes). Returns defaults() if the data is malformed.
    static WindowsCurve fromRegistry(const std::vector<unsigned char>& xCurve,
                                     const std::vector<unsigned char>& yCurve);
    // Piecewise linear interpolation, extrapolating the last segment.
    double evaluate(double x) const;
};

// Multiplier of the Windows pointer speed slider with EPP disabled.
double windowsSliderMultiplier(int speed);

// Gain (pixels per count) applied with EPP enabled at a given per-report magnitude.
// Windows 8 and later: the curve's X is the magnitude / 3.5, and the pointer moves
//   Y(X) * screenDpi / 120 * slider / 10   pixels,
// i.e. a gain of (Y / X) * screenDpi / (3.5 * 120) per count (Windows 7 used 150 in
// place of 120). screenDpi is the system DPI: 96 at 100 % display scaling.
double windowsEppGain(double magnitude, int speed, const WindowsCurve& curve, double screenDpi = 96.0);

// Windows' cheap vector length approximation used by the EPP code.
double windowsMagnitude(double dx, double dy);

struct MotionParams {
    MovementSettings movement;
    int pointerSpeed = 10;
    bool enhancePrecision = true;
    WindowsCurve curve = WindowsCurve::defaults();
    double screenDpi = 96.0;  // system DPI (display scaling): EPP depends on it as in Windows
};

// Gain of a user curve (MovementMode::Curve) at a speed: piecewise linear between
// the points, flat before the first and after the last point.
double evaluateSpeedCurve(const std::vector<SpeedPoint>& pts, double in);

// Converts raw relative device counts into a pixel delta (fractional).
PointD computeMotion(int dx, int dy, const MotionParams& p);

}  // namespace mm
