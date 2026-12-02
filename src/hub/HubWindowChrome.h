#pragma once

namespace sentwin::hub {
// Applies native Windows decoration colours without replacing window chrome.
// The handle is borrowed for this call only. Unsupported platforms return false.
bool apply_hub_window_chrome(void* native_window, bool dark);
// Hub-only custom client frame; keeps OS dragging, resizing and window commands.
bool extend_hub_window_content(void* native_window, float dpi);
}
