// Device test window: live input of every device (movement, buttons, wheel, report
// rate, pen / touch state, keys), for checking hardware and settings.
#pragma once

#include <string>
#include <vector>

#include "engine/Engine.h"
#include "platform/Win.h"
#include "ui/UiKit.h"

namespace mm::ui {

class DeviceTestWindow {
public:
    explicit DeviceTestWindow(Engine& engine) : engine_(engine) {}
    ~DeviceTestWindow();
    DeviceTestWindow(const DeviceTestWindow&) = delete;
    DeviceTestWindow& operator=(const DeviceTestWindow&) = delete;

    void show(HWND owner);
    void close();
    bool isOpen() const { return hwnd_ != nullptr; }
    bool preTranslate(MSG* msg);
    void applyTheme();  // after the settings window changed the theme

private:
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
    LRESULT handle(UINT msg, WPARAM wp, LPARAM lp);
    void build();
    void refresh();

    Engine& engine_;
    HWND hwnd_ = nullptr;
    HWND list_ = nullptr;
    HWND summary_ = nullptr;
    Layout layout_;
    std::vector<std::string> rows_;  // device keys in list order
};

}  // namespace mm::ui
