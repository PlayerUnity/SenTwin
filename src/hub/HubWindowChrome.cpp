#include "HubWindowChrome.h"
#include "HubTheme.h"

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <cmath>
#include <algorithm>

namespace sentwin::hub {
namespace {
constexpr wchar_t frame_property[] = L"HubClientFrame";
struct ClientFrame { WNDPROC original; float dpi; bool maximize_pressed = false; };
LRESULT CALLBACK client_frame_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    auto* frame = static_cast<ClientFrame*>(GetPropW(window, frame_property));
    if (!frame) return DefWindowProcW(window, message, wparam, lparam);
    const auto original = frame->original;
    if (message == WM_NCCALCSIZE) {
        auto* proposed = wparam ? &reinterpret_cast<NCCALCSIZE_PARAMS*>(lparam)->rgrc[0]
            : reinterpret_cast<RECT*>(lparam);
        const LONG window_top = proposed->top;
        CallWindowProcW(original, window, message, wparam, lparam);
        // Keep the native side/bottom resize frame, but replace its thick top
        // inset with a single-pixel border. Maximized bounds stay native.
        if (!IsZoomed(window)) proposed->top = window_top + 1;
        return 0;
    }
    if (message == WM_NCHITTEST) {
        const auto native_hit = CallWindowProcW(original, window, message, wparam, lparam);
        if (native_hit != HTCLIENT) return native_hit;
        POINT point{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        ScreenToClient(window, &point);
        RECT client{}; GetClientRect(window, &client);
        const int resize_band = std::max(1, int(std::lround(5 * frame->dpi)));
        if (!IsZoomed(window) && point.y >= 0 && point.y < resize_band) {
            if (point.x < resize_band) return HTTOPLEFT;
            if (point.x >= client.right - resize_band) return HTTOPRIGHT;
            return HTTOP;
        }
        const int title_height = int(std::lround(36 * frame->dpi));
        const int caption_button = int(std::lround(46 * frame->dpi));
        if (point.y >= 0 && point.y < title_height) {
            if (point.x >= client.right - 2 * caption_button && point.x < client.right - caption_button) return HTMAXBUTTON;
            if (point.x < client.right - 3 * caption_button) return HTCAPTION;
        }
        return HTCLIENT;
    }
    if (message == WM_NCLBUTTONDOWN && wparam == HTMAXBUTTON) {
        frame->maximize_pressed = true; return 0;
    }
    if (message == WM_NCLBUTTONUP && frame->maximize_pressed) {
        frame->maximize_pressed = false;
        if (wparam == HTMAXBUTTON) SendMessageW(window, WM_SYSCOMMAND, IsZoomed(window) ? SC_RESTORE : SC_MAXIMIZE, 0);
        return 0;
    }
    if (message == WM_CANCELMODE || message == WM_KILLFOCUS) frame->maximize_pressed = false;
    if (message == WM_NCDESTROY) {
        RemovePropW(window, frame_property);
        SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(original));
        delete frame;
    }
    return CallWindowProcW(original, window, message, wparam, lparam);
}
COLORREF native_colour(ImVec4 colour) {
    return RGB(std::lround(colour.x * 255), std::lround(colour.y * 255),
        std::lround(colour.z * 255));
}
}
bool extend_hub_window_content(void* native_window, float dpi) {
    const auto window = static_cast<HWND>(native_window);
    if (!window) return false;
    if (auto* frame = static_cast<ClientFrame*>(GetPropW(window, frame_property))) {
        frame->dpi = HubTheme::sanitize_scale(dpi); return true;
    }
    auto* frame = new ClientFrame{reinterpret_cast<WNDPROC>(GetWindowLongPtrW(window, GWLP_WNDPROC)), HubTheme::sanitize_scale(dpi)};
    RECT previous_client{}; GetClientRect(window, &previous_client);
    if (!SetPropW(window, frame_property, frame)) { delete frame; return false; }
    SetLastError(0);
    const auto previous = SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(client_frame_proc));
    if (!previous && GetLastError()) { RemovePropW(window, frame_property); delete frame; return false; }
    const auto style = GetWindowLongPtrW(window, GWL_STYLE);
    SetWindowLongPtrW(window, GWL_STYLE, style & ~static_cast<LONG_PTR>(WS_CAPTION));
    SetWindowPos(window, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    // Preserve the requested content size instead of growing saved dimensions
    // every time the native caption/frame inset is removed on startup.
    RECT client{}, bounds{}; GetClientRect(window, &client); GetWindowRect(window, &bounds);
    SetWindowPos(window, nullptr, 0, 0,
        bounds.right - bounds.left + previous_client.right - client.right,
        bounds.bottom - bounds.top + previous_client.bottom - client.bottom,
        SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    return true;
}
bool apply_hub_window_chrome(void* native_window, bool dark) {
    const auto handle = static_cast<HWND>(native_window);
    if (!handle) return false;
    using SetAttribute = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    const auto dwm = LoadLibraryExW(L"dwmapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dwm) return false;
    const auto set = reinterpret_cast<SetAttribute>(GetProcAddress(dwm, "DwmSetWindowAttribute"));
    bool applied = false;
    if (set) {
        const BOOL enabled = dark ? TRUE : FALSE;
        // Current Windows 10/11 attribute, with the existing older Windows fallback.
        auto status = set(handle, 20, &enabled, sizeof(enabled));
        if (FAILED(status)) status = set(handle, 19, &enabled, sizeof(enabled));
        applied = SUCCEEDED(status);
        const auto& palette = HubTheme::palette(dark);
        const COLORREF caption = native_colour(palette.background);
        const COLORREF text = native_colour(palette.text);
        const COLORREF border = native_colour(palette.border);
        // Windows 11 supports explicit colours. Older Windows ignores these;
        // immersive dark/light decoration remains the fallback.
        set(handle, 35, &caption, sizeof(caption)); // DWMWA_CAPTION_COLOR
        set(handle, 36, &text, sizeof(text));       // DWMWA_TEXT_COLOR
        set(handle, 34, &border, sizeof(border));   // DWMWA_BORDER_COLOR
        RedrawWindow(handle, nullptr, nullptr, RDW_FRAME | RDW_INVALIDATE);
    }
    FreeLibrary(dwm);
    return applied;
}
}
#else
namespace sentwin::hub {
bool apply_hub_window_chrome(void*, bool) { return false; }
bool extend_hub_window_content(void*, float) { return false; }
}
#endif
