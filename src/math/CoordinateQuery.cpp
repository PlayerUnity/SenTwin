#include "CoordinateQuery.h"
#include "QueryNumeric.h"
#include <algorithm>

namespace sentwin::math {
namespace {
struct PreparedProjection {
    glm::dmat4 view, view_projection, inverse_view_projection;
};

QueryResult<PreparedProjection> invert_projection(const glm::dmat4& vp) {
    if (!detail::finite(vp)) return QueryResult<PreparedProjection>::failed(QueryStatus::InvalidMatrix);
    double scale = 0;
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) scale = std::max(scale, std::abs(vp[c][r]));
    if (!(scale > 0)) return QueryResult<PreparedProjection>::failed(QueryStatus::SingularMatrix);
    const auto matrix = vp / scale;
    const auto determinant = glm::determinant(matrix);
    if (!std::isfinite(determinant) || determinant == 0)
        return QueryResult<PreparedProjection>::failed(QueryStatus::SingularMatrix);
    const auto inverse = glm::inverse(matrix) / scale;
    if (!detail::finite(inverse)) return QueryResult<PreparedProjection>::failed(QueryStatus::SingularMatrix);
    const auto residual = vp * inverse - glm::dmat4(1);
    double error = 0, matrix_norm = 0, inverse_norm = 0;
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) {
            error = std::max(error, std::abs(residual[c][r]));
            matrix_norm = std::max(matrix_norm, std::abs(vp[c][r]));
            inverse_norm = std::max(inverse_norm, std::abs(inverse[c][r]));
        }
    if (!detail::finite(residual) || error > 1e-10 * std::max(1.0, matrix_norm * inverse_norm))
        return QueryResult<PreparedProjection>::failed(QueryStatus::SingularMatrix);
    return QueryResult<PreparedProjection>::ok({glm::dmat4(1),vp,inverse});
}

QueryResult<PreparedProjection> prepare(const CameraProjectionView& camera) {
    if (camera.type != ProjectionType::Perspective && camera.type != ProjectionType::Orthographic)
        return QueryResult<PreparedProjection>::failed(QueryStatus::UnsupportedProjection);
    if (camera.depth != DeviceDepthConvention::ForwardZeroToOne &&
        camera.depth != DeviceDepthConvention::ReversedZeroToOne)
        return QueryResult<PreparedProjection>::failed(QueryStatus::UnsupportedDepthConvention);
    const glm::dmat4 view(camera.view), projection(camera.projection);
    if (!detail::finite(view) || !detail::finite(projection))
        return QueryResult<PreparedProjection>::failed(QueryStatus::InvalidMatrix);
    const double row_scale = std::max({std::abs(projection[0][3]), std::abs(projection[1][3]),
        std::abs(projection[2][3]), std::abs(projection[3][3])});
    const auto zero = [row_scale](double value) { return std::abs(value) <= row_scale * 1e-12; };
    if (row_scale > 0 && (!zero(projection[0][3]) || !zero(projection[1][3]) ||
        (camera.type == ProjectionType::Perspective ?
            zero(projection[2][3]) || !zero(projection[3][3]) :
            !zero(projection[2][3]) || zero(projection[3][3]))))
        return QueryResult<PreparedProjection>::failed(QueryStatus::UnsupportedProjection);

    const auto vp = projection * view;
    const auto prepared = invert_projection(vp);
    if (!prepared) return prepared;
    const auto& inverse = prepared.value->inverse_view_projection;
    // Refuse mislabeled depth ordering rather than returning a unit ray that
    // points backwards. This uses the supplied matrices, never configured n/f.
    const auto near = detail::divide(inverse, {0, 0,
        camera.depth == DeviceDepthConvention::ForwardZeroToOne ? 0.0 : 1.0, 1});
    const auto interior = detail::divide(inverse, {0, 0, .5, 1});
    if (!near || !interior)
        return QueryResult<PreparedProjection>::failed(QueryStatus::UnsupportedDepthConvention);
    const auto view_near = detail::divide(view, glm::dvec4(*near, 1));
    const auto view_interior = detail::divide(view, glm::dvec4(*interior, 1));
    if (!view_near || !view_interior || !(view_interior->z < view_near->z))
        return QueryResult<PreparedProjection>::failed(QueryStatus::UnsupportedDepthConvention);
    return QueryResult<PreparedProjection>::ok({view, vp, inverse});
}

QueryResult<glm::dvec3> unproject(const glm::dmat4& inverse, ViewportPoint point, DeviceDepth01 depth) {
    if (!detail::finite(point.value)) return QueryResult<glm::dvec3>::failed(QueryStatus::InvalidArgument);
    if (!std::isfinite(depth.value) || depth.value < 0 || depth.value > 1)
        return QueryResult<glm::dvec3>::failed(QueryStatus::InvalidDepth);
    const auto world = detail::divide(inverse,
        glm::dvec4(glm::dvec2(point.value) * 2.0 - 1.0, depth.value, 1));
    if (!world) return QueryResult<glm::dvec3>::failed(QueryStatus::PointAtInfinity);
    return QueryResult<glm::dvec3>::ok(*world);
}
} // namespace

QueryResult<PreparedCameraProjection> prepare_camera_projection(const CameraProjectionView& camera) {
    const auto result = prepare(camera);
    if (!result) return QueryResult<PreparedCameraProjection>::failed(result.status);
    return QueryResult<PreparedCameraProjection>::ok(PreparedCameraProjection(result.value->view,
        result.value->view_projection, result.value->inverse_view_projection, camera.depth));
}

QueryResult<ViewportProjection> world_to_viewport(const PreparedCameraProjection& camera, glm::vec3 world) {
    if (!detail::finite(world)) return QueryResult<ViewportProjection>::failed(QueryStatus::InvalidArgument);
    const auto input = glm::dvec4(world, 1);
    const auto ndc = detail::divide(camera.view_projection_matrix(), input);
    const auto view = detail::divide(camera.view_matrix(), input);
    if (!ndc || !view) return QueryResult<ViewportProjection>::failed(QueryStatus::PointAtInfinity);
    const auto values = detail::float_vector(glm::dvec3((glm::dvec2(*ndc) + 1.0) * 0.5, ndc->z));
    if (!values) return QueryResult<ViewportProjection>::failed(QueryStatus::UnrepresentableResult);
    return QueryResult<ViewportProjection>::ok({{glm::vec2(*values)}, values->z, view->z < 0,
        ndc->x >= -1 && ndc->x <= 1 && ndc->y >= -1 && ndc->y <= 1, ndc->z >= 0 && ndc->z <= 1});
}

QueryResult<glm::vec3> viewport_to_world(const PreparedCameraProjection& camera, ViewportPoint point, DeviceDepth01 depth) {
    const auto world = unproject(camera.inverse_view_projection_matrix(), point, depth);
    if (!world) return QueryResult<glm::vec3>::failed(world.status);
    const auto value = detail::float_vector(*world.value);
    return value ? QueryResult<glm::vec3>::ok(*value) : QueryResult<glm::vec3>::failed(QueryStatus::UnrepresentableResult);
}

QueryResult<ScreenProjection> world_to_screen(const PreparedCameraProjection& camera, const ScreenViewportRect& image, glm::vec3 world) {
    const auto projected = world_to_viewport(camera, world);
    if (!projected) return QueryResult<ScreenProjection>::failed(projected.status);
    const auto screen = viewport_to_screen(image, projected.value->point);
    if (!screen) return QueryResult<ScreenProjection>::failed(screen.status);
    const auto& p = *projected.value;
    return QueryResult<ScreenProjection>::ok({*screen.value, p.device_depth, p.in_front, p.inside_image, p.inside_depth});
}

QueryResult<glm::vec3> screen_to_world(const PreparedCameraProjection& camera, const ScreenViewportRect& image,
    ScreenPoint point, DeviceDepth01 depth) {
    const auto viewport = screen_to_viewport(image, point);
    if (!viewport) return QueryResult<glm::vec3>::failed(viewport.status);
    return viewport_to_world(camera, viewport.value->point, depth);
}

namespace {
QueryResult<Ray> make_ray(const glm::dmat4& inverse, ViewportPoint point, DeviceDepthConvention depth) {
    const auto near = unproject(inverse, point,
        {depth == DeviceDepthConvention::ForwardZeroToOne ? 0.0f : 1.0f});
    if (!near) return QueryResult<Ray>::failed(near.status);
    const auto interior = unproject(inverse, point, {0.5f});
    if (!interior) return QueryResult<Ray>::failed(interior.status);
    const auto delta = *interior.value - *near.value;
    const auto magnitude = detail::length(delta);
    if (!(magnitude > 0) || !std::isfinite(magnitude)) return QueryResult<Ray>::failed(QueryStatus::DegenerateRay);
    const auto origin = detail::float_vector(*near.value);
    if (!origin) return QueryResult<Ray>::failed(QueryStatus::UnrepresentableResult);
    return QueryResult<Ray>::ok({*origin, glm::vec3(delta / magnitude)});
}

} // namespace

QueryResult<Ray> viewport_ray(const CameraProjectionView& camera, ViewportPoint point) {
    const auto prepared = prepare_camera_projection(camera);
    return prepared ? viewport_ray(*prepared.value, point) : QueryResult<Ray>::failed(prepared.status);
}
QueryResult<Ray> viewport_ray(const PreparedCameraProjection& camera, ViewportPoint point) {
    return make_ray(camera.inverse_view_projection_matrix(), point, camera.depth_convention());
}
QueryResult<Ray> viewport_ray_from_view_projection(const glm::mat4& vp, ViewportPoint point, DeviceDepthConvention depth) {
    if (depth != DeviceDepthConvention::ForwardZeroToOne && depth != DeviceDepthConvention::ReversedZeroToOne)
        return QueryResult<Ray>::failed(QueryStatus::UnsupportedDepthConvention);
    const auto prepared = invert_projection(glm::dmat4(vp));
    return prepared ? make_ray(prepared.value->inverse_view_projection, point, depth) : QueryResult<Ray>::failed(prepared.status);
}

QueryResult<Ray> screen_ray(const CameraProjectionView& camera, const ScreenViewportRect& image, ScreenPoint point) {
    const auto viewport = screen_to_viewport(image, point);
    if (!viewport) return QueryResult<Ray>::failed(viewport.status);
    return viewport_ray(camera, viewport.value->point);
}

QueryResult<Ray> screen_ray(const PreparedCameraProjection& camera, const ScreenViewportRect& image, ScreenPoint point) {
    const auto viewport = screen_to_viewport(image, point);
    return viewport ? viewport_ray(camera, viewport.value->point) : QueryResult<Ray>::failed(viewport.status);
}
QueryResult<ViewportProjection> world_to_viewport(const CameraProjectionView& camera, glm::vec3 world) {
    const auto prepared = prepare_camera_projection(camera);
    return prepared ? world_to_viewport(*prepared.value,world) : QueryResult<ViewportProjection>::failed(prepared.status);
}
QueryResult<glm::vec3> viewport_to_world(const CameraProjectionView& camera, ViewportPoint point, DeviceDepth01 depth) {
    const auto prepared = prepare_camera_projection(camera);
    return prepared ? viewport_to_world(*prepared.value,point,depth) : QueryResult<glm::vec3>::failed(prepared.status);
}
QueryResult<ScreenProjection> world_to_screen(const CameraProjectionView& camera, const ScreenViewportRect& image, glm::vec3 world) {
    const auto prepared = prepare_camera_projection(camera);
    return prepared ? world_to_screen(*prepared.value,image,world) : QueryResult<ScreenProjection>::failed(prepared.status);
}
QueryResult<glm::vec3> screen_to_world(const CameraProjectionView& camera, const ScreenViewportRect& image, ScreenPoint point, DeviceDepth01 depth) {
    const auto prepared = prepare_camera_projection(camera);
    return prepared ? screen_to_world(*prepared.value,image,point,depth) : QueryResult<glm::vec3>::failed(prepared.status);
}

} // namespace sentwin::math
