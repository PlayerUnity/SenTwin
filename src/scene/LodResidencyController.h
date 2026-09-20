#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

std::string make_lod_consumer_key(
    bool scene_view, std::string_view game_object_id,
    std::string_view mesh_uuid, uint32_t chunk_index);

struct LodSelectionInput {
    std::string consumer_key;
    uint64_t frame = 0;
    float distance = 1.0f;
    float world_scale = 1.0f;
    float viewport_height = 1.0f;
    // Approximate projected Chunk radius in pixels.  Large on-screen
    // geometry must retain source-detail LOD0; geometric simplification
    // error alone is not reliable for very large industrial meshes.
    float projected_radius_pixels = 0.0f;
    float camera_speed = 0.0f;
    std::vector<float> geometric_errors;
    std::vector<bool> resident;
    std::vector<bool> failed;
};

struct LodSelectionPolicy {
    float error_pixels = 2.0f;
    float refine_hysteresis_pixels = 2.4f;
    float coarsen_hysteresis_pixels = 1.6f;
    float fast_motion_threshold = 10.0f;
    uint64_t minimum_hold_frames = 15;
    float exact_lod0_radius_pixels = 96.0f;
};

struct LodSelectionResult {
    uint32_t current_lod = 0;
    uint32_t target_lod = 0;
    uint32_t draw_lod = 0;
    bool target_requested = false;
    bool waiting_for_residency = false;
    bool target_failed = false;
    bool switched = false;
    bool drawable = false;
};

struct LodLevelStatistics {
    uint64_t resident = 0;
    uint64_t requested = 0;
    uint64_t draw_count = 0;
};

struct LodDrawItemKey {
    std::string game_object_id;
    std::string mesh_uuid;
    uint32_t chunk_index = 0;

    bool operator==(const LodDrawItemKey&) const = default;
};

struct LodDrawItemKeyHash {
    size_t operator()(const LodDrawItemKey& key) const noexcept {
        size_t result =
            std::hash<std::string>{}(key.game_object_id);
        const auto combine = [&result](size_t value) {
            result ^= value + 0x9e3779b97f4a7c15ull +
                (result << 6) + (result >> 2);
        };
        combine(std::hash<std::string>{}(key.mesh_uuid));
        combine(std::hash<uint32_t>{}(key.chunk_index));
        return result;
    }
};

enum class LodDrawItemInsertResult : uint8_t {
    Added,
    DuplicateSameLod,
    DuplicateDifferentLod,
};

class LodDrawItemRegistry {
public:
    LodDrawItemInsertResult insert(
        LodDrawItemKey key,
        uint32_t lod,
        uint32_t* previous_lod = nullptr) {
        auto [entry, inserted] =
            selected_lods_.emplace(std::move(key), lod);
        if (inserted) return LodDrawItemInsertResult::Added;
        if (previous_lod) *previous_lod = entry->second;
        return entry->second == lod
            ? LodDrawItemInsertResult::DuplicateSameLod
            : LodDrawItemInsertResult::DuplicateDifferentLod;
    }

    size_t size() const { return selected_lods_.size(); }

private:
    std::unordered_map<
        LodDrawItemKey,
        uint32_t,
        LodDrawItemKeyHash> selected_lods_;
};

class LodResidencyController {
public:
    explicit LodResidencyController(
        LodSelectionPolicy policy = {});

    LodSelectionResult select(const LodSelectionInput& input);
    const std::vector<LodLevelStatistics>& statistics() const {
        return statistics_;
    }
    void clear_statistics();
    void retain_game_objects(
        const std::unordered_set<std::string>& game_object_ids);
    size_t state_count() const { return states_.size(); }
    uint64_t generation() const { return generation_; }
    void reset();

private:
    struct State {
        uint32_t current_lod = 0;
        uint64_t last_switch_frame = 0;
        bool initialized = false;
    };

    float projected_error(
        const LodSelectionInput& input,
        uint32_t lod) const;
    uint32_t desired_lod(const LodSelectionInput& input) const;
    bool available(
        const std::vector<bool>& values,
        uint32_t lod) const;

    LodSelectionPolicy policy_;
    std::unordered_map<std::string, State> states_;
    std::vector<LodLevelStatistics> statistics_;
    uint64_t generation_ = 1;
};
