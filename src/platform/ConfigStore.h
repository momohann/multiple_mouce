// Thread-safe owner of the AppConfig shared by the UI thread and the engine thread.
// Writers call modify(); every registered listener window (except the writer) gets a
// posted message so it can pull a fresh snapshot.
#pragma once

#include <functional>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "core/Settings.h"
#include "platform/Win.h"

namespace mm {

bool readWholeFile(const std::wstring& path, std::string& out);
// Writes path.tmp and renames it over path.
bool writeFileAtomic(const std::wstring& path, const std::string& data);

class ConfigStore {
public:
    explicit ConfigStore(std::wstring path);

    // Loads the file; on a missing/corrupt file the defaults are kept (a corrupt
    // file is preserved as *.bad). Returns true when a file was read.
    bool load();
    // load() and notify every listener (the file was replaced by someone else).
    bool reload();
    bool save();
    bool saveIfDirty();

    AppConfig snapshot() const;
    uint64_t version() const;

    // Applies f under the lock and notifies all listeners except `origin`.
    void modify(const std::function<void(AppConfig&)>& f, HWND origin = nullptr);

    void addListener(HWND hwnd, UINT msg);
    void removeListener(HWND hwnd);

    const std::wstring& path() const { return path_; }

private:
    void notify(HWND origin);

    std::wstring path_;
    mutable std::mutex mutex_;
    AppConfig config_;
    uint64_t version_ = 1;
    bool dirty_ = false;
    std::vector<std::pair<HWND, UINT>> listeners_;
};

}  // namespace mm
