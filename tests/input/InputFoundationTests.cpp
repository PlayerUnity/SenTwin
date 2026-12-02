#include "input/GlfwInputKeyMap.h"
#include "input/GLFWPlatformInputBackend.h"
#include "input/InputActionRuntime.h"
#include "input/InputDeviceState.h"
#include "input/InputSystem.h"
#include "input/InputRouter.h"

#include <GLFW/glfw3.h>
#include <cassert>
#include <iostream>
#ifdef _WIN32
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#endif

namespace {

class FakeBackend final : public sentwin::input::IPlatformInputBackend {
public:
    void begin_frame() override { ++begin_count; state.begin_frame(); }
    void poll_platform_input() override { ++poll_count; }
    void end_frame() override { ++end_count; state.end_frame(); }
    void reset() override { ++reset_count; state.reset(); }
    sentwin::input::InputDeviceState snapshot() const override { return state; }
    bool set_cursor_capture(sentwin::input::CursorCaptureMode value) override {
        cursor = value;
        return true;
    }
    sentwin::input::CursorCaptureMode cursor_capture() const noexcept override { return cursor; }
    bool set_cursor_locked(bool value) override { game_locked = value; return true; }
    bool set_editor_mouse_capture(bool value) override { editor_captured = value; return true; }
    bool cursor_locked() const noexcept override { return game_locked; }
    bool editor_mouse_capture() const noexcept override { return editor_captured; }

    sentwin::input::InputDeviceState state;
    int begin_count = 0;
    int poll_count = 0;
    int end_count = 0;
    int reset_count = 0;
    sentwin::input::CursorCaptureMode cursor = sentwin::input::CursorCaptureMode::Free;
    bool game_locked = false;
    bool editor_captured = false;
};

int chained_key_calls = 0;
void chained_key_callback(GLFWwindow*, int, int, int, int) { ++chained_key_calls; }

} // namespace

int main() {
    using namespace sentwin::input;

    static_assert(static_cast<std::uint16_t>(SenTwinKey::A) == 1);
    static_assert(static_cast<std::uint16_t>(SenTwinKey::Digit0) == 32);
    static_assert(static_cast<std::uint16_t>(SenTwinKey::F1) == 64);
    static_assert(static_cast<std::uint16_t>(SenTwinKey::Space) == 96);

    for (int glfw_key = GLFW_KEY_A; glfw_key <= GLFW_KEY_Z; ++glfw_key) {
        const SenTwinKey key = sentwin_key_from_glfw(glfw_key);
        assert(valid_key(key));
        assert(glfw_key_from_sentwin(key) == glfw_key);
    }
    assert(sentwin_key_from_glfw(GLFW_KEY_F5) == SenTwinKey::F5);
    assert(sentwin_key_from_glfw(-42) == SenTwinKey::Unknown);
    assert(glfw_key_from_sentwin(SenTwinKey::Unknown) == GLFW_KEY_UNKNOWN);

    InputDeviceState state;
    assert(state.frame_sequence() == 0);
    state.begin_frame();
    assert(state.frame_sequence() == 1 && state.frame_open());
    assert(state.set_key(SenTwinKey::W, true));
    assert(!state.set_key(SenTwinKey::Unknown, true));
    assert(state.key_phase(SenTwinKey::W) == InputButtonPhase::Pressed);
    assert(state.set_mouse_button(SenTwinMouseButton::Left, true));
    assert(state.mouse_button_phase(SenTwinMouseButton::Left) == InputButtonPhase::Pressed);
    state.add_mouse_delta({2.0f, -3.0f});
    state.add_scroll_delta({0.0f, 1.0f});
    state.append_text_utf8("a");
    state.end_frame();

    state.begin_frame();
    assert(state.frame_sequence() == 2);
    assert(state.key_phase(SenTwinKey::W) == InputButtonPhase::Held);
    assert(state.mouse_delta() == InputVector2{});
    assert(state.scroll_delta() == InputVector2{});
    assert(state.text_input().empty());
    assert(state.set_key(SenTwinKey::W, false));
    assert(state.key_phase(SenTwinKey::W) == InputButtonPhase::Released);
    state.set_window_focused(false);
    assert(state.key_phase(SenTwinKey::W) == InputButtonPhase::Up);
    assert(!state.window_focused());
    assert(state.frame_sequence() == 2); // Reset never reuses a frame identity.

    InputActionMapDefinition map;
    map.id = 1;
    map.name = "Test";
    InputActionDefinition move;
    move.id = 2;
    move.name = "Move";
    move.value_type = InputValueType::Axis2D;
    InputBindingDefinition binding;
    binding.kind = InputBindingKind::Axis2DComposite;
    binding.left = SenTwinKey::A;
    binding.right = SenTwinKey::D;
    binding.down = SenTwinKey::S;
    binding.up = SenTwinKey::W;
    move.bindings.push_back(binding);
    map.actions.push_back(move);
    InputActionRuntime runtime;
    assert(runtime.set_definition(map));
    state.begin_frame();
    state.set_window_focused(true);
    state.set_key(SenTwinKey::D, true);
    state.set_key(SenTwinKey::W, true);
    runtime.evaluate(state);
    const InputVector2 expected_move{1.0f, 1.0f};
    assert(runtime.value(2) && runtime.value(2)->axis2d == expected_move);

    FakeBackend backend;
    InputSystem system(backend);
    const auto rejected = system.router().route(InputRoutingContext::Runtime, state);
    assert(rejected.frame_sequence() == state.frame_sequence());
    assert(!rejected.key_down(SenTwinKey::W));
    system.router().set_enabled(InputRoutingContext::Runtime, true);
    system.router().set_focused(InputRoutingContext::Runtime, true);
    system.begin_input_frame();
    system.begin_input_frame(); // idempotent within one frame
    system.poll_platform_input();
    system.publish_device_snapshot();
    system.end_input_frame();
    assert(backend.begin_count == 1 && backend.poll_count == 1 && backend.end_count == 1);
    system.reset();
    assert(backend.reset_count == 1);

    // Central routing owns Editor/Scene/Game isolation and Runtime generations.
    InputRouter router;
    InputDeviceState routed_source;
    routed_source.begin_frame();
    routed_source.set_window_focused(true);
    routed_source.set_key(SenTwinKey::W, true);
    InputRoutingFrameContext routing;
    routing.editor_window_valid = true;
    routing.play_active = true;
    routing.game_view_visible = true;
    routing.game_view_size_valid = true;
    routing.game_view_focused = true;
    routing.play_session_generation = 7;
    auto routed = router.route_frame(routed_source, routing);
    assert(routed.editor_shortcuts_allowed && routed.runtime_allowed);
    assert(routed.runtime.key_phase(SenTwinKey::W) == InputButtonPhase::Pressed);
    assert(router.consume_runtime_frame(7).has_value());
    assert(!router.consume_runtime_frame(7).has_value()); // one frame, one consumption

    routing.scene_view_visible = true;
    routing.scene_view_hovered = true;
    routed = router.route_frame(routed_source, routing);
    assert(routed.scene_camera_allowed && !routed.runtime_allowed);
    assert(routed.scene_view.key_down(SenTwinKey::W));

    routing.scene_view_hovered = false;
    routing.imgui_text_input_active = true;
    routed_source.begin_frame();
    routed = router.route_frame(routed_source, routing);
    assert(!routed.editor_shortcuts_allowed);
    assert(!routed.runtime.key_down(SenTwinKey::W));

    routing.imgui_text_input_active = false;
    routed_source.set_key(SenTwinKey::LeftControl, true);
    routed_source.set_key(SenTwinKey::S, true);
    routed = router.route_frame(routed_source, routing);
    assert(routed.editor_shortcuts_allowed);
    assert(!routed.runtime.key_down(SenTwinKey::S)); // Ctrl+S never leaks to gameplay
    routed_source.set_key(SenTwinKey::LeftControl, false);
    routed_source.set_key(SenTwinKey::S, false);

    routing.paused = true;
    routed = router.route_frame(routed_source, routing);
    assert(!routed.runtime_allowed);
    routed_source.begin_frame(); // key is held while paused
    routing.paused = false;
    routed = router.route_frame(routed_source, routing);
    assert(routed.runtime.key_phase(SenTwinKey::W) == InputButtonPhase::Held);

    routing.paused = true;
    routing.stepping = true;
    routed_source.begin_frame();
    routed_source.set_key(SenTwinKey::D, true);
    routed = router.route_frame(routed_source, routing);
    assert(routed.runtime_allowed);
    assert(router.consume_runtime_frame(7).has_value());
    assert(!router.consume_runtime_frame(7).has_value());

    const auto stale_generation = router.input_generation();
    router.invalidate_runtime(RuntimeInputInvalidationReason::SceneChanged);
    assert(router.input_generation() != stale_generation);
    assert(!router.is_current(stale_generation, 7));
    assert(!router.consume_runtime_frame(7).has_value());

    routing.game_view_visible = false;
    routing.stepping = false;
    routing.paused = false;
    routed_source.begin_frame();
    routed = router.route_frame(routed_source, routing);
    assert(!routed.runtime_allowed);
    routing.game_view_visible = true;
    routing.game_view_size_valid = false;
    routed = router.route_frame(routed_source, routing);
    assert(!routed.runtime_allowed);
    routing.game_view_size_valid = true;
    routing.game_view_focused = false;
    routing.cursor_locked = true;
    routed = router.route_frame(routed_source, routing);
    assert(routed.runtime_allowed); // Lock owns the route outside panel bounds.
    routing.cursor_locked = false;
    routing.game_view_focused = true;
    routed_source.set_window_focused(false);
    const auto before_focus_loss = router.input_generation();
    routed = router.route_frame(routed_source, routing);
    assert(!routed.runtime_allowed);
    assert(router.input_generation() != before_focus_loss);

    // Repeated Play/Stop transitions must never expose a snapshot from the
    // preceding Play Session, even when the same device state is reused.
    routed_source.set_window_focused(true);
    routing.game_view_focused = true;
    routing.cursor_locked = false;
    for (std::uint64_t session = 8; session < 136; ++session) {
        routing.play_active = true;
        routing.play_session_generation = session;
        routed_source.begin_frame();
        routed_source.set_key(SenTwinKey::W, true);
        routed = router.route_frame(routed_source, routing);
        assert(routed.runtime_allowed);
        assert(router.consume_runtime_frame(session).has_value());
        const auto session_input_generation = router.input_generation();
        router.invalidate_runtime(RuntimeInputInvalidationReason::Stop);
        assert(!router.consume_runtime_frame(session).has_value());
        assert(!router.is_current(session_input_generation, session));
    }

    if (glfwInit() != GLFW_TRUE) return 77;
    glfwDefaultWindowHints();
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    GLFWwindow* window = glfwCreateWindow(64, 64, "input-test", nullptr, nullptr);
    if (!window) { glfwTerminate(); return 77; }
    glfwSetKeyCallback(window, chained_key_callback);
    {
        GLFWPlatformInputBackend glfw_backend(window);
        glfw_backend.reset();
        glfw_backend.begin_frame();
        glfw_backend.handle_key(GLFW_KEY_W, GLFW_PRESS);
        glfw_backend.handle_key(GLFW_KEY_A, GLFW_PRESS);
        auto input = glfw_backend.snapshot();
        assert(input.key_phase(SenTwinKey::W) == InputButtonPhase::Pressed);
        assert(input.key_phase(SenTwinKey::A) == InputButtonPhase::Pressed);
        glfw_backend.end_frame();

        glfw_backend.begin_frame();
        input = glfw_backend.snapshot();
        assert(input.key_phase(SenTwinKey::W) == InputButtonPhase::Held);
        glfw_backend.handle_key(GLFW_KEY_W, GLFW_RELEASE);
        assert(glfw_backend.snapshot().key_phase(SenTwinKey::W) == InputButtonPhase::Released);
        glfw_backend.handle_key(-123, GLFW_PRESS);

        glfw_backend.handle_mouse_button(GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS);
        assert(glfw_backend.snapshot().mouse_button_phase(SenTwinMouseButton::Left) == InputButtonPhase::Pressed);
        glfw_backend.handle_cursor_position(10.0, 20.0);
        glfw_backend.handle_cursor_position(13.0, 18.0);
        glfw_backend.handle_scroll(1.0, -2.0);
        glfw_backend.handle_character(0x4e2d); // 中
        input = glfw_backend.snapshot();
        const InputVector2 expected_delta{3.0f, -2.0f};
        const InputVector2 expected_scroll{1.0f, -2.0f};
        assert(input.mouse_delta() == expected_delta);
        assert(input.scroll_delta() == expected_scroll);
        assert(input.text_input() == "\xE4\xB8\xAD");
        glfw_backend.end_frame();
        glfw_backend.begin_frame();
        input = glfw_backend.snapshot();
        assert(input.mouse_delta() == InputVector2{} && input.scroll_delta() == InputVector2{});
        assert(input.text_input().empty());

        assert(glfw_backend.set_cursor_locked(true));
        assert(glfw_backend.cursor_locked() && !glfw_backend.editor_mouse_capture());
        assert(glfw_backend.set_editor_mouse_capture(true));
        assert(glfw_backend.cursor_locked() && glfw_backend.editor_mouse_capture());
        glfw_backend.handle_focus(false);
        input = glfw_backend.snapshot();
        assert(!input.key_down(SenTwinKey::A));
        assert(!input.mouse_button_down(SenTwinMouseButton::Left));
        assert(!glfw_backend.editor_mouse_capture());
        assert(!glfw_backend.cursor_locked());

#ifdef _WIN32
        // Exercise the real installed subclass and GLFW chain without claiming
        // to emulate an actual input method/candidate UI.
        glfw_backend.begin_frame();
        assert(glfw_backend.supports_composition());
        glfw_backend.set_text_input_session(71);
        const auto native=glfwGetWin32Window(window);
        SendMessageW(native,WM_IME_STARTCOMPOSITION,0,0);
        assert(glfw_backend.ime_owns_edit_keys());
        SendMessageW(native,WM_IME_CHAR,0x4e2d,0);
        assert(glfw_backend.snapshot().text_input().empty()); // No duplicate GLFW commit.
        SendMessageW(native,WM_IME_ENDCOMPOSITION,0,0);
        auto ime_events=glfw_backend.take_text_events();
        assert(ime_events.size()==2 && ime_events[0].kind==PlatformTextEventKind::Start &&
            ime_events[1].kind==PlatformTextEventKind::Cancel);
        SendMessageW(native,WM_IME_STARTCOMPOSITION,0,0);
        SendMessageW(native,WM_IME_COMPOSITION,0,0);
        ime_events=glfw_backend.take_text_events();
        assert(ime_events.size()==2 && ime_events.back().kind==PlatformTextEventKind::Cancel);
        glfw_backend.begin_frame();
        SendMessageW(native,WM_CHAR,'q',0);
        ime_events=glfw_backend.take_text_events();
        assert(ime_events.size()==1 && ime_events[0].kind==PlatformTextEventKind::Commit && ime_events[0].text=="q");
        assert(glfw_backend.snapshot().text_input().empty()); // Single authoritative queue.
        SendMessageW(native,WM_KILLFOCUS,0,0);
        ime_events=glfw_backend.take_text_events();
        assert(ime_events.size()==1&&ime_events[0].kind==PlatformTextEventKind::FocusLost&&ime_events[0].session==71);
        SendMessageW(native,WM_SETFOCUS,0,0);
        glfw_backend.begin_frame();
        SendMessageW(native,WM_CHAR,'r',0);
        assert(glfw_backend.snapshot().text_input()=="r"); // GLFW normal route restored.
#endif
        GLFWkeyfun installed = glfwSetKeyCallback(window, nullptr);
        assert(installed != nullptr && installed != chained_key_callback);
        glfwSetKeyCallback(window, installed);
        installed(window, GLFW_KEY_B, 0, GLFW_PRESS, 0);
        assert(chained_key_calls == 1);
        assert(glfw_backend.snapshot().key_down(SenTwinKey::B));
    }
    GLFWkeyfun restored = glfwSetKeyCallback(window, nullptr);
    assert(restored == chained_key_callback);
    glfwDestroyWindow(window);
    glfwTerminate();

    std::cout << "Input foundation tests passed\n";
    return 0;
}
