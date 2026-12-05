#include "platform/Injector.h"

#include <algorithm>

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

void Injector::buttonAt(MouseButton b, bool down, int x, int y) {
    INPUT in[2] = {};
    fillMove(in[0], x, y);
    if (!fillButton(in[1], b, down)) return;
    SendInput(2, in, sizeof(INPUT));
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
    INPUT in[2] = {};
    fillMove(in[0], x, y);
    fillWheel(in[1], delta, horizontal);
    SendInput(2, in, sizeof(INPUT));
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
