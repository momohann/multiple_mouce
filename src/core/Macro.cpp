#include "core/Macro.h"

#include <algorithm>
#include <cstdlib>

namespace mm {

namespace {

struct Word {
    const char* text;
    MacroOp op;
    int clicks;  // Click: how many
};
const Word kWords[] = {
    {"click", MacroOp::Click, 1},      {"クリック", MacroOp::Click, 1},
    {"double", MacroOp::Click, 2},     {"ダブルクリック", MacroOp::Click, 2},
    {"triple", MacroOp::Click, 3},     {"トリプルクリック", MacroOp::Click, 3},
    {"down", MacroOp::Down, 0},        {"押す", MacroOp::Down, 0},
    {"up", MacroOp::Up, 0},            {"離す", MacroOp::Up, 0},
    {"move", MacroOp::Move, 0},        {"移動", MacroOp::Move, 0},
    {"moveby", MacroOp::MoveBy, 0},    {"相対移動", MacroOp::MoveBy, 0},
    {"center", MacroOp::Center, 0},    {"中央", MacroOp::Center, 0},
    {"return", MacroOp::Back, 0},      {"元の位置", MacroOp::Back, 0},
    {"wheel", MacroOp::Wheel, 0},      {"ホイール", MacroOp::Wheel, 0},
    {"hwheel", MacroOp::HWheel, 0},    {"横ホイール", MacroOp::HWheel, 0},
    {"keys", MacroOp::Keys, 0},        {"キー", MacroOp::Keys, 0},
    {"text", MacroOp::Text, 0},        {"文字", MacroOp::Text, 0},
    {"wait", MacroOp::Wait, 0},        {"待つ", MacroOp::Wait, 0},
    {"repeat", MacroOp::Repeat, 0},    {"繰り返し", MacroOp::Repeat, 0},
    {"end", MacroOp::End, 0},          {"終わり", MacroOp::End, 0},
};

struct ButtonName {
    int button;
    const char* names[4];
};
const ButtonName kButtonNames[] = {
    {0, {"left", "l", "左", nullptr}},
    {1, {"right", "r", "右", nullptr}},
    {2, {"middle", "m", "中", nullptr}},
    {3, {"back", "x1", "戻る", nullptr}},
    {4, {"forward", "x2", "進む", nullptr}},
};

std::string lowerAscii(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

// Spaces: ASCII blanks and the full-width space (U+3000, E3 80 80 in UTF-8).
size_t spaceAt(std::string_view s, size_t i) {
    if (i >= s.size()) return 0;
    if (s[i] == ' ' || s[i] == '\t') return 1;
    if (s.size() - i >= 3 && static_cast<unsigned char>(s[i]) == 0xE3 &&
        static_cast<unsigned char>(s[i + 1]) == 0x80 && static_cast<unsigned char>(s[i + 2]) == 0x80) {
        return 3;
    }
    return 0;
}

std::string_view trim(std::string_view s) {
    size_t a = 0;
    while (size_t n = spaceAt(s, a)) a += n;
    size_t b = s.size();
    while (b > a) {
        if (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r') {
            --b;
        } else if (b - a >= 3 && static_cast<unsigned char>(s[b - 3]) == 0xE3 &&
                   static_cast<unsigned char>(s[b - 2]) == 0x80 && static_cast<unsigned char>(s[b - 1]) == 0x80) {
            b -= 3;
        } else {
            break;
        }
    }
    return s.substr(a, b - a);
}

std::vector<std::string_view> tokens(std::string_view s) {
    std::vector<std::string_view> out;
    size_t i = 0;
    while (i < s.size()) {
        while (size_t n = spaceAt(s, i)) i += n;
        if (i >= s.size()) break;
        size_t start = i;
        while (i < s.size() && spaceAt(s, i) == 0) ++i;
        out.push_back(s.substr(start, i - start));
    }
    return out;
}

// A whole number in [lo, hi]; "2s" / "1.5s" are seconds when `seconds` (ms result).
bool parseNumber(std::string_view t, int lo, int hi, int& out, bool seconds = false) {
    std::string s = lowerAscii(t);
    double scale = 1.0;
    if (seconds) {
        if (s.size() > 2 && s.compare(s.size() - 2, 2, "ms") == 0) {
            s.resize(s.size() - 2);
        } else if (s.size() > 1 && s.back() == 's') {
            s.pop_back();
            scale = 1000.0;
        }
    }
    if (s.empty() || s.size() > 12) return false;
    char* end = nullptr;
    double v = std::strtod(s.c_str(), &end);
    if (!end || *end != '\0') return false;
    // Only plain decimal numbers (no hex, inf, nan, exponents).
    for (char c : s) {
        if (!((c >= '0' && c <= '9') || c == '-' || c == '+' || (c == '.' && scale != 1.0))) return false;
    }
    v *= scale;
    if (!(v >= lo && v <= hi)) return false;
    out = static_cast<int>(v + (v >= 0 ? 0.5 : -0.5));
    return true;
}

}  // namespace

int macroButtonFromName(std::string_view name) {
    std::string n = lowerAscii(name);
    for (const auto& b : kButtonNames) {
        for (const char* s : b.names) {
            if (s && n == s) return b.button;
        }
    }
    return -1;
}

const char* macroButtonName(int button) {
    static const char* names[] = {"left", "right", "middle", "back", "forward"};
    return button >= 0 && button < 5 ? names[button] : "left";
}

MacroParseResult parseMacro(std::string_view script) {
    MacroParseResult r;
    auto fail = [&](MacroError e, int line, std::string_view detail = {}) {
        r.ok = false;
        r.error = e;
        r.errorLine = line;
        r.detail = std::string(detail.substr(0, 60));
        r.steps.clear();
        return r;
    };
    std::vector<size_t> open;  // indexes of the repeats not closed yet
    bool anyAction = false;
    int lineNo = 0;
    size_t pos = 0;
    while (pos <= script.size()) {
        size_t nl = script.find('\n', pos);
        std::string_view raw = script.substr(pos, nl == std::string_view::npos ? std::string_view::npos : nl - pos);
        pos = nl == std::string_view::npos ? script.size() + 1 : nl + 1;
        ++lineNo;
        std::string_view line = trim(raw);
        if (line.empty() || line[0] == '#' || line.rfind("//", 0) == 0) continue;
        // The first word names the step.
        size_t wordEnd = 0;
        while (wordEnd < line.size() && spaceAt(line, wordEnd) == 0) ++wordEnd;
        std::string word = lowerAscii(line.substr(0, wordEnd));
        const Word* w = nullptr;
        for (const auto& k : kWords) {
            if (word == k.text) w = &k;
        }
        if (!w) return fail(MacroError::UnknownStep, lineNo, line.substr(0, wordEnd));
        std::string_view rest = trim(line.substr(wordEnd));
        // A comment after the step (not in text, which may contain "#").
        if (w->op != MacroOp::Text) {
            if (size_t hash = rest.find('#'); hash != std::string_view::npos) rest = trim(rest.substr(0, hash));
        }
        std::vector<std::string_view> args = tokens(rest);

        MacroStep s;
        s.op = w->op;
        s.line = lineNo;
        switch (w->op) {
            case MacroOp::Click:
            case MacroOp::Down:
            case MacroOp::Up: {
                s.a = w->clicks;
                size_t i = 0;
                if (i < args.size()) {
                    int b = macroButtonFromName(args[i]);
                    int n = 0;
                    if (b >= 0) {
                        s.button = b;
                        ++i;
                    } else if (!(w->op == MacroOp::Click && parseNumber(args[i], 1, 10, n))) {
                        return fail(MacroError::BadButton, lineNo, args[i]);
                    }
                }
                if (i < args.size()) {
                    if (w->op != MacroOp::Click || !parseNumber(args[i], 1, 10, s.a)) {
                        return fail(MacroError::BadNumber, lineNo, args[i]);
                    }
                    ++i;
                }
                if (i < args.size()) return fail(MacroError::BadNumber, lineNo, args[i]);
                anyAction = true;
                break;
            }
            case MacroOp::Move:
            case MacroOp::MoveBy:
                if (args.size() < 2) return fail(MacroError::MissingValue, lineNo);
                if (!parseNumber(args[0], -100000, 100000, s.a)) return fail(MacroError::BadNumber, lineNo, args[0]);
                if (!parseNumber(args[1], -100000, 100000, s.b)) return fail(MacroError::BadNumber, lineNo, args[1]);
                if (args.size() > 2) return fail(MacroError::BadNumber, lineNo, args[2]);
                anyAction = true;
                break;
            case MacroOp::Center:
            case MacroOp::Back:
                if (!args.empty()) return fail(MacroError::BadNumber, lineNo, args[0]);
                anyAction = true;
                break;
            case MacroOp::Wheel:
            case MacroOp::HWheel:
                if (args.empty()) return fail(MacroError::MissingValue, lineNo);
                if (!parseNumber(args[0], -100, 100, s.a) || s.a == 0) return fail(MacroError::BadNumber, lineNo, args[0]);
                if (args.size() > 1) return fail(MacroError::BadNumber, lineNo, args[1]);
                anyAction = true;
                break;
            case MacroOp::Keys:
                if (rest.empty()) return fail(MacroError::MissingValue, lineNo);
                if (!parseHotkey(std::string(rest)).valid()) return fail(MacroError::BadKeys, lineNo, rest);
                s.text = std::string(rest);
                anyAction = true;
                break;
            case MacroOp::Text:
                if (rest.empty()) return fail(MacroError::MissingValue, lineNo);
                s.text = std::string(rest.substr(0, 2000));
                anyAction = true;
                break;
            case MacroOp::Wait: {
                if (args.empty()) return fail(MacroError::MissingValue, lineNo);
                if (args.size() > 1) return fail(MacroError::BadNumber, lineNo, args[1]);
                std::string_view v = args[0];
                size_t dash = v.find('-', 1);
                if (dash != std::string_view::npos) {
                    if (!parseNumber(v.substr(0, dash), 0, 3600000, s.a, true) ||
                        !parseNumber(v.substr(dash + 1), 0, 3600000, s.b, true)) {
                        return fail(MacroError::BadNumber, lineNo, v);
                    }
                    if (s.b < s.a) std::swap(s.a, s.b);
                } else {
                    if (!parseNumber(v, 0, 3600000, s.a, true)) return fail(MacroError::BadNumber, lineNo, v);
                    s.b = s.a;
                }
                break;
            }
            case MacroOp::Repeat:
                if (args.empty()) return fail(MacroError::MissingValue, lineNo);
                if (!parseNumber(args[0], 0, 1000000, s.a)) return fail(MacroError::BadNumber, lineNo, args[0]);
                if (args.size() > 1) return fail(MacroError::BadNumber, lineNo, args[1]);
                if (static_cast<int>(open.size()) >= kMacroMaxNesting) return fail(MacroError::TooDeep, lineNo);
                open.push_back(r.steps.size());
                break;
            case MacroOp::End:
                if (!args.empty()) return fail(MacroError::BadNumber, lineNo, args[0]);
                if (open.empty()) return fail(MacroError::EndWithoutRepeat, lineNo);
                if (open.back() + 1 == r.steps.size()) return fail(MacroError::EmptyRepeat, lineNo);
                open.pop_back();
                break;
        }
        if (static_cast<int>(r.steps.size()) >= kMacroMaxSteps) return fail(MacroError::TooManySteps, lineNo);
        r.steps.push_back(std::move(s));
    }
    if (!open.empty()) return fail(MacroError::RepeatNotClosed, r.steps[open.back()].line);
    if (!anyAction) return fail(MacroError::NoAction, 0);
    return r;
}

std::string formatMacroStep(const MacroStep& s) {
    auto n = [](int v) { return std::to_string(v); };
    switch (s.op) {
        case MacroOp::Click: return std::string("click ") + macroButtonName(s.button) + (s.a > 1 ? " " + n(s.a) : "");
        case MacroOp::Down: return std::string("down ") + macroButtonName(s.button);
        case MacroOp::Up: return std::string("up ") + macroButtonName(s.button);
        case MacroOp::Move: return "move " + n(s.a) + " " + n(s.b);
        case MacroOp::MoveBy: return "moveby " + n(s.a) + " " + n(s.b);
        case MacroOp::Center: return "center";
        case MacroOp::Back: return "return";
        case MacroOp::Wheel: return "wheel " + n(s.a);
        case MacroOp::HWheel: return "hwheel " + n(s.a);
        case MacroOp::Keys: return "keys " + s.text;
        case MacroOp::Text: return "text " + s.text;
        case MacroOp::Wait: return "wait " + n(s.a) + (s.b > s.a ? "-" + n(s.b) : "");
        case MacroOp::Repeat: return "repeat " + n(s.a);
        case MacroOp::End: return "end";
    }
    return {};
}

// ---------------------------------------------------------------- player

void MacroPlayer::start(std::vector<MacroStep> steps, int repeat, int speedPercent, uint64_t now, uint32_t seed) {
    steps_ = std::move(steps);
    loops_.clear();
    pc_ = 0;
    repeat_ = std::max(0, repeat);
    round_ = 0;
    speed_ = std::clamp(speedPercent, 10, 1000);
    clock_ = now;
    gapPending_ = false;
    rng_ = seed ? seed : 0x9E3779B9u;
    running_ = !steps_.empty();
}

int MacroPlayer::waitMs(const MacroStep& s) {
    long long v = s.a;
    if (s.b > s.a) {
        // xorshift32
        rng_ ^= rng_ << 13;
        rng_ ^= rng_ >> 17;
        rng_ ^= rng_ << 5;
        v = s.a + static_cast<long long>(rng_ % static_cast<uint32_t>(s.b - s.a + 1));
    }
    return static_cast<int>((v * 100 + speed_ / 2) / speed_);
}

bool MacroPlayer::next(uint64_t now, MacroAction& out) {
    if (!running_) return false;
    // After a stall (sleep, a busy PC) carry on from now instead of catching up with a
    // burst of clicks.
    if (now > clock_ + 250) clock_ = now;
    for (int guard = 0; guard < 10000; ++guard) {
        if (now < clock_) return false;
        if (pc_ >= steps_.size()) {
            ++round_;
            if (repeat_ != 0 && round_ >= repeat_) {
                running_ = false;
                return false;
            }
            pc_ = 0;
            loops_.clear();
            continue;
        }
        const MacroStep& s = steps_[pc_];
        switch (s.op) {
            case MacroOp::Wait:
                clock_ += static_cast<uint64_t>(waitMs(s));
                gapPending_ = false;
                ++pc_;
                continue;
            case MacroOp::Repeat:
                loops_.push_back({pc_, s.a == 0 ? -1 : s.a - 1});
                ++pc_;
                continue;
            case MacroOp::End: {
                if (loops_.empty()) {
                    ++pc_;
                    continue;
                }
                Loop& l = loops_.back();
                if (l.left == 0) {
                    loops_.pop_back();
                    ++pc_;
                    continue;
                }
                if (l.left > 0) --l.left;
                pc_ = l.start + 1;
                continue;
            }
            default:
                if (gapPending_) {
                    gapPending_ = false;
                    clock_ += static_cast<uint64_t>(std::max(2, kStepGapMs * 100 / speed_));
                    if (now < clock_) return false;
                }
                out.op = s.op;
                out.button = s.button;
                out.a = s.a;
                out.b = s.b;
                out.text = s.text;
                ++pc_;
                gapPending_ = true;
                return true;
        }
    }
    clock_ = now + 1;  // a loop of zero-length waits: try again later
    return false;
}

std::vector<MacroStep> autoClickSteps(const AutoClickSettings& s) {
    std::vector<MacroStep> steps;
    const int button = std::clamp(s.button, 0, 4);
    const int clicks = std::clamp(s.clicks, 1, 3);
    const int hold = std::clamp(s.holdMs, 1, 2000);
    const int between = 40;  // between the clicks of a double / triple click
    int used = 0;
    if (s.fixedPosition) {
        MacroStep m;
        m.op = MacroOp::Move;
        m.a = s.x;
        m.b = s.y;
        steps.push_back(m);
        used += MacroPlayer::kStepGapMs;
    }
    for (int i = 0; i < clicks; ++i) {
        MacroStep d;
        d.op = MacroOp::Down;
        d.button = button;
        steps.push_back(d);
        MacroStep w;
        w.op = MacroOp::Wait;
        w.a = w.b = hold;
        steps.push_back(w);
        MacroStep u = d;
        u.op = MacroOp::Up;
        steps.push_back(u);
        used += hold;
        if (i + 1 < clicks) {
            MacroStep g;
            g.op = MacroOp::Wait;
            g.a = g.b = between;
            steps.push_back(g);
            used += between;
        }
    }
    const int interval = std::clamp(s.intervalMs, 10, 600000);
    const int spread = interval * std::clamp(s.randomPercent, 0, 50) / 100;
    MacroStep w;
    w.op = MacroOp::Wait;
    w.a = std::max(1, interval - spread - used);
    w.b = std::max(w.a, interval + spread - used);
    steps.push_back(w);
    return steps;
}

// ---------------------------------------------------------------- recorder

void MacroRecorder::start(uint64_t now, int x, int y) {
    events_.clear();
    active_ = true;
    start_ = now;
    x_ = keptX_ = x;
    y_ = keptY_ = y;
    lastMove_ = keptMove_ = now;
    movePending_ = false;
    wheelAccum_ = hwheelAccum_ = 0;
    MacroStep m;
    m.op = MacroOp::Move;
    m.a = x;
    m.b = y;
    add(now, m);
}

void MacroRecorder::add(uint64_t t, MacroStep s) {
    if (full()) return;
    events_.push_back({t, std::move(s)});
}

void MacroRecorder::flushMove(uint64_t /*now*/, bool /*force*/) {
    if (!movePending_) return;
    MacroStep m;
    m.op = MacroOp::Move;
    m.a = x_;
    m.b = y_;
    add(lastMove_, m);
    keptX_ = x_;
    keptY_ = y_;
    keptMove_ = lastMove_;
    movePending_ = false;
}

void MacroRecorder::move(int x, int y, uint64_t now) {
    if (!active_) return;
    x_ = x;
    y_ = y;
    lastMove_ = now;
    movePending_ = x != keptX_ || y != keptY_;
    if (movePending_ && now - keptMove_ >= static_cast<uint64_t>(kMoveEveryMs)) flushMove(now, false);
}

void MacroRecorder::button(int button, bool down, int x, int y, uint64_t now) {
    if (!active_) return;
    move(x, y, now);
    flushMove(now, true);
    MacroStep s;
    s.op = down ? MacroOp::Down : MacroOp::Up;
    s.button = std::clamp(button, 0, 4);
    add(now, s);
}

void MacroRecorder::wheel(int delta, bool horizontal, int x, int y, uint64_t now) {
    if (!active_) return;
    move(x, y, now);
    flushMove(now, true);
    int& accum = horizontal ? hwheelAccum_ : wheelAccum_;
    accum += delta;
    int notches = accum / 120;
    if (notches == 0) return;
    accum -= notches * 120;
    const MacroOp op = horizontal ? MacroOp::HWheel : MacroOp::Wheel;
    // A turn of the wheel arrives as several events: one step per turn.
    if (!events_.empty()) {
        Event& last = events_.back();
        if (last.step.op == op && (last.step.a > 0) == (notches > 0) && now - last.t < 120 &&
            std::abs(last.step.a + notches) <= 100) {
            last.step.a += notches;
            return;
        }
    }
    MacroStep s;
    s.op = op;
    s.a = std::clamp(notches, -100, 100);
    add(now, s);
}

std::string MacroRecorder::finish(uint64_t now) {
    if (!active_) return {};
    flushMove(now, true);
    active_ = false;
    std::string out;
    // Where playback will be (ms from the start): steps without a wait between them
    // play kStepGapMs apart, so the next wait is shortened by that much.
    const uint64_t t0 = events_.empty() ? now : events_.front().t;
    uint64_t played = 0;
    for (size_t i = 0; i < events_.size(); ++i) {
        const Event& e = events_[i];
        MacroStep step = e.step;
        size_t skip = 0;
        // A press and its release close together: one click.
        if (step.op == MacroOp::Down && i + 1 < events_.size()) {
            const Event& n = events_[i + 1];
            if (n.step.op == MacroOp::Up && n.step.button == step.button && n.t - e.t <= 200) {
                step.op = MacroOp::Click;
                step.a = 1;
                skip = 1;
            }
        }
        const uint64_t at = e.t - t0;
        if (i == 0) {
            played = at;
        } else if (at > played) {
            out += "wait " + std::to_string(std::min<uint64_t>(at - played, 3600000)) + "\n";
            played = at;
        } else {
            played += MacroPlayer::kStepGapMs;
        }
        out += formatMacroStep(step) + "\n";
        i += skip;
    }
    events_.clear();
    return out;
}

// ---------------------------------------------------------------- lookups

std::vector<MacroHotkey> macroHotkeys(const AppConfig& c) {
    std::vector<MacroHotkey> out;
    for (const auto& [key, p] : c.pointers) {
        const MacroSettings& m = p.macro;
        if (parseHotkey(m.autoClick.hotkey).valid()) out.push_back({key, -1, m.autoClick.hotkey});
        for (size_t i = 0; i < m.macros.size(); ++i) {
            if (parseHotkey(m.macros[i].hotkey).valid()) out.push_back({key, static_cast<int>(i), m.macros[i].hotkey});
        }
        if (out.size() >= 64) {
            out.resize(64);
            break;
        }
    }
    return out;
}

int findMacro(const MacroSettings& m, std::string_view name) {
    std::string want = lowerAscii(trim(name));
    if (want.empty()) return -1;
    for (size_t i = 0; i < m.macros.size(); ++i) {
        if (lowerAscii(trim(m.macros[i].name)) == want) return static_cast<int>(i);
    }
    return -1;
}

}  // namespace mm
