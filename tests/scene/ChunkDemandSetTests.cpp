#include "../../src/scene/ChunkDemandSet.h"

#include <iostream>

namespace {

bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

} // namespace

int main() {
    bool passed = true;
    ChunkDemandSet demands;
    const ChunkDemandMeshKey shared{"mesh:large", 3, 1};

    demands.begin_frame(1);
    passed &= require(
        demands.add(
            shared, 69, ChunkDemandSource::SceneInstance) &&
        demands.statistics().active_demand_meshes == 1 &&
        demands.statistics().chunk_candidates == 69,
        "Active large Model did not produce its Chunk candidates");
    passed &= require(
        !demands.add(
            shared, 69, ChunkDemandSource::SceneInstance) &&
        demands.statistics().active_demand_meshes == 1 &&
        demands.statistics().chunk_candidates == 69 &&
        demands.statistics().scene_sources == 2,
        "Shared Mesh produced duplicate Chunk candidates");

    demands.begin_frame(1);
    passed &= require(
        demands.statistics().active_demand_meshes == 0 &&
        demands.statistics().warm_cached_meshes == 1 &&
        demands.statistics().chunk_candidates == 0,
        "Deleting the last Model did not leave a candidate-free Warm Cache");
    passed &= require(
        !demands.add(
            shared, 69, ChunkDemandSource::SceneInstance, false) &&
        demands.statistics().chunk_candidates == 0,
        "Inactive Model requested Chunk candidates");

    demands.begin_frame(1);
    passed &= require(
        demands.add(
            shared, 69, ChunkDemandSource::PendingUpload) &&
        demands.statistics().pending_sources == 1 &&
        demands.statistics().chunk_candidates == 69,
        "Pending Model upload did not preserve InitialCoverage demand");

    demands.begin_frame(1);
    passed &= require(
        demands.add(shared, 69, ChunkDemandSource::Preload) &&
        demands.statistics().preload_sources == 1 &&
        demands.statistics().chunk_candidates == 69,
        "Explicit preload did not produce Chunk candidates");

    demands.begin_frame(1);
    passed &= require(
        demands.add(
            shared, 69, ChunkDemandSource::SceneInstance) &&
        demands.statistics().warm_cached_meshes == 0,
        "Warm Cache did not become an active demand when reused");
    return passed ? 0 : 1;
}
