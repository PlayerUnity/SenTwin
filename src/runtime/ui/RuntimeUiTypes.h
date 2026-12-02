#pragma once

#include "../../assets/AssetHandle.h"
#include "../../scene/GameObjectId.h"
#include "../RuntimeIdentity.h"
#include "SensitiveTextDisplay.h"
#include <memory>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <variant>
#include <cmath>

namespace sentwin::runtime::ui {

// These are authoring values, not a second Scene object tree. An adapter will
// later read them from Components owned by the existing GameObjects.
enum class UiComponentKind : std::uint8_t { Canvas, Rect, Image, Text, Button, InputField };
enum class UiCanvasScaleMode : std::uint8_t { ConstantPixelSize, ScaleWithScreenSize };
enum class UiCanvasRenderMode : std::uint8_t { ScreenSpaceOverlay, WorldSpace };
enum class UiWorldPointerMode : std::uint8_t { Disabled, ColliderBlocking };
enum class UiButtonVisualState : std::uint8_t { Normal, Hovered, Pressed, Disabled };
struct UiButtonPresentation {
    GameObjectId button_id;
    UiButtonVisualState state = UiButtonVisualState::Normal;
};

struct UiVec2 { float x = 0.0f; float y = 0.0f; bool operator==(const UiVec2&) const = default; };
struct UiColor {
    float r = 1.0f, g = 1.0f, b = 1.0f, a = 1.0f;
    bool operator==(const UiColor&) const = default;
};

struct UiCanvasData {
    bool enabled = true;
    UiVec2 reference_resolution{1920.0f, 1080.0f};
    UiCanvasScaleMode scale_mode = UiCanvasScaleMode::ScaleWithScreenSize;
    float match_width_or_height = 0.5f;
    std::int32_t sort_order = 0;
    UiCanvasRenderMode render_mode = UiCanvasRenderMode::ScreenSpaceOverlay;
    UiVec2 world_size{1920.0f, 1080.0f}; // Logical UI units, never screen pixels or metres.
    UiVec2 world_pivot{0.5f, 0.5f};     // Top-left normalized origin of the world plane.
    float world_units_per_ui_unit = 0.01f;
    UiWorldPointerMode world_pointer_mode = UiWorldPointerMode::Disabled;
    bool operator==(const UiCanvasData&) const = default;
};

inline bool valid_canvas_data(const UiCanvasData& value) noexcept {
    const auto size = [](UiVec2 v) {
        return std::isfinite(v.x) && std::isfinite(v.y) &&
            v.x >= 1 && v.y >= 1 && v.x <= 16384 && v.y <= 16384;
    };
    return (value.world_pointer_mode == UiWorldPointerMode::Disabled ||
            value.world_pointer_mode == UiWorldPointerMode::ColliderBlocking) &&
        (value.render_mode == UiCanvasRenderMode::ScreenSpaceOverlay ||
            value.render_mode == UiCanvasRenderMode::WorldSpace) &&
        (value.scale_mode == UiCanvasScaleMode::ConstantPixelSize ||
         value.scale_mode == UiCanvasScaleMode::ScaleWithScreenSize) &&
        // Preserve the legacy Overlay reference-resolution range.
        std::isfinite(value.reference_resolution.x) && std::isfinite(value.reference_resolution.y) &&
        value.reference_resolution.x >= 1 && value.reference_resolution.y >= 1 &&
        std::isfinite(value.match_width_or_height) && value.match_width_or_height >= 0 &&
        value.match_width_or_height <= 1 && size(value.world_size) &&
        std::isfinite(value.world_pivot.x) && std::isfinite(value.world_pivot.y) &&
        value.world_pivot.x >= 0 && value.world_pivot.x <= 1 &&
        value.world_pivot.y >= 0 && value.world_pivot.y <= 1 &&
        std::isfinite(value.world_units_per_ui_unit) &&
        value.world_units_per_ui_unit >= 1e-6f && value.world_units_per_ui_unit <= 1000;
}

struct UiRectData {
    bool enabled = true;
    UiVec2 anchor_min{0.5f, 0.5f};
    UiVec2 anchor_max{0.5f, 0.5f};
    UiVec2 pivot{0.5f, 0.5f};
    UiVec2 anchored_position{};
    UiVec2 size_delta{160.0f, 40.0f};
    UiVec2 minimum_size{0.0f, 0.0f};
    float rotation_degrees = 0.0f; // Local, around Pivot; screen Y points down.
};

struct UiImageData {
    bool enabled = true;
    AssetHandle texture_ref; // UUID only. Empty keeps the solid-color behavior.
    UiColor color{};
    float opacity = 1.0f;
    bool maintain_aspect = true;
    bool raycast_target = true;

    bool operator==(const UiImageData&) const = default;
};

enum class UiTextHorizontalAlign : std::uint8_t { Left, Center, Right };
enum class UiTextVerticalAlign : std::uint8_t { Top, Middle, Bottom };

struct UiTextData {
    bool enabled = true;
    std::string utf8_text;
    AssetHandle font_ref; // UUID only; empty selects the packaged development default.
    float font_size = 24.0f;
    UiColor color{};
    UiTextHorizontalAlign horizontal_align = UiTextHorizontalAlign::Left;
    UiTextVerticalAlign vertical_align = UiTextVerticalAlign::Top;
    bool wrap = true;
    bool clip = true;
    bool raycast_target = false;
    bool operator==(const UiTextData&) const = default;
};

struct UiButtonData {
    bool enabled = true;
    bool interactable = true;
    GameObjectId target_graphic_id; // Stable Scene identity, never a Component*.
    std::array<UiColor, 4> state_colors{{
        {1.0f, 1.0f, 1.0f, 1.0f},
        {0.96f, 0.96f, 0.96f, 1.0f},
        {0.78f, 0.78f, 0.78f, 1.0f},
        {0.78f, 0.78f, 0.78f, 0.5f}}};
    bool operator==(const UiButtonData&) const = default;
};

struct UiInputFieldData {
    bool enabled = true;
    bool interactable = true;
    bool read_only = false;
    bool password = false;
    bool allow_password_paste = true;
    std::string initial_text;
    std::string placeholder = "Enter text...";
    std::uint32_t max_graphemes = 256;
    float font_size = 24.0f; // Existing UIText screen-pixel convention.
    float padding = 6.0f;
    UiColor text_color{0.95f, 0.95f, 0.95f, 1.0f};
    UiColor background_color{0.12f, 0.12f, 0.14f, 1.0f};
    bool operator==(const UiInputFieldData&) const = default;
};

// Derived display only. Never serialized; passwords are already masked here.
struct UiInputFieldPresentation {
    GameObjectId id;
    std::string display_text;
    std::size_t caret_codepoints = 0;
    bool focused = false;
    bool placeholder = false;
    std::size_t anchor_codepoints = 0;
    std::uint64_t text_revision = 0;
    float scroll_x = 0;
    bool composing = false;
    std::size_t composition_begin = 0, composition_end = 0; // Display scalar bounds, never serialized.
    std::string committed_display_text; // Only during preedit; already masked for passwords.
    bool password_revealed = false;
    std::shared_ptr<const SensitiveTextDisplay> visible_password; // Explicit rendering capability, never a diagnostic string.
    void blur() noexcept {
        focused=false;
        visible_password.reset();
        if (password_revealed) { password_revealed=false; ++text_revision; }
        if (composing) {
            display_text.swap(committed_display_text);
            committed_display_text.clear();
            placeholder=display_text.empty();
            composing=false;
            ++text_revision;
        }
    }
};

enum class UiInputFieldEventType { Submit, Cancel, EndEdit, ValueChanged };
struct UiInputFieldEvent {
    UiInputFieldEventType type;
    GameObjectId id;
    std::uint64_t component_identity = 0;
    std::uint64_t source_frame = 0;
}; // Identity only, never a password/plaintext event payload.

using UiComponentValue = std::variant<UiCanvasData, UiRectData, UiImageData,
    UiTextData, UiButtonData, UiInputFieldData>;

struct UiAuthoringRecord {
    GameObjectId game_object_id;
    UiComponentValue value;
};

UiComponentKind component_kind(const UiComponentValue& value) noexcept;
bool validate_authoring_record(const UiAuthoringRecord& record) noexcept;

struct UiScope {
    std::string project_uuid;
    sentwin::runtime::SceneIdentity scene_identity;
    sentwin::runtime::AuthoringScopeGeneration authoring_generation;
    sentwin::runtime::PlaySessionGeneration play_session_generation;
    sentwin::runtime::RuntimeEpoch runtime_epoch;

    bool valid_authoring() const noexcept {
        return !project_uuid.empty() && scene_identity.valid() &&
            authoring_generation.valid();
    }
    bool valid_runtime() const noexcept {
        return valid_authoring() && play_session_generation.valid() &&
            runtime_epoch.valid();
    }
    bool operator==(const UiScope&) const = default;
};

struct UiAsyncRequestIdentity {
    UiScope scope;
    GameObjectId game_object_id;
    UiComponentKind component = UiComponentKind::Image;
    std::string asset_uuid;
    std::uint64_t asset_generation = 0;
    std::uint64_t request_generation = 0;
    std::uint64_t ui_generation = 0;
};

} // namespace sentwin::runtime::ui
