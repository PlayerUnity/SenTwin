#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sentwin::runtime::ui {

enum class TextEditStatus { Changed, NoChange, ReadOnly, InvalidUtf8, InvalidText, CapacityExceeded };
struct TextEditResult {
    TextEditStatus status = TextEditStatus::NoChange;
    bool truncated = false;
    bool changed() const noexcept { return status == TextEditStatus::Changed; }
};
struct TextEditOptions {
    bool single_line = true;
    std::size_t max_graphemes = 65536;
};
struct TextSelection {
    std::size_t anchor = 0, caret = 0; // Extended grapheme indices, never bytes.
    bool operator==(const TextSelection&) const = default;
};
struct TextComposition {
    std::string text;
    std::size_t caret = 0; // Grapheme index in preedit, not committed text.
    TextSelection replacement;
    bool operator==(const TextComposition&) const = default;
};
struct TextCutResult {
    TextEditResult edit;
    std::string clipboard_text; // Caller may publish only after successful cut.
};

// Pure single-/multi-line storage/editing. No I/O, clipboard, scene or UI calls.
// Input UTF-8 is strict; NUL is rejected. Single-line input strips CR/LF,
// U+0085, U+2028 and U+2029; multi-line CR/CRLF normalize to LF.
// All writes (including set_text) respect read-only and max_graphemes.
class TextEditModel {
public:
    static constexpr std::size_t max_utf8_bytes = 1024 * 1024; // Resource cap, not character limit.
    explicit TextEditModel(TextEditOptions options = {});
    const std::string& text() const noexcept { return text_; }
    std::size_t length() const noexcept { return boundaries_.size() - 1; }
    TextSelection selection() const noexcept { return selection_; }
    bool read_only() const noexcept { return read_only_; }
    void set_read_only(bool value);
    const std::optional<TextComposition>& composition() const noexcept { return composition_; }

    TextEditResult set_text(std::string_view text);
    TextEditResult insert_committed(std::string_view text);
    TextEditResult paste(std::string_view text); // Intent only; no OS clipboard access.
    std::string copy() const;
    TextCutResult cut();
    TextEditResult backspace();
    TextEditResult delete_forward();
    void select(std::size_t anchor, std::size_t caret); // Clamped grapheme indices.
    void select_all();
    void move_left(bool extend = false);
    void move_right(bool extend = false);
    void home(bool extend = false); // Document bounds (single-line MVP).
    void end(bool extend = false);

    TextEditResult update_composition(std::string_view text, std::size_t caret);
    TextEditResult commit_composition();
    void cancel_composition() noexcept;

private:
    TextEditResult prepare(std::string_view input, std::string& output) const;
    TextEditResult replace(std::string_view input, TextSelection range);
    void move_to(std::size_t caret, bool extend);
    TextEditOptions options_;
    bool read_only_ = false;
    std::string text_;
    std::vector<std::size_t> boundaries_{0};
    TextSelection selection_;
    std::optional<TextComposition> composition_;
};

} // namespace sentwin::runtime::ui
