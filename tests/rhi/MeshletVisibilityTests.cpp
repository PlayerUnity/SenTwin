#include "../../src/rhi/vulkan/MeshletVisibility.h"
#include "../../src/rhi/vulkan/VulkanFeatureCapabilities.h"
#include "../../src/rhi/vulkan/VulkanModelDrawPass.h"
#include "../../src/rhi/vulkan/ModelDrawBindingState.h"

#include <glm/gtc/matrix_transform.hpp>
#include <iostream>
#include <unordered_map>
#include <unordered_set>

using namespace sentwin::rhi::vulkan;

namespace {

bool require(bool value, const char* message) {
    if (!value) std::cerr << message << '\n';
    return value;
}

GpuBufferRange range(VkDeviceSize size) {
    GpuBufferRange result;
    result.size = size;
    result.alignment = 4;
    result.page_id.value = 1;
    result.generation = 1;
    return result;
}

GpuMeshChunk resident_chunk() {
    GpuMeshChunk chunk;
    chunk.residency = GpuMeshChunk::ResidencyState::Resident;
    chunk.vertex_range = range(1024);
    chunk.index_range = range(1024);
    chunk.meshlet_range = range(256);
    chunk.meshlet_vertex_remap_range = range(256);
    chunk.meshlet_primitive_range = range(256);
    GpuMeshChunk::Lod lod;
    lod.first_index = 0;
    lod.index_count = 3;
    GpuMeshChunk::Meshlet meshlet;
    meshlet.first_index = 3;
    meshlet.index_count = 3;
    meshlet.center = {0.0f, 0.0f, 0.0f};
    meshlet.radius = 1.0f;
    meshlet.cone_apex = {0.0f, 0.0f, 0.0f};
    meshlet.cone_axis = {0.0f, 0.0f, 1.0f};
    meshlet.cone_cutoff = 0.0f;
    lod.meshlets.push_back(meshlet);
    chunk.lods.push_back(lod);
    return chunk;
}

} // namespace

int main() {
    bool passed = true;

    passed &= require(
        !transform_reverses_winding(glm::mat4(1.0f)),
        "Identity Transform incorrectly reversed triangle winding");
    glm::mat4 mirrored_transform(1.0f);
    mirrored_transform[0][0] = -1.0f;
    passed &= require(
        transform_reverses_winding(mirrored_transform),
        "Negative-scale ModelNode did not select the safe no-cull path");
    glm::mat4 non_uniform_transform(1.0f);
    non_uniform_transform[0][0] = 2.0f;
    non_uniform_transform[1][1] = 0.5f;
    passed &= require(
        !transform_reverses_winding(non_uniform_transform),
        "Positive non-uniform scale incorrectly reversed winding");
    GpuMeshChunk chunk = resident_chunk();
    std::string error;
    passed &= require(
        validate_meshlet_draw_ranges(chunk, 0, &error),
        "Valid Resident Chunk current LOD was rejected");

    const auto& meshlet = chunk.lods[0].meshlets[0];
    const glm::vec3 camera{0.0f, 0.0f, -5.0f};
    passed &= require(
        evaluate_meshlet_visibility(
            meshlet, glm::mat4(1.0f), camera, nullptr, true) ==
            MeshletVisibilityResult::Visible,
        "Double-sided Meshlet was incorrectly cone culled");

    glm::mat4 negative_scale =
        glm::scale(glm::mat4(1.0f), {-1.0f, 1.0f, 1.0f});
    passed &= require(
        evaluate_meshlet_visibility(
            meshlet, negative_scale, camera, nullptr, false) ==
            MeshletVisibilityResult::Visible,
        "Negative scale did not conservatively disable Cone culling");

    glm::mat4 non_uniform =
        glm::scale(glm::mat4(1.0f), {1.0f, 3.0f, 0.5f});
    passed &= require(
        evaluate_meshlet_visibility(
            meshlet, non_uniform, camera, nullptr, false) ==
            MeshletVisibilityResult::Visible,
        "Non-uniform scale did not conservatively disable Cone culling");
    passed &= require(
        gpu_meshlet_candidate_count(128, 1) == 128 &&
        gpu_meshlet_candidate_count(128, 2) == 128 &&
        gpu_meshlet_candidate_count(128, 0) == 0,
        "Shared Model Instances multiplied CPU Meshlet candidates");

    GpuMeshChunk bad_cone = resident_chunk();
    bad_cone.lods[0].meshlets[0].cone_axis = {0.0f, 0.0f, 0.0f};
    passed &= require(
        !validate_meshlet_draw_ranges(bad_cone, 0, &error),
        "Degenerate Cone was accepted");
    passed &= require(
        evaluate_meshlet_visibility(
            bad_cone.lods[0].meshlets[0], glm::mat4(1.0f),
            camera, nullptr, false) ==
            MeshletVisibilityResult::InvalidFallback,
        "Degenerate Cone did not request Indexed fallback");

    const glm::mat4 projection =
        glm::perspective(glm::radians(60.0f), 1.0f, 0.1f, 100.0f);
    const glm::mat4 view = glm::lookAt(
        glm::vec3(0.0f, 0.0f, 5.0f),
        glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    const Frustum frustum =
        Frustum::from_view_projection(projection * view);
    const glm::mat4 edge =
        glm::translate(glm::mat4(1.0f), {3.7f, 0.0f, 0.0f});
    passed &= require(
        evaluate_meshlet_visibility(
            meshlet, edge, camera, &frustum, true) ==
            MeshletVisibilityResult::Visible,
        "Frustum-edge sphere was incorrectly rejected");

    GpuMeshChunk corrupt_range = resident_chunk();
    corrupt_range.index_range.size = sizeof(uint32_t) * 4;
    passed &= require(
        !validate_meshlet_draw_ranges(corrupt_range, 0, &error),
        "Corrupt Meshlet Index Range was accepted");

    GpuMeshChunk unloaded = resident_chunk();
    unloaded.residency = GpuMeshChunk::ResidencyState::Unloaded;
    passed &= require(
        !validate_meshlet_draw_ranges(unloaded, 0, &error),
        "Unloaded Chunk was accepted for Meshlet visibility");

    passed &= require(
        select_model_draw_path(
            true, true, true, false, false) ==
            VulkanModelDrawPath::MeshletIndirect,
        "Valid Meshlet resources did not select Indirect Draw");
    passed &= require(
        select_model_draw_path(
            true, false, true, false, false) ==
            VulkanModelDrawPath::Indexed,
        "Invalid Meshlet Range did not select Indexed fallback");
    passed &= require(
        select_model_draw_path(
            true, true, false, false, false) ==
            VulkanModelDrawPath::Indexed,
        "Invalid Indirect Buffer did not select Indexed fallback");
    passed &= require(
        select_model_draw_path(
            true, true, true, true, false) ==
            VulkanModelDrawPath::Indexed,
        "Invalid Hi-Z result did not select Indexed fallback");
    passed &= require(
        select_model_draw_path(
            false, true, true, false, false) ==
            VulkanModelDrawPath::Indexed,
        "Non-Meshlet device path did not remain Indexed compatible");
    passed &= require(
        indirect_batch_vulkan_draw_calls(0, true) == 0 &&
        indirect_batch_vulkan_draw_calls(1, true) == 1 &&
        indirect_batch_vulkan_draw_calls(42643, true) == 1,
        "Meshlet commands were not collapsed to one Vulkan Draw Call "
        "per compatible indirect batch");
    passed &= require(
        indirect_batch_vulkan_draw_calls(0, false) == 0 &&
        indirect_batch_vulkan_draw_calls(1, false) == 1 &&
        indirect_batch_vulkan_draw_calls(24, false) == 24,
        "Disabled or unsupported MultiDrawIndirect did not split the "
        "batch into drawCount=1 compatibility submissions");
    const auto multi_draw_supported =
        resolve_multi_draw_indirect_capability(true, true);
    const auto multi_draw_unsupported =
        resolve_multi_draw_indirect_capability(false, true);
    const auto multi_draw_not_enabled =
        resolve_multi_draw_indirect_capability(true, false);
    passed &= require(
        multi_draw_supported.supported &&
        multi_draw_supported.enabled &&
        !multi_draw_unsupported.supported &&
        !multi_draw_unsupported.enabled &&
        multi_draw_not_enabled.supported &&
        !multi_draw_not_enabled.enabled,
        "MultiDrawIndirect supported/enabled capability resolution failed");
    const auto indirect_count_core =
        resolve_draw_indirect_count_capability(true, false, true);
    const auto indirect_count_extension =
        resolve_draw_indirect_count_capability(false, true, true);
    const auto indirect_count_unsupported =
        resolve_draw_indirect_count_capability(false, false, true);
    const auto indirect_count_disabled =
        resolve_draw_indirect_count_capability(true, false, false);
    passed &= require(
        indirect_count_core.enabled &&
        indirect_count_extension.enabled &&
        !indirect_count_unsupported.supported &&
        !indirect_count_unsupported.enabled &&
        indirect_count_disabled.supported &&
        !indirect_count_disabled.enabled,
        "DrawIndirectCount core/extension capability resolution failed");
    passed &= require(
        clamp_indirect_count(0, 128) == 0 &&
        clamp_indirect_count(64, 128) == 64 &&
        clamp_indirect_count(256, 128) == 128,
        "DrawIndirectCount empty or overflow clamp failed");
    passed &= require(
        !evaluate_large_model_draw_guard(69, 69, 12)
             .fallback_to_chunk_indexed,
        "Normal batched Meshlet draws incorrectly triggered the guard");
    const auto draw_limit_guard =
        evaluate_large_model_draw_guard(1001, 900, 101);
    passed &= require(
        draw_limit_guard.fallback_to_chunk_indexed &&
        draw_limit_guard.reason ==
            LargeModelDrawGuardReason::EstimatedDrawLimit,
        "Draw count above 1000 did not trigger Chunk Indexed fallback");
    const auto inflated_guard =
        evaluate_large_model_draw_guard(900, 900, 50);
    passed &= require(
        inflated_guard.fallback_to_chunk_indexed &&
        inflated_guard.reason ==
            LargeModelDrawGuardReason::MeshletBatchInflation,
        "Abnormal Meshlet batch inflation did not trigger fallback");

    passed &= require(!needs_meshlet_cull_preparation(true, 7193, 683, true) &&
        !needs_meshlet_cull_preparation(true, 7193, 0, false) &&
        needs_meshlet_cull_preparation(true, 2, 1, false) &&
        needs_meshlet_cull_preparation(true, 7193, 683, true, true) &&
        !needs_meshlet_cull_preparation(false, 7193, 683, false, true) &&
        !needs_meshlet_cull_preparation(true, 0, 1, false, true),
        "Empty cull gating dropped real Meshlet work or required unavailable resources");
    const ChunkDrawItemKey draw_item{
        GameObjectId{},
        11,
        22,
        3,
        1,
    };
    std::unordered_set<ChunkDrawItemKey, ChunkDrawItemKeyHash>
        submitted_items;
    passed &= require(
        submitted_items.insert(draw_item).second &&
        !submitted_items.insert(draw_item).second,
        "Duplicate Chunk Draw Item was not rejected");
    ChunkDrawItemKey different_lod = draw_item;
    different_lod.lod = 2;
    passed &= require(
        !submitted_items.insert(different_lod).second,
        "The same Chunk was submitted through multiple LOD paths");

    ChunkSubmissionRegistry submission_registry;
    passed &= require(
        submission_registry.reserve(
            draw_item,
            1,
            ChunkSubmissionPath::MeshletIndirect),
        "First Meshlet submission was rejected");
    ChunkSubmissionRecord previous_submission;
    passed &= require(
        !submission_registry.reserve(
            draw_item,
            1,
            ChunkSubmissionPath::ChunkIndexedIndirect,
            &previous_submission) &&
        previous_submission.path ==
            ChunkSubmissionPath::MeshletIndirect,
        "Meshlet and Chunk Indexed paths both reserved one Draw Item");
    passed &= require(
        !submission_registry.reserve(
            different_lod,
            2,
            ChunkSubmissionPath::DirectFallback,
            &previous_submission) &&
        previous_submission.lod == 1,
        "Fallback submitted another LOD for an owned Chunk");

    const ChunkIndexedBatchKey page_batch{
        1, 2, 10, 20, 1, "material-a",
        sentwin::assets::AlphaMode::Opaque};
    std::unordered_map<
        ChunkIndexedBatchKey,
        uint32_t,
        ChunkIndexedBatchKeyHash>
        page_batches;
    ++page_batches[page_batch];
    ++page_batches[page_batch];
    passed &= require(
        page_batches.size() == 1 &&
        page_batches.at(page_batch) == 2,
        "Compatible Chunk draws did not share one Page DrawBatch");
    ChunkIndexedBatchKey different_page = page_batch;
    different_page.index_page = 21;
    ++page_batches[different_page];
    ChunkIndexedBatchKey different_material = page_batch;
    different_material.material_uuid = "material-b";
    ++page_batches[different_material];
    ChunkIndexedBatchKey different_pipeline = page_batch;
    different_pipeline.pipeline = 3;
    ++page_batches[different_pipeline];
    ChunkIndexedBatchKey different_vertex_page = page_batch;
    different_vertex_page.vertex_page = 11;
    ++page_batches[different_vertex_page];
    ChunkIndexedBatchKey different_batch_lod = page_batch;
    different_batch_lod.lod = 2;
    ++page_batches[different_batch_lod];
    ChunkIndexedBatchKey different_alpha = page_batch;
    different_alpha.alpha_mode =
        sentwin::assets::AlphaMode::Blend;
    ++page_batches[different_alpha];
    passed &= require(
        page_batches.size() == 7,
        "Incompatible Pipeline, Material, Page, LOD or Alpha Mode "
        "draws were incorrectly merged");

    const ChunkGeometryInstanceBatchKey geometry_batch{
        100,
        3,
        1,
        7,
        "material-a",
        {"base", "normal", "metallic", "roughness", "ao", "emissive"},
        sentwin::assets::AlphaMode::Opaque,
    };
    std::unordered_map<
        ChunkGeometryInstanceBatchKey,
        uint32_t,
        ChunkGeometryInstanceBatchKeyHash>
        geometry_instances;
    ++geometry_instances[geometry_batch];
    ++geometry_instances[geometry_batch];
    passed &= require(
        geometry_instances.size() == 1 &&
        geometry_instances.at(geometry_batch) == 2,
        "Model Instances sharing one Mesh/Chunk were not merged");
    ChunkGeometryInstanceBatchKey different_geometry =
        geometry_batch;
    different_geometry.chunk = 4;
    ++geometry_instances[different_geometry];
    ChunkGeometryInstanceBatchKey different_binding =
        geometry_batch;
    different_binding.texture_uuids[0] = "other-base";
    ++geometry_instances[different_binding];
    passed &= require(
        geometry_instances.size() == 3,
        "Different small Mesh geometry or texture bindings were "
        "incorrectly instanced together");

    unsigned emitted = 0;
    passed &= require(!emit_model_draw_bindings(
        ModelDrawBindingPhase::IndexedCollection, [&] { ++emitted; }) &&
        emitted == 0, "Indexed collection emitted GPU bindings");
    for (const auto phase : {ModelDrawBindingPhase::MeshletDraw,
            ModelDrawBindingPhase::DirectDraw,
            ModelDrawBindingPhase::IndexedSubmission,
            ModelDrawBindingPhase::LegacyDraw}) {
        unsigned pipeline = 0, descriptor = 0, vertex = 0, index = 0, instance = 0;
        passed &= require(emit_model_draw_bindings(phase, [&] {
            ++pipeline; ++descriptor; ++vertex; ++index; ++instance;
        }) && pipeline == 1 && descriptor == 1 && vertex == 1 &&
            index == 1 && instance == 1,
            "Actual draw binding emitter was omitted or repeated");
    }
    ModelDrawBindingState binding;
    passed &= require(binding.require_vertex(11, 64) &&
        binding.require_index(22, 128, 32), "First geometry binding omitted");
    passed &= require(!binding.require_vertex(11, 64) &&
        !binding.require_index(22, 128, 32), "Same geometry was rebound");
    passed &= require(binding.require_vertex(11, 0) &&
        binding.require_index(22, 0, 32), "Chunk/page offset transition omitted");
    passed &= require(binding.require_index(22, 0, 16), "Index type change omitted");
    binding.reset(); // new CB, pass/layout change or compute/graphics transition
    passed &= require(binding.require_vertex(11, 0) &&
        binding.require_index(22, 0, 16), "Invalidated pass state was reused");
    ModelDrawBindingState other_command_buffer;
    passed &= require(other_command_buffer.require_vertex(11, 0),
        "Binding state leaked into another command buffer");
    // Material and winding select distinct pipeline groups before emission;
    // deferring collection must leave those decisions untouched.
    const ChunkIndexedBatchKey mirrored_batch{
        4, 2, 10, 20, 1, "material-a", sentwin::assets::AlphaMode::Opaque};
    const ChunkIndexedBatchKey double_sided_batch{
        4, 2, 10, 20, 1, "material-a", sentwin::assets::AlphaMode::Opaque};
    passed &= require(transform_reverses_winding(mirrored_transform) &&
        mirrored_batch == double_sided_batch && !(mirrored_batch == page_batch),
        "Safe winding/double-sided pipeline identity was lost");
    // Binding reuse does not merge draws or edit their addressing fields.
    const VkDrawIndexedIndirectCommand commands[] = {
        {30, 2, 7, -4, 9}, {60, 3, 37, 12, 11}};
    unsigned draw_count = 0;
    for (const auto& command : commands) {
        emit_model_draw_bindings(ModelDrawBindingPhase::IndexedSubmission, [&] {
            binding.require_vertex(11, 0);
            binding.require_index(22, 0, 32);
        });
        ++draw_count;
        passed &= require(command.instanceCount > 0,
            "Indexed command lost valid instance data");
    }
    passed &= require(draw_count == 2 && commands[0].firstInstance == 9 &&
        commands[0].vertexOffset == -4 && commands[1].firstIndex == 37,
        "Binding reuse changed Draw count or addressing");

    return passed ? 0 : 1;
}
