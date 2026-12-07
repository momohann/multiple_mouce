// Parser for HID digitizer reports (touch screens, pens / LCD tablets, touch pads)
// delivered through Raw Input. It understands the standard multi-touch layout:
// one logical collection per contact with Tip Switch / In Range / Contact ID / X / Y
// and an optional top level Contact Count.
#pragma once

#include <cstdint>
#include <vector>

#include "platform/Win.h"

namespace mm {

struct DigitizerContact {
    uint32_t id = 0;
    bool tip = false;      // touching the surface
    bool inRange = false;  // hovering (pens) or touching
    bool barrel = false;   // pen side button
    bool eraser = false;
    double x = 0.0;        // normalized 0..1 over the logical range
    double y = 0.0;
    double pressure = -1.0;  // tip pressure 0..1, < 0 when the device reports none
};

class HidDigitizerParser {
public:
    bool init(HANDLE device);
    bool valid() const { return !collections_.empty(); }
    // Pen displays often report themselves as "touch screen" (usage 0x0D/0x04) to be
    // accepted by Windows without a driver. Stylus collections or pen buttons (barrel,
    // eraser, invert) reveal a pen; it then hovers (In Range) like one.
    bool looksLikePen() const { return (stylus_ || penButtons_) && !finger_; }

    // Parses one HID input report. Appends the contacts present in the report.
    // Keeps state between calls to follow "hybrid mode" frames that are split over
    // several reports (first report carries the contact count, the rest carry 0).
    void parse(const BYTE* report, ULONG length, std::vector<DigitizerContact>& out);

private:
    struct Axis {
        bool present = false;
        LONG min = 0;
        LONG max = 0;
        USHORT bits = 0;
    };
    struct Collection {
        USHORT link = 0;
        Axis x, y;
        Axis pressure;
        bool hasContactId = false;
        bool hasTip = false;
        bool hasInRange = false;
    };

    std::vector<BYTE> preparsed_;
    std::vector<Collection> collections_;
    bool stylus_ = false;
    bool finger_ = false;
    bool penButtons_ = false;
    bool hasContactCount_ = false;
    USHORT contactCountLink_ = 0;
    ULONG remainingInFrame_ = 0;
};

}  // namespace mm
