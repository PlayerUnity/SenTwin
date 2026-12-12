#include "GLFWPlatformInputBackend.h"
#include "WindowsTextInput.h"

#include <unordered_map>
#include <chrono>

namespace sentwin::input {

bool GLFWPlatformInputBackend::supports_composition() const noexcept { return native_text_ && native_text_->available(); }
void GLFWPlatformInputBackend::set_text_input_session(std::uint64_t token) {
    if (supports_composition()) native_text_->activate(token);
}
void GLFWPlatformInputBackend::cancel_composition() { if (native_text_) native_text_->cancel(); }
void GLFWPlatformInputBackend::set_text_input_caret(TextInputRect rect) {
    if (native_text_) if (const auto client=text_caret_to_client(rect,text_view_)) native_text_->caret(*client);
}

TextShortcutModifier GLFWPlatformInputBackend::shortcut_modifier() const noexcept {
#if defined(__APPLE__)
    return TextShortcutModifier::Super;
#else
    return TextShortcutModifier::Control;
#endif
}
std::optional<std::string> GLFWPlatformInputBackend::read_clipboard_utf8() {
    if (!window_) return {};
    const auto* value = glfwGetClipboardString(window_);
    if (!value) return {};
    constexpr std::size_t limit = 1024 * 1024;
    std::size_t size = 0;
    while (size <= limit && value[size]) ++size;
    if (size > limit) return {};
    return std::string(value, size);
}
bool GLFWPlatformInputBackend::write_clipboard_utf8(std::string_view value) {
    if (!window_ || value.size() > 1024 * 1024 || value.find('\0') != std::string_view::npos) return false;
    const std::string owned(value);
    glfwSetClipboardString(window_, owned.c_str());
    const auto copied = read_clipboard_utf8();
    return copied && *copied == value;
}

GLFWPlatformInputBackend* GLFWPlatformInputBackend::from_window(GLFWwindow* window) noexcept {
    return find(window);
}
namespace {
std::unordered_map<GLFWwindow*, GLFWPlatformInputBackend*>& backends() {
    static std::unordered_map<GLFWwindow*, GLFWPlatformInputBackend*> values;
    return values;
}

std::string utf8(unsigned int codepoint) {
    std::string result;
    if (codepoint <= 0x7f) result.push_back(static_cast<char>(codepoint));
    else if (codepoint <= 0x7ff) {
        result.push_back(static_cast<char>(0xc0 | (codepoint >> 6)));
        result.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
    } else if (codepoint >= 0xd800 && codepoint <= 0xdfff) return result;
    else if (codepoint <= 0xffff) {
        result.push_back(static_cast<char>(0xe0 | (codepoint >> 12)));
        result.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
        result.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
    } else if (codepoint <= 0x10ffff) {
        result.push_back(static_cast<char>(0xf0 | (codepoint >> 18)));
        result.push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3f)));
        result.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
        result.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
    }
    return result;
}
}

GLFWPlatformInputBackend::GLFWPlatformInputBackend(GLFWwindow* window)
    : window_(window) {
    if (!window_) return;
    backends()[window_] = this;
    state_.set_window_focused(glfwGetWindowAttrib(window_, GLFW_FOCUSED) == GLFW_TRUE);
    double x = 0.0, y = 0.0;
    glfwGetCursorPos(window_, &x, &y);
    last_cursor_position_ = {static_cast<float>(x), static_cast<float>(y)};
    have_cursor_position_ = true;
    state_.set_mouse_window_position(last_cursor_position_);
    attach_callbacks();
    native_text_=std::make_unique<WindowsTextInput>(window_,text_state_);
}

GLFWPlatformInputBackend::~GLFWPlatformInputBackend() { native_text_.reset(); detach_callbacks(); }

void GLFWPlatformInputBackend::attach_callbacks() {
    previous_key_ = glfwSetKeyCallback(window_, key_callback);
    previous_mouse_button_ = glfwSetMouseButtonCallback(window_, mouse_button_callback);
    previous_cursor_position_ = glfwSetCursorPosCallback(window_, cursor_position_callback);
    previous_scroll_ = glfwSetScrollCallback(window_, scroll_callback);
    previous_character_ = glfwSetCharCallback(window_, character_callback);
    previous_focus_ = glfwSetWindowFocusCallback(window_, focus_callback);
}

void GLFWPlatformInputBackend::detach_callbacks() noexcept {
    if (!window_) return;
    backends().erase(window_);
    glfwSetKeyCallback(window_, previous_key_);
    glfwSetMouseButtonCallback(window_, previous_mouse_button_);
    glfwSetCursorPosCallback(window_, previous_cursor_position_);
    glfwSetScrollCallback(window_, previous_scroll_);
    glfwSetCharCallback(window_, previous_character_);
    glfwSetWindowFocusCallback(window_, previous_focus_);
    window_ = nullptr;
}

void GLFWPlatformInputBackend::begin_frame() {
    state_.begin_frame();
    text_state_.begin_frame();
    editor_mouse_delta_ = {};
}
void GLFWPlatformInputBackend::poll_platform_input() {
    const auto begin = std::chrono::steady_clock::now();
    glfwPollEvents();
    last_poll_milliseconds_ = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - begin).count();
}
void GLFWPlatformInputBackend::end_frame() { state_.end_frame(); }
void GLFWPlatformInputBackend::reset() {
    set_text_input_session(0);
    state_.reset();
    if (window_)
        state_.set_window_focused(
            glfwGetWindowAttrib(window_, GLFW_FOCUSED) == GLFW_TRUE);
    have_cursor_position_ = false;
    editor_cursor_position_.reset();
    editor_mouse_delta_ = {};
}

bool GLFWPlatformInputBackend::set_cursor_capture(CursorCaptureMode mode) {
    if (mode == CursorCaptureMode::Confined) return set_editor_mouse_capture(true);
    if (mode == CursorCaptureMode::Locked) return set_cursor_locked(true);
    cursor_locked_ = false;
    editor_mouse_capture_ = false;
    apply_cursor_mode();
    return window_ != nullptr;
}

CursorCaptureMode GLFWPlatformInputBackend::cursor_capture() const noexcept {
    if (cursor_locked_) return CursorCaptureMode::Locked;
    if (editor_mouse_capture_) return CursorCaptureMode::Confined;
    return CursorCaptureMode::Free;
}

bool GLFWPlatformInputBackend::set_cursor_locked(bool locked) {
    cursor_locked_ = locked;
    apply_cursor_mode();
    return window_ != nullptr;
}

bool GLFWPlatformInputBackend::set_editor_mouse_capture(bool captured) {
    editor_mouse_capture_ = captured;
    apply_cursor_mode();
    return window_ != nullptr;
}

std::optional<InputVector2> GLFWPlatformInputBackend::editor_captured_mouse_delta() const noexcept {
    if (!editor_capture_active_) return std::nullopt;
    return editor_mouse_delta_;
}

void GLFWPlatformInputBackend::apply_cursor_mode() noexcept {
    if (!window_) return;
    const bool focused = glfwGetWindowAttrib(window_, GLFW_FOCUSED) == GLFW_TRUE;
    const bool captured = focused && (cursor_locked_ || editor_mouse_capture_);
    const bool editor_capture = captured && editor_mouse_capture_ && !cursor_locked_;
    glfwSetInputMode(window_, GLFW_CURSOR, captured ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
    if (glfwRawMouseMotionSupported()) {
        bool raw_motion = captured;
#ifdef _WIN32
        // GLFW's absolute WM_INPUT deltas can include the cursor recentering
        // at capture on some devices. Scene drags use the regular disabled
        // cursor stream. Game cursor locks still use raw motion.
        raw_motion = captured && !editor_capture;
#endif
        glfwSetInputMode(window_, GLFW_RAW_MOUSE_MOTION, raw_motion ? GLFW_TRUE : GLFW_FALSE);
    }
    have_cursor_position_ = false;
    if (editor_capture_active_ != editor_capture) {
        editor_capture_active_ = editor_capture;
        editor_cursor_position_.reset();
        editor_mouse_delta_ = {};
    }
}

void GLFWPlatformInputBackend::handle_key(int key, int action) noexcept {
    const SenTwinKey mapped = sentwin_key_from_glfw(key);
    if (!valid_key(mapped)) return;
    if (action == GLFW_PRESS || action == GLFW_REPEAT) state_.set_key(mapped, true);
    else if (action == GLFW_RELEASE) state_.set_key(mapped, false);
}

void GLFWPlatformInputBackend::handle_mouse_button(int button, int action) noexcept {
    SenTwinMouseButton mapped = SenTwinMouseButton::Count;
    switch (button) {
    case GLFW_MOUSE_BUTTON_LEFT: mapped = SenTwinMouseButton::Left; break;
    case GLFW_MOUSE_BUTTON_RIGHT: mapped = SenTwinMouseButton::Right; break;
    case GLFW_MOUSE_BUTTON_MIDDLE: mapped = SenTwinMouseButton::Middle; break;
    case GLFW_MOUSE_BUTTON_4: mapped = SenTwinMouseButton::Button4; break;
    case GLFW_MOUSE_BUTTON_5: mapped = SenTwinMouseButton::Button5; break;
    default: return;
    }
    if (action == GLFW_PRESS) state_.set_mouse_button(mapped, true);
    else if (action == GLFW_RELEASE) state_.set_mouse_button(mapped, false);
}

void GLFWPlatformInputBackend::handle_cursor_position(double x, double y) noexcept {
    const InputVector2 position{static_cast<float>(x), static_cast<float>(y)};
    state_.set_mouse_window_position(position);
    if (have_cursor_position_)
        state_.add_mouse_delta({position.x - last_cursor_position_.x, position.y - last_cursor_position_.y});
    last_cursor_position_ = position;
    have_cursor_position_ = true;

    if (editor_capture_active_) {
        // Wait for a cursor event, even when capture starts with empty frames.
        // The first event establishes a baseline for this capture.
        if (editor_cursor_position_) {
            editor_mouse_delta_.x += position.x - editor_cursor_position_->x;
            editor_mouse_delta_.y += position.y - editor_cursor_position_->y;
        }
        editor_cursor_position_ = position;
    }
}

void GLFWPlatformInputBackend::handle_scroll(double x, double y) noexcept {
    state_.add_scroll_delta({static_cast<float>(x), static_cast<float>(y)});
}
void GLFWPlatformInputBackend::handle_character(unsigned int codepoint) {
    if (text_state_.session) {
        text_state_.publish(PlatformTextEventKind::Commit,utf8(codepoint));
        if (text_state_.overflowed()) cancel_composition();
    }
    else state_.append_text_utf8(utf8(codepoint));
}
void GLFWPlatformInputBackend::handle_focus(bool focused) noexcept {
    if (!focused) {
        set_text_input_session(0);
        editor_mouse_capture_ = false;
        cursor_locked_ = false;
        state_.set_window_focused(false);
    } else state_.set_window_focused(true);
    apply_cursor_mode();
}

GLFWPlatformInputBackend* GLFWPlatformInputBackend::find(GLFWwindow* window) noexcept {
    const auto found = backends().find(window);
    return found == backends().end() ? nullptr : found->second;
}

void GLFWPlatformInputBackend::key_callback(GLFWwindow* w, int key, int scan, int action, int mods) {
    auto* self = find(w); if (!self) return;
    self->handle_key(key, action);
    if (self->previous_key_) self->previous_key_(w, key, scan, action, mods);
}
void GLFWPlatformInputBackend::mouse_button_callback(GLFWwindow* w, int button, int action, int mods) {
    auto* self = find(w); if (!self) return;
    self->handle_mouse_button(button, action);
    if (self->previous_mouse_button_) self->previous_mouse_button_(w, button, action, mods);
}
void GLFWPlatformInputBackend::cursor_position_callback(GLFWwindow* w, double x, double y) {
    auto* self = find(w); if (!self) return;
    self->handle_cursor_position(x, y);
    if (self->previous_cursor_position_) self->previous_cursor_position_(w, x, y);
}
void GLFWPlatformInputBackend::scroll_callback(GLFWwindow* w, double x, double y) {
    auto* self = find(w); if (!self) return;
    self->handle_scroll(x, y);
    if (self->previous_scroll_) self->previous_scroll_(w, x, y);
}
void GLFWPlatformInputBackend::character_callback(GLFWwindow* w, unsigned int value) {
    auto* self = find(w); if (!self) return;
    self->handle_character(value);
    if (self->previous_character_) self->previous_character_(w, value);
}
void GLFWPlatformInputBackend::focus_callback(GLFWwindow* w, int focused) {
    auto* self = find(w); if (!self) return;
    self->handle_focus(focused == GLFW_TRUE);
    if (self->previous_focus_) self->previous_focus_(w, focused);
}

} // namespace sentwin::input
