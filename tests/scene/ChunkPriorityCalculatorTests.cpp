#include "../../src/scene/ChunkPriorityCalculator.h"
#include "../../src/scene/ChunkPriorityGeometryCache.h"

#include <glm/gtc/matrix_transform.hpp>
#include <iostream>

namespace {

bool require(bool value, const char* message) {
    if (!value) std::cerr << message << '\n';
    return value;
}

ChunkPriorityView view(
    glm::vec3 position,
    glm::vec3 target,
    uint32_t width = 1000,
    uint32_t height = 1000) {
    ChunkPriorityView result;
    result.camera_position = position;
    result.viewport_width = width;
    result.viewport_height = height;
    result.view_projection =
        glm::perspective(
            glm::radians(60.0f),
            static_cast<float>(width) /
                static_cast<float>(height),
            0.1f, 1000.0f) *
        glm::lookAt(
            position, target, glm::vec3(0, 1, 0));
    return result;
}

ChunkPriorityCandidate candidate(glm::vec3 center) {
    ChunkPriorityCandidate result;
    result.world_bounds = {
        center - glm::vec3(0.5f),
        center + glm::vec3(0.5f)};
    result.current_frame = 100;
    result.last_visible_frame = 95;
    result.load_requested_frame = 80;
    result.lod_geometric_errors = {0.0f, 0.01f, 0.05f};
    return result;
}

} // namespace

int main() {
    bool passed = true;
    ChunkPriorityCalculator calculator;
    ChunkPriorityView disabled;
    disabled.enabled = false;
    const auto fixed_view = view({0, 0, 0}, {0, 0, -1});

    auto near_chunk = candidate({0, 0, -5});
    near_chunk.selected = true;
    const auto near_result =
        calculator.calculate(near_chunk, fixed_view, disabled);
    auto far_chunk = candidate({0, 0, -50});
    const auto far_result =
        calculator.calculate(far_chunk, fixed_view, disabled);
    passed &= require(
        near_result.demanded && near_result.scene_visible &&
        near_result.priority > far_result.priority &&
        near_result.projected_area_pixels >
            far_result.projected_area_pixels,
        "Fixed camera priority did not favor the near selected Chunk");

    auto motion_chunk = candidate({9, 0, -10});
    ChunkPriorityView slow_view = fixed_view;
    slow_view.base_margin_ratio = 0.0f;
    const auto slow_result =
        calculator.calculate(motion_chunk, slow_view, disabled);
    ChunkPriorityView fast_view = slow_view;
    fast_view.camera_velocity = {30, 0, 0};
    fast_view.fast_motion_threshold = 10.0f;
    fast_view.fast_motion_margin_seconds = 0.2f;
    const auto fast_result =
        calculator.calculate(motion_chunk, fast_view, disabled);
    passed &= require(
        !slow_result.demanded && fast_result.demanded &&
        fast_result.margin_prefetch &&
        fast_result.target_lod ==
            motion_chunk.lod_geometric_errors.size() - 1,
        "Fast camera motion did not expand the prefetch range");

    auto resize_chunk = candidate({0, 0, -20});
    const auto small_window = calculator.calculate(
        resize_chunk,
        view({0, 0, 0}, {0, 0, -1}, 400, 300),
        disabled);
    const auto large_window = calculator.calculate(
        resize_chunk,
        view({0, 0, 0}, {0, 0, -1}, 1600, 1200),
        disabled);
    passed &= require(
        large_window.projected_area_pixels >
            small_window.projected_area_pixels &&
        large_window.target_lod <= small_window.target_lod,
        "Window resize did not update projected area or LOD demand");

    auto edge_chunk = candidate({6.8f, 0, -10});
    ChunkPriorityView no_margin = fixed_view;
    no_margin.base_margin_ratio = 0.0f;
    ChunkPriorityView margin = no_margin;
    margin.base_margin_ratio = 2.0f;
    const auto outside =
        calculator.calculate(edge_chunk, no_margin, disabled);
    const auto prefetched =
        calculator.calculate(edge_chunk, margin, disabled);
    passed &= require(
        !outside.demanded && prefetched.demanded &&
        prefetched.margin_prefetch,
        "Frustum-edge preload Margin did not retain the Chunk");

    const auto scene = view({0, 0, 0}, {0, 0, -1});
    const auto game = view({0, 0, -20}, {0, 0, -1});
    auto union_chunk = candidate({0, 0, -10});
    const auto union_result =
        calculator.calculate(union_chunk, scene, game);
    passed &= require(
        union_result.demanded &&
        union_result.scene_visible &&
        union_result.game_visible,
        "Scene View and Game View demand was not combined");

    union_chunk.active = false;
    passed &= require(
        !calculator.calculate(
             union_chunk, scene, game).demanded,
        "Inactive object generated a Chunk demand");

    ChunkPriorityGeometryCache geometry_cache;
    ChunkPriorityGeometryKey key{1, 2, 3, 4};
    unsigned builds = 0;
    const auto build = [&] {
        ++builds;
        return calculator.calculate_geometry(near_chunk,
            calculator.prepare_view(fixed_view), calculator.prepare_view(disabled));
    };
    passed &= require(!geometry_cache.begin(key), "Cold geometry cache hit");
    const auto initial_geometry = geometry_cache.resolve(0, build);
    geometry_cache.finish(1);
    const auto first_priority = calculator.apply_history(near_chunk, initial_geometry);
    near_chunk.current_frame += 10;
    passed &= require(geometry_cache.begin(key), "Stationary geometry was invalidated by time");
    const auto reused_geometry = geometry_cache.resolve(0, build);
    geometry_cache.finish(1);
    const auto next_priority = calculator.apply_history(near_chunk, reused_geometry);
    const auto fresh_priority = calculator.calculate(near_chunk, fixed_view, disabled);
    passed &= require(builds == 1 && next_priority.priority == fresh_priority.priority &&
        next_priority.priority != first_priority.priority,
        "Cached geometry froze load age/recent history or changed priority math");
    near_chunk.selected = false;
    passed &= require(calculator.apply_history(near_chunk, reused_geometry).priority ==
        calculator.calculate(near_chunk, fixed_view, disabled).priority,
        "Selection incorrectly reused old priority");
    near_chunk.active = false;
    passed &= require(!calculator.apply_history(near_chunk, reused_geometry).demanded,
        "Inactive object retained cached demand");
    for (int reason = 0; reason < 5; ++reason) {
        auto changed = key;
        if (reason == 0) ++changed.membership; // delete/undo/replacement/project
        if (reason == 1) ++changed.camera; // motion/near view/resize
        if (reason == 2) ++changed.transform; // object/parent bounds
        if (reason == 3) ++changed.lod_metadata; // generation/reimport
        if (reason == 4) ++changed.viewport; // independent resize/hidden view
        passed &= require(!geometry_cache.begin(changed), "Dependency change reused stale geometry");
        geometry_cache.resolve(0, build);
        geometry_cache.finish(1);
        geometry_cache.begin(key);
        geometry_cache.resolve(0, build);
        geometry_cache.finish(1);
    }
    geometry_cache.reset();
    passed &= require(!geometry_cache.begin(key), "Scene/project reset retained geometry");
    geometry_cache.resolve(0, build);
    geometry_cache.finish(0);
    passed &= require(!geometry_cache.valid(), "Incomplete binding traversal published valid cache");

    return passed ? 0 : 1;
}
