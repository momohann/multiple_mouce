#include "platform/Log.h"

#include <cstdarg>
#include <cstdio>
#include <mutex>

#include "platform/Win.h"

namespace mm {

namespace {
std::mutex g_mutex;
HANDLE g_file = INVALID_HANDLE_VALUE;
}  // namespace

void logInit(const std::wstring& path) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file != INVALID_HANDLE_VALUE) return;
    // Keep the previous run's log next to the new one.
    std::wstring old = path + L".old";
    MoveFileExW(path.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING);
    g_file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
}

void logShutdown() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file != INVALID_HANDLE_VALUE) {
        CloseHandle(g_file);
        g_file = INVALID_HANDLE_VALUE;
    }
}

void logf(const char* fmt, ...) {
    char msg[1024];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    SYSTEMTIME st;
    GetLocalTime(&st);
    char line[1200];
    int n = std::snprintf(line, sizeof(line), "%02u:%02u:%02u.%03u [%5lu] %s\r\n", st.wHour, st.wMinute,
                          st.wSecond, st.wMilliseconds, GetCurrentThreadId(), msg);
    if (n < 0) return;
    if (n >= static_cast<int>(sizeof(line))) n = static_cast<int>(sizeof(line)) - 1;

    OutputDebugStringA(line);
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(g_file, line, static_cast<DWORD>(n), &written, nullptr);
    }
}

}  // namespace mm
