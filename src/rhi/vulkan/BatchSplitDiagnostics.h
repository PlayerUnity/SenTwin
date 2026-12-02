#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace sentwin::rhi::vulkan {
// Observation only: never used to accept/merge/sort a draw. Counts describe
// adjacent ALREADY generated batches, overlap, and are not marginal merge gains.
enum class BatchDifference : size_t {
    Pipeline, RasterVariant, Material, TextureSources, Descriptor,
    VertexPage, IndexPage, VertexBuffer, IndexBuffer, Mesh, Chunk, Lod, AlphaMode, Count
};
inline constexpr size_t batch_difference_count = static_cast<size_t>(BatchDifference::Count);
inline constexpr std::array<const char*, batch_difference_count> batch_difference_names{
    "Pipeline", "RasterVariant", "Material", "TextureSources", "Descriptor",
    "VertexPage", "IndexPage", "VertexBuffer", "IndexBuffer", "Mesh", "Chunk", "Lod", "AlphaMode"};
struct BatchDiagnosticKey {
    uintptr_t pipeline = 0, descriptor = 0, vertex_buffer = 0, index_buffer = 0, mesh = 0;
    uint32_t vertex_page = 0, index_page = 0, raster_variant = 0, alpha_mode = 0;
    size_t chunk = 0, lod = 0;
    std::string_view material;
    std::span<const std::string> texture_sources;
};
struct BatchSplitSnapshot {
    uint64_t batches = 0, boundaries = 0, cross_geometry_pairs = 0, unknown_texture_pairs = 0;
    uint64_t source_items = 0, instanced_batches = 0, maximum_instances = 0;
    std::array<uint64_t, batch_difference_count> differences{};
    void boundary(const BatchDiagnosticKey& a, const BatchDiagnosticKey& b, bool instancing) {
        ++boundaries;
        auto diff = [&](BatchDifference field, bool changed) {
            differences[static_cast<size_t>(field)] += changed;
        };
        diff(BatchDifference::Pipeline, a.pipeline != b.pipeline);
        diff(BatchDifference::RasterVariant, a.raster_variant != b.raster_variant);
        diff(BatchDifference::Material, a.material != b.material);
        diff(BatchDifference::Descriptor, a.descriptor != b.descriptor);
        diff(BatchDifference::VertexPage, a.vertex_page != b.vertex_page);
        diff(BatchDifference::IndexPage, a.index_page != b.index_page);
        diff(BatchDifference::VertexBuffer, a.vertex_buffer != b.vertex_buffer);
        diff(BatchDifference::IndexBuffer, a.index_buffer != b.index_buffer);
        diff(BatchDifference::Lod, a.lod != b.lod);
        diff(BatchDifference::AlphaMode, a.alpha_mode != b.alpha_mode);
        const bool cross_geometry = a.mesh != b.mesh || a.chunk != b.chunk;
        cross_geometry_pairs += cross_geometry;
        if (instancing) {
            diff(BatchDifference::Mesh, a.mesh != b.mesh);
            diff(BatchDifference::Chunk, a.chunk != b.chunk);
            if (a.texture_sources.size() != 6 || b.texture_sources.size() != 6) {
                ++unknown_texture_pairs;
            } else {
                bool changed = false;
                for (size_t i = 0; i < 6; ++i) changed |= a.texture_sources[i] != b.texture_sources[i];
                diff(BatchDifference::TextureSources, changed);
            }
        }
        // Different Mesh/Chunk is NOT a split constraint for indexed MDI.
        // Texture source identity is represented by the bound descriptor there.
    }
};
} // namespace sentwin::rhi::vulkan
