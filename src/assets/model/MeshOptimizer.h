#pragma once

#include "../import/ImportTypes.h"

namespace sentwin::assets {

struct MeshOptimizationStatistics {
    uint64_t index_count = 0;
    uint32_t chunk_count = 0;
    uint32_t lod_count = 0;
    uint32_t meshlet_count = 0;
    uint32_t vertex_count_before = 0;
    uint32_t vertex_count_after = 0;
    double lod_milliseconds = 0, meshlet_milliseconds = 0, bounds_milliseconds = 0;
};

bool optimize_mesh_and_build_chunks(
    MeshAsset& mesh,
    const MeshImportSettings& settings,
    MeshOptimizationStatistics* statistics = nullptr,
    std::string* error = nullptr);

} // namespace sentwin::assets
