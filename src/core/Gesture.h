// Mouse gesture recognition (platform independent): the path drawn while the
// gesture button is held becomes a sequence of strokes, e.g. "DR" (down, right).
#pragma once

#include <string>
#include <vector>

#include "core/Geometry.h"

namespace mm {

class GestureTracker {
public:
    void begin(PointD p);
    // Adds a point of the path. `minStroke` is the movement (px) that makes one
    // stroke. Returns true when the stroke sequence changed.
    bool add(PointD p, double minStroke);
    void end() { active_ = false; }

    bool active() const { return active_; }
    const std::string& strokes() const { return strokes_; }
    double travelled() const { return travelled_; }
    const std::vector<PointD>& path() const { return path_; }  // capped, for drawing the trail

    static constexpr size_t kMaxStrokes = 6;
    static constexpr size_t kMaxPath = 512;

private:
    bool active_ = false;
    PointD anchor_;
    PointD last_;
    std::string strokes_;
    double travelled_ = 0.0;
    std::vector<PointD> path_;
};

// "DR" -> "↓→" (UTF-8), for the settings window and the trail label.
std::string gestureArrows(const std::string& pattern);

// Built-in window commands a gesture can run besides key combinations.
const std::vector<std::string>& gestureCommands();  // "!minimize", "!maximize", ...
// Display name of a gesture action: commands get a name, key combinations stay.
std::string gestureActionName(const std::string& action, bool english);

}  // namespace mm
