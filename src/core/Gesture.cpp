#include "core/Gesture.h"

#include <cmath>

namespace mm {

void GestureTracker::begin(PointD p) {
    active_ = true;
    anchor_ = p;
    last_ = p;
    strokes_.clear();
    travelled_ = 0.0;
    path_.clear();
    path_.push_back(p);
}

bool GestureTracker::add(PointD p, double minStroke) {
    if (!active_) return false;
    double sx = p.x - last_.x;
    double sy = p.y - last_.y;
    travelled_ += std::sqrt(sx * sx + sy * sy);
    last_ = p;
    if (path_.size() < kMaxPath) path_.push_back(p);
    else path_.back() = p;

    double dx = p.x - anchor_.x;
    double dy = p.y - anchor_.y;
    if (std::sqrt(dx * dx + dy * dy) < minStroke) return false;
    char dir;
    if (std::fabs(dx) >= std::fabs(dy)) dir = dx < 0 ? 'L' : 'R';
    else dir = dy < 0 ? 'U' : 'D';  // screen coordinates: y grows downwards
    anchor_ = p;
    if (!strokes_.empty() && strokes_.back() == dir) return false;
    if (strokes_.size() >= kMaxStrokes) return false;
    strokes_.push_back(dir);
    return true;
}

std::string gestureArrows(const std::string& pattern) {
    std::string out;
    for (char c : pattern) {
        switch (c) {
            case 'L': out += "\xE2\x86\x90"; break;  // ←
            case 'U': out += "\xE2\x86\x91"; break;  // ↑
            case 'R': out += "\xE2\x86\x92"; break;  // →
            case 'D': out += "\xE2\x86\x93"; break;  // ↓
            default: out.push_back(c); break;
        }
    }
    return out;
}

const std::vector<std::string>& gestureCommands() {
    static const std::vector<std::string> list = {"!minimize", "!maximize", "!close", "!desktop", "!switch"};
    return list;
}

std::string gestureActionName(const std::string& action, bool english) {
    struct Name {
        const char* id;
        const char* ja;
        const char* en;
    };
    static const Name names[] = {
        {"!minimize", "\xE6\x9C\x80\xE5\xB0\x8F\xE5\x8C\x96", "Minimize"},
        {"!maximize", "\xE6\x9C\x80\xE5\xA4\xA7\xE5\x8C\x96 / \xE5\x85\x83\xE3\x81\xAB\xE6\x88\xBB\xE3\x81\x99",
         "Maximize / restore"},
        {"!close", "\xE3\x82\xA6\xE3\x82\xA3\xE3\x83\xB3\xE3\x83\x89\xE3\x82\xA6\xE3\x82\x92\xE9\x96\x89\xE3\x81\x98\xE3\x82\x8B",
         "Close window"},
        {"!desktop", "\xE3\x83\x87\xE3\x82\xB9\xE3\x82\xAF\xE3\x83\x88\xE3\x83\x83\xE3\x83\x97\xE3\x82\x92\xE8\xA1\xA8\xE7\xA4\xBA",
         "Show desktop"},
        {"!switch", "\xE5\x89\x8D\xE3\x81\xAE\xE3\x82\xA6\xE3\x82\xA3\xE3\x83\xB3\xE3\x83\x89\xE3\x82\xA6\xE3\x81\xB8",
         "Previous window"},
    };
    for (const auto& n : names) {
        if (action == n.id) return english ? n.en : n.ja;
    }
    return action;
}

}  // namespace mm
