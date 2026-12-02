#pragma once

#include <glm/glm.hpp>

#include <cstdint>

namespace sentwin::rhi::vulkan {

struct HiZOcclusionFrameInput {
    bool requested = false;
    bool depth_history_valid = false;
    bool model_loading = false;
    uint32_t width = 0;
    uint32_t height = 0;
    uint64_t scene_generation = 0;
    uint64_t render_content_signature = 0;
    uint64_t candidate_count = 0;
    glm::vec3 camera_position{0.0f};
    glm::mat4 view_projection{1.0f};
};

struct HiZOcclusionDecision {
    bool enabled = false;
    bool invalidate_depth = false;
    bool reset_confirmation = false;
};

class HiZOcclusionController {
public:
    HiZOcclusionDecision begin_frame(
        const HiZOcclusionFrameInput& input);
    void end_frame(bool depth_written);
    void report_performance(
        uint64_t candidates,
        uint64_t visible,
        double total_cost_milliseconds);
    void reset();

private:
    static constexpr uint32_t kSafetyFrames = 3;
    static constexpr uint64_t kCandidateThreshold = 512;
    bool initialized_ = false;
    bool depth_written_ = false;
    uint32_t disable_frames_ = kSafetyFrames;
    uint32_t width_ = 0;
    uint32_t height_ = 0;
    uint64_t scene_generation_ = 0;
    uint64_t render_content_signature_ = 0;
    glm::vec3 camera_position_{0.0f};
    glm::mat4 view_projection_{1.0f};
    uint32_t low_benefit_frames_ = 0;
    uint32_t expensive_frames_ = 0;
    uint32_t cooldown_frames_ = 0;
    double last_occlusion_ratio_ = 0.0;
    bool has_performance_history_ = false;
};

} // namespace sentwin::rhi::vulkan
