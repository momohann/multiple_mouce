#include "platform/RawDevices.h"

#include <initguid.h>
// initguid.h must precede devpkey.h so the property keys are defined here.
#include <cfgmgr32.h>
#include <devpkey.h>
// MinGW's HID headers lack extern "C" guards; harmless with the Windows SDK.
extern "C" {
#include <hidsdi.h>
}
#include <setupapi.h>

#include "platform/Log.h"

namespace mm {

namespace {

constexpr USHORT kPageGeneric = 0x01;
constexpr USHORT kPageDigitizer = 0x0D;
constexpr USHORT kUsageMouse = 0x02;
constexpr USHORT kUsageKeyboard = 0x06;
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

// Device manager name of the device that owns the interface, preferring the
// "bus reported" product name of the parent USB/Bluetooth device.
std::wstring deviceManagerName(const std::wstring& path) {
    HDEVINFO set = SetupDiCreateDeviceInfoList(nullptr, nullptr);
    if (set == INVALID_HANDLE_VALUE) return {};
    std::wstring result;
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
                result = devNodeString(parent, DEVPKEY_Device_BusReportedDeviceDesc);
            }
            if (result.empty()) result = devNodeString(dev.DevInst, DEVPKEY_Device_BusReportedDeviceDesc);
            if (result.empty()) result = devNodeString(dev.DevInst, DEVPKEY_NAME);
        }
    }
    SetupDiDestroyDeviceInfoList(set);
    return result;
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
            if (out.usage == kUsagePen) out.kind = DeviceKind::Pen;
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
        std::wstring name = hidProductString(wpath);
        if (name.empty()) name = deviceManagerName(wpath);
        out.product = narrow(name);
        if (out.product.empty()) {
            out.product = formatVidPid(out.identity);
            if (out.product.empty()) out.product = toString(out.kind);
        }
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
    // Touch pads are deliberately not registered: their movement already arrives as
    // mouse input, and their contact coordinates are not screen positions.
    RAWINPUTDEVICE rid[4] = {
        {kPageGeneric, kUsageMouse, flags, hwnd},
        {kPageGeneric, kUsageKeyboard, flags, hwnd},
        {kPageDigitizer, kUsagePen, flags, hwnd},
        {kPageDigitizer, kUsageTouchScreen, flags, hwnd},
    };
    if (RegisterRawInputDevices(rid, 4, sizeof(RAWINPUTDEVICE))) return true;
    logf("RegisterRawInputDevices(all) failed: %lu; retrying without digitizers", GetLastError());
    // Mouse + keyboard are essential; digitizers are optional.
    return RegisterRawInputDevices(rid, 2, sizeof(RAWINPUTDEVICE)) != FALSE;
}

void unregisterRawInput() {
    RAWINPUTDEVICE rid[4] = {
        {kPageGeneric, kUsageMouse, RIDEV_REMOVE, nullptr},
        {kPageGeneric, kUsageKeyboard, RIDEV_REMOVE, nullptr},
        {kPageDigitizer, kUsagePen, RIDEV_REMOVE, nullptr},
        {kPageDigitizer, kUsageTouchScreen, RIDEV_REMOVE, nullptr},
    };
    RegisterRawInputDevices(rid, 4, sizeof(RAWINPUTDEVICE));
}

}  // namespace mm
