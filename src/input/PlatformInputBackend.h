#pragma once

#include "InputDeviceState.h"
#include "TextEditingPlatform.h"

namespace sentwin::input {

class IPlatformInputBackend {
public:
    virtual ~IPlatformInputBackend() = default;
    virtual ITextEditingPlatform* text_editing_platform() noexcept { return nullptr; }
    virtual void begin_frame() = 0;
    virtual void poll_platform_input() = 0;
    virtual void end_frame() = 0;
    virtual void reset() = 0;
    [[nodiscard]] virtual InputDeviceState snapshot() const = 0;
    virtual bool set_cursor_capture(CursorCaptureMode mode) = 0;
    [[nodiscard]] virtual CursorCaptureMode cursor_capture() const noexcept = 0;
    virtual bool set_cursor_locked(bool locked) = 0;
    virtual bool set_editor_mouse_capture(bool captured) = 0;
    [[nodiscard]] virtual bool cursor_locked() const noexcept = 0;
    [[nodiscard]] virtual bool editor_mouse_capture() const noexcept = 0;
    [[nodiscard]] virtual double last_poll_milliseconds() const noexcept { return 0.0; }
};

} // namespace sentwin::input
