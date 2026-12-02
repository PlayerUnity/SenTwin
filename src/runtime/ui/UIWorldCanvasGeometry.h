#pragma once
#include "UIRectLayout.h"
#include "../../math/GeometryQuery.h"
#include "../../assets/core/AssetBounds.h"
#include <array>
#include <optional>

namespace sentwin::runtime::ui {
enum class UiCanvasGeometryStatus : std::uint8_t {
    Ready, InvalidScope, TargetMissing, InvalidData, UnsupportedNesting,
    TransformNotPublished, InvalidMatrix, SingularMatrix, Unrepresentable
};
// Derived values only. CanvasLocal means logical UI coordinates (X right/Y down).
// Not an authorization handle: consumers must revalidate Scope/target before use.
struct UiCanvasWorldGeometry {
    UiScope scope;
    GameObjectId canvas_id;
    std::uint64_t scene_lifetime = 0, transform_generation = 0, layout_generation = 0;
    UiCanvasRenderMode render_mode = UiCanvasRenderMode::WorldSpace;
    glm::mat4 canvas_local_to_world{1}, world_to_canvas_local{1};
    UiCalculatedRect logical_region;
    math::Plane plane; // Unit front normal; local object +Z, including mirrored winding.
    Aabb bounds;
    std::array<glm::vec3,4> corners;
    bool visible = false;
    bool front_face_only = true;
    bool geometry_interactable = false; // Geometry only, not visibility/Pointer authorization.
    bool mirrored = false;
};
struct UiCanvasGeometryResult {
    UiCanvasGeometryStatus status = UiCanvasGeometryStatus::InvalidData;
    std::optional<UiCanvasWorldGeometry> value;
    explicit operator bool() const { return status == UiCanvasGeometryStatus::Ready && value.has_value(); }
};
UiCanvasGeometryResult build_world_canvas_geometry(const UiCanvasData&, const glm::mat4& object_world,
    const UiScope&, const GameObjectId&, std::uint64_t scene_lifetime,
    std::uint64_t transform_generation, std::uint64_t layout_generation, bool active_in_hierarchy);
}
