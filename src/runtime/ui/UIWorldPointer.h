#pragma once
#include "RuntimeUIPointerEventSystem.h"
#include "UIWorldCanvasGeometry.h"
#include "../../math/CoordinateQuery.h"

namespace sentwin::runtime::ui {
// Cached values, no Scene/Component/Physics pointers. Commands are grouped once
// per Canvas; a pointer query intersects one plane, not each graphic in 3D.
struct UiPointerCanvas {
    GameObjectId id;
    UiCanvasData config;
    std::optional<UiCanvasWorldGeometry> geometry;
    std::vector<UIDrawCommand> commands;
};
struct UiColliderOcclusion {
    bool available = false; // Never interpret unavailable as an unobstructed ray.
    std::optional<float> nearest_distance;
};
struct UiCanvasPointerSample {
    GameObjectId canvas;
    std::optional<UiVec2> local;
    bool available = false;
    float view_depth = 0;
    std::optional<float> distance;
};
// Synchronous borrow of cached Canvas values and an existing prepared camera.
// Do not retain this frame or its borrowed spans beyond the input dispatch.
struct UiPointerProjectionFrame {
    UIPointerScope scope;
    UiVec2 extent{}, pixel{};
    const math::PreparedCameraProjection* camera = nullptr;
    std::span<const UiPointerCanvas> canvases;
    std::vector<UiCanvasPointerSample> samples;
    std::vector<UiPointerTarget> targets;
    std::optional<math::Ray> ray;
    UiResolvedPointer resolved;
    float maximum_distance = 0;
    void prepare(const UIPointerScope&, std::span<const UiPointerCanvas>, UiVec2 output,
        UiVec2 pointer, const math::PreparedCameraProjection*);
    void resolve(UiColliderOcclusion);
    std::optional<UiVec2> point_for(const GameObjectId& object) const;
    bool available(const GameObjectId& object) const;
    std::optional<UiCalculatedRect> project_rect(const GameObjectId& object,
        UiCalculatedRect rect,const UiTransform2D&) const;
};
}
