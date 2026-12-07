// Acceleration curve editor (MovementMode::Curve): speed (device counts per report)
// on the horizontal axis, gain on the vertical axis. Drag a point to move it,
// double-click to add one, right-click a point to remove it. Every finished change
// is reported to the parent as WM_COMMAND / EN_CHANGE with the control's handle.
#pragma once

#include <vector>

#include "core/Settings.h"
#include "platform/Win.h"
#include "ui/UiKit.h"

namespace mm::ui {

class CurveEditor {
public:
    static constexpr double kMaxIn = 60.0;
    static constexpr double kMaxOut = 6.0;

    HWND create(HWND parent, Layout& layout, int x, int y, int w, int h, int id);
    HWND hwnd() const { return hwnd_; }
    void setPoints(const std::vector<SpeedPoint>& pts);
    const std::vector<SpeedPoint>& points() const { return pts_; }
    void setColor(COLORREF c);

private:
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
    LRESULT handle(UINT msg, WPARAM wp, LPARAM lp);
    void paint(HDC dc);
    RECT plotRect() const;
    POINT toScreen(const SpeedPoint& p) const;
    SpeedPoint fromScreen(int x, int y) const;
    int hitTest(int x, int y) const;
    void notifyParent();

    HWND hwnd_ = nullptr;
    std::vector<SpeedPoint> pts_ = defaultSpeedCurve();
    int drag_ = -1;
    int hover_ = -1;
    COLORREF color_ = RGB(40, 110, 220);
};

}  // namespace mm::ui
