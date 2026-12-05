// Monitor enumeration with stable ids and friendly names.
#pragma once

#include <string>
#include <vector>

#include "core/Geometry.h"
#include "platform/Win.h"

namespace mm {

struct MonitorInfo {
    std::string id;            // stable id: monitor device interface path (fallback: GDI name)
    std::wstring gdiName;      // \\.\DISPLAY1
    std::string friendlyName;  // e.g. "DELL U2720Q" (may be empty)
    RectI rect;                // physical pixels
    RectI work;
    UINT dpi = 96;
    bool primary = false;
    HMONITOR handle = nullptr;
    int number = 0;            // the "N" of \\.\DISPLAYN (what Windows' display settings show)
};

std::vector<MonitorInfo> enumerateMonitors();
RectI virtualScreenRect();
const MonitorInfo* findMonitorById(const std::vector<MonitorInfo>& mons, const std::string& id);
const MonitorInfo* primaryMonitor(const std::vector<MonitorInfo>& mons);
const MonitorInfo* monitorAt(const std::vector<MonitorInfo>& mons, double x, double y);
// "2: DELL U2720Q 3840x2160 (メイン)"
std::wstring describeMonitor(const MonitorInfo& m);

}  // namespace mm
