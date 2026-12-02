#pragma once

#include "Ray.h"
#include "ScreenMapping.h"
#include <glm/mat4x4.hpp>

namespace sentwin::math {

enum class ProjectionType { Perspective, Orthographic };
enum class DeviceDepthConvention { ForwardZeroToOne, ReversedZeroToOne };
// Explicit nonlinear clip.z/clip.w in [0,1], never camera-space/world distance.
// No GPU depth readback is performed; caller must supply this extra constraint.
struct DeviceDepth01 { float value; };

// Call-scoped borrow of the existing GLM matrices, never a Camera/Scene owner or
// a second matrix cache. Matrices must outlive the call; do not retain this view.
// RH View front is -Z. Projection already contains the Vulkan Y flip; clip XY
// (-1,-1) maps to the top-left. Device depth is clip.z/clip.w, not view distance.
struct CameraProjectionView {
    const glm::mat4& view;
    const glm::mat4& projection;
    ProjectionType type = ProjectionType::Perspective;
    DeviceDepthConvention depth = DeviceDepthConvention::ForwardZeroToOne;
};

// Immutable, validated derived math for a synchronous query batch. This is not
// a camera authority or permission to access a Scene. Rebuild when source V/P
// changes; a batch value deliberately continues to describe its captured data.
class PreparedCameraProjection {
public:
    const glm::dmat4& view_matrix() const noexcept { return view_; }
    const glm::dmat4& view_projection_matrix() const noexcept { return view_projection_; }
    const glm::dmat4& inverse_view_projection_matrix() const noexcept { return inverse_view_projection_; }
    DeviceDepthConvention depth_convention() const noexcept { return depth_; }
private:
    friend QueryResult<PreparedCameraProjection> prepare_camera_projection(const CameraProjectionView&);
    PreparedCameraProjection(glm::dmat4 view, glm::dmat4 vp, glm::dmat4 inverse, DeviceDepthConvention depth)
        : view_(view), view_projection_(vp), inverse_view_projection_(inverse), depth_(depth) {}
    glm::dmat4 view_, view_projection_, inverse_view_projection_;
    DeviceDepthConvention depth_;
};
QueryResult<PreparedCameraProjection> prepare_camera_projection(const CameraProjectionView&);

struct ViewportProjection {
    ViewportPoint point;
    float device_depth = 0; // May be outside [0,1]; no implicit clamp/remap.
    bool in_front = false;
    bool inside_image = false;
    bool inside_depth = false;
    bool inside_frustum() const { return in_front && inside_image && inside_depth; }
};
struct ScreenProjection {
    ScreenPoint point;
    float device_depth = 0;
    bool in_front = false, inside_image = false, inside_depth = false;
    bool inside_frustum() const { return in_front && inside_image && inside_depth; }
};

// A finite behind-camera/off-screen projection is mathematically successful;
// classification is independent. w=0/infinite or invalid results have no value.
QueryResult<ViewportProjection> world_to_viewport(const CameraProjectionView&, glm::vec3 world);
QueryResult<glm::vec3> viewport_to_world(const CameraProjectionView&, ViewportPoint, DeviceDepth01);
QueryResult<ScreenProjection> world_to_screen(const CameraProjectionView&, const ScreenViewportRect&, glm::vec3);
QueryResult<glm::vec3> screen_to_world(const CameraProjectionView&, const ScreenViewportRect&, ScreenPoint, DeviceDepth01);

// Origin is the effective near device plane (0 forward / 1 reversed), not the
// camera position or configured near distance. Direction is unit world-space.
// An interior depth probe avoids requiring a finite far-plane endpoint.
QueryResult<Ray> viewport_ray(const CameraProjectionView&, ViewportPoint);
QueryResult<Ray> screen_ray(const CameraProjectionView&, const ScreenViewportRect&, ScreenPoint);
// Batch overloads never invert a matrix or read a camera/Scene.
QueryResult<ViewportProjection> world_to_viewport(const PreparedCameraProjection&, glm::vec3);
QueryResult<glm::vec3> viewport_to_world(const PreparedCameraProjection&, ViewportPoint, DeviceDepth01);
QueryResult<ScreenProjection> world_to_screen(const PreparedCameraProjection&, const ScreenViewportRect&, glm::vec3);
QueryResult<glm::vec3> screen_to_world(const PreparedCameraProjection&, const ScreenViewportRect&, ScreenPoint, DeviceDepth01);
QueryResult<Ray> viewport_ray(const PreparedCameraProjection&, ViewportPoint);
QueryResult<Ray> screen_ray(const PreparedCameraProjection&, const ScreenViewportRect&, ScreenPoint);
// Compatibility for consumers which already own only P*V. Same device-space
// unprojection, no inferred camera pose/type and no implicit pixel-center shift.
QueryResult<Ray> viewport_ray_from_view_projection(const glm::mat4&, ViewportPoint,
    DeviceDepthConvention = DeviceDepthConvention::ForwardZeroToOne);

} // namespace sentwin::math
