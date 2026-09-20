#include "../../src/scene/LodResidencyController.h"

#include <iostream>

namespace {

bool require(bool value, const char* message) {
    if (!value) std::cerr << message << '\n';
    return value;
}

LodSelectionInput input(
    std::string key,
    uint64_t frame,
    float distance,
    float viewport_height = 1000.0f) {
    LodSelectionInput value;
    value.consumer_key = std::move(key);
    value.frame = frame;
    value.distance = distance;
    value.viewport_height = viewport_height;
    value.geometric_errors = {0.0f, 0.5f, 2.0f};
    value.resident = {true, true, true};
    value.failed = {false, false, false};
    return value;
}

} // namespace

int main() {
    bool passed = true;
    LodSelectionPolicy policy;
    policy.minimum_hold_frames = 5;
    LodResidencyController controller(policy);

    const uint64_t initial_generation = controller.generation();
    auto near = controller.select(input("camera", 0, 100.0f));
    passed &= require(
        near.draw_lod == 0 && near.drawable,
        "Near camera did not select high-detail LOD");
    passed &= require(
        controller.generation() > initial_generation,
        "Initializing a drawable LOD did not advance LOD Generation");
    auto edge = controller.select(input("camera", 5, 1000.0f));
    passed &= require(
        edge.draw_lod == 0,
        "LOD changed inside the coarsening hysteresis band");
    auto far = controller.select(input("camera", 6, 1500.0f));
    const uint64_t switched_generation = controller.generation();
    passed &= require(
        far.draw_lod == 2 && far.switched,
        "Pulling the camera away did not select low-detail LOD");
    auto return_near =
        controller.select(input("camera", 11, 100.0f));
    passed &= require(
        return_near.draw_lod == 0 && return_near.switched,
        "Pulling the camera near did not restore high-detail LOD");
    passed &= require(
        controller.generation() > switched_generation,
        "LOD switch did not invalidate the frame cache Generation");

    auto small_window =
        controller.select(input("resize", 0, 600.0f, 400.0f));
    auto large_window =
        controller.select(input("resize-2", 0, 600.0f, 2000.0f));
    passed &= require(
        small_window.draw_lod > large_window.draw_lod,
        "Window resize did not affect screen-space LOD");

    auto fast_input = input("fast", 0, 50.0f);
    fast_input.camera_speed = 30.0f;
    auto fast = controller.select(fast_input);
    passed &= require(
        fast.draw_lod == 2,
        "Fast camera motion did not prioritize low LOD");

    auto close_surface_input = input("close-surface", 0, 1500.0f);
    close_surface_input.projected_radius_pixels = 180.0f;
    auto close_surface = controller.select(close_surface_input);
    passed &= require(
        close_surface.target_lod == 0 &&
        close_surface.draw_lod == 0,
        "A large on-screen industrial surface did not force exact LOD0");

    auto coarse_surface = input("refine-close-surface", 0, 1500.0f);
    auto coarse_result = controller.select(coarse_surface);
    auto exact_surface = input("refine-close-surface", 5, 1500.0f);
    exact_surface.projected_radius_pixels = 180.0f;
    auto exact_result = controller.select(exact_surface);
    passed &= require(
        coarse_result.draw_lod == 2 &&
        exact_result.draw_lod == 0 && exact_result.switched,
        "Large on-screen geometry remained stuck on a simplified LOD");

    // Scene and Game can view the same Chunk at different distances. Their
    // hysteresis histories must not overwrite each other between draws.
    LodResidencyController two_views(policy);
    auto scene_near = input(
        make_lod_consumer_key(true, "shared", "mesh", 0), 0, 50.0f);
    auto game_far = input(
        make_lod_consumer_key(false, "shared", "mesh", 0), 0, 1500.0f);
    passed &= require(
        scene_near.consumer_key != game_far.consumer_key,
        "Scene and Game generated the same Chunk LOD history key");
    passed &= require(
        two_views.select(scene_near).draw_lod == 0 &&
        two_views.select(game_far).draw_lod == 2,
        "Scene and Game did not initialize independent Chunk LODs");
    for (uint64_t frame = 1; frame <= 20; ++frame) {
        scene_near.frame = frame;
        game_far.frame = frame;
        passed &= require(
            two_views.select(scene_near).draw_lod == 0 &&
            two_views.select(game_far).draw_lod == 2,
            "Scene and Game views changed each other's Chunk LOD");
    }

    auto stable_low =
        controller.select(input("failure", 0, 1500.0f));
    auto failed_high_input = input("failure", 5, 50.0f);
    failed_high_input.resident[0] = false;
    failed_high_input.failed[0] = true;
    auto failed_high = controller.select(failed_high_input);
    passed &= require(
        stable_low.draw_lod == 2 &&
        failed_high.target_lod == 0 &&
        failed_high.draw_lod == 2 &&
        failed_high.target_failed &&
        failed_high.waiting_for_residency,
        "Failed target LOD did not retain the current drawable LOD");

    auto waiting_input = input("waiting", 0, 1500.0f);
    waiting_input.resident = {true, false, false};
    auto waiting = controller.select(waiting_input);
    passed &= require(
        waiting.target_lod == 2 &&
        waiting.draw_lod == 0 &&
        waiting.waiting_for_residency &&
        waiting.drawable,
        "Unavailable target LOD caused the current LOD to disappear");

    const auto& statistics = controller.statistics();
    passed &= require(
        statistics.size() == 3 &&
        statistics[0].draw_count > 0 &&
        statistics[2].requested > 0 &&
        statistics[2].resident > 0,
        "Per-LOD Resident, Requested or Draw statistics are missing");

    controller.select(input("Scene:keep:node:mesh:0", 20, 100.0f));
    controller.select(input("Game:remove:node:mesh:0", 20, 100.0f));
    const size_t states_before_cleanup = controller.state_count();
    controller.retain_game_objects({"keep"});
    passed &= require(
        states_before_cleanup >= 2 &&
        controller.state_count() == 1,
        "LOD histories for removed Model Instances were not cleaned");

    LodDrawItemRegistry draw_items;
    for (uint32_t chunk = 0; chunk < 69; ++chunk) {
        passed &= require(
            draw_items.insert(
                {"vehicle-instance", "vehicle-mesh", chunk},
                chunk % 4) ==
                LodDrawItemInsertResult::Added,
            "A unique Chunk LOD selection was rejected");
    }
    passed &= require(
        draw_items.size() == 69,
        "69 Chunks produced more or fewer than 69 LOD selections");
    passed &= require(
        draw_items.insert(
            {"vehicle-instance", "vehicle-mesh", 12}, 0) !=
            LodDrawItemInsertResult::Added &&
        draw_items.size() == 69,
        "A duplicate Chunk created an additional LOD selection");
    passed &= require(
        draw_items.insert(
            {"vehicle-instance", "vehicle-mesh", 12}, 3) ==
            LodDrawItemInsertResult::DuplicateDifferentLod &&
        draw_items.size() == 69,
        "The same Chunk was allowed to select multiple LODs");

    return passed ? 0 : 1;
}
