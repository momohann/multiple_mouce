#include "platform/Injector.h"

#include <algorithm>

#include "core/Settings.h"
#include "platform/InputHook.h"
#include "platform/Log.h"

namespace mm {

Injector::~Injector() { shutdown(); }

void Injector::init() {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    create_ = reinterpret_cast<CreateFn>(reinterpret_cast<void*>(GetProcAddress(user32, "CreateSyntheticPointerDevice")));
    inject_ = reinterpret_cast<InjectFn>(reinterpret_cast<void*>(GetProcAddress(user32, "InjectSyntheticPointerInput")));
    destroy_ = reinterpret_cast<DestroyFn>(reinterpret_cast<void*>(GetProcAddress(user32, "DestroySyntheticPointerDevice")));
    if (create_ && inject_ && destroy_) {
        device_ = create_(PT_TOUCH, kMaxContacts, POINTER_FEEDBACK_NONE);
        if (!device_) logf("CreateSyntheticPointerDevice failed: %lu", GetLastError());
    } else {
        logf("synthetic pointer API unavailable (Windows 10 1809+ required) - concurrent presses disabled");
    }
}

void Injector::shutdown() {
    if (device_) {
        touchCancelAll();
        destroy_(device_);
        device_ = nullptr;
    }
}

// ---------------------------------------------------------------- real mouse

namespace {
bool fillButton(INPUT& in, MouseButton b, bool down) {
    in.type = INPUT_MOUSE;
    in.mi.dwExtraInfo = input_hook::kInjectedTag;
    switch (b) {
        case MouseButton::Left: in.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP; break;
        case MouseButton::Right: in.mi.dwFlags = down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP; break;
        case MouseButton::Middle: in.mi.dwFlags = down ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP; break;
        case MouseButton::X1:
            in.mi.dwFlags = down ? MOUSEEVENTF_XDOWN : MOUSEEVENTF_XUP;
            in.mi.mouseData = XBUTTON1;
            break;
        case MouseButton::X2:
            in.mi.dwFlags = down ? MOUSEEVENTF_XDOWN : MOUSEEVENTF_XUP;
            in.mi.mouseData = XBUTTON2;
            break;
        default: return false;
    }
    return true;
}

void fillWheel(INPUT& in, int delta, bool horizontal) {
    in.type = INPUT_MOUSE;
    in.mi.dwFlags = horizontal ? MOUSEEVENTF_HWHEEL : MOUSEEVENTF_WHEEL;
    in.mi.mouseData = static_cast<DWORD>(delta);
    in.mi.dwExtraInfo = input_hook::kInjectedTag;
}
}  // namespace

void Injector::fillMove(INPUT& in, int x, int y) const {
    in.type = INPUT_MOUSE;
    in.mi.dx = toNormalizedAbsolute(x, vs_.left, vs_.width());
    in.mi.dy = toNormalizedAbsolute(y, vs_.top, vs_.height());
    in.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
    in.mi.dwExtraInfo = input_hook::kInjectedTag;
}

void Injector::noteMoved(int x, int y) {
    hasPos_ = true;
    lastX_ = x;
    lastY_ = y;
    lastMoveTick_ = GetTickCount64();
    input_hook::noteInjectedPosition(x, y);
}

void Injector::moveTo(int x, int y) {
    INPUT in{};
    fillMove(in, x, y);
    SendInput(1, &in, sizeof(INPUT));
    noteMoved(x, y);
}

void Injector::button(MouseButton b, bool down) {
    INPUT in{};
    if (fillButton(in, b, down)) SendInput(1, &in, sizeof(INPUT));
}

// One INPUT carrying the move and the button: Windows applies both in the same event,
// so nothing - not even the pen or a finger, whose input SendInput does not keep out
// of a batch - can move the cursor between them.
void Injector::buttonAt(MouseButton b, bool down, int x, int y) {
    INPUT in{};
    if (!fillButton(in, b, down)) return;
    DWORD button = in.mi.dwFlags;
    fillMove(in, x, y);
    in.mi.dwFlags |= button;
    SendInput(1, &in, sizeof(INPUT));
    noteMoved(x, y);
}

void Injector::wheel(int delta, bool horizontal) {
    if (delta == 0) return;
    INPUT in{};
    fillWheel(in, delta, horizontal);
    SendInput(1, &in, sizeof(INPUT));
}

void Injector::wheelAt(int delta, bool horizontal, int x, int y) {
    if (delta == 0) return;
    INPUT in{};
    fillWheel(in, delta, horizontal);
    DWORD wheel = in.mi.dwFlags;
    fillMove(in, x, y);
    in.mi.dwFlags |= wheel;
    SendInput(1, &in, sizeof(INPUT));
    noteMoved(x, y);
}

void Injector::postWheel(int x, int y, int delta, bool horizontal) {
    POINT pt{x, y};
    HWND target = WindowFromPoint(pt);
    if (!target) return;
    WPARAM keys = 0;
    if (GetKeyState(VK_CONTROL) < 0) keys |= MK_CONTROL;
    if (GetKeyState(VK_SHIFT) < 0) keys |= MK_SHIFT;
    WPARAM wp = MAKEWPARAM(static_cast<WORD>(keys), static_cast<WORD>(static_cast<short>(delta)));
    LPARAM lp = MAKELPARAM(static_cast<WORD>(static_cast<short>(x)), static_cast<WORD>(static_cast<short>(y)));
    PostMessageW(target, horizontal ? WM_MOUSEHWHEEL : WM_MOUSEWHEEL, wp, lp);
}

// ---------------------------------------------------------------- keyboard

namespace {
bool extendedKey(unsigned vk) {
    switch (vk) {
        case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN:
        case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT:
        case VK_INSERT: case VK_DELETE: case VK_DIVIDE: case VK_NUMLOCK:
        case VK_RCONTROL: case VK_RMENU: case VK_LWIN: case VK_RWIN: case VK_APPS:
        case VK_SNAPSHOT:
        case VK_VOLUME_MUTE: case VK_VOLUME_DOWN: case VK_VOLUME_UP:
        case VK_MEDIA_NEXT_TRACK: case VK_MEDIA_PREV_TRACK: case VK_MEDIA_STOP: case VK_MEDIA_PLAY_PAUSE:
        case VK_BROWSER_BACK: case VK_BROWSER_FORWARD: case VK_BROWSER_REFRESH: case VK_BROWSER_STOP:
        case VK_BROWSER_SEARCH: case VK_BROWSER_FAVORITES: case VK_BROWSER_HOME:
            return true;
        default:
            return false;
    }
}

void fillKey(INPUT& in, unsigned vk, bool down) {
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = static_cast<WORD>(vk);
    in.ki.wScan = static_cast<WORD>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
    in.ki.dwFlags = (down ? 0 : KEYEVENTF_KEYUP) | (extendedKey(vk) ? KEYEVENTF_EXTENDEDKEY : 0);
    in.ki.dwExtraInfo = input_hook::kInjectedTag;
}
}  // namespace

void Injector::keys(const Hotkey& h) {
    if (!h.valid()) return;
    INPUT in[10] = {};
    UINT n = 0;
    unsigned mods[4] = {};
    int m = 0;
    if (h.ctrl) mods[m++] = VK_CONTROL;
    if (h.alt) mods[m++] = VK_MENU;
    if (h.shift) mods[m++] = VK_SHIFT;
    if (h.win) mods[m++] = VK_LWIN;
    for (int i = 0; i < m; ++i) fillKey(in[n++], mods[i], true);
    fillKey(in[n++], h.vk, true);
    fillKey(in[n++], h.vk, false);
    for (int i = m - 1; i >= 0; --i) fillKey(in[n++], mods[i], false);
    SendInput(n, in, sizeof(INPUT));
}

void Injector::text(const std::wstring& s) {
    std::vector<INPUT> in;
    in.reserve(s.size() * 2);
    for (wchar_t c : s) {
        if (c == L'\r') continue;
        for (int up = 0; up < 2; ++up) {
            INPUT k{};
            k.type = INPUT_KEYBOARD;
            k.ki.dwExtraInfo = input_hook::kInjectedTag;
            if (c == L'\n' || c == L'\t') {
                k.ki.wVk = c == L'\n' ? VK_RETURN : VK_TAB;
                k.ki.wScan = static_cast<WORD>(MapVirtualKeyW(k.ki.wVk, MAPVK_VK_TO_VSC));
                k.ki.dwFlags = up ? KEYEVENTF_KEYUP : 0;
            } else {
                k.ki.wScan = c;
                k.ki.dwFlags = KEYEVENTF_UNICODE | (up ? KEYEVENTF_KEYUP : 0);
            }
            in.push_back(k);
        }
    }
    if (!in.empty()) SendInput(static_cast<UINT>(in.size()), in.data(), sizeof(INPUT));
}

void Injector::rawKey(USHORT vk, USHORT makeCode, USHORT flags) {
    if (vk == 0xFF) return;  // "fake" key of an escape sequence (Pause, Print Screen ...)
    INPUT in{};
    in.type = INPUT_KEYBOARD;
    in.ki.dwExtraInfo = input_hook::kInjectedTag;
    DWORD up = (flags & RI_KEY_BREAK) ? KEYEVENTF_KEYUP : 0;
    if (makeCode != 0 && !(flags & RI_KEY_E1)) {
        // The scan code, as the keyboard sent it: Windows translates it with the
        // current layout exactly like hardware input (IME keys, left / right keys).
        in.ki.wScan = makeCode;
        in.ki.dwFlags = KEYEVENTF_SCANCODE | up | ((flags & RI_KEY_E0) ? KEYEVENTF_EXTENDEDKEY : 0);
    } else {
        in.ki.wVk = vk;
        in.ki.wScan = static_cast<WORD>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
        in.ki.dwFlags = up | (extendedKey(vk) ? KEYEVENTF_EXTENDEDKEY : 0);
    }
    SendInput(1, &in, sizeof(INPUT));
}

// ---------------------------------------------------------------- touch

int Injector::touchDown(int x, int y) {
    if (!device_) return -1;
    int id = -1;
    for (int candidate = 0; candidate < kMaxContacts; ++candidate) {
        bool used = std::any_of(contacts_.begin(), contacts_.end(), [&](const Contact& c) { return c.id == candidate; });
        if (!used) {
            id = candidate;
            break;
        }
    }
    if (id < 0) return -1;
    contacts_.push_back({id, x, y, Contact::State::Down});
    injectFrame();
    return id;
}

void Injector::touchMove(int id, int x, int y) {
    for (auto& c : contacts_) {
        if (c.id == id && c.state != Contact::State::Up) {
            if (c.x == x && c.y == y) return;
            c.x = x;
            c.y = y;
            if (c.state != Contact::State::Down) c.state = Contact::State::Update;
            injectFrame();
            return;
        }
    }
}

void Injector::touchUp(int id) {
    for (auto& c : contacts_) {
        if (c.id == id) {
            c.state = Contact::State::Up;
            injectFrame();
            return;
        }
    }
}

void Injector::touchCancelAll() {
    if (contacts_.empty()) return;
    for (auto& c : contacts_) c.state = Contact::State::Up;
    injectFrame();
}

void Injector::touchKeepAlive() {
    if (contacts_.empty()) return;
    for (auto& c : contacts_) {
        if (c.state == Contact::State::Down) c.state = Contact::State::Update;
    }
    injectFrame();
}

void Injector::injectFrame() {
    if (!device_ || contacts_.empty()) return;
    lastTouchTick_ = nowMs();
    std::vector<POINTER_TYPE_INFO> frame(contacts_.size());
    for (size_t i = 0; i < contacts_.size(); ++i) {
        const Contact& c = contacts_[i];
        POINTER_TYPE_INFO& t = frame[i];
        t = {};
        t.type = PT_TOUCH;
        POINTER_TOUCH_INFO& ti = t.touchInfo;
        ti.pointerInfo.pointerType = PT_TOUCH;
        ti.pointerInfo.pointerId = static_cast<UINT32>(c.id);
        ti.pointerInfo.ptPixelLocation = {c.x, c.y};
        switch (c.state) {
            case Contact::State::Down:
                ti.pointerInfo.pointerFlags = POINTER_FLAG_DOWN | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT;
                break;
            case Contact::State::Update:
                ti.pointerInfo.pointerFlags = POINTER_FLAG_UPDATE | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT;
                break;
            case Contact::State::Up:
                ti.pointerInfo.pointerFlags = POINTER_FLAG_UP;
                break;
        }
        ti.touchFlags = TOUCH_FLAG_NONE;
        ti.touchMask = TOUCH_MASK_CONTACTAREA;
        ti.rcContact = {c.x - 2, c.y - 2, c.x + 2, c.y + 2};
    }
    if (!inject_(device_, frame.data(), static_cast<UINT32>(frame.size()))) {
        logf("InjectSyntheticPointerInput failed: %lu", GetLastError());
    }
    // Contacts that went down are "update" from now on; lifted ones disappear.
    contacts_.erase(std::remove_if(contacts_.begin(), contacts_.end(),
                                   [](const Contact& c) { return c.state == Contact::State::Up; }),
                    contacts_.end());
    for (auto& c : contacts_) c.state = Contact::State::Update;
}

}  // namespace mm
