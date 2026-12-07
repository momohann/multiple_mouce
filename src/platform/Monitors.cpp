#include "platform/Monitors.h"
#include "platform/Tr.h"

#include <shellscalingapi.h>

#include <algorithm>
#include <map>

namespace mm {

namespace {

struct TargetName {
    std::string friendly;
    std::string path;
};

// GDI device name (\\.\DISPLAY1) -> monitor friendly name / device path.
std::map<std::wstring, TargetName> queryTargetNames() {
    std::map<std::wstring, TargetName> out;
    UINT32 pathCount = 0, modeCount = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) != ERROR_SUCCESS) {
        return out;
    }
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(),
                           nullptr) != ERROR_SUCCESS) {
        return out;
    }
    paths.resize(pathCount);
    for (const auto& p : paths) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME src{};
        src.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        src.header.size = sizeof(src);
        src.header.adapterId = p.sourceInfo.adapterId;
        src.header.id = p.sourceInfo.id;
        if (DisplayConfigGetDeviceInfo(&src.header) != ERROR_SUCCESS) continue;

        DISPLAYCONFIG_TARGET_DEVICE_NAME tgt{};
        tgt.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
        tgt.header.size = sizeof(tgt);
        tgt.header.adapterId = p.targetInfo.adapterId;
        tgt.header.id = p.targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&tgt.header) != ERROR_SUCCESS) continue;

        std::wstring gdi = src.viewGdiDeviceName;
        if (out.count(gdi)) continue;  // mirrored: keep the first target
        TargetName t;
        t.friendly = narrow(tgt.monitorFriendlyDeviceName, wcslen(tgt.monitorFriendlyDeviceName));
        t.path = narrow(tgt.monitorDevicePath, wcslen(tgt.monitorDevicePath));
        out[gdi] = t;
    }
    return out;
}

struct EnumCtx {
    std::vector<MonitorInfo>* list;
    const std::map<std::wstring, TargetName>* names;
};

BOOL CALLBACK enumProc(HMONITOR hmon, HDC, LPRECT, LPARAM lp) {
    auto* ctx = reinterpret_cast<EnumCtx*>(lp);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hmon, &mi)) return TRUE;
    MonitorInfo m;
    m.handle = hmon;
    m.gdiName = mi.szDevice;
    m.rect = {mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right, mi.rcMonitor.bottom};
    m.work = {mi.rcWork.left, mi.rcWork.top, mi.rcWork.right, mi.rcWork.bottom};
    m.primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
    UINT dx = 96, dy = 96;
    if (SUCCEEDED(GetDpiForMonitor(hmon, MDT_EFFECTIVE_DPI, &dx, &dy))) m.dpi = dx;
    auto it = ctx->names->find(m.gdiName);
    if (it != ctx->names->end()) {
        m.friendlyName = it->second.friendly;
        m.id = it->second.path;
    }
    if (m.id.empty()) m.id = narrow(m.gdiName);
    // \\.\DISPLAY12 -> 12
    size_t pos = m.gdiName.find_last_not_of(L"0123456789");
    if (pos != std::wstring::npos && pos + 1 < m.gdiName.size()) {
        m.number = _wtoi(m.gdiName.c_str() + pos + 1);
    }
    ctx->list->push_back(std::move(m));
    return TRUE;
}

}  // namespace

std::vector<MonitorInfo> enumerateMonitors() {
    std::vector<MonitorInfo> list;
    auto names = queryTargetNames();
    EnumCtx ctx{&list, &names};
    EnumDisplayMonitors(nullptr, nullptr, enumProc, reinterpret_cast<LPARAM>(&ctx));
    std::sort(list.begin(), list.end(), [](const MonitorInfo& a, const MonitorInfo& b) {
        if (a.number != b.number) return a.number < b.number;
        return a.rect.left < b.rect.left;
    });
    return list;
}

RectI virtualScreenRect() {
    int x = GetSystemMetrics(SM_XVIRTUALSCREEN);
    int y = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int w = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    int h = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    return {x, y, x + w, y + h};
}

const MonitorInfo* findMonitorById(const std::vector<MonitorInfo>& mons, const std::string& id) {
    for (const auto& m : mons) {
        if (m.id == id) return &m;
    }
    // Fall back to GDI names so hand edited configs ("\\.\DISPLAY2") also work.
    for (const auto& m : mons) {
        if (narrow(m.gdiName) == id) return &m;
    }
    return nullptr;
}

const MonitorInfo* primaryMonitor(const std::vector<MonitorInfo>& mons) {
    for (const auto& m : mons) {
        if (m.primary) return &m;
    }
    return mons.empty() ? nullptr : &mons.front();
}

const MonitorInfo* monitorAt(const std::vector<MonitorInfo>& mons, double x, double y) {
    for (const auto& m : mons) {
        if (m.rect.contains(x, y)) return &m;
    }
    const MonitorInfo* best = nullptr;
    double bestD = 1e300;
    for (const auto& m : mons) {
        double d = distanceToRect({x, y}, m.rect);
        if (d < bestD) {
            bestD = d;
            best = &m;
        }
    }
    return best;
}

std::wstring describeMonitor(const MonitorInfo& m) {
    std::wstring s = std::to_wstring(m.number) + L": ";
    s += m.friendlyName.empty() ? m.gdiName : widen(m.friendlyName);
    s += L"  " + std::to_wstring(m.rect.width()) + L"x" + std::to_wstring(m.rect.height());
    if (m.primary) s += tr(L" (メイン)");
    return s;
}

}  // namespace mm
