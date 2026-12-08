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
    // Helper on the secure desktop (lock / sign-in screen), started by the service.
    int runSecureDesktop();
    void registerHotkeys();
    void unregisterHotkeys();
    void restartElevated();
    // Asks the helper service to start the installed copy with UI Access; true when
    // it did (this process then exits).
    bool relaunchWithUiAccess(const std::wstring& cmdLine);
    void restartWithUiAccess();
    void restart(const std::wstring& args, const std::wstring& exe = {});
    void exit();
    int runUninstall(bool removeSettings, bool quiet, bool keepService, bool removeProgram);
    void startUninstall();

    HANDLE mutex_ = nullptr;
    std::unique_ptr<ConfigStore> store_;
    std::unique_ptr<Engine> engine_;
    std::unique_ptr<ui::MainWindow> window_;
    bool exiting_ = false;
    bool safeMode_ = false;
};

}  // namespace mm
