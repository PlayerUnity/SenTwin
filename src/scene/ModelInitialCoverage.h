#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

enum class ModelInitialLoadState : uint8_t {
    Loading,
    RenderReady,
    Failed,
    Cancelled,
};

enum class InitialCoverageMode : uint8_t {
    CompleteLod0,
    VisibleLowLodOutline,
};

struct InitialCoverageChunk {
    std::string mesh_uuid;
    uint32_t chunk_index = 0;
    uint32_t lowest_lod = 0;
    bool initially_visible = true;
};

class ModelInitialCoverage {
public:
    // Industrial models commonly contain fewer than 128 spatial chunks but
    // still carry millions of indices and tens of thousands of Meshlets.
    // Keep the default conservative enough for the staged outline path.
    static constexpr uint32_t kDefaultLargeModelThreshold = 32;

    void configure(
        std::vector<InitialCoverageChunk> chunks,
        uint32_t large_model_threshold =
            kDefaultLargeModelThreshold);
    bool mark_resident(
        const std::string& mesh_uuid,
        uint32_t chunk_index,
        uint32_t lod);
    void fail(std::string error);
    void cancel();

    ModelInitialLoadState state() const { return state_; }
    InitialCoverageMode mode() const { return mode_; }
    bool render_ready() const {
        return state_ == ModelInitialLoadState::RenderReady;
    }
    float progress() const;
    uint32_t required_count() const { return required_count_; }
    uint32_t completed_count() const { return completed_count_; }
    const std::string& error() const { return error_; }

private:
    struct Requirement {
        uint32_t required_lod = 0;
        bool complete = false;
    };
    static std::string key(
        const std::string& mesh_uuid,
        uint32_t chunk_index);

    ModelInitialLoadState state_ = ModelInitialLoadState::Loading;
    InitialCoverageMode mode_ = InitialCoverageMode::CompleteLod0;
    std::unordered_map<std::string, Requirement> requirements_;
    uint32_t required_count_ = 0;
    uint32_t completed_count_ = 0;
    std::string error_;
};
