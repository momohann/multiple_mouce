// Tiny thread-safe file logger (%LOCALAPPDATA%\MultiMouse\multimouse.log).
#pragma once

#include <string>

namespace mm {

void logInit(const std::wstring& path);
void logShutdown();
void logf(const char* fmt, ...)
#if defined(__MINGW32__)
    __attribute__((format(gnu_printf, 1, 2)))
#elif defined(__GNUC__)
    __attribute__((format(printf, 1, 2)))
#endif
    ;

}  // namespace mm
