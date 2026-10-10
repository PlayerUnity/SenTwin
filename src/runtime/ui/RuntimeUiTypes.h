#pragma once

#include "../../assets/AssetHandle.h"
#include "../../scene/GameObjectId.h"
#include "../RuntimeIdentity.h"

#include <array>
#include <cstdint>
#include <string>
#include <variant>

namespace nexus::runtime::ui {

// These are authoring values, not a second Scene object tree. An adapter will
// later read them from Components owned by the existing GameObjects.
enum class UiComponentKind : std::uint8_t { Canvas, Rect, Image, Text, Button };
enum class UiCanvasScaleMode : std::uint8_t { ConstantPixelSize, ScaleWithScreenSize };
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
};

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

using UiComponentValue = std::variant<UiCanvasData, UiRectData, UiImageData,
    UiTextData, UiButtonData>;

struct UiAuthoringRecord {
    GameObjectId game_object_id;
    UiComponentValue value;
};

UiComponentKind component_kind(const UiComponentValue& value) noexcept;
bool validate_authoring_record(const UiAuthoringRecord& record) noexcept;

struct UiScope {
    std::string project_uuid;
    nexus::runtime::SceneIdentity scene_identity;
    nexus::runtime::AuthoringScopeGeneration authoring_generation;
    nexus::runtime::PlaySessionGeneration play_session_generation;
    nexus::runtime::RuntimeEpoch runtime_epoch;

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

} // namespace nexus::runtime::ui
