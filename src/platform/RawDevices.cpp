#include "platform/RawDevices.h"

#include <initguid.h>
// initguid.h must precede devpkey.h so the property keys are defined here.
#include <cfgmgr32.h>
#include <devpkey.h>
// MinGW's HID headers lack extern "C" guards; harmless with the Windows SDK.
extern "C" {
#include <hidsdi.h>
#include <hidpi.h>
}
#include <setupapi.h>

#include <cstdio>
#include <vector>

#include "platform/Log.h"

namespace mm {

namespace {

constexpr USHORT kPageGeneric = 0x01;
constexpr USHORT kPageDigitizer = 0x0D;
constexpr USHORT kUsageMouse = 0x02;
constexpr USHORT kUsageKeyboard = 0x06;
constexpr USHORT kUsageX = 0x30;
constexpr USHORT kUsageY = 0x31;
constexpr USHORT kUsageDigitizerGeneric = 0x01;  // external pen tablets often use this
constexpr USHORT kUsagePen = 0x02;
constexpr USHORT kUsageTouchScreen = 0x04;
constexpr USHORT kUsageTouchPad = 0x05;

std::wstring devicePath(HANDLE h) {
    UINT size = 0;
    GetRawInputDeviceInfoW(h, RIDI_DEVICENAME, nullptr, &size);
    if (size == 0) return {};
    std::wstring name(size, L'\0');
    if (GetRawInputDeviceInfoW(h, RIDI_DEVICENAME, name.data(), &size) == static_cast<UINT>(-1)) return {};
    name.resize(wcslen(name.c_str()));
    // Windows XP-era quirk: some paths start with \??\ instead of \\?\.
    if (name.size() > 1 && name[1] == L'?') name[1] = L'\\';
    return name;
}

std::wstring hidProductString(const std::wstring& path) {
    HANDLE f = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return {};
    wchar_t buf[256] = {};
    std::wstring s;
    if (HidD_GetProductString(f, buf, sizeof(buf))) s = buf;
    CloseHandle(f);
    while (!s.empty() && (s.back() == L' ' || s.back() == L'\0')) s.pop_back();
    return s;
}

// Whether a mouse collection has X / Y at all (see RawDeviceInfo::motion).
int hidReportsPosition(const std::wstring& path) {
    HANDLE f = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return -1;
    int result = -1;
    PHIDP_PREPARSED_DATA pp = nullptr;
    if (HidD_GetPreparsedData(f, &pp)) {
        HIDP_CAPS caps{};
        if (HidP_GetCaps(pp, &caps) == HIDP_STATUS_SUCCESS) {
            USHORT n = caps.NumberInputValueCaps;
            std::vector<HIDP_VALUE_CAPS> values(n);
            if (n == 0) {
                result = 0;
            } else if (HidP_GetValueCaps(HidP_Input, values.data(), &n, pp) == HIDP_STATUS_SUCCESS) {
                result = 0;
                for (USHORT i = 0; i < n && result == 0; ++i) {
                    const HIDP_VALUE_CAPS& v = values[i];
                    if (v.UsagePage != kPageGeneric) continue;
                    USHORT lo = v.IsRange ? v.Range.UsageMin : v.NotRange.Usage;
                    USHORT hi = v.IsRange ? v.Range.UsageMax : v.NotRange.Usage;
                    if (lo <= kUsageY && hi >= kUsageX) result = 1;
                }
            }
        }
        HidD_FreePreparsedData(pp);
    }
    CloseHandle(f);
    return result;
}

std::wstring devNodeString(DEVINST inst, const DEVPROPKEY& key) {
    DEVPROPTYPE type = 0;
    ULONG size = 0;
    if (CM_Get_DevNode_PropertyW(inst, &key, &type, nullptr, &size, 0) != CR_BUFFER_SMALL || type != DEVPROP_TYPE_STRING) {
        return {};
    }
    std::wstring s(size / sizeof(wchar_t), L'\0');
    if (CM_Get_DevNode_PropertyW(inst, &key, &type, reinterpret_cast<PBYTE>(s.data()), &size, 0) != CR_SUCCESS) {
        return {};
    }
    s.resize(wcslen(s.c_str()));
    return s;
}

std::string devNodeGuid(DEVINST inst, const DEVPROPKEY& key) {
    DEVPROPTYPE type = 0;
    GUID g{};
    ULONG size = sizeof(g);
    if (CM_Get_DevNode_PropertyW(inst, &key, &type, reinterpret_cast<PBYTE>(&g), &size, 0) != CR_SUCCESS ||
        type != DEVPROP_TYPE_GUID) {
        return {};
    }
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x",
                  static_cast<unsigned long>(g.Data1), g.Data2, g.Data3, g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3],
                  g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
    return buf;
}

std::string instanceId(DEVINST inst) {
    wchar_t buf[MAX_DEVICE_ID_LEN + 1] = {};
    if (CM_Get_Device_IDW(inst, buf, MAX_DEVICE_ID_LEN, 0) != CR_SUCCESS) return {};
    return narrow(std::wstring(buf));
}

// What Device Manager knows about the device that owns the interface.
struct DevNodeFacts {
    std::wstring name;       // "bus reported" product name of the parent USB/Bluetooth device
    std::string container;   // DEVPKEY_Device_ContainerId
    std::vector<std::string> chain;  // instance ids, collection first
    std::vector<DEVINST> nodes;
};

DevNodeFacts devNodeFacts(const std::wstring& path) {
    DevNodeFacts f;
    HDEVINFO set = SetupDiCreateDeviceInfoList(nullptr, nullptr);
    if (set == INVALID_HANDLE_VALUE) return f;
    SP_DEVICE_INTERFACE_DATA ifd{};
    ifd.cbSize = sizeof(ifd);
    if (SetupDiOpenDeviceInterfaceW(set, path.c_str(), 0, &ifd)) {
        SP_DEVINFO_DATA dev{};
        dev.cbSize = sizeof(dev);
        DWORD needed = 0;
        SetupDiGetDeviceInterfaceDetailW(set, &ifd, nullptr, 0, &needed, &dev);
        if (dev.DevInst) {
            DEVINST parent = 0;
            if (CM_Get_Parent(&parent, dev.DevInst, 0) == CR_SUCCESS) {
                f.name = devNodeString(parent, DEVPKEY_Device_BusReportedDeviceDesc);
            }
            if (f.name.empty()) f.name = devNodeString(dev.DevInst, DEVPKEY_Device_BusReportedDeviceDesc);
            if (f.name.empty()) f.name = devNodeString(dev.DevInst, DEVPKEY_NAME);
            f.container = devNodeGuid(dev.DevInst, DEVPKEY_Device_ContainerId);
            DEVINST cur = dev.DevInst;
            for (int depth = 0; depth < 8 && cur; ++depth) {
                std::string id = instanceId(cur);
                if (id.empty()) break;
                f.chain.push_back(id);
                f.nodes.push_back(cur);
                DEVINST up = 0;
                if (CM_Get_Parent(&up, cur, 0) != CR_SUCCESS) break;
                cur = up;
            }
        }
    }
    SetupDiDestroyDeviceInfoList(set);
    return f;
}

}  // namespace

bool queryRawDevice(HANDLE handle, RawDeviceInfo& out) {
    RID_DEVICE_INFO info{};
    info.cbSize = sizeof(info);
    UINT size = sizeof(info);
    if (GetRawInputDeviceInfoW(handle, RIDI_DEVICEINFO, &info, &size) == static_cast<UINT>(-1)) return false;

    out = RawDeviceInfo{};
    out.handle = handle;
    switch (info.dwType) {
        case RIM_TYPEMOUSE:
            out.kind = DeviceKind::Mouse;
            out.usagePage = kPageGeneric;
            out.usage = kUsageMouse;
            break;
        case RIM_TYPEKEYBOARD:
            out.keyboard = true;
            out.usagePage = kPageGeneric;
            out.usage = kUsageKeyboard;
            break;
        case RIM_TYPEHID:
            out.usagePage = info.hid.usUsagePage;
            out.usage = info.hid.usUsage;
            if (out.usagePage != kPageDigitizer) return false;
            if (out.usage == kUsagePen || out.usage == kUsageDigitizerGeneric) out.kind = DeviceKind::Pen;
            else if (out.usage == kUsageTouchScreen) out.kind = DeviceKind::Touchscreen;
            else if (out.usage == kUsageTouchPad) out.kind = DeviceKind::Touchpad;
            else return false;
            break;
        default:
            return false;
    }

    std::wstring wpath = devicePath(handle);
    out.path = narrow(wpath);
    out.identity = parseDeviceIdentity(out.path.empty() ? std::string("unknown") : out.path);
    if (!out.keyboard) {
        DevNodeFacts facts = devNodeFacts(wpath);
        std::wstring name = hidProductString(wpath);
        if (name.empty()) name = facts.name;
        out.product = narrow(name);
        if (out.product.empty()) {
            out.product = formatVidPid(out.identity);
            if (out.product.empty()) out.product = toString(out.kind);
        }
        if (out.kind == DeviceKind::Mouse) out.motion = hidReportsPosition(wpath);
        PhysicalGroup g = physicalGroup(facts.container, facts.chain);
        out.group = g.key.empty() ? out.identity.key : g.key;
        out.software = g.software;
        if (g.node >= 0 && static_cast<size_t>(g.node) < facts.nodes.size()) {
            out.groupName = narrow(devNodeString(facts.nodes[static_cast<size_t>(g.node)], DEVPKEY_Device_BusReportedDeviceDesc));
        }
        if (out.groupName.empty()) out.groupName = out.product;
    }
    return true;
}

std::vector<RawDeviceInfo> enumerateRawDevices() {
    std::vector<RawDeviceInfo> result;
    UINT count = 0;
    if (GetRawInputDeviceList(nullptr, &count, sizeof(RAWINPUTDEVICELIST)) != 0 || count == 0) return result;
    std::vector<RAWINPUTDEVICELIST> list(count);
    UINT got = GetRawInputDeviceList(list.data(), &count, sizeof(RAWINPUTDEVICELIST));
    if (got == static_cast<UINT>(-1)) return result;
    list.resize(got);
    for (const auto& d : list) {
        RawDeviceInfo info;
        if (queryRawDevice(d.hDevice, info)) result.push_back(std::move(info));
    }
    return result;
}

bool registerRawInput(HWND hwnd) {
    const DWORD flags = RIDEV_INPUTSINK | RIDEV_DEVNOTIFY;
    // A touch pad's movement arrives as mouse input without a device; its own reports
    // (read only, Windows goes on handling the pad) tell that this input is the pad's.
    RAWINPUTDEVICE rid[6] = {
        {kPageGeneric, kUsageMouse, flags, hwnd},
        {kPageGeneric, kUsageKeyboard, flags, hwnd},
        {kPageDigitizer, kUsagePen, flags, hwnd},
        {kPageDigitizer, kUsageTouchScreen, flags, hwnd},
        {kPageDigitizer, kUsageDigitizerGeneric, flags, hwnd},
        {kPageDigitizer, kUsageTouchPad, flags, hwnd},
    };
    if (RegisterRawInputDevices(rid, 6, sizeof(RAWINPUTDEVICE))) return true;
    logf("RegisterRawInputDevices(all) failed: %lu; retrying without the touch pad", GetLastError());
    if (RegisterRawInputDevices(rid, 5, sizeof(RAWINPUTDEVICE))) return true;
    logf("RegisterRawInputDevices(all) failed: %lu; retrying without digitizers", GetLastError());
    // Mouse + keyboard are essential; digitizers are optional.
    return RegisterRawInputDevices(rid, 2, sizeof(RAWINPUTDEVICE)) != FALSE;
}

void unregisterRawInput() {
    RAWINPUTDEVICE rid[6] = {
        {kPageGeneric, kUsageMouse, RIDEV_REMOVE, nullptr},
        {kPageGeneric, kUsageKeyboard, RIDEV_REMOVE, nullptr},
        {kPageDigitizer, kUsagePen, RIDEV_REMOVE, nullptr},
        {kPageDigitizer, kUsageTouchScreen, RIDEV_REMOVE, nullptr},
        {kPageDigitizer, kUsageDigitizerGeneric, RIDEV_REMOVE, nullptr},
        {kPageDigitizer, kUsageTouchPad, RIDEV_REMOVE, nullptr},
    };
    for (const RAWINPUTDEVICE& r : rid) RegisterRawInputDevices(&r, 1, sizeof(RAWINPUTDEVICE));
}

}  // namespace mm
