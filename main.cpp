#include "pch.h"
#include "App.h"

int APIENTRY wWinMain(
    _In_     HINSTANCE hInstance,
    _In_opt_ HINSTANCE /*hPrevInstance*/,
    _In_     LPWSTR    lpCmdLine,
    _In_     int       nCmdShow)
{
    // Enable per-monitor DPI awareness so Direct2D renders at native resolution
    // on high-DPI displays (requires Windows 10 1703 or later).
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    App app;
    if (!app.Initialize(hInstance, lpCmdLine, nCmdShow))
        return 1;

    return app.Run();
}
