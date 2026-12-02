#include "RuntimeUiTypes.h"

#include <cmath>
#include <type_traits>

namespace sentwin::runtime::ui {
namespace {
bool finite(UiVec2 value) noexcept {
    return std::isfinite(value.x) && std::isfinite(value.y);
}
bool normalized(UiVec2 value) noexcept {
    return finite(value) && value.x >= 0.0f && value.x <= 1.0f &&
        value.y >= 0.0f && value.y <= 1.0f;
}
bool valid_color(UiColor value) noexcept {
    return std::isfinite(value.r) && std::isfinite(value.g) &&
        std::isfinite(value.b) && std::isfinite(value.a) &&
        value.a >= 0.0f && value.a <= 1.0f;
}
}

UiComponentKind component_kind(const UiComponentValue& value) noexcept {
    return static_cast<UiComponentKind>(value.index());
}

bool validate_authoring_record(const UiAuthoringRecord& record) noexcept {
    if (!record.game_object_id.valid()) return false;
    return std::visit([](const auto& value) noexcept {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, UiCanvasData>) {
            return finite(value.reference_resolution) &&
                value.reference_resolution.x >= 1.0f &&
                value.reference_resolution.y >= 1.0f &&
                std::isfinite(value.match_width_or_height) &&
                value.match_width_or_height >= 0.0f &&
                value.match_width_or_height <= 1.0f;
        } else if constexpr (std::is_same_v<T, UiRectData>) {
            return normalized(value.anchor_min) && normalized(value.anchor_max) &&
                normalized(value.pivot) && finite(value.anchored_position) &&
                finite(value.size_delta) && finite(value.minimum_size) && std::isfinite(value.rotation_degrees) &&
                value.minimum_size.x >= 0.0f && value.minimum_size.y >= 0.0f &&
                value.anchor_min.x <= value.anchor_max.x &&
                value.anchor_min.y <= value.anchor_max.y;
        } else if constexpr (std::is_same_v<T, UiImageData>) {
            return valid_color(value.color) &&
                std::isfinite(value.opacity) && value.opacity >= 0.0f &&
                value.opacity <= 1.0f;
        } else if constexpr (std::is_same_v<T, UiTextData>) {
            return std::isfinite(value.font_size) && value.font_size >= 1.0f &&
                value.font_size <= 256.0f && value.utf8_text.size() <= 65536 &&
                static_cast<int>(value.horizontal_align) <= 2 &&
                static_cast<int>(value.vertical_align) <= 2 && valid_color(value.color);
        } else if constexpr (std::is_same_v<T, UiInputFieldData>) {
            return value.initial_text.size() <= 65536 && value.placeholder.size() <= 65536 &&
                (!value.password || value.initial_text.empty()) && value.max_graphemes <= 65536 &&
                std::isfinite(value.padding) && value.padding >= 0 && value.padding <= 256 &&
                std::isfinite(value.font_size) && value.font_size >= 1 && value.font_size <= 256 &&
                valid_color(value.text_color) && valid_color(value.background_color);
        } else {
            for (const auto color : value.state_colors)
                if (!valid_color(color)) return false;
            return true;
        }
    }, record.value);
}

} // namespace sentwin::runtime::ui
