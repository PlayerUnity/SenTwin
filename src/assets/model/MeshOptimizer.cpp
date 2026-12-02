#include "MeshOptimizer.h"

#include <meshoptimizer.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_set>
#include <chrono>

namespace {

void set_error(std::string* error, const std::string& message) {
    if (error) *error = message;
}

template <typename T>
void remap_stream(
    std::vector<T>& stream,
    const std::vector<unsigned int>& remap,
    size_t remapped_vertex_count) {
    if (stream.empty()) return;
    std::vector<T> remapped(stream.size());
    meshopt_remapVertexBuffer(
        remapped.data(), stream.data(), stream.size(), sizeof(T), remap.data());
    remapped.resize(remapped_vertex_count);
    stream = std::move(remapped);
}

Aabb calculate_index_bounds(
    const std::vector<uint32_t>& indices,
    size_t first,
    size_t count,
    const std::vector<glm::vec3>& positions) {
    Aabb bounds;
    for (size_t offset = first; offset < first + count; ++offset) {
        bounds.expand(positions[indices[offset]]);
    }
    return bounds;
}

uint32_t count_unique_vertices(
    const std::vector<uint32_t>& indices,
    size_t first,
    size_t count) {
    std::unordered_set<uint32_t> unique;
    unique.reserve(count);
    for (size_t offset = first; offset < first + count; ++offset) {
        unique.insert(indices[offset]);
    }
    return static_cast<uint32_t>(unique.size());
}

void build_meshlets(
    sentwin::assets::MeshChunk::Lod& lod,
    const uint32_t* indices,
    size_t index_count,
    const std::vector<glm::vec3>& positions) {
    constexpr size_t kMaximumVertices = 64;
    constexpr size_t kMaximumTriangles = 124;
    const size_t bound = meshopt_buildMeshletsBound(
        index_count, kMaximumVertices, kMaximumTriangles);
    std::vector<meshopt_Meshlet> generated(bound);
    lod.meshlet_vertices.resize(index_count);
    lod.meshlet_primitives.resize(index_count);
    const size_t count = meshopt_buildMeshlets(
        generated.data(),
        lod.meshlet_vertices.data(),
        lod.meshlet_primitives.data(),
        indices,
        index_count,
        &positions.front().x,
        positions.size(),
        sizeof(glm::vec3),
        kMaximumVertices,
        kMaximumTriangles,
        0.5f);
    generated.resize(count);
    if (generated.empty()) {
        lod.meshlet_vertices.clear();
        lod.meshlet_primitives.clear();
        return;
    }
    const meshopt_Meshlet& last = generated.back();
    lod.meshlet_vertices.resize(last.vertex_offset + last.vertex_count);
    lod.meshlet_primitives.resize(
        last.triangle_offset + last.triangle_count * 3);
    lod.meshlets.reserve(generated.size());
    for (const meshopt_Meshlet& source : generated) {
        meshopt_optimizeMeshlet(
            lod.meshlet_vertices.data() + source.vertex_offset,
            lod.meshlet_primitives.data() + source.triangle_offset,
            source.triangle_count,
            source.vertex_count);
        const meshopt_Bounds bounds = meshopt_computeMeshletBounds(
            lod.meshlet_vertices.data() + source.vertex_offset,
            lod.meshlet_primitives.data() + source.triangle_offset,
            source.triangle_count,
            &positions.front().x,
            positions.size(),
            sizeof(glm::vec3));
        lod.meshlets.push_back({
            source.vertex_offset,
            source.vertex_count,
            source.triangle_offset,
            source.triangle_count,
            {bounds.center[0], bounds.center[1], bounds.center[2]},
            bounds.radius,
            {bounds.cone_apex[0], bounds.cone_apex[1], bounds.cone_apex[2]},
            {bounds.cone_axis[0], bounds.cone_axis[1], bounds.cone_axis[2]},
            bounds.cone_cutoff,
        });
    }
}

struct SimplifyVertexAttributes {
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    glm::vec2 texcoord{0.0f};
};

} // namespace

namespace sentwin::assets {

bool optimize_mesh_and_build_chunks(
    MeshAsset& mesh,
    const MeshImportSettings& settings,
    MeshOptimizationStatistics* statistics,
    std::string* error) {
    if (!mesh.validate(error)) return false;
    const size_t vertex_count = mesh.geometry.vertices.vertex_count();
    if (vertex_count > std::numeric_limits<uint32_t>::max()) {
        set_error(error, "meshoptimizer only supports 32-bit vertex indices");
        return false;
    }

    std::vector<uint32_t>& indices = mesh.geometry.indices;
    const auto& positions = mesh.geometry.vertices.positions;
    for (const SubMesh& submesh : mesh.submeshes) {
        if (submesh.base_vertex == 0) continue;
        const size_t end =
            static_cast<size_t>(submesh.first_index) + submesh.index_count;
        for (size_t offset = submesh.first_index; offset < end; ++offset) {
            indices[offset] = static_cast<uint32_t>(
                static_cast<int64_t>(indices[offset]) + submesh.base_vertex);
        }
    }
    for (SubMesh& submesh : mesh.submeshes) submesh.base_vertex = 0;

    mesh.chunks.clear();
    const size_t maximum_chunk_indices =
        static_cast<size_t>(settings.max_triangles_per_chunk) * 3;
    for (size_t submesh_index = 0;
         submesh_index < mesh.submeshes.size();
         ++submesh_index) {
        const SubMesh& submesh = mesh.submeshes[submesh_index];
        const size_t first = submesh.first_index;
        const size_t count = submesh.index_count;
        std::vector<uint32_t> ordered(count);
        if (settings.generate_mesh_chunks) {
            meshopt_spatialSortTriangles(
                ordered.data(),
                indices.data() + first,
                count,
                &positions.front().x,
                vertex_count,
                sizeof(glm::vec3));
        } else {
            std::copy_n(indices.data() + first, count, ordered.data());
        }

        const size_t chunk_limit = settings.generate_mesh_chunks
            ? maximum_chunk_indices
            : count;
        for (size_t chunk_first = 0;
             chunk_first < count;
             chunk_first += chunk_limit) {
            const size_t chunk_count =
                std::min(chunk_limit, count - chunk_first);
            uint32_t* chunk_indices = ordered.data() + chunk_first;
            if (settings.improve_vertex_cache_locality) {
                std::vector<uint32_t> optimized(chunk_count);
                meshopt_optimizeVertexCache(
                    optimized.data(), chunk_indices, chunk_count, vertex_count);
                std::copy(optimized.begin(), optimized.end(), chunk_indices);
            }
            if (settings.optimize_overdraw) {
                std::vector<uint32_t> optimized(chunk_count);
                meshopt_optimizeOverdraw(
                    optimized.data(),
                    chunk_indices,
                    chunk_count,
                    &positions.front().x,
                    vertex_count,
                    sizeof(glm::vec3),
                    1.05f);
                std::copy(optimized.begin(), optimized.end(), chunk_indices);
            }
        }
        std::copy(ordered.begin(), ordered.end(), indices.begin() + first);

        if (settings.generate_mesh_chunks) {
            for (size_t chunk_first = 0;
                 chunk_first < count;
                 chunk_first += chunk_limit) {
                const size_t chunk_count =
                    std::min(chunk_limit, count - chunk_first);
                const size_t absolute_first = first + chunk_first;
                mesh.chunks.push_back(MeshChunk{
                    static_cast<uint32_t>(absolute_first),
                    static_cast<uint32_t>(chunk_count),
                    static_cast<uint32_t>(submesh_index),
                    count_unique_vertices(
                        indices, absolute_first, chunk_count),
                    submesh.material_ref,
                    calculate_index_bounds(
                        indices, absolute_first, chunk_count, positions),
                });
            }
        }
    }

    const auto lod_started = std::chrono::steady_clock::now();
    mesh.lod_indices.clear();
    if (settings.generate_lods) {
        std::vector<SimplifyVertexAttributes> simplify_attributes(
            vertex_count);
        const MeshVertexStreams& streams = mesh.geometry.vertices;
        for (size_t vertex = 0; vertex < vertex_count; ++vertex) {
            if (!streams.normals.empty()) {
                simplify_attributes[vertex].normal =
                    streams.normals[vertex];
            }
            if (!streams.texcoord0.empty()) {
                simplify_attributes[vertex].texcoord =
                    streams.texcoord0[vertex];
            }
        }
        constexpr float attribute_weights[] = {
            0.5f, 0.5f, 0.5f,
            1.0f, 1.0f,
        };
        for (MeshChunk& chunk : mesh.chunks) {
            chunk.lods.clear();
            const uint32_t lod0_first =
                static_cast<uint32_t>(mesh.lod_indices.size());
            mesh.lod_indices.insert(
                mesh.lod_indices.end(),
                indices.begin() + chunk.first_index,
                indices.begin() + chunk.first_index + chunk.index_count);
            chunk.lods.push_back({
                0,
                lod0_first,
                chunk.index_count,
                0.0f,
            });

            for (uint32_t level = 1;
                 level < settings.lod_count;
                 ++level) {
                const float reduction =
                    std::pow(settings.lod_reduction_ratio,
                             static_cast<float>(level));
                size_t target_count = static_cast<size_t>(
                    static_cast<double>(chunk.index_count) * reduction);
                target_count = std::max<size_t>(3, target_count / 3 * 3);
                if (target_count >= chunk.lods.back().index_count) break;

                std::vector<uint32_t> simplified(chunk.index_count);
                float result_error = 0.0f;
                const size_t result_count =
                    meshopt_simplifyWithAttributes(
                    simplified.data(),
                    indices.data() + chunk.first_index,
                    chunk.index_count,
                    &positions.front().x,
                    vertex_count,
                    sizeof(glm::vec3),
                    &simplify_attributes.front().normal.x,
                    sizeof(SimplifyVertexAttributes),
                    attribute_weights,
                    std::size(attribute_weights),
                    nullptr,
                    target_count,
                    settings.lod_target_error,
                    // Chunks are simplified independently.  Without locked
                    // borders, both sides of an artificial Chunk boundary
                    // collapse differently and expose visible cracks when a
                    // lower LOD is selected.
                    meshopt_SimplifyLockBorder,
                    &result_error);
                if (result_count < 3 ||
                    result_count >= chunk.lods.back().index_count) {
                    break;
                }
                simplified.resize(result_count);
                meshopt_optimizeVertexCache(
                    simplified.data(),
                    simplified.data(),
                    simplified.size(),
                    vertex_count);
                const uint32_t first =
                    static_cast<uint32_t>(mesh.lod_indices.size());
                mesh.lod_indices.insert(
                    mesh.lod_indices.end(),
                    simplified.begin(),
                    simplified.end());
                chunk.lods.push_back({
                    level,
                    first,
                    static_cast<uint32_t>(simplified.size()),
                    result_error *
                        meshopt_simplifyScale(
                            &positions.front().x,
                            vertex_count,
                            sizeof(glm::vec3)),
                });
            }
        }
    }

    if (statistics) statistics->lod_milliseconds += std::chrono::duration<double,std::milli>(
        std::chrono::steady_clock::now()-lod_started).count();
    if (settings.optimize_vertex_fetch) {
        std::vector<unsigned int> remap(vertex_count);
        const size_t remapped_vertex_count =
            meshopt_optimizeVertexFetchRemap(
                remap.data(), indices.data(), indices.size(), vertex_count);
        MeshVertexStreams& streams = mesh.geometry.vertices;
        remap_stream(streams.positions, remap, remapped_vertex_count);
        remap_stream(streams.normals, remap, remapped_vertex_count);
        remap_stream(streams.tangents, remap, remapped_vertex_count);
        remap_stream(streams.texcoord0, remap, remapped_vertex_count);
        remap_stream(streams.texcoord1, remap, remapped_vertex_count);
        remap_stream(streams.colors0, remap, remapped_vertex_count);
        remap_stream(streams.bone_indices, remap, remapped_vertex_count);
        remap_stream(streams.bone_weights, remap, remapped_vertex_count);
        std::vector<uint32_t> remapped_indices(indices.size());
        meshopt_remapIndexBuffer(
            remapped_indices.data(), indices.data(), indices.size(), remap.data());
        indices = std::move(remapped_indices);
        if (!mesh.lod_indices.empty()) {
            std::vector<uint32_t> remapped_lod_indices(
                mesh.lod_indices.size());
            meshopt_remapIndexBuffer(
                remapped_lod_indices.data(),
                mesh.lod_indices.data(),
                mesh.lod_indices.size(),
                remap.data());
            mesh.lod_indices = std::move(remapped_lod_indices);
        }
    }

    const auto bounds_started = std::chrono::steady_clock::now();
    mesh.recalculate_bounds();
    for (SubMesh& submesh : mesh.submeshes) {
        submesh.bounds = calculate_index_bounds(
            indices,
            submesh.first_index,
            submesh.index_count,
            mesh.geometry.vertices.positions);
    }
    if (statistics) statistics->bounds_milliseconds += std::chrono::duration<double,std::milli>(
        std::chrono::steady_clock::now()-bounds_started).count();
    for (MeshChunk& chunk : mesh.chunks) {
        const auto chunk_bounds_started = std::chrono::steady_clock::now();
        chunk.bounds = calculate_index_bounds(
            indices,
            chunk.first_index,
            chunk.index_count,
            mesh.geometry.vertices.positions);
        if (statistics) statistics->bounds_milliseconds += std::chrono::duration<double,std::milli>(
            std::chrono::steady_clock::now()-chunk_bounds_started).count();
        if (chunk.lods.empty()) {
            const uint32_t lod_first =
                static_cast<uint32_t>(mesh.lod_indices.size());
            mesh.lod_indices.insert(
                mesh.lod_indices.end(),
                mesh.geometry.indices.begin() + chunk.first_index,
                mesh.geometry.indices.begin() +
                    chunk.first_index + chunk.index_count);
            chunk.lods.push_back({
                0,
                lod_first,
                chunk.index_count,
                0.0f,
            });
        }
        for (MeshChunk::Lod& lod : chunk.lods) {
            const uint32_t* lod_data =
                mesh.lod_indices.data() + lod.first_index;
            const auto meshlet_started = std::chrono::steady_clock::now();
            build_meshlets(
                lod,
                lod_data,
                lod.index_count,
                mesh.geometry.vertices.positions);
            if (statistics) statistics->meshlet_milliseconds += std::chrono::duration<double,std::milli>(
                std::chrono::steady_clock::now()-meshlet_started).count();
        }
    }
    if (!mesh.validate(error)) return false;
    if (statistics) {
        statistics->index_count = indices.size();
        statistics->chunk_count =
            static_cast<uint32_t>(mesh.chunks.size());
        for (const MeshChunk& chunk : mesh.chunks) {
            statistics->lod_count +=
                static_cast<uint32_t>(chunk.lods.size());
            for (const MeshChunk::Lod& lod : chunk.lods) {
                statistics->meshlet_count +=
                    static_cast<uint32_t>(lod.meshlets.size());
            }
        }
        statistics->vertex_count_before =
            static_cast<uint32_t>(vertex_count);
        statistics->vertex_count_after =
            static_cast<uint32_t>(mesh.geometry.vertices.vertex_count());
    }
    return true;
}

} // namespace sentwin::assets
