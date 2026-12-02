#pragma once

#include <cstddef>
#include <cstdint>

namespace sentwin::input {

// Stable engine key identity. Serialized bindings must never contain GLFW codes.
enum class SenTwinKey : std::uint16_t {
    Unknown = 0,
    A = 1, B, C, D, E, F, G, H, I, J, K, L, M,
    N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
    Digit0 = 32, Digit1, Digit2, Digit3, Digit4,
    Digit5, Digit6, Digit7, Digit8, Digit9,
    Left = 48, Right, Up, Down,
    F1 = 64, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
    LeftShift = 80, RightShift, LeftControl, RightControl,
    LeftAlt, RightAlt, LeftSuper, RightSuper,
    Space = 96, Enter, Escape, Tab, Backspace, Delete, Insert,
    Home, End, PageUp, PageDown,
    Count = 112
};

enum class SenTwinMouseButton : std::uint8_t {
    Left = 0,
    Right,
    Middle,
    Button4,
    Button5,
    Count
};

enum class InputButtonPhase : std::uint8_t { Up, Pressed, Held, Released };
enum class InputValueType : std::uint8_t { Button, Axis1D, Axis2D };
enum class InputRoutingContext : std::uint8_t { Editor, SceneView, GameView, Runtime, Count };
enum class CursorCaptureMode : std::uint8_t { Free, Confined, Locked };

struct InputVector2 {
    float x = 0.0f;
    float y = 0.0f;
    constexpr bool operator==(const InputVector2&) const noexcept = default;
};

constexpr std::size_t sentwin_key_count() noexcept {
    return static_cast<std::size_t>(SenTwinKey::Count);
}

constexpr std::size_t sentwin_mouse_button_count() noexcept {
    return static_cast<std::size_t>(SenTwinMouseButton::Count);
}

constexpr bool valid_key(SenTwinKey key) noexcept {
    return key > SenTwinKey::Unknown && key < SenTwinKey::Count;
}

} // namespace sentwin::input
