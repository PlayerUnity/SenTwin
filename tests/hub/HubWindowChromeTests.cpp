#define NOMINMAX
#include <windows.h>
#include <dwmapi.h>
#include "hub/HubWindowChrome.h"
#include "hub/HubTheme.h"
#include <cmath>
#include <cstdio>
#include <initializer_list>

int main() {
    using namespace sentwin::hub;
    if (apply_hub_window_chrome(nullptr, true)) return 1;
    const auto window = CreateWindowExW(0, L"STATIC", L"Hub title theme test",
        WS_OVERLAPPEDWINDOW, 0, 0, 320, 200, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!window) return 1;
    bool passed = true;
    for (bool dark : {true, false, true}) {
        if (!apply_hub_window_chrome(window, dark)) {
            DestroyWindow(window);
            std::puts("Native DWM theme unavailable"); return 77;
        }
        BOOL actual = FALSE;
        auto status = DwmGetWindowAttribute(window, 20, &actual, sizeof(actual));
        if (FAILED(status)) status = DwmGetWindowAttribute(window, 19, &actual, sizeof(actual));
        passed &= SUCCEEDED(status) && bool(actual) == dark;
        const auto& p = HubTheme::palette(dark);
        const auto rgb = [](ImVec4 c) { return RGB(std::lround(c.x*255),std::lround(c.y*255),std::lround(c.z*255)); };
        const DWORD attributes[]{35,36,34};
        const COLORREF expected[]{rgb(p.background),rgb(p.text),rgb(p.border)};
        for (int i=0;i<3;++i) {
            COLORREF colour = 0;
            if (SUCCEEDED(DwmGetWindowAttribute(window,attributes[i],&colour,sizeof(colour))))
                passed &= colour == expected[i]; // Explicit colours are Windows 11 only.
        }
        passed &= (GetWindowLongPtrW(window,GWL_STYLE) & WS_OVERLAPPEDWINDOW) == WS_OVERLAPPEDWINDOW;
    }
    DestroyWindow(window);
    std::puts(passed ? "Native Hub dark/light/dark colours and window styles passed" : "Native Hub theme failed");
    return passed ? 0 : 1;
}
