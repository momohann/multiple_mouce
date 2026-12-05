#include "platform/ConfigStore.h"

#include <algorithm>

#include "core/Json.h"
#include "platform/Log.h"

namespace mm {

ConfigStore::ConfigStore(std::wstring path) : path_(std::move(path)) {}

bool readWholeFile(const std::wstring& path, std::string& out) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(f, &size) && size.QuadPart < (16 << 20);
    if (ok) {
        out.resize(static_cast<size_t>(size.QuadPart));
        DWORD read = 0;
        ok = out.empty() || (ReadFile(f, out.data(), static_cast<DWORD>(out.size()), &read, nullptr) &&
                             read == out.size());
    }
    CloseHandle(f);
    return ok;
}

bool writeFileAtomic(const std::wstring& path, const std::string& data) {
    std::wstring tmp = path + L".tmp";
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                           nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool ok = WriteFile(f, data.data(), static_cast<DWORD>(data.size()), &written, nullptr) &&
              written == data.size();
    FlushFileBuffers(f);
    CloseHandle(f);
    if (!ok) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

bool ConfigStore::reload() {
    if (!load()) return false;
    notify(nullptr);
    return true;
}

bool ConfigStore::load() {
    std::string text;
    if (!readWholeFile(path_, text)) {
        logf("config: no file, using defaults");
        return false;
    }
    auto r = json::parse(text);
    if (!r.ok) {
        logf("config: parse error: %s", r.error.c_str());
        std::wstring bad = path_ + L".bad";
        CopyFileW(path_.c_str(), bad.c_str(), FALSE);
        return false;
    }
    size_t count = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        config_ = configFromJson(r.value);
        count = config_.pointers.size();
        ++version_;
        dirty_ = false;
    }
    logf("config: loaded %zu pointer entries", count);
    return true;
}

bool ConfigStore::save() {
    std::string text;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        text = json::serialize(toJson(config_));
        dirty_ = false;
    }
    bool ok = writeFileAtomic(path_, text);
    if (!ok) {
        logf("config: save failed (%lu)", GetLastError());
        std::lock_guard<std::mutex> lock(mutex_);
        dirty_ = true;
    }
    return ok;
}

bool ConfigStore::saveIfDirty() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!dirty_) return true;
    }
    return save();
}

AppConfig ConfigStore::snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return config_;
}

uint64_t ConfigStore::version() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return version_;
}

void ConfigStore::modify(const std::function<void(AppConfig&)>& f, HWND origin) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        f(config_);
        ++version_;
        dirty_ = true;
    }
    notify(origin);
}

void ConfigStore::addListener(HWND hwnd, UINT msg) {
    std::lock_guard<std::mutex> lock(mutex_);
    listeners_.emplace_back(hwnd, msg);
}

void ConfigStore::removeListener(HWND hwnd) {
    std::lock_guard<std::mutex> lock(mutex_);
    listeners_.erase(std::remove_if(listeners_.begin(), listeners_.end(),
                                    [&](const auto& l) { return l.first == hwnd; }),
                     listeners_.end());
}

void ConfigStore::notify(HWND origin) {
    std::vector<std::pair<HWND, UINT>> ls;
    uint64_t v;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        ls = listeners_;
        v = version_;
    }
    for (const auto& [hwnd, msg] : ls) {
        if (hwnd != origin) PostMessageW(hwnd, msg, static_cast<WPARAM>(v), 0);
    }
}

}  // namespace mm
