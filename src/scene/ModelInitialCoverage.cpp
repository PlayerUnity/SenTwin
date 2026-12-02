#include "ModelInitialCoverage.h"

#include <algorithm>

std::string ModelInitialCoverage::key(
    const std::string& mesh_uuid,
    uint32_t chunk_index) {
    return mesh_uuid + ":" + std::to_string(chunk_index);
}

void ModelInitialCoverage::configure(
    std::vector<InitialCoverageChunk> chunks,
    uint32_t large_model_threshold) {
    requirements_.clear();
    required_count_ = 0;
    completed_count_ = 0;
    error_.clear();
    state_ = ModelInitialLoadState::Loading;
    mode_ = chunks.size() > large_model_threshold
        ? InitialCoverageMode::VisibleLowLodOutline
        : InitialCoverageMode::CompleteLod0;
    for (const InitialCoverageChunk& chunk : chunks) {
        // Camera visibility is not model completeness. Hidden/offscreen chunks
        // must not disappear from the initial whole-model publication gate.
        requirements_.insert_or_assign(
            key(chunk.mesh_uuid, chunk.chunk_index),
            Requirement{
                mode_ == InitialCoverageMode::CompleteLod0
                    ? 0u : chunk.lowest_lod,
                false});
    }
    required_count_ =
        static_cast<uint32_t>(requirements_.size());
    if (required_count_ == 0)
        state_ = ModelInitialLoadState::RenderReady;
}

bool ModelInitialCoverage::mark_resident(
    const std::string& mesh_uuid,
    uint32_t chunk_index,
    uint32_t lod) {
    if (state_ != ModelInitialLoadState::Loading)
        return false;
    const auto found = requirements_.find(
        key(mesh_uuid, chunk_index));
    if (found == requirements_.end() || found->second.complete)
        return false;
    const bool satisfies =
        mode_ == InitialCoverageMode::CompleteLod0
            ? lod == 0
            : lod >= found->second.required_lod;
    if (!satisfies) return false;
    found->second.complete = true;
    ++completed_count_;
    if (completed_count_ == required_count_)
        state_ = ModelInitialLoadState::RenderReady;
    return true;
}

void ModelInitialCoverage::fail(std::string error) {
    if (state_ != ModelInitialLoadState::Loading) return;
    error_ = std::move(error);
    state_ = ModelInitialLoadState::Failed;
}

void ModelInitialCoverage::cancel() {
    if (state_ == ModelInitialLoadState::Loading)
        state_ = ModelInitialLoadState::Cancelled;
}

float ModelInitialCoverage::progress() const {
    if (state_ == ModelInitialLoadState::RenderReady) return 1.0f;
    if (required_count_ == 0) return 0.0f;
    return std::clamp(
        static_cast<float>(completed_count_) /
            static_cast<float>(required_count_),
        0.0f, 1.0f);
}
