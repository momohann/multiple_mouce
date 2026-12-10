cmake_minimum_required(VERSION 3.20)
project(MultiMouse VERSION 0.6.0 LANGUAGES CXX)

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
    src/core/ClickRouting.cpp
    src/core/DeviceId.cpp
    src/core/Settings.cpp
    src/core/Acceleration.cpp
    src/core/WindowRules.cpp
    src/core/Lang.cpp
    src/core/Features.cpp
    src/core/Gesture.cpp
    src/core/Edges.cpp
    src/core/Dwell.cpp
    src/core/Zip.cpp
    src/core/Sha256.cpp
    src/core/Version.cpp
    src/core/Profiles.cpp
    src/core/Wav.cpp
    src/core/Macro.cpp
    src/core/HelpDoc.cpp
)
target_include_directories(mm_core PUBLIC src)
if(MSVC)
    target_compile_options(mm_core PRIVATE /W4 /utf-8 /permissive- /guard:cf)
else()
    target_compile_options(mm_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(MM_BUILD_TESTS)
    enable_testing()
    add_executable(mm_tests tests/test_main.cpp)
    target_link_libraries(mm_tests PRIVATE mm_core)
    target_compile_definitions(mm_tests PRIVATE MM_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    if(MSVC)
        target_compile_options(mm_tests PRIVATE /utf-8)
    endif()
    add_test(NAME mm_tests COMMAND mm_tests)
endif()

# ------------------------------------------------------------------ Windows app
# The GitHub branch the built program is published on: its version.json announces
# updates (settings: an empty "更新情報の URL" means this branch).
set(MM_UPDATE_REPO "momohann/multiple_mouce" CACHE STRING "GitHub repository (owner/name) checked for updates")
set(MM_UPDATE_BRANCH "claude/win64-exe" CACHE STRING "Branch of MM_UPDATE_REPO that holds version.json")
set(MM_UPDATE_PORTABLE_BRANCH "claude/win64-portable" CACHE STRING "Branch of MM_UPDATE_REPO that holds the portable version.json")

if(WIN32 AND MM_BUILD_APP)
    enable_language(RC)
    set(MM_MSVC_HARDENING /guard:cf /CETCOMPAT /DEPENDENTLOADFLAG:0x800 /DYNAMICBASE /NXCOMPAT /HIGHENTROPYVA)

    # The help text is built into MultiMouse.exe (the help window, src/ui/HelpWindow.h).
    configure_file(res/help.rc.in "${CMAKE_CURRENT_BINARY_DIR}/generated/help.rc" @ONLY)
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
        src/platform/Overlay.cpp
        src/platform/Autostart.cpp
        src/platform/AppWindows.cpp
        src/platform/AppTabs.cpp
        src/platform/SecureDesktop.cpp
        src/platform/Tr.cpp
        src/platform/Maintenance.cpp
        src/platform/FileRemoval.cpp
        src/platform/ShellOpen.cpp
        src/engine/Engine.cpp
        src/engine/Pointers.cpp
        src/engine/Routing.cpp
        src/engine/WindowTargets.cpp
        src/engine/Features.cpp
        src/engine/Macros.cpp
        src/ui/UiKit.cpp
        src/ui/Theme.cpp
        src/ui/MainWindow.cpp
        src/ui/MainWindowPages.cpp
        src/ui/MainWindowMacros.cpp
        src/ui/MainWindowGlobal.cpp
        src/ui/MainWindowTools.cpp
        src/ui/CurveEditor.cpp
        src/ui/DeviceTestWindow.cpp
        src/ui/HelpWindow.cpp
        src/ui/Tray.cpp
        res/app.rc
        "${CMAKE_CURRENT_BINARY_DIR}/generated/help.rc"
    )
    target_link_libraries(MultiMouse PRIVATE
        mm_core user32 gdi32 gdiplus hid setupapi comctl32 comdlg32 shell32 shlwapi
        wtsapi32 userenv advapi32 ole32 oleaut32 dwmapi uxtheme shcore cfgmgr32 winmm winhttp crypt32)
    target_compile_definitions(MultiMouse PRIVATE
        UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
        _WIN32_WINNT=0x0A00 WINVER=0x0A00 NTDDI_VERSION=0x0A000006
        MM_VERSION="${PROJECT_VERSION}"
        MM_UPDATE_REPO="${MM_UPDATE_REPO}" MM_UPDATE_BRANCH="${MM_UPDATE_BRANCH}"
        MM_UPDATE_PORTABLE_BRANCH="${MM_UPDATE_PORTABLE_BRANCH}")
    # Version resource values come from the project version above.
    configure_file(res/version.h.in "${CMAKE_CURRENT_BINARY_DIR}/generated/version.h" @ONLY)
    target_include_directories(MultiMouse PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
    set_source_files_properties(res/app.rc PROPERTIES
        OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/res/app.manifest;${CMAKE_CURRENT_SOURCE_DIR}/res/app.ico;${CMAKE_CURRENT_BINARY_DIR}/generated/version.h")
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/generated/help.rc" PROPERTIES
        OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/help/help-ja.md;${CMAKE_CURRENT_SOURCE_DIR}/help/help-en.md")
    # One output folder for every configuration (the generator expression keeps
    # Visual Studio from adding Release/Debug), so the setup can embed the program.
    set(MM_BIN_DIR "${CMAKE_CURRENT_BINARY_DIR}/bin")
    set_target_properties(MultiMouse PROPERTIES RUNTIME_OUTPUT_DIRECTORY "$<1:${MM_BIN_DIR}>")
    # The English UI table next to the program (build folder).
    add_custom_command(TARGET MultiMouse POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${MM_BIN_DIR}/lang"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/lang/en.txt" "${MM_BIN_DIR}/lang/en.txt")

    if(MSVC)
        target_compile_options(MultiMouse PRIVATE /W4 /utf-8 /permissive- /EHsc /guard:cf)
        # The manifest is embedded through res/app.rc. Hardening: control flow guard,
        # CET shadow stack, and DLLs the program imports only from System32 (not from
        # its own folder; SetDefaultDllDirectories covers the ones loaded later).
        target_link_options(MultiMouse PRIVATE /MANIFEST:NO ${MM_MSVC_HARDENING})
    else()
        target_compile_options(MultiMouse PRIVATE -Wall -Wextra -municode)
        target_compile_definitions(MultiMouse PRIVATE __USE_MINGW_ANSI_STDIO=1)
        target_link_options(MultiMouse PRIVATE -municode -static -static-libgcc -static-libstdc++ $<$<CONFIG:Release>:-s>)
    endif()

    # -------------------------------------------------------------- setup
    # MultiMouse-Setup.exe carries the program and its files as resources and installs
    # the features and components the user picks (src/setup/Setup.h).
    configure_file(res/setup_payload.rc.in "${CMAKE_CURRENT_BINARY_DIR}/generated/setup_payload.rc" @ONLY)
    add_executable(MultiMouseSetup WIN32
        src/setup/SetupMain.cpp
        src/setup/Ops.cpp
        src/setup/SetupWindow.cpp
        src/platform/FileRemoval.cpp
        src/platform/ShellOpen.cpp
        src/platform/Log.cpp
        src/platform/WinUtil.cpp
        src/platform/ConfigStore.cpp
        src/platform/Tr.cpp
        src/ui/UiKit.cpp
        res/setup.rc
        "${CMAKE_CURRENT_BINARY_DIR}/generated/setup_payload.rc"
    )
    add_dependencies(MultiMouseSetup MultiMouse)
    set_target_properties(MultiMouseSetup PROPERTIES
        OUTPUT_NAME "MultiMouse-Setup"
        RUNTIME_OUTPUT_DIRECTORY "$<1:${MM_BIN_DIR}>")
    target_link_libraries(MultiMouseSetup PRIVATE
        mm_core user32 gdi32 comctl32 comdlg32 shell32 shlwapi advapi32 ole32 oleaut32 uuid)
    target_compile_definitions(MultiMouseSetup PRIVATE
        UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
        _WIN32_WINNT=0x0A00 WINVER=0x0A00 NTDDI_VERSION=0x0A000006
        MM_VERSION="${PROJECT_VERSION}")
    target_include_directories(MultiMouseSetup PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated" src)
    set_source_files_properties(res/setup.rc PROPERTIES
        OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/res/setup.manifest;${CMAKE_CURRENT_SOURCE_DIR}/res/setup.ico;${CMAKE_CURRENT_BINARY_DIR}/generated/version.h")
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/generated/setup_payload.rc" PROPERTIES
        OBJECT_DEPENDS "${MM_BIN_DIR}/MultiMouse.exe;${CMAKE_CURRENT_SOURCE_DIR}/lang/en.txt;${CMAKE_CURRENT_SOURCE_DIR}/dist/README-setup.md;${CMAKE_CURRENT_SOURCE_DIR}/LICENSE;${CMAKE_CURRENT_SOURCE_DIR}/tools/MultiMouse-Cleanup.bat;${CMAKE_CURRENT_SOURCE_DIR}/tools/MultiMouse-Cleanup.ps1;${CMAKE_CURRENT_SOURCE_DIR}/src/setup/PayloadIds.h")
    if(MSVC)
        target_compile_options(MultiMouseSetup PRIVATE /W4 /utf-8 /permissive- /EHsc /guard:cf)
        target_link_options(MultiMouseSetup PRIVATE /MANIFEST:NO ${MM_MSVC_HARDENING})
    else()
        target_compile_options(MultiMouseSetup PRIVATE -Wall -Wextra -municode)
        target_compile_definitions(MultiMouseSetup PRIVATE __USE_MINGW_ANSI_STDIO=1)
        target_link_options(MultiMouseSetup PRIVATE -municode -static -static-libgcc -static-libstdc++ $<$<CONFIG:Release>:-s>)
    endif()

    # -------------------------------------------------------------- portable zip
    # Everything, no setup: unpack and run MultiMouse.exe (all features).
    set(MM_PORTABLE_STAGE "${CMAKE_CURRENT_BINARY_DIR}/portable")
    set(MM_PORTABLE_ZIP "${MM_BIN_DIR}/MultiMouse-portable.zip")
    add_custom_command(OUTPUT "${MM_PORTABLE_ZIP}"
        COMMAND ${CMAKE_COMMAND} -E rm -rf "${MM_PORTABLE_STAGE}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${MM_PORTABLE_STAGE}/MultiMouse/lang" "${MM_PORTABLE_STAGE}/MultiMouse/tools"
        COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:MultiMouse>" "${MM_PORTABLE_STAGE}/MultiMouse/MultiMouse.exe"
        COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/lang/en.txt" "${MM_PORTABLE_STAGE}/MultiMouse/lang/en.txt"
        COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/dist/README-portable.md" "${MM_PORTABLE_STAGE}/MultiMouse/README.md"
        COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE" "${MM_PORTABLE_STAGE}/MultiMouse/LICENSE.txt"
        COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/tools/MultiMouse-Cleanup.bat"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/MultiMouse-Cleanup.ps1" "${MM_PORTABLE_STAGE}/MultiMouse/tools/"
        COMMAND ${CMAKE_COMMAND} -E rm -f "${MM_PORTABLE_ZIP}"
        COMMAND ${CMAKE_COMMAND} -E chdir "${MM_PORTABLE_STAGE}" ${CMAKE_COMMAND} -E tar cf "${MM_PORTABLE_ZIP}" --format=zip MultiMouse
        DEPENDS MultiMouse
                "${CMAKE_CURRENT_SOURCE_DIR}/lang/en.txt"
                "${CMAKE_CURRENT_SOURCE_DIR}/dist/README-portable.md"
                "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/MultiMouse-Cleanup.bat"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/MultiMouse-Cleanup.ps1"
        COMMENT "Packing MultiMouse-portable.zip"
        VERBATIM)
    add_custom_target(MultiMousePortable ALL DEPENDS "${MM_PORTABLE_ZIP}")
endif()
