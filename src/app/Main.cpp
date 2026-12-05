#include "app/App.h"

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR cmdLine, int) {
    mm::App app;
    return app.run(cmdLine ? cmdLine : L"");
}
