#include "../../src/scene/ModelInitialCoverage.h"

#include <iostream>
#include <vector>

namespace {

bool require(bool value, const char* message) {
    if (!value) std::cerr << message << '\n';
    return value;
}

std::vector<InitialCoverageChunk> chunks(
    uint32_t count,
    uint32_t lowest_lod,
    bool visible = true) {
    std::vector<InitialCoverageChunk> result;
    for (uint32_t index = 0; index < count; ++index)
        result.push_back({
            "mesh", index, lowest_lod, visible});
    return result;
}

} // namespace

int main() {
    bool passed = true;

    ModelInitialCoverage small;
    small.configure(chunks(3, 2), 4);
    passed &= require(
        small.mode() == InitialCoverageMode::CompleteLod0 &&
        !small.render_ready() &&
        !small.mark_resident("mesh", 0, 2) &&
        small.mark_resident("mesh", 0, 0) &&
        small.mark_resident("mesh", 1, 0) &&
        !small.render_ready() &&
        small.progress() > 0.6f &&
        small.mark_resident("mesh", 2, 0) &&
        small.render_ready(),
        "Complete small Model did not wait for every LOD0 Chunk");

    auto large_chunks = chunks(6, 3);
    large_chunks[4].initially_visible = false;
    large_chunks[5].initially_visible = false;
    ModelInitialCoverage large;
    large.configure(large_chunks, 4);
    passed &= require(
        large.mode() ==
            InitialCoverageMode::VisibleLowLodOutline &&
        large.required_count() == 6,
        "Large Model excluded offscreen chunks from complete coverage");
    for (uint32_t index = 0; index < 4; ++index) {
        passed &= require(
            !large.mark_resident("mesh", index, 0),
            "Large Model accepted high-detail LOD as outline coverage");
        passed &= require(
            large.mark_resident("mesh", index, 3),
            "Large Model rejected its low-LOD outline");
    }
    passed &= require(!large.render_ready(), "Partial visible outline was published as complete");
    passed &= require(large.mark_resident("mesh", 4, 3) && !large.render_ready() &&
        large.mark_resident("mesh", 5, 3) && large.render_ready(),
        "Whole-model outline did not wait for offscreen coverage");

    ModelInitialCoverage failed;
    failed.configure(chunks(2, 0));
    failed.mark_resident("mesh", 0, 0);
    failed.fail("missing Chunk");
    passed &= require(
        failed.state() == ModelInitialLoadState::Failed &&
        !failed.render_ready() &&
        failed.error() == "missing Chunk" &&
        !failed.mark_resident("mesh", 1, 0),
        "Failed initial coverage became renderable");

    ModelInitialCoverage cancelled;
    cancelled.configure(chunks(2, 0));
    cancelled.cancel();
    passed &= require(
        cancelled.state() == ModelInitialLoadState::Cancelled &&
        !cancelled.render_ready() &&
        !cancelled.mark_resident("mesh", 0, 0),
        "Cancelled initial coverage continued loading");

    ModelInitialCoverage low_lod_first;
    low_lod_first.configure(chunks(5, 4), 2);
    for (uint32_t index = 0; index < 5; ++index)
        low_lod_first.mark_resident("mesh", index, 4);
    passed &= require(
        low_lod_first.render_ready() &&
        low_lod_first.progress() == 1.0f,
        "Low-LOD first display did not produce a complete outline");

    ModelInitialCoverage industrial;
    industrial.configure(chunks(69, 3));
    passed &= require(
        industrial.mode() ==
            InitialCoverageMode::VisibleLowLodOutline &&
        industrial.required_count() == 69,
        "69-Chunk industrial Model was not classified as large");

    return passed ? 0 : 1;
}
