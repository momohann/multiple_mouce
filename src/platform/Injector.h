// Delivers pointer actions to other applications.
//  * The real mouse (SendInput, tagged with input_hook::kInjectedTag) for the pointer
//    that currently owns it: hover, clicks, drags, wheel.
//  * A synthetic touch device (CreateSyntheticPointerDevice, Windows 10 1809+) so
//    that other pointers can press / drag at the same time as touch contacts.
#pragma once

#include <cstdint>
#include <vector>

#include "core/Geometry.h"
#include "platform/Win.h"

namespace mm {

struct Hotkey;

enum class MouseButton : int { Left = 0, Right, Middle, X1, X2, Count };

class Injector {
public:
    Injector() = default;
    ~Injector();
    Injector(const Injector&) = delete;
    Injector& operator=(const Injector&) = delete;

    void init();
    void shutdown();
    void setVirtualScreen(const RectI& vs) { vs_ = vs; }

    // ---- real mouse
    void moveTo(int x, int y);
    bool cursorAt(int x, int y) const { return hasPos_ && x == lastX_ && y == lastY_; }
    // When the real cursor was last moved by us (GetTickCount64).
    uint64_t lastMoveTick() const { return lastMoveTick_; }
    void invalidatePosition() { hasPos_ = false; }
    void button(MouseButton b, bool down);  // physical button (system swap applies)
    void wheel(int delta, bool horizontal);
    // Moves the real cursor to (x, y) and presses / releases / scrolls there in one
    // input event: nothing (the pen, a finger, another pointer) can move the cursor in
    // between, so the click always lands where the pointer is.
    void buttonAt(MouseButton b, bool down, int x, int y);
    void wheelAt(int delta, bool horizontal, int x, int y);
    // Sends WM_MOUSEWHEEL directly to the window under (x, y), used while the real
    // cursor is held by another pointer.
    static void postWheel(int x, int y, int delta, bool horizontal);

    // ---- keyboard
    // Presses the modifiers, taps the key and releases the modifiers again.
    static void keys(const Hotkey& h);
    // Types the text (as characters, whatever the keyboard layout).
    static void text(const std::wstring& s);
    // Re-sends one key event read from Raw Input (keyboard pairing).
    static void rawKey(USHORT vk, USHORT makeCode, USHORT flags);

    // ---- synthetic touch
    bool touchAvailable() const { return device_ != nullptr; }
    // Returns a contact id (>= 0) or -1 when no contact slot / API is available.
    int touchDown(int x, int y);
    void touchMove(int id, int x, int y);
    void touchUp(int id);
    void touchCancelAll();
    bool hasTouchContacts() const { return !contacts_.empty(); }
    // Re-sends the current frame; held contacts must be refreshed periodically.
    void touchKeepAlive();
    // When a synthetic touch frame was last sent (GetTickCount64). Windows moves the
    // real cursor to synthetic touch contacts too.
    uint64_t lastTouchTick() const { return lastTouchTick_; }

private:
    void fillMove(INPUT& in, int x, int y) const;
    void noteMoved(int x, int y);
    struct Contact {
        int id;
        int x;
        int y;
        enum class State { Down, Update, Up } state;
    };
    void injectFrame();

    RectI vs_{};
    bool hasPos_ = false;
    int lastX_ = 0;
    int lastY_ = 0;
    uint64_t lastMoveTick_ = 0;
    uint64_t lastTouchTick_ = 0;

    using CreateFn = HANDLE(WINAPI*)(DWORD, ULONG, DWORD);
    using InjectFn = BOOL(WINAPI*)(HANDLE, const void*, UINT32);
    using DestroyFn = VOID(WINAPI*)(HANDLE);
    CreateFn create_ = nullptr;
    InjectFn inject_ = nullptr;
    DestroyFn destroy_ = nullptr;
    HANDLE device_ = nullptr;
    static constexpr int kMaxContacts = 10;
    std::vector<Contact> contacts_;
};

}  // namespace mm
