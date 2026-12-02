#pragma once

#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

namespace sentwin::runtime::ui {

// Strict UTF-8. Offsets include 0 and text.size(); empty text has {0}.
// No normalization, replacement characters, font or platform dependencies.
std::optional<std::vector<std::size_t>> grapheme_boundaries(std::string_view text);
std::string_view text_unicode_version() noexcept;
std::string_view text_unicode_library_version() noexcept;

} // namespace sentwin::runtime::ui
