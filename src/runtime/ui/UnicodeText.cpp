#include "UnicodeText.h"

#include <utf8proc.h>
#include <limits>

namespace sentwin::runtime::ui {

std::optional<std::vector<std::size_t>> grapheme_boundaries(std::string_view text) {
    if (text.size() > static_cast<std::size_t>(
            std::numeric_limits<utf8proc_ssize_t>::max())) return std::nullopt;
    std::vector<std::size_t> boundaries{0};
    utf8proc_int32_t previous = 0, state = 0;
    bool first = true;
    for (std::size_t offset = 0; offset < text.size();) {
        utf8proc_int32_t current = 0;
        const auto length = utf8proc_iterate(
            reinterpret_cast<const utf8proc_uint8_t*>(text.data() + offset),
            static_cast<utf8proc_ssize_t>(text.size() - offset), &current);
        if (length <= 0) return std::nullopt;
        if (!first && utf8proc_grapheme_break_stateful(previous, current, &state))
            boundaries.push_back(offset);
        first = false;
        previous = current;
        offset += static_cast<std::size_t>(length);
    }
    if (!text.empty()) boundaries.push_back(text.size());
    return boundaries;
}

std::string_view text_unicode_version() noexcept { return utf8proc_unicode_version(); }
std::string_view text_unicode_library_version() noexcept { return utf8proc_version(); }

} // namespace sentwin::runtime::ui
