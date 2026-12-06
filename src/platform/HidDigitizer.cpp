#include "platform/HidDigitizer.h"

// MinGW's HID headers lack extern "C" guards; harmless with the Windows SDK.
extern "C" {
#include <hidsdi.h>
#include <hidpi.h>
}

#include <algorithm>

#include "platform/Log.h"

namespace mm {

namespace {
constexpr USAGE kPageGeneric = 0x01;
constexpr USAGE kPageDigitizer = 0x0D;
constexpr USAGE kUsageX = 0x30;
constexpr USAGE kUsageY = 0x31;
constexpr USAGE kUsageStylus = 0x20;
constexpr USAGE kUsageFinger = 0x22;
constexpr USAGE kUsageInRange = 0x32;
constexpr USAGE kUsageInvert = 0x3C;
constexpr USAGE kUsageTip = 0x42;
constexpr USAGE kUsageBarrel = 0x44;
constexpr USAGE kUsageEraser = 0x45;
constexpr USAGE kUsageContactId = 0x51;
constexpr USAGE kUsageContactCount = 0x54;
constexpr USAGE kUsageTipPressure = 0x30;

bool rangeContains(const HIDP_BUTTON_CAPS& c, USAGE u) {
    if (c.IsRange) return u >= c.Range.UsageMin && u <= c.Range.UsageMax;
    return c.NotRange.Usage == u;
}
}  // namespace

bool HidDigitizerParser::init(HANDLE device) {
    UINT size = 0;
    if (GetRawInputDeviceInfoW(device, RIDI_PREPARSEDDATA, nullptr, &size) != 0 || size == 0) return false;
    preparsed_.resize(size);
    if (GetRawInputDeviceInfoW(device, RIDI_PREPARSEDDATA, preparsed_.data(), &size) == static_cast<UINT>(-1)) {
        preparsed_.clear();
        return false;
    }
    auto pp = reinterpret_cast<PHIDP_PREPARSED_DATA>(preparsed_.data());
    HIDP_CAPS caps{};
    if (HidP_GetCaps(pp, &caps) != HIDP_STATUS_SUCCESS) return false;

    auto collection = [&](USHORT link) -> Collection& {
        for (auto& c : collections_) {
            if (c.link == link) return c;
        }
        collections_.push_back({});
        collections_.back().link = link;
        return collections_.back();
    };

    USHORT nv = caps.NumberInputValueCaps;
    std::vector<HIDP_VALUE_CAPS> vcaps(nv);
    if (nv && HidP_GetValueCaps(HidP_Input, vcaps.data(), &nv, pp) == HIDP_STATUS_SUCCESS) {
        vcaps.resize(nv);
        for (const auto& v : vcaps) {
            USAGE usage = v.IsRange ? v.Range.UsageMin : v.NotRange.Usage;
            Axis axis;
            axis.present = true;
            axis.min = v.LogicalMin;
            axis.max = v.LogicalMax;
            axis.bits = v.BitSize;
            if (axis.max <= axis.min && axis.bits > 0 && axis.bits < 32) {
                // Logical maximum encoded with the sign bit set: treat as unsigned.
                axis.min = 0;
                axis.max = static_cast<LONG>((1UL << axis.bits) - 1);
            }
            if (v.UsagePage == kPageGeneric && usage == kUsageX) collection(v.LinkCollection).x = axis;
            else if (v.UsagePage == kPageGeneric && usage == kUsageY) collection(v.LinkCollection).y = axis;
            else if (v.UsagePage == kPageDigitizer && usage == kUsageContactId)
                collection(v.LinkCollection).hasContactId = true;
            else if (v.UsagePage == kPageDigitizer && usage == kUsageTipPressure)
                collection(v.LinkCollection).pressure = axis;
            else if (v.UsagePage == kPageDigitizer && usage == kUsageContactCount) {
                hasContactCount_ = true;
                contactCountLink_ = v.LinkCollection;
            }
        }
    }

    USHORT nb = caps.NumberInputButtonCaps;
    std::vector<HIDP_BUTTON_CAPS> bcaps(nb);
    if (nb && HidP_GetButtonCaps(HidP_Input, bcaps.data(), &nb, pp) == HIDP_STATUS_SUCCESS) {
        bcaps.resize(nb);
        for (const auto& b : bcaps) {
            if (b.UsagePage != kPageDigitizer) continue;
            if (rangeContains(b, kUsageBarrel) || rangeContains(b, kUsageEraser) || rangeContains(b, kUsageInvert)) {
                penButtons_ = true;
            }
            for (auto& c : collections_) {
                if (c.link != b.LinkCollection) continue;
                if (rangeContains(b, kUsageTip)) c.hasTip = true;
                if (rangeContains(b, kUsageInRange)) c.hasInRange = true;
            }
        }
    }

    ULONG nodes = caps.NumberLinkCollectionNodes;
    if (nodes > 0) {
        std::vector<HIDP_LINK_COLLECTION_NODE> list(nodes);
        if (HidP_GetLinkCollectionNodes(list.data(), &nodes, pp) == HIDP_STATUS_SUCCESS) {
            for (ULONG i = 0; i < nodes; ++i) {
                if (list[i].LinkUsagePage != kPageDigitizer) continue;
                if (list[i].LinkUsage == kUsageStylus) stylus_ = true;
                if (list[i].LinkUsage == kUsageFinger) finger_ = true;
            }
        }
    }

    collections_.erase(std::remove_if(collections_.begin(), collections_.end(),
                                      [](const Collection& c) {
                                          return !c.x.present || !c.y.present || c.x.max <= c.x.min ||
                                                 c.y.max <= c.y.min;
                                      }),
                       collections_.end());
    logf("digitizer: %zu contact collection(s), contactCount=%d, stylus=%d finger=%d penButtons=%d",
         collections_.size(), hasContactCount_, stylus_, finger_, penButtons_);
    return valid();
}

void HidDigitizerParser::parse(const BYTE* report, ULONG length, std::vector<DigitizerContact>& out) {
    if (!valid()) return;
    auto pp = reinterpret_cast<PHIDP_PREPARSED_DATA>(preparsed_.data());
    auto rep = reinterpret_cast<PCHAR>(const_cast<BYTE*>(report));

    size_t limit = collections_.size();
    if (hasContactCount_) {
        ULONG count = 0;
        if (HidP_GetUsageValue(HidP_Input, kPageDigitizer, contactCountLink_, kUsageContactCount, &count, pp, rep,
                               length) == HIDP_STATUS_SUCCESS) {
            if (count > 0) remainingInFrame_ = count;
            limit = std::min<size_t>(limit, remainingInFrame_);
            remainingInFrame_ -= static_cast<ULONG>(limit);
        }
    }

    for (size_t i = 0; i < limit; ++i) {
        const Collection& col = collections_[i];
        ULONG xv = 0, yv = 0;
        if (HidP_GetUsageValue(HidP_Input, kPageGeneric, col.link, kUsageX, &xv, pp, rep, length) !=
                HIDP_STATUS_SUCCESS ||
            HidP_GetUsageValue(HidP_Input, kPageGeneric, col.link, kUsageY, &yv, pp, rep, length) !=
                HIDP_STATUS_SUCCESS) {
            continue;
        }
        DigitizerContact c;
        c.x = std::clamp((static_cast<double>(xv) - col.x.min) / (col.x.max - col.x.min), 0.0, 1.0);
        c.y = std::clamp((static_cast<double>(yv) - col.y.min) / (col.y.max - col.y.min), 0.0, 1.0);
        if (col.hasContactId) {
            ULONG id = 0;
            if (HidP_GetUsageValue(HidP_Input, kPageDigitizer, col.link, kUsageContactId, &id, pp, rep, length) ==
                HIDP_STATUS_SUCCESS) {
                c.id = id;
            }
        } else {
            c.id = static_cast<uint32_t>(i);
        }
        USAGE usages[32];
        ULONG n = 32;
        if (HidP_GetUsages(HidP_Input, kPageDigitizer, col.link, usages, &n, pp, rep, length) ==
            HIDP_STATUS_SUCCESS) {
            for (ULONG k = 0; k < n; ++k) {
                switch (usages[k]) {
                    case kUsageTip: c.tip = true; break;
                    case kUsageInRange: c.inRange = true; break;
                    case kUsageBarrel: c.barrel = true; break;
                    case kUsageEraser: c.eraser = true; break;
                    case kUsageInvert: c.eraser = true; break;  // eraser end hovering
                    default: break;
                }
            }
        }
        if (!col.hasInRange) c.inRange = c.tip;
        if (c.tip) c.inRange = true;
        if (col.pressure.present && col.pressure.max > col.pressure.min) {
            ULONG pv = 0;
            if (HidP_GetUsageValue(HidP_Input, kPageDigitizer, col.link, kUsageTipPressure, &pv, pp, rep, length) ==
                HIDP_STATUS_SUCCESS) {
                c.pressure = std::clamp((static_cast<double>(pv) - col.pressure.min) /
                                            (col.pressure.max - col.pressure.min), 0.0, 1.0);
            }
        }
        out.push_back(c);
    }
}

}  // namespace mm
