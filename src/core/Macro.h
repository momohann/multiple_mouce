// Auto clicker and macros (Feature::Macros), platform independent: the script
// language, the player that turns a script into timed actions, and the recorder that
// turns what a pointer did into a script.
//
// A script has one step per line ("#" starts a comment; upper / lower case and
// Japanese step names alike):
//   click [left|right|middle|back|forward] [count]   クリック  (count 2 = double click)
//   down [button] / up [button]                       押す / 離す
//   move X Y        to a screen position (pixels)     移動
//   moveby DX DY    from where the pointer is         相対移動
//   center          to the middle of its display      中央
//   return          to where the macro started        元の位置
//   wheel N / hwheel N   notches (+ up / right)       ホイール / 横ホイール
//   keys Ctrl+C     a key combination                 キー
//   text Hello      types the text                    文字
//   wait MS  or  wait MIN-MAX (random)                待つ
//   repeat N ... end   (N = 0: until stopped)         繰り返し ... 終わり
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "core/Settings.h"

namespace mm {

enum class MacroOp { Click, Down, Up, Move, MoveBy, Center, Back, Wheel, HWheel, Keys, Text, Wait, Repeat, End };

struct MacroStep {
    MacroOp op = MacroOp::Wait;
    int button = 0;    // Click / Down / Up: 0 left, 1 right, 2 middle, 3 back (X1), 4 forward (X2)
    int a = 0;         // Click: count; Move / MoveBy: x; Wheel: notches; Wait: shortest ms; Repeat: count (0 = forever)
    int b = 0;         // Move / MoveBy: y; Wait: longest ms
    std::string text;  // Keys / Text
    int line = 0;      // line of the script (1 = first)
    bool operator==(const MacroStep& o) const {
        return op == o.op && button == o.button && a == o.a && b == o.b && text == o.text;
    }
};

inline constexpr int kMacroMaxSteps = 20000;
inline constexpr int kMacroMaxNesting = 8;

enum class MacroError {
    None,
    UnknownStep,       // detail: the word
    BadButton,         // detail: the word
    BadNumber,         // detail: the value
    BadKeys,           // detail: the key combination
    MissingValue,      // a step without its value(s)
    TooManySteps,
    RepeatNotClosed,   // "repeat" without "end"
    EndWithoutRepeat,
    TooDeep,           // more than kMacroMaxNesting repeats inside each other
    EmptyRepeat,       // nothing between "repeat" and "end"
    NoAction,          // the script does nothing at all
};

struct MacroParseResult {
    std::vector<MacroStep> steps;
    bool ok = true;
    MacroError error = MacroError::None;
    int errorLine = 0;   // 1 = first line
    std::string detail;  // the word / value the error is about
};
MacroParseResult parseMacro(std::string_view script);

// "left", "right", ... (-1 when unknown).
int macroButtonFromName(std::string_view name);
const char* macroButtonName(int button);
// One step as a script line ("click left 2", "wait 100-200").
std::string formatMacroStep(const MacroStep& s);

// What the player asks the pointer to do (never Wait / Repeat / End).
struct MacroAction {
    MacroOp op = MacroOp::Click;
    int button = 0;
    int a = 0, b = 0;
    std::string text;
};

class MacroPlayer {
public:
    // Steps of one more step of input follow each other this far apart (ms) unless a
    // wait says otherwise: applications see every click and every move.
    static constexpr int kStepGapMs = 10;

    // `repeat`: how often the whole script runs (0 = until stopped). `speedPercent`:
    // 200 halves every wait. The steps must come from a successful parseMacro.
    void start(std::vector<MacroStep> steps, int repeat, int speedPercent, uint64_t now, uint32_t seed);
    void stop() { running_ = false; }
    bool running() const { return running_; }
    // The next action due at `now`; false when nothing is due (ask again at dueAt()).
    bool next(uint64_t now, MacroAction& out);
    uint64_t dueAt() const { return clock_; }
    // Rounds of the whole script finished so far.
    int rounds() const { return round_; }

private:
    int waitMs(const MacroStep& s);
    std::vector<MacroStep> steps_;
    std::vector<int> jump_;  // Repeat -> its End, End -> its Repeat
    struct Loop {
        size_t start = 0;  // index of the Repeat step
        int left = 0;      // rounds still to run after this one (-1: forever)
    };
    std::vector<Loop> loops_;
    size_t pc_ = 0;
    int repeat_ = 1;
    int round_ = 0;
    int speed_ = 100;
    uint64_t clock_ = 0;  // when the next step is due
    bool gapPending_ = false;
    bool running_ = false;
    uint32_t rng_ = 1;
};

// The script of an auto clicker: click, wait, click ... (`count` clicks, 0 = forever).
std::vector<MacroStep> autoClickSteps(const AutoClickSettings& s);
// How often the auto clicker's script runs (0 = until stopped).
inline int autoClickRounds(const AutoClickSettings& s) { return s.count > 0 ? s.count : 0; }

// Turns what a pointer does into a script. Movement is kept at most every
// kMoveEveryMs, and always where a button or the wheel acts.
class MacroRecorder {
public:
    static constexpr int kMoveEveryMs = 15;
    static constexpr size_t kMaxEvents = 10000;

    void start(uint64_t now, int x, int y);
    bool active() const { return active_; }
    bool full() const { return events_.size() >= kMaxEvents; }
    void move(int x, int y, uint64_t now);
    void button(int button, bool down, int x, int y, uint64_t now);
    void wheel(int delta, bool horizontal, int x, int y, uint64_t now);  // delta: 120 = one notch
    // Ends the recording and returns its script.
    std::string finish(uint64_t now);

private:
    void flushMove(uint64_t now, bool force);
    void add(uint64_t t, MacroStep s);
    struct Event {
        uint64_t t = 0;
        MacroStep step;
    };
    std::vector<Event> events_;
    bool active_ = false;
    uint64_t start_ = 0;
    int x_ = 0, y_ = 0;              // last position seen
    int keptX_ = 0, keptY_ = 0;      // last position recorded
    uint64_t lastMove_ = 0;          // when the last position was seen
    uint64_t keptMove_ = 0;          // when the last move was recorded
    bool movePending_ = false;
    int wheelAccum_ = 0, hwheelAccum_ = 0;
};

// Macro and auto clicker hotkeys of every pointer, in a fixed order (registration).
struct MacroHotkey {
    std::string pointerKey;
    int macro = -1;  // index in MacroSettings::macros; -1 = the auto clicker
    std::string hotkey;
};
std::vector<MacroHotkey> macroHotkeys(const AppConfig& c);
// The macro of `p` with this name (case-insensitive), -1 when there is none.
int findMacro(const MacroSettings& m, std::string_view name);

}  // namespace mm
