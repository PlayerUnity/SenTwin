#include "../../src/rhi/vulkan/HiZOcclusionController.h"

#include <glm/gtc/matrix_transform.hpp>
#include <iostream>

using namespace sentwin::rhi::vulkan;

namespace {

bool require(bool value, const char* message) {
    if (!value) std::cerr << message << '\n';
    return value;
}

HiZOcclusionFrameInput stable_input() {
    HiZOcclusionFrameInput input;
    input.requested = true;
    input.depth_history_valid = true;
    input.width = 1280;
    input.height = 720;
    input.scene_generation = 1;
    input.render_content_signature = 10;
    input.candidate_count = 1000;
    input.camera_position = {0.0f, 0.0f, 5.0f};
    input.view_projection = glm::mat4(1.0f);
    return input;
}

void warm_up(
    HiZOcclusionController& controller,
    const HiZOcclusionFrameInput& input) {
    for (int frame = 0; frame < 4; ++frame) {
        controller.begin_frame(input);
        controller.end_frame(true);
    }
}

} // namespace

int main() {
    bool passed = true;
    const HiZOcclusionFrameInput stable = stable_input();

    HiZOcclusionController first_frame;
    auto decision = first_frame.begin_frame(stable);
    passed &= require(
        !decision.enabled && decision.invalidate_depth,
        "First frame did not disable and invalidate Hi-Z");

    HiZOcclusionController rapid_motion;
    warm_up(rapid_motion, stable);
    auto moved = stable;
    moved.camera_position.x += 2.0f;
    decision = rapid_motion.begin_frame(moved);
    passed &= require(
        !decision.enabled && decision.invalidate_depth &&
            decision.reset_confirmation,
        "Rapid camera motion did not reset Hi-Z history");

    HiZOcclusionController resized;
    warm_up(resized, stable);
    auto new_size = stable;
    new_size.width = 1920;
    decision = resized.begin_frame(new_size);
    passed &= require(
        !decision.enabled && decision.invalidate_depth,
        "Viewport resize did not disable Hi-Z");

    HiZOcclusionController occluder_removed;
    warm_up(occluder_removed, stable);
    auto changed_content = stable;
    changed_content.render_content_signature = 11;
    decision = occluder_removed.begin_frame(changed_content);
    passed &= require(
        !decision.enabled && decision.reset_confirmation,
        "Occluder removal did not reset confirmation history");

    HiZOcclusionController scene_switch;
    warm_up(scene_switch, stable);
    auto switched = stable;
    switched.scene_generation = 2;
    decision = scene_switch.begin_frame(switched);
    passed &= require(
        !decision.enabled && decision.invalidate_depth,
        "Scene switch did not invalidate Hi-Z");

    HiZOcclusionController model_reload;
    warm_up(model_reload, stable);
    auto loading = stable;
    loading.model_loading = true;
    decision = model_reload.begin_frame(loading);
    passed &= require(
        !decision.enabled && decision.reset_confirmation,
        "Model reload did not disable Hi-Z");
    loading.model_loading = false;
    loading.render_content_signature = 12;
    decision = model_reload.begin_frame(loading);
    passed &= require(
        !decision.enabled && decision.reset_confirmation,
        "Newly loaded Model did not reset Hi-Z history");

    HiZOcclusionController invalid_depth;
    warm_up(invalid_depth, stable);
    auto no_depth = stable;
    no_depth.depth_history_valid = false;
    decision = invalid_depth.begin_frame(no_depth);
    passed &= require(
        !decision.enabled,
        "Invalid depth history incorrectly enabled Hi-Z");

    HiZOcclusionController stable_controller;
    warm_up(stable_controller, stable);
    decision = stable_controller.begin_frame(stable);
    passed &= require(
        decision.enabled,
        "Stable history did not eventually enable Hi-Z");

    HiZOcclusionController small_workload;
    auto too_few = stable;
    too_few.candidate_count = 128;
    warm_up(small_workload, too_few);
    decision = small_workload.begin_frame(too_few);
    passed &= require(
        !decision.enabled,
        "Small workload incorrectly enabled Hi-Z");

    HiZOcclusionController low_benefit;
    warm_up(low_benefit, stable);
    for (int frame = 0; frame < 30; ++frame)
        low_benefit.report_performance(1000, 990, 0.01);
    decision = low_benefit.begin_frame(stable);
    passed &= require(
        !decision.enabled,
        "Low occlusion benefit did not enter cooldown");

    HiZOcclusionController expensive;
    warm_up(expensive, stable);
    for (int frame = 0; frame < 10; ++frame)
        expensive.report_performance(1000, 500, 10.0);
    decision = expensive.begin_frame(stable);
    passed &= require(
        !decision.enabled,
        "Expensive Hi-Z did not enter cooldown");

    return passed ? 0 : 1;
}
