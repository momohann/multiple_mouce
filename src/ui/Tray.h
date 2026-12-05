// Notification area icon + context menu.
#pragma once

#include <string>

#include "platform/Win.h"

namespace mm::ui {

enum : UINT {
    IDM_TRAY_SETTINGS = 40001,
    IDM_TRAY_TOGGLE,
    IDM_TRAY_HIGHLIGHT,
    IDM_TRAY_EXIT,
};

// Generated at runtime (no binary resources needed). `active` selects the colour.
HICON makeAppIcon(bool active, int size);

class Tray {
public:
    ~Tray();
    bool create(HWND owner, UINT callbackMsg);
    void destroy();
    void recreate();  // after Explorer restarts ("TaskbarCreated")
    void setState(bool enabled, bool active);
    void balloon(const std::wstring& title, const std::wstring& text);
    void showMenu(bool enabled, const std::wstring& toggleHotkey);

private:
    HWND owner_ = nullptr;
    UINT msg_ = 0;
    bool created_ = false;
    bool enabled_ = true;
    bool active_ = true;
    HICON iconOn_ = nullptr;
    HICON iconOff_ = nullptr;
};

}  // namespace mm::ui
