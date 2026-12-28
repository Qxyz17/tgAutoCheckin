#include "gui.hpp"
#include "util.hpp"
#include <commctrl.h>
#include <windows.h>

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_STANDARD_CLASSES | ICC_WIN95_CLASSES | ICC_LISTVIEW_CLASSES | ICC_DATE_CLASSES };
    InitCommonControlsEx(&icc);
    tgc::App app(inst);
    return app.run();
}
