#pragma once

#include "GlfwInputKeyMap.h"
#include "PlatformInputBackend.h"
#include "PlatformTextInputState.h"
#include <memory>

#include <GLFW/glfw3.h>

namespace sentwin::input {
class WindowsTextInput;

class GLFWPlatformInputBackend final : public IPlatformInputBackend, public ITextEditingPlatform {
public:
    explicit GLFWPlatformInputBackend(GLFWwindow* window);
    ITextEditingPlatform* text_editing_platform() noexcept override { return this; }
    TextShortcutModifier shortcut_modifier() const noexcept override;
    std::optional<std::string> read_clipboard_utf8() override;
    bool write_clipboard_utf8(std::string_view value) override;
    bool supports_composition() const noexcept override;
    void set_text_input_session(std::uint64_t) override;
    void cancel_composition() override;
    std::vector<PlatformTextEvent> take_text_events() override { return text_state_.take(); }
    bool ime_owns_edit_keys() const noexcept override { return text_state_.composing || text_state_.frame_owned; }
    void set_text_input_viewport(TextInputViewport view) override { text_view_=view; }
    void set_text_input_caret(TextInputRect) override;
    ~GLFWPlatformInputBackend() override;
    GLFWPlatformInputBackend(const GLFWPlatformInputBackend&) = delete;
    GLFWPlatformInputBackend& operator=(const GLFWPlatformInputBackend&) = delete;

    void begin_frame() override;
    void poll_platform_input() override;
    void end_frame() override;
    void reset() override;
    [[nodiscard]] InputDeviceState snapshot() const override { return state_; }
    bool set_cursor_capture(CursorCaptureMode mode) override;
    [[nodiscard]] CursorCaptureMode cursor_capture() const noexcept override;
    bool set_cursor_locked(bool locked) override;
    bool set_editor_mouse_capture(bool captured) override;
    [[nodiscard]] bool cursor_locked() const noexcept override { return cursor_locked_; }
    [[nodiscard]] bool editor_mouse_capture() const noexcept override { return editor_mouse_capture_; }
    [[nodiscard]] std::optional<InputVector2> editor_captured_mouse_delta() const noexcept;
    [[nodiscard]] double last_poll_milliseconds() const noexcept override {
        return last_poll_milliseconds_;
    }
    [[nodiscard]] static GLFWPlatformInputBackend* from_window(GLFWwindow* window) noexcept;

    void handle_key(int glfw_key, int action) noexcept;
    void handle_mouse_button(int glfw_button, int action) noexcept;
    void handle_cursor_position(double x, double y) noexcept;
    void handle_scroll(double x, double y) noexcept;
    void handle_character(unsigned int codepoint);
    void handle_focus(bool focused) noexcept;

private:
    void attach_callbacks();
    void detach_callbacks() noexcept;
    void apply_cursor_mode() noexcept;
    static GLFWPlatformInputBackend* find(GLFWwindow* window) noexcept;
    static void key_callback(GLFWwindow*, int, int, int, int);
    static void mouse_button_callback(GLFWwindow*, int, int, int);
    static void cursor_position_callback(GLFWwindow*, double, double);
    static void scroll_callback(GLFWwindow*, double, double);
    static void character_callback(GLFWwindow*, unsigned int);
    static void focus_callback(GLFWwindow*, int);

    GLFWwindow* window_ = nullptr;
    InputDeviceState state_;
    PlatformTextInputState text_state_;
    TextInputViewport text_view_;
    std::unique_ptr<WindowsTextInput> native_text_;
    GLFWkeyfun previous_key_ = nullptr;
    GLFWmousebuttonfun previous_mouse_button_ = nullptr;
    GLFWcursorposfun previous_cursor_position_ = nullptr;
    GLFWscrollfun previous_scroll_ = nullptr;
    GLFWcharfun previous_character_ = nullptr;
    GLFWwindowfocusfun previous_focus_ = nullptr;
    InputVector2 last_cursor_position_{};
    bool have_cursor_position_ = false;
    bool cursor_locked_ = false;
    bool editor_mouse_capture_ = false;
    bool editor_capture_active_ = false;
    std::optional<InputVector2> editor_cursor_position_;
    InputVector2 editor_mouse_delta_{};
    double last_poll_milliseconds_ = 0.0;
};

} // namespace sentwin::input
