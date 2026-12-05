// Application tabs (browser tabs, Explorer / Terminal / Notepad tabs...) through
// UI Automation, plus a background worker for these potentially slow calls.
//
// UI Automation calls are cross-process and can block while the target application
// is busy, so they never run on the engine or UI thread: queue them on a
// ComWorker and post the result back.
#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "platform/Win.h"

namespace mm::app_tabs {

struct TabInfo {
    std::wstring name;
    bool selected = false;
};

// Blocking. The calling thread must have initialised COM (ComWorker does).
bool listTabs(HWND window, std::vector<TabInfo>& out);
// Selects the first tab whose name contains `nameContains` (case-insensitive).
// Returns true when that tab is (now) the selected one.
bool selectTab(HWND window, const std::wstring& nameContains);

// A thread with COM initialised that runs queued jobs in order.
class ComWorker {
public:
    ComWorker() = default;
    ~ComWorker();
    ComWorker(const ComWorker&) = delete;
    ComWorker& operator=(const ComWorker&) = delete;

    void start();
    void stop();
    void post(std::function<void()> job);
    size_t pending() const;

private:
    void run();
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<std::function<void()>> jobs_;
    std::thread thread_;
    bool stop_ = false;
};

}  // namespace mm::app_tabs
