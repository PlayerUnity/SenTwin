#include "ChunkPriorityCalculator.h"

#include "Frustum.h"
#include "../core/FrameDiagnostics.h"

namespace fd = sentwin::core::diagnostics;

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

ChunkPriorityCalculator::ChunkPriorityCalculator(
    ChunkPriorityWeights weights)
    : weights_(weights) {}

PreparedChunkPriorityView ChunkPriorityCalculator::prepare_view(
    const ChunkPriorityView& view) const {
    PreparedChunkPriorityView result;
    result.view = view;
    if (view.enabled && view.viewport_width && view.viewport_height) {
        fd::Scope profile(fd::Stage::PriorityFrustum);
        fd::count(fd::Counter::PriorityFrustumBuild);
        result.frustum = Frustum::from_view_projection(view.view_projection);
    }
    return result;
}

ChunkPriorityCalculator::ViewResult
ChunkPriorityCalculator::evaluate_view(
    const ChunkPriorityCandidate& chunk,
    const PreparedChunkPriorityView& prepared) const {
    const ChunkPriorityView& view = prepared.view;
    ViewResult result;
    if (!view.enabled || view.viewport_width == 0 ||
        view.viewport_height == 0 || !chunk.world_bounds.valid())
        return result;
    fd::Scope frustum_profile(fd::Stage::PriorityFrustum);
    const Frustum& frustum = prepared.frustum;
    result.visible = frustum.intersects(chunk.world_bounds);
    const float speed = glm::length(view.camera_velocity);
    const float base_margin =
        glm::length(chunk.world_bounds.extent()) *
        std::max(0.0f, view.base_margin_ratio);
    const float motion_margin =
        speed >= view.fast_motion_threshold
            ? speed * std::max(
                  0.0f, view.fast_motion_margin_seconds)
            : 0.0f;
    Aabb expanded = chunk.world_bounds;
    const glm::vec3 margin(base_margin + motion_margin);
    expanded.min -= margin;
    expanded.max += margin;
    result.margin_visible =
        !result.visible && frustum.intersects(expanded);
    frustum_profile.finish();
    if (!result.visible && !result.margin_visible) return result;

    fd::Scope projection_profile(fd::Stage::PriorityProjection);

    result.distance = std::max(
        glm::length(
            chunk.world_bounds.center() - view.camera_position),
        0.001f);
    const std::array<glm::vec3, 8> corners{{
        {chunk.world_bounds.min.x, chunk.world_bounds.min.y,
         chunk.world_bounds.min.z},
        {chunk.world_bounds.max.x, chunk.world_bounds.min.y,
         chunk.world_bounds.min.z},
        {chunk.world_bounds.min.x, chunk.world_bounds.max.y,
         chunk.world_bounds.min.z},
        {chunk.world_bounds.max.x, chunk.world_bounds.max.y,
         chunk.world_bounds.min.z},
        {chunk.world_bounds.min.x, chunk.world_bounds.min.y,
         chunk.world_bounds.max.z},
        {chunk.world_bounds.max.x, chunk.world_bounds.min.y,
         chunk.world_bounds.max.z},
        {chunk.world_bounds.min.x, chunk.world_bounds.max.y,
         chunk.world_bounds.max.z},
        {chunk.world_bounds.max.x, chunk.world_bounds.max.y,
         chunk.world_bounds.max.z},
    }};
    glm::vec2 minimum(1.0f);
    glm::vec2 maximum(-1.0f);
    bool projected = false;
    for (const glm::vec3& corner : corners) {
        const glm::vec4 clip =
            view.view_projection * glm::vec4(corner, 1.0f);
        if (clip.w <= 1.0e-5f) continue;
        const glm::vec2 ndc = glm::vec2(clip) / clip.w;
        minimum = glm::min(minimum, ndc);
        maximum = glm::max(maximum, ndc);
        projected = true;
    }
    if (projected) {
        minimum = glm::clamp(
            minimum, glm::vec2(-1.0f), glm::vec2(1.0f));
        maximum = glm::clamp(
            maximum, glm::vec2(-1.0f), glm::vec2(1.0f));
        const glm::vec2 pixels =
            glm::max(maximum - minimum, glm::vec2(0.0f)) *
            0.5f *
            glm::vec2(
                static_cast<float>(view.viewport_width),
                static_cast<float>(view.viewport_height));
        result.projected_area_pixels = pixels.x * pixels.y;
    }
    result.target_lod = 0;
    for (uint32_t lod = 1;
         lod < chunk.lod_geometric_errors.size();
         ++lod) {
        const float projected_error =
            chunk.lod_geometric_errors[lod] *
            static_cast<float>(view.viewport_height) /
            result.distance;
        if (projected_error <= weights_.lod_error_pixels)
            result.target_lod = lod;
    }
    if (speed >= view.fast_motion_threshold &&
        !chunk.lod_geometric_errors.empty()) {
        result.target_lod = static_cast<uint32_t>(
            chunk.lod_geometric_errors.size() - 1);
    }
    return result;
}

ChunkPriorityResult ChunkPriorityCalculator::calculate(
    const ChunkPriorityCandidate& chunk,
    const ChunkPriorityView& scene_view,
    const ChunkPriorityView& game_view) const {
    return apply_history(chunk, calculate_geometry(chunk,
        prepare_view(scene_view), prepare_view(game_view)));
}

ChunkPriorityResult ChunkPriorityCalculator::calculate_geometry(
    const ChunkPriorityCandidate& chunk,
    const PreparedChunkPriorityView& scene_view,
    const PreparedChunkPriorityView& game_view) const {
    ChunkPriorityResult result;
    fd::count(fd::Counter::DemandPriorityEvaluate);
    if (!chunk.active || !chunk.world_bounds.valid()) return result;
    const ViewResult scene = evaluate_view(chunk, scene_view);
    const ViewResult game = evaluate_view(chunk, game_view);
    result.scene_visible = scene.visible;
    result.game_visible = game.visible;
    result.margin_prefetch =
        scene.margin_visible || game.margin_visible;
    result.demanded = scene.visible || game.visible ||
        result.margin_prefetch;
    if (!result.demanded) return result;
    result.distance = std::min(
        scene.visible || scene.margin_visible
            ? scene.distance
            : std::numeric_limits<float>::max(),
        game.visible || game.margin_visible
            ? game.distance
            : std::numeric_limits<float>::max());
    result.projected_area_pixels = std::max(
        scene.projected_area_pixels,
        game.projected_area_pixels);
    if (scene.visible || scene.margin_visible)
        result.target_lod = scene.target_lod;
    if (game.visible || game.margin_visible)
        result.target_lod = (scene.visible || scene.margin_visible)
            ? std::min(result.target_lod, game.target_lod)
            : game.target_lod;

    const float lod_cost =
        result.target_lod <
                chunk.lod_geometric_errors.size()
            ? chunk.lod_geometric_errors[result.target_lod]
            : 0.0f;
    result.geometric_lod_cost = lod_cost;
    return result;
}

ChunkPriorityResult ChunkPriorityCalculator::apply_history(
    const ChunkPriorityCandidate& chunk,
    ChunkPriorityResult result) const {
    fd::Scope history_profile(fd::Stage::PriorityHistory);
    if (!chunk.active || !result.demanded) return {};
    const uint64_t frames_since_visible =
        chunk.current_frame >= chunk.last_visible_frame
            ? chunk.current_frame - chunk.last_visible_frame
            : 0;
    const float recent_factor = std::max(
        0.0f,
        1.0f - static_cast<float>(frames_since_visible) /
            std::max(weights_.recent_frame_window, 1.0f));
    const uint64_t load_age =
        chunk.load_requested_frame > 0 &&
        chunk.current_frame >= chunk.load_requested_frame
            ? chunk.current_frame - chunk.load_requested_frame
            : 0;
    const float visibility_weight = result.scene_visible || result.game_visible
        ? weights_.visible : weights_.margin_visible;
    result.priority = visibility_weight +
        result.projected_area_pixels * weights_.screen_area +
        (chunk.selected ? weights_.selected : 0.0f) +
        recent_factor * weights_.recent +
        static_cast<float>(load_age) * weights_.loading_age -
        result.distance * weights_.distance -
        result.geometric_lod_cost * weights_.lod_cost;
    return result;
}
