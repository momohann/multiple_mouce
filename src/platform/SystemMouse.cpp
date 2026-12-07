#include "platform/SystemMouse.h"

#include <vector>

#include "platform/Log.h"

namespace mm {

namespace {
constexpr const wchar_t* kRestoreKey = L"Software\\MultiMouse\\Restore";

bool readBinary(const wchar_t* name, std::vector<unsigned char>& out) {
    DWORD type = 0, size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Mouse", name, RRF_RT_REG_BINARY, &type, nullptr,
                     &size) != ERROR_SUCCESS) {
        return false;
    }
    out.resize(size);
    return RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Mouse", name, RRF_RT_REG_BINARY, &type,
                        out.data(), &size) == ERROR_SUCCESS;
}
}  // namespace

MouseValues readSystemMouseValues() {
    MouseValues v;
    v.swapButtons = GetSystemMetrics(SM_SWAPBUTTON) != 0;
    v.doubleClickTime = static_cast<int>(GetDoubleClickTime());
    BOOL b = FALSE;
    if (SystemParametersInfoW(SPI_GETMOUSECLICKLOCK, 0, &b, 0)) v.clickLock = b != FALSE;
    DWORD clt = 0;
    if (SystemParametersInfoW(SPI_GETMOUSECLICKLOCKTIME, 0, &clt, 0)) v.clickLockTime = static_cast<int>(clt);
    int speed = 10;
    if (SystemParametersInfoW(SPI_GETMOUSESPEED, 0, &speed, 0)) v.pointerSpeed = speed;
    int accel[3] = {0, 0, 0};
    if (SystemParametersInfoW(SPI_GETMOUSE, 0, accel, 0)) v.enhancePrecision = accel[2] != 0;
    UINT lines = 3;
    if (SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0)) {
        v.wheelScrollLines = lines == WHEEL_PAGESCROLL ? -1 : static_cast<int>(lines);
    }
    UINT chars = 3;
    if (SystemParametersInfoW(SPI_GETWHEELSCROLLCHARS, 0, &chars, 0)) v.wheelScrollChars = static_cast<int>(chars);
    int trails = 0;
    if (SystemParametersInfoW(SPI_GETMOUSETRAILS, 0, &trails, 0)) v.trails = trails;
    if (SystemParametersInfoW(SPI_GETMOUSEVANISH, 0, &b, 0)) v.hideWhileTyping = b != FALSE;
    if (SystemParametersInfoW(SPI_GETMOUSESONAR, 0, &b, 0)) v.showLocationOnCtrl = b != FALSE;
    return v;
}

WindowsCurve readSystemMouseCurve() {
    std::vector<unsigned char> xs, ys;
    if (!readBinary(L"SmoothMouseXCurve", xs) || !readBinary(L"SmoothMouseYCurve", ys)) {
        return WindowsCurve::defaults();
    }
    return WindowsCurve::fromRegistry(xs, ys);
}

// ---------------------------------------------------------------- restore record

namespace restore_record {

void setDword(const wchar_t* name, DWORD value) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRestoreKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) ==
        ERROR_SUCCESS) {
        RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value));
        RegCloseKey(key);
    }
}

bool getDword(const wchar_t* name, DWORD& value) {
    DWORD size = sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER, kRestoreKey, name, RRF_RT_REG_DWORD, nullptr, &value, &size) ==
           ERROR_SUCCESS;
}

void remove(const wchar_t* name) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRestoreKey, 0, KEY_SET_VALUE, &key) == ERROR_SUCCESS) {
        RegDeleteValueW(key, name);
        RegCloseKey(key);
    }
}

void recoverFromPreviousRun(HKEY root) {
    auto getDword = [root](const wchar_t* name, DWORD& value) {
        DWORD size = sizeof(value);
        return RegGetValueW(root, kRestoreKey, name, RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS;
    };
    auto remove = [root](const wchar_t* name) {
        HKEY key = nullptr;
        if (RegOpenKeyExW(root, kRestoreKey, 0, KEY_SET_VALUE, &key) == ERROR_SUCCESS) {
            RegDeleteValueW(key, name);
            RegCloseKey(key);
        }
    };
    DWORD v = 0;
    bool any = false;
    if (getDword(L"CursorsHidden", v)) {
        SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0);
        remove(L"CursorsHidden");
        any = true;
    }
    if (getDword(L"DoubleClickTime", v)) {
        SystemParametersInfoW(SPI_SETDOUBLECLICKTIME, v, nullptr, 0);
        remove(L"DoubleClickTime");
        any = true;
    }
    if (getDword(L"WheelScrollLines", v)) {
        SystemParametersInfoW(SPI_SETWHEELSCROLLLINES, v, nullptr, 0);
        remove(L"WheelScrollLines");
        any = true;
    }
    if (getDword(L"ClickLock", v)) {
        SystemParametersInfoW(SPI_SETMOUSECLICKLOCK, 0, reinterpret_cast<PVOID>(static_cast<UINT_PTR>(v)), 0);
        remove(L"ClickLock");
        any = true;
    }
    if (getDword(L"Trails", v)) {
        SystemParametersInfoW(SPI_SETMOUSETRAILS, v, nullptr, 0);
        remove(L"Trails");
        any = true;
    }
    if (getDword(L"Sonar", v)) {
        SystemParametersInfoW(SPI_SETMOUSESONAR, 0, reinterpret_cast<PVOID>(static_cast<UINT_PTR>(v)), 0);
        remove(L"Sonar");
        any = true;
    }
    if (getDword(L"Vanish", v)) {
        SystemParametersInfoW(SPI_SETMOUSEVANISH, 0, reinterpret_cast<PVOID>(static_cast<UINT_PTR>(v)), 0);
        remove(L"Vanish");
        any = true;
    }
    if (any) logf("restored system mouse settings left over from a previous run");
}

}  // namespace restore_record

// ---------------------------------------------------------------- guard

void SystemMouseGuard::begin() {
    if (active_) return;
    original_ = readSystemMouseValues();
    active_ = true;
    appliedDoubleClick_ = original_.doubleClickTime;
    appliedWheelLines_ = original_.wheelScrollLines;
    if (original_.clickLock) {
        restore_record::setDword(L"ClickLock", 1);
        SystemParametersInfoW(SPI_SETMOUSECLICKLOCK, 0, reinterpret_cast<PVOID>(FALSE), 0);
    }
    if (original_.trails > 1) {
        restore_record::setDword(L"Trails", static_cast<DWORD>(original_.trails));
        SystemParametersInfoW(SPI_SETMOUSETRAILS, 0, nullptr, 0);
    }
    if (original_.showLocationOnCtrl) {
        restore_record::setDword(L"Sonar", 1);
        SystemParametersInfoW(SPI_SETMOUSESONAR, 0, reinterpret_cast<PVOID>(FALSE), 0);
    }
    // Windows' own "hide pointer while typing" hides the one real cursor (and with it
    // whichever pointer currently drives it) on any key, Enter included, and only a
    // physical move brings it back - which our blocked mice never produce. The engine
    // emulates the option per pointer instead.
    if (original_.hideWhileTyping) {
        restore_record::setDword(L"Vanish", 1);
        SystemParametersInfoW(SPI_SETMOUSEVANISH, 0, reinterpret_cast<PVOID>(FALSE), 0);
    }
    logf("system mouse guard active (clicklock=%d trails=%d sonar=%d dbl=%d lines=%d)", original_.clickLock,
         original_.trails, original_.showLocationOnCtrl, original_.doubleClickTime, original_.wheelScrollLines);
}

void SystemMouseGuard::end() {
    if (!active_) return;
    if (original_.clickLock) {
        SystemParametersInfoW(SPI_SETMOUSECLICKLOCK, 0, reinterpret_cast<PVOID>(TRUE), 0);
        restore_record::remove(L"ClickLock");
    }
    if (original_.trails > 1) {
        SystemParametersInfoW(SPI_SETMOUSETRAILS, static_cast<UINT>(original_.trails), nullptr, 0);
        restore_record::remove(L"Trails");
    }
    if (original_.showLocationOnCtrl) {
        SystemParametersInfoW(SPI_SETMOUSESONAR, 0, reinterpret_cast<PVOID>(TRUE), 0);
        restore_record::remove(L"Sonar");
    }
    if (original_.hideWhileTyping) {
        SystemParametersInfoW(SPI_SETMOUSEVANISH, 0, reinterpret_cast<PVOID>(TRUE), 0);
        restore_record::remove(L"Vanish");
    }
    applyDoubleClickTime(original_.doubleClickTime);
    applyWheelScrollLines(original_.wheelScrollLines);
    restore_record::remove(L"DoubleClickTime");
    restore_record::remove(L"WheelScrollLines");
    active_ = false;
}

void SystemMouseGuard::refresh() {
    if (!active_) {
        original_ = readSystemMouseValues();
        return;
    }
    MouseValues cur = readSystemMouseValues();
    // Fields we never touch: take them as they are.
    original_.swapButtons = cur.swapButtons;
    original_.clickLockTime = cur.clickLockTime;
    original_.pointerSpeed = cur.pointerSpeed;
    original_.enhancePrecision = cur.enhancePrecision;
    original_.wheelScrollChars = cur.wheelScrollChars;
    // Fields we override: a value different from ours means the user changed it.
    if (cur.doubleClickTime != appliedDoubleClick_) {
        original_.doubleClickTime = cur.doubleClickTime;
        appliedDoubleClick_ = cur.doubleClickTime;
    }
    if (cur.wheelScrollLines != appliedWheelLines_) {
        original_.wheelScrollLines = cur.wheelScrollLines;
        appliedWheelLines_ = cur.wheelScrollLines;
    }
    if (cur.clickLock) {
        original_.clickLock = true;
        restore_record::setDword(L"ClickLock", 1);
        SystemParametersInfoW(SPI_SETMOUSECLICKLOCK, 0, reinterpret_cast<PVOID>(FALSE), 0);
    }
    if (cur.trails > 1) {
        original_.trails = cur.trails;
        restore_record::setDword(L"Trails", static_cast<DWORD>(cur.trails));
        SystemParametersInfoW(SPI_SETMOUSETRAILS, 0, nullptr, 0);
    }
    if (cur.showLocationOnCtrl) {
        original_.showLocationOnCtrl = true;
        restore_record::setDword(L"Sonar", 1);
        SystemParametersInfoW(SPI_SETMOUSESONAR, 0, reinterpret_cast<PVOID>(FALSE), 0);
    }
    if (cur.hideWhileTyping) {
        original_.hideWhileTyping = true;
        restore_record::setDword(L"Vanish", 1);
        SystemParametersInfoW(SPI_SETMOUSEVANISH, 0, reinterpret_cast<PVOID>(FALSE), 0);
    }
}

void SystemMouseGuard::applyDoubleClickTime(int ms) {
    if (ms <= 0 || ms == appliedDoubleClick_) return;
    if (active_ && ms != original_.doubleClickTime) {
        restore_record::setDword(L"DoubleClickTime", static_cast<DWORD>(original_.doubleClickTime));
    }
    SystemParametersInfoW(SPI_SETDOUBLECLICKTIME, static_cast<UINT>(ms), nullptr, 0);
    appliedDoubleClick_ = ms;
}

void SystemMouseGuard::applyWheelScrollLines(int lines) {
    if (lines == appliedWheelLines_) return;
    UINT v = lines < 0 ? WHEEL_PAGESCROLL : static_cast<UINT>(lines);
    if (active_ && lines != original_.wheelScrollLines) {
        UINT orig = original_.wheelScrollLines < 0 ? WHEEL_PAGESCROLL : static_cast<UINT>(original_.wheelScrollLines);
        restore_record::setDword(L"WheelScrollLines", orig);
    }
    SystemParametersInfoW(SPI_SETWHEELSCROLLLINES, v, nullptr, 0);
    appliedWheelLines_ = lines;
}

}  // namespace mm
