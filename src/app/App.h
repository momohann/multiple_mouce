// Application glue: single instance, startup / shutdown order, hotkeys.
#pragma once

#include <memory>
#include <string>

#include "platform/Win.h"

namespace mm {

class ConfigStore;
class Engine;
namespace ui {
class MainWindow;
}

class App {
public:
    App();
    ~App();
    int run(const std::wstring& cmdLine);

private:
    void registerHotkeys();
    void unregisterHotkeys();
    void restartElevated();
    void exit();

    HANDLE mutex_ = nullptr;
    std::unique_ptr<ConfigStore> store_;
    std::unique_ptr<Engine> engine_;
    std::unique_ptr<ui::MainWindow> window_;
    bool exiting_ = false;
};

}  // namespace mm
