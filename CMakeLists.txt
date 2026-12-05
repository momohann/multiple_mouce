cmake_minimum_required(VERSION 3.20)
project(MultiMouse VERSION 0.3.2 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# Static MSVC runtime for every target: MultiMouse links mm_core, and mixing /MT
# with /MD fails at link time (LNK2038).
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

option(MM_BUILD_TESTS "Build unit tests for the platform independent core" ON)
option(MM_BUILD_APP "Build the Windows application (Windows / MinGW only)" ON)

# ------------------------------------------------------------------ core (portable)
add_library(mm_core STATIC
    src/core/Json.cpp
    src/core/Geometry.cpp
    src/core/DeviceId.cpp
    src/core/Settings.cpp
    src/core/Acceleration.cpp
    src/core/WindowRules.cpp
)
target_include_directories(mm_core PUBLIC src)
if(MSVC)
    target_compile_options(mm_core PRIVATE /W4 /utf-8 /permissive-)
else()
    target_compile_options(mm_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(MM_BUILD_TESTS)
    enable_testing()
    add_executable(mm_tests tests/test_main.cpp)
    target_link_libraries(mm_tests PRIVATE mm_core)
    if(MSVC)
        target_compile_options(mm_tests PRIVATE /utf-8)
    endif()
    add_test(NAME mm_tests COMMAND mm_tests)
endif()

# ------------------------------------------------------------------ Windows app
if(WIN32 AND MM_BUILD_APP)
    enable_language(RC)

    add_executable(MultiMouse WIN32
        src/app/Main.cpp
        src/app/App.cpp
        src/platform/Log.cpp
        src/platform/WinUtil.cpp
        src/platform/ConfigStore.cpp
        src/platform/Monitors.cpp
        src/platform/SystemMouse.cpp
        src/platform/SystemCursor.cpp
        src/platform/InputHook.cpp
        src/platform/RawDevices.cpp
        src/platform/HidDigitizer.cpp
        src/platform/CursorImages.cpp
        src/platform/Injector.cpp
        src/platform/CursorWindow.cpp
        src/platform/Autostart.cpp
        src/platform/AppWindows.cpp
        src/platform/AppTabs.cpp
        src/platform/SecureDesktop.cpp
        src/engine/Engine.cpp
        src/engine/Pointers.cpp
        src/engine/WindowTargets.cpp
        src/ui/UiKit.cpp
        src/ui/MainWindow.cpp
        src/ui/MainWindowPages.cpp
        src/ui/Tray.cpp
        res/app.rc
    )
    target_link_libraries(MultiMouse PRIVATE
        mm_core user32 gdi32 gdiplus hid setupapi comctl32 comdlg32 shell32 shlwapi
        wtsapi32 userenv advapi32 ole32 oleaut32 dwmapi uxtheme shcore cfgmgr32)
    target_compile_definitions(MultiMouse PRIVATE
        UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
        _WIN32_WINNT=0x0A00 WINVER=0x0A00 NTDDI_VERSION=0x0A000006
        MM_VERSION="${PROJECT_VERSION}")
    # Version resource values come from the project version above.
    configure_file(res/version.h.in "${CMAKE_CURRENT_BINARY_DIR}/generated/version.h" @ONLY)
    target_include_directories(MultiMouse PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
    set_source_files_properties(res/app.rc PROPERTIES
        OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/res/app.manifest;${CMAKE_CURRENT_BINARY_DIR}/generated/version.h")

    if(MSVC)
        target_compile_options(MultiMouse PRIVATE /W4 /utf-8 /permissive- /EHsc)
        # The manifest is embedded through res/app.rc.
        target_link_options(MultiMouse PRIVATE /MANIFEST:NO)
    else()
        target_compile_options(MultiMouse PRIVATE -Wall -Wextra -municode)
        target_compile_definitions(MultiMouse PRIVATE __USE_MINGW_ANSI_STDIO=1)
        target_link_options(MultiMouse PRIVATE -municode -static -static-libgcc -static-libstdc++)
    endif()
endif()
