#pragma once
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <cstdint>
#include <cmath>

namespace sentwin::input {
enum class TextShortcutModifier { Control, Super };
enum class PlatformTextEventKind { Start, Update, Commit, Cancel, FocusLost };
struct PlatformTextEvent {
    PlatformTextEventKind kind;
    std::uint64_t session = 0;
    std::string text; // Owned UTF-8. Update cursor counts Unicode scalars.
    std::size_t cursor_scalars = 0;
};
struct TextInputRect { float x=0, y=0, width=1, height=1; };
struct TextInputViewport {
    TextInputRect client_rect; // GLFW window/client units, not desktop pixels.
    float target_width=0, target_height=0;
};
// Pure conversion; host supplies the actual fitted image, not the Dock window.
inline std::optional<TextInputRect> text_caret_to_client(TextInputRect caret, TextInputViewport view) {
    for (float value:{caret.x,caret.y,caret.width,caret.height,view.target_width,view.target_height,
        view.client_rect.x,view.client_rect.y,view.client_rect.width,view.client_rect.height})
        if (!std::isfinite(value)) return {};
    if (!(view.target_width>0 && view.target_height>0 && view.client_rect.width>0 && view.client_rect.height>0)) return {};
    const float sx=view.client_rect.width/view.target_width, sy=view.client_rect.height/view.target_height;
    return TextInputRect{view.client_rect.x+caret.x*sx,view.client_rect.y+caret.y*sy,caret.width*sx,caret.height*sy};
}
// Borrowed only during a synchronous UI evaluation on the window thread.
// No Scene/component knowledge. Clipboard failures never erase selected text.
class ITextEditingPlatform {
public:
    virtual ~ITextEditingPlatform() = default;
    virtual TextShortcutModifier shortcut_modifier() const noexcept = 0;
    virtual std::optional<std::string> read_clipboard_utf8() = 0;
    virtual bool write_clipboard_utf8(std::string_view value) = 0;
    virtual bool supports_composition() const noexcept { return false; }
    virtual void set_text_input_session(std::uint64_t) {} // Zero revokes before native cancellation.
    virtual void cancel_composition() {}
    virtual std::vector<PlatformTextEvent> take_text_events() { return {}; }
    virtual bool ime_owns_edit_keys() const noexcept { return false; }
    virtual void set_text_input_viewport(TextInputViewport) {}
    virtual void set_text_input_caret(TextInputRect) {}
};
} // namespace sentwin::input
