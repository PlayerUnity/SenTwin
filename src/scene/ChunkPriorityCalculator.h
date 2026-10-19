#pragma once

#include "../assets/core/AssetBounds.h"
#include "Frustum.h"

#include <cstdint>
#include <glm/glm.hpp>
#include <vector>

struct ChunkPriorityView {
    bool enabled = true;
    glm::mat4 view_projection{1.0f};
    glm::vec3 camera_position{0.0f};
    glm::vec3 camera_velocity{0.0f};
    uint32_t viewport_width = 1;
    uint32_t viewport_height = 1;
    float base_margin_ratio = 0.1f;
    float fast_motion_threshold = 10.0f;
    float fast_motion_margin_seconds = 0.25f;
};

struct PreparedChunkPriorityView {
    ChunkPriorityView view;
    Frustum frustum;
};

struct ChunkPriorityCandidate {
    Aabb world_bounds;
    bool active = true;
    bool selected = false;
    uint64_t current_frame = 0;
    uint64_t last_visible_frame = 0;
    uint64_t load_requested_frame = 0;
    std::vector<float> lod_geometric_errors;
};

struct ChunkPriorityWeights {
    float visible = 1000.0f;
    float margin_visible = 400.0f;
    float screen_area = 0.02f;
    float selected = 500.0f;
    float recent = 250.0f;
    float loading_age = 2.0f;
    float distance = 1.0f;
    float lod_cost = 20.0f;
    float recent_frame_window = 120.0f;
    float lod_error_pixels = 2.0f;
};

struct ChunkPriorityResult {
    bool demanded = false;
    bool scene_visible = false;
    bool game_visible = false;
    bool margin_prefetch = false;
    float priority = 0.0f;
    float distance = 0.0f;
    float projected_area_pixels = 0.0f;
    uint32_t target_lod = 0;
    float geometric_lod_cost = 0.0f;
};

class ChunkPriorityCalculator {
public:
    explicit ChunkPriorityCalculator(
        ChunkPriorityWeights weights = {});

    ChunkPriorityResult calculate(
        const ChunkPriorityCandidate& chunk,
        const ChunkPriorityView& scene_view,
        const ChunkPriorityView& game_view) const;

    PreparedChunkPriorityView prepare_view(const ChunkPriorityView& view) const;
    // Returns geometric values only. Frame history and selection must be
    // applied every frame, even when this value is reused.
    ChunkPriorityResult calculate_geometry(
        const ChunkPriorityCandidate& chunk,
        const PreparedChunkPriorityView& scene_view,
        const PreparedChunkPriorityView& game_view) const;
    ChunkPriorityResult apply_history(
        const ChunkPriorityCandidate& chunk,
        ChunkPriorityResult geometry) const;

private:
    struct ViewResult {
        bool visible = false;
        bool margin_visible = false;
        float distance = 0.0f;
        float projected_area_pixels = 0.0f;
        uint32_t target_lod = 0;
    };

    ViewResult evaluate_view(
        const ChunkPriorityCandidate& chunk,
        const PreparedChunkPriorityView& prepared) const;

    ChunkPriorityWeights weights_;
};
