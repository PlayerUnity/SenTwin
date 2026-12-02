#pragma once

#include "RuntimeUiTypes.h"

#include <span>
#include <vector>

namespace sentwin::runtime::ui {

struct UiViewport { float width = 0.0f; float height = 0.0f; };
struct UiResolvedRect {
    GameObjectId game_object_id;
    UiVec2 min;
    UiVec2 max;
    std::int32_t sort_order = 0;
};
struct UiDrawCommand {
    GameObjectId game_object_id;
    UiComponentKind kind = UiComponentKind::Image;
    UiResolvedRect rect;
    AssetHandle resource_ref;
};
struct UiInputFrame {
    UiVec2 viewport_position;
    bool pointer_pressed = false;
    bool pointer_released = false;
    bool submit_pressed = false;
    bool cancel_pressed = false;
    std::uint64_t input_generation = 0;
    std::uint64_t frame_sequence = 0;
};
struct UiEvent {
    enum class Type : std::uint8_t { HoverEnter, HoverExit, Press, Release, Click, Submit };
    Type type = Type::Click;
    GameObjectId game_object_id;
};

// Later adapters read the existing Scene hierarchy/Components. Neither this
// interface nor the session owns Scene, GameObject, or Component pointers.
class IRuntimeUiSceneReader {
public:
    virtual ~IRuntimeUiSceneReader() = default;
    virtual bool collect_authoring_records(const UiScope& scope,
        std::vector<UiAuthoringRecord>& out) = 0;
};
class IRuntimeUiLayout {
public:
    virtual ~IRuntimeUiLayout() = default;
    virtual bool resolve(std::span<const UiAuthoringRecord> records,
        UiViewport viewport, std::vector<UiResolvedRect>& out) = 0;
};
class IRuntimeUiDrawBuilder {
public:
    virtual ~IRuntimeUiDrawBuilder() = default;
    virtual bool build(std::span<const UiAuthoringRecord> records,
        std::span<const UiResolvedRect> layout,
        std::vector<UiDrawCommand>& out) = 0;
};
class IRuntimeUiRenderBackend {
public:
    virtual ~IRuntimeUiRenderBackend() = default;
    virtual bool submit(const UiScope& scope,
        std::span<const UiDrawCommand> commands) = 0;
};
class IRuntimeUiEventSystem {
public:
    virtual ~IRuntimeUiEventSystem() = default;
    virtual void reset() noexcept = 0;
    virtual bool process(const UiScope& scope, const UiInputFrame& frame,
        std::span<const UiResolvedRect> layout,
        std::vector<UiEvent>& out) = 0;
};

} // namespace sentwin::runtime::ui
