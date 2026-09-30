#include "GlfwInputKeyMap.h"

#include <GLFW/glfw3.h>

namespace nexus::input {

NexusKey nexus_key_from_glfw(int key) noexcept {
    if (key >= GLFW_KEY_A && key <= GLFW_KEY_Z)
        return static_cast<NexusKey>(static_cast<int>(NexusKey::A) + key - GLFW_KEY_A);
    if (key >= GLFW_KEY_0 && key <= GLFW_KEY_9)
        return static_cast<NexusKey>(static_cast<int>(NexusKey::Digit0) + key - GLFW_KEY_0);
    if (key >= GLFW_KEY_F1 && key <= GLFW_KEY_F12)
        return static_cast<NexusKey>(static_cast<int>(NexusKey::F1) + key - GLFW_KEY_F1);
    switch (key) {
    case GLFW_KEY_LEFT: return NexusKey::Left;
    case GLFW_KEY_RIGHT: return NexusKey::Right;
    case GLFW_KEY_UP: return NexusKey::Up;
    case GLFW_KEY_DOWN: return NexusKey::Down;
    case GLFW_KEY_LEFT_SHIFT: return NexusKey::LeftShift;
    case GLFW_KEY_RIGHT_SHIFT: return NexusKey::RightShift;
    case GLFW_KEY_LEFT_CONTROL: return NexusKey::LeftControl;
    case GLFW_KEY_RIGHT_CONTROL: return NexusKey::RightControl;
    case GLFW_KEY_LEFT_ALT: return NexusKey::LeftAlt;
    case GLFW_KEY_RIGHT_ALT: return NexusKey::RightAlt;
    case GLFW_KEY_LEFT_SUPER: return NexusKey::LeftSuper;
    case GLFW_KEY_RIGHT_SUPER: return NexusKey::RightSuper;
    case GLFW_KEY_SPACE: return NexusKey::Space;
    case GLFW_KEY_ENTER: return NexusKey::Enter;
    case GLFW_KEY_ESCAPE: return NexusKey::Escape;
    case GLFW_KEY_TAB: return NexusKey::Tab;
    case GLFW_KEY_BACKSPACE: return NexusKey::Backspace;
    case GLFW_KEY_DELETE: return NexusKey::Delete;
    case GLFW_KEY_INSERT: return NexusKey::Insert;
    case GLFW_KEY_HOME: return NexusKey::Home;
    case GLFW_KEY_END: return NexusKey::End;
    case GLFW_KEY_PAGE_UP: return NexusKey::PageUp;
    case GLFW_KEY_PAGE_DOWN: return NexusKey::PageDown;
    default: return NexusKey::Unknown;
    }
}

int glfw_key_from_nexus(NexusKey key) noexcept {
    if (key >= NexusKey::A && key <= NexusKey::Z)
        return GLFW_KEY_A + static_cast<int>(key) - static_cast<int>(NexusKey::A);
    if (key >= NexusKey::Digit0 && key <= NexusKey::Digit9)
        return GLFW_KEY_0 + static_cast<int>(key) - static_cast<int>(NexusKey::Digit0);
    if (key >= NexusKey::F1 && key <= NexusKey::F12)
        return GLFW_KEY_F1 + static_cast<int>(key) - static_cast<int>(NexusKey::F1);
    switch (key) {
    case NexusKey::Left: return GLFW_KEY_LEFT;
    case NexusKey::Right: return GLFW_KEY_RIGHT;
    case NexusKey::Up: return GLFW_KEY_UP;
    case NexusKey::Down: return GLFW_KEY_DOWN;
    case NexusKey::LeftShift: return GLFW_KEY_LEFT_SHIFT;
    case NexusKey::RightShift: return GLFW_KEY_RIGHT_SHIFT;
    case NexusKey::LeftControl: return GLFW_KEY_LEFT_CONTROL;
    case NexusKey::RightControl: return GLFW_KEY_RIGHT_CONTROL;
    case NexusKey::LeftAlt: return GLFW_KEY_LEFT_ALT;
    case NexusKey::RightAlt: return GLFW_KEY_RIGHT_ALT;
    case NexusKey::LeftSuper: return GLFW_KEY_LEFT_SUPER;
    case NexusKey::RightSuper: return GLFW_KEY_RIGHT_SUPER;
    case NexusKey::Space: return GLFW_KEY_SPACE;
    case NexusKey::Enter: return GLFW_KEY_ENTER;
    case NexusKey::Escape: return GLFW_KEY_ESCAPE;
    case NexusKey::Tab: return GLFW_KEY_TAB;
    case NexusKey::Backspace: return GLFW_KEY_BACKSPACE;
    case NexusKey::Delete: return GLFW_KEY_DELETE;
    case NexusKey::Insert: return GLFW_KEY_INSERT;
    case NexusKey::Home: return GLFW_KEY_HOME;
    case NexusKey::End: return GLFW_KEY_END;
    case NexusKey::PageUp: return GLFW_KEY_PAGE_UP;
    case NexusKey::PageDown: return GLFW_KEY_PAGE_DOWN;
    default: return GLFW_KEY_UNKNOWN;
    }
}

} // namespace nexus::input
