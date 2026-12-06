#include "app/App.h"

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR cmdLine, int) {
    // DLLs only from System32, never from the folder the program was started from (a
    // portable folder, Downloads), where another program could have put one.
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    mm::App app;
    return app.run(cmdLine ? cmdLine : L"");
}
