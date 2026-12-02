#include "HiZOcclusionController.h"

#include <algorithm>
#include <cmath>

namespace sentwin::rhi::vulkan {

HiZOcclusionDecision HiZOcclusionController::begin_frame(
    const HiZOcclusionFrameInput& input) {
    HiZOcclusionDecision decision;
    float matrix_delta = 0.0f;
    for (int column = 0; column < 4; ++column)
        for (int row = 0; row < 4; ++row)
            matrix_delta = std::max(
                matrix_delta,
                std::abs(
                    input.view_projection[column][row] -
                    view_projection_[column][row]));
    const bool first_frame = !initialized_;
    const bool resized =
        initialized_ &&
        (input.width != width_ || input.height != height_);
    const bool scene_changed =
        initialized_ && input.scene_generation != scene_generation_;
    const bool content_changed =
        initialized_ &&
        input.render_content_signature != render_content_signature_;
    const bool rapid_camera_motion =
        initialized_ &&
        (glm::length(input.camera_position - camera_position_) > 1.0f ||
         matrix_delta > 0.35f);
    const bool unsafe =
        first_frame || resized || scene_changed || content_changed ||
        rapid_camera_motion || input.model_loading;
    if (unsafe) {
        disable_frames_ = kSafetyFrames;
        decision.invalidate_depth = true;
        decision.reset_confirmation = true;
    }
    if (cooldown_frames_ > 0) --cooldown_frames_;

    decision.enabled =
        input.requested && !unsafe && disable_frames_ == 0 &&
        depth_written_ && input.depth_history_valid &&
        input.candidate_count >= kCandidateThreshold &&
        cooldown_frames_ == 0;

    initialized_ = true;
    width_ = input.width;
    height_ = input.height;
    scene_generation_ = input.scene_generation;
    render_content_signature_ = input.render_content_signature;
    camera_position_ = input.camera_position;
    view_projection_ = input.view_projection;
    return decision;
}

void HiZOcclusionController::report_performance(
    uint64_t candidates,
    uint64_t visible,
    double total_cost_milliseconds) {
    if (candidates == 0) return;
    const uint64_t clamped_visible =
        std::min(candidates, visible);
    last_occlusion_ratio_ =
        static_cast<double>(candidates - clamped_visible) /
        static_cast<double>(candidates);
    has_performance_history_ = true;
    low_benefit_frames_ =
        last_occlusion_ratio_ < 0.05
        ? low_benefit_frames_ + 1 : 0;
    const double estimated_saved_milliseconds =
        static_cast<double>(candidates - clamped_visible) * 0.002;
    expensive_frames_ =
        total_cost_milliseconds >
            estimated_saved_milliseconds
        ? expensive_frames_ + 1 : 0;
    if (low_benefit_frames_ >= 30 || expensive_frames_ >= 10) {
        cooldown_frames_ = 120;
        low_benefit_frames_ = 0;
        expensive_frames_ = 0;
    }
}

void HiZOcclusionController::end_frame(bool depth_written) {
    depth_written_ = depth_written;
    if (depth_written && disable_frames_ > 0) --disable_frames_;
}

void HiZOcclusionController::reset() {
    *this = {};
}

} // namespace sentwin::rhi::vulkan
