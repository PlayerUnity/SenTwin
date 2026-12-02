#include "GlfwInputKeyMap.h"

#include <GLFW/glfw3.h>

namespace sentwin::input {

SenTwinKey sentwin_key_from_glfw(int key) noexcept {
    if (key >= GLFW_KEY_A && key <= GLFW_KEY_Z)
        return static_cast<SenTwinKey>(static_cast<int>(SenTwinKey::A) + key - GLFW_KEY_A);
    if (key >= GLFW_KEY_0 && key <= GLFW_KEY_9)
        return static_cast<SenTwinKey>(static_cast<int>(SenTwinKey::Digit0) + key - GLFW_KEY_0);
    if (key >= GLFW_KEY_F1 && key <= GLFW_KEY_F12)
        return static_cast<SenTwinKey>(static_cast<int>(SenTwinKey::F1) + key - GLFW_KEY_F1);
    switch (key) {
    case GLFW_KEY_LEFT: return SenTwinKey::Left;
    case GLFW_KEY_RIGHT: return SenTwinKey::Right;
    case GLFW_KEY_UP: return SenTwinKey::Up;
    case GLFW_KEY_DOWN: return SenTwinKey::Down;
    case GLFW_KEY_LEFT_SHIFT: return SenTwinKey::LeftShift;
    case GLFW_KEY_RIGHT_SHIFT: return SenTwinKey::RightShift;
    case GLFW_KEY_LEFT_CONTROL: return SenTwinKey::LeftControl;
    case GLFW_KEY_RIGHT_CONTROL: return SenTwinKey::RightControl;
    case GLFW_KEY_LEFT_ALT: return SenTwinKey::LeftAlt;
    case GLFW_KEY_RIGHT_ALT: return SenTwinKey::RightAlt;
    case GLFW_KEY_LEFT_SUPER: return SenTwinKey::LeftSuper;
    case GLFW_KEY_RIGHT_SUPER: return SenTwinKey::RightSuper;
    case GLFW_KEY_SPACE: return SenTwinKey::Space;
    case GLFW_KEY_ENTER: return SenTwinKey::Enter;
    case GLFW_KEY_ESCAPE: return SenTwinKey::Escape;
    case GLFW_KEY_TAB: return SenTwinKey::Tab;
    case GLFW_KEY_BACKSPACE: return SenTwinKey::Backspace;
    case GLFW_KEY_DELETE: return SenTwinKey::Delete;
    case GLFW_KEY_INSERT: return SenTwinKey::Insert;
    case GLFW_KEY_HOME: return SenTwinKey::Home;
    case GLFW_KEY_END: return SenTwinKey::End;
    case GLFW_KEY_PAGE_UP: return SenTwinKey::PageUp;
    case GLFW_KEY_PAGE_DOWN: return SenTwinKey::PageDown;
    default: return SenTwinKey::Unknown;
    }
}

int glfw_key_from_sentwin(SenTwinKey key) noexcept {
    if (key >= SenTwinKey::A && key <= SenTwinKey::Z)
        return GLFW_KEY_A + static_cast<int>(key) - static_cast<int>(SenTwinKey::A);
    if (key >= SenTwinKey::Digit0 && key <= SenTwinKey::Digit9)
        return GLFW_KEY_0 + static_cast<int>(key) - static_cast<int>(SenTwinKey::Digit0);
    if (key >= SenTwinKey::F1 && key <= SenTwinKey::F12)
        return GLFW_KEY_F1 + static_cast<int>(key) - static_cast<int>(SenTwinKey::F1);
    switch (key) {
    case SenTwinKey::Left: return GLFW_KEY_LEFT;
    case SenTwinKey::Right: return GLFW_KEY_RIGHT;
    case SenTwinKey::Up: return GLFW_KEY_UP;
    case SenTwinKey::Down: return GLFW_KEY_DOWN;
    case SenTwinKey::LeftShift: return GLFW_KEY_LEFT_SHIFT;
    case SenTwinKey::RightShift: return GLFW_KEY_RIGHT_SHIFT;
    case SenTwinKey::LeftControl: return GLFW_KEY_LEFT_CONTROL;
    case SenTwinKey::RightControl: return GLFW_KEY_RIGHT_CONTROL;
    case SenTwinKey::LeftAlt: return GLFW_KEY_LEFT_ALT;
    case SenTwinKey::RightAlt: return GLFW_KEY_RIGHT_ALT;
    case SenTwinKey::LeftSuper: return GLFW_KEY_LEFT_SUPER;
    case SenTwinKey::RightSuper: return GLFW_KEY_RIGHT_SUPER;
    case SenTwinKey::Space: return GLFW_KEY_SPACE;
    case SenTwinKey::Enter: return GLFW_KEY_ENTER;
    case SenTwinKey::Escape: return GLFW_KEY_ESCAPE;
    case SenTwinKey::Tab: return GLFW_KEY_TAB;
    case SenTwinKey::Backspace: return GLFW_KEY_BACKSPACE;
    case SenTwinKey::Delete: return GLFW_KEY_DELETE;
    case SenTwinKey::Insert: return GLFW_KEY_INSERT;
    case SenTwinKey::Home: return GLFW_KEY_HOME;
    case SenTwinKey::End: return GLFW_KEY_END;
    case SenTwinKey::PageUp: return GLFW_KEY_PAGE_UP;
    case SenTwinKey::PageDown: return GLFW_KEY_PAGE_DOWN;
    default: return GLFW_KEY_UNKNOWN;
    }
}

} // namespace sentwin::input
