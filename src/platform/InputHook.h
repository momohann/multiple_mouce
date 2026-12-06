// Low level mouse hook that keeps the hardware from moving the real cursor.
//
// Raw Input still delivers every device's movement to the engine (blocking in a
// WH_MOUSE_LL hook does not suppress WM_INPUT), so the engine can move each
// pointer independently and inject the result. The hook runs on its own thread so
// that a busy engine never stalls system wide input, and it contains a watchdog:
// when the engine stops sending heartbeats the hook lets everything through and
// restores the real cursor, so the user can never be left without a mouse.
#pragma once

#include <cstdint>

#include "platform/Win.h"

namespace mm::input_hook {

// dwExtraInfo tag carried by every event the engine injects.
inline constexpr ULONG_PTR kInjectedTag = 0x4D4D5054;  // 'MMPT'

// Mouse messages Windows synthesizes from pen / touch input carry this signature.
inline constexpr ULONG_PTR kPenTouchSignatureMask = 0xFFFFFF00;
inline constexpr ULONG_PTR kPenTouchSignature = 0xFF515700;
inline bool isPenOrTouchPromoted(ULONG_PTR extra) {
    return (extra & kPenTouchSignatureMask) == kPenTouchSignature;
}

// Pen-generated mouse messages (bit 0x80 clear; set means touch).
inline bool isPenPromoted(ULONG_PTR extra) { return isPenOrTouchPromoted(extra) && (extra & 0x80) == 0; }

bool start();
void stop();

// Receives WM_MM_NATIVE_PEN (wParam = x, lParam = y) whenever a pen moves the real
// cursor (Windows Ink pens are handled natively; the engine only draws them), and
// WM_MM_NATIVE_PEN_TIP (wParam = 1 down / 0 up) when the pen tip touches / leaves.
void setNotifyWindow(HWND hwnd);

// Whether physical (and foreign injected, see below) mouse input is swallowed.
void setBlocking(bool blocking);
bool isBlocking();
// When true, input injected by other programs is swallowed as well (it reaches the
// engine through Raw Input as the "synthetic" device instead).
void setBlockForeignInjected(bool block);

// While the engine holds synthetic touch contacts, the mouse messages Windows
// promotes from touch are swallowed so they cannot move the real cursor away from
// the pointer that is dragging with it.
void setBlockTouchPromotion(bool block);
// While a mouse holds a button of the real cursor, mouse messages promoted from the
// pen are swallowed so the pen cannot drag the mouse's press somewhere else.
void setBlockPenPromotion(bool block);

// Keyboard pairing (experimental): while on, physical key events are swallowed; the
// engine re-sends each one (tagged with kInjectedTag) after it has read from Raw
// Input which keyboard it came from and brought that keyboard's pointer window to
// the front. The watchdog lets keys through when the engine stops responding.
void setKeyboardCapture(bool capture);
bool keyboardCapture();

// When the hook last saw mouse input Windows made from touch (GetTickCount64): touch
// moves the real cursor as well, and that must not be taken for the pen.
uint64_t lastTouchPromotedTick();
// When the hook last saw mouse input Windows made from the pen (GetTickCount64).
uint64_t lastPenPromotedTick();

// Number of events swallowed so far. The engine compares it with the Raw Input it
// receives to detect systems where blocked input never reaches Raw Input.
uint64_t blockedCount();

// Called by the engine regularly; missing heartbeats for kWatchdogMs => pass-through.
void heartbeat();
inline constexpr uint64_t kWatchdogMs = 2000;
// True once the watchdog released the input since the last heartbeat.
bool watchdogTripped();

}  // namespace mm::input_hook
