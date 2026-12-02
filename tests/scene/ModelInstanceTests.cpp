#include "../../src/scene/ModelInstance.h"
#include "../../src/core/FrameDiagnostics.h"
#include "../../src/rhi/vulkan/VisibilityFrameCacheKey.h"
#include "../../src/rhi/vulkan/ModelMaterialFlags.h"
#include "../../src/rhi/vulkan/GpuMeshCache.h"
#include "../../src/scene/Frustum.h"
#include "../../src/scene/GameObject.h"
#include "../../src/scene/ModelComponent.h"
#include "../../src/scene/RenderProxy.h"
#include "../../src/scene/TransformComponent.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <algorithm>
#include <iostream>

namespace {

bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

bool near(float left, float right) {
    return std::abs(left - right) < 0.001f;
}
ModelInstanceMeshBinding cpu_binding(const char* id) {
    auto metadata=std::make_shared<sentwin::assets::MeshRenderMetadata>();metadata->handle.uuid=id;
    return {AssetHandle{id},std::move(metadata),"test-v1"};
}

} // namespace

int main() {
    const glm::mat4 test_view = glm::lookAt(
        glm::vec3(0.0f, 0.0f, 5.0f),
        glm::vec3(0.0f),
        glm::vec3(0.0f, 1.0f, 0.0f));
    glm::mat4 test_projection = glm::perspective(
        glm::radians(60.0f), 1.0f, 0.1f, 100.0f);
    test_projection[1][1] *= -1.0f;
    const Frustum test_frustum =
        Frustum::from_view_projection(test_projection * test_view);
    bool passed = true;
    passed &= require(
        test_frustum.intersects(
            Aabb(glm::vec3(-1.0f), glm::vec3(1.0f))),
        "Frustum rejected a visible AABB");
    passed &= require(
        !test_frustum.intersects(
            Aabb(glm::vec3(100.0f), glm::vec3(101.0f))),
        "Frustum accepted an AABB outside the view");

    using namespace sentwin::assets;
    auto model = std::make_shared<ModelAsset>();
    model->handle.uuid = "model-instance-test";
    model->name = "Factory";
    model->root_node = 0;
    model->bounds = Aabb(glm::vec3(0.0f), glm::vec3(1.0f));
    model->mesh_refs = {AssetHandle{"mesh-a"}, AssetHandle{"mesh-b"}};

    ModelNode root;
    root.name = "FactoryRoot";
    root.children = {1};
    root.source_node_path = "FactoryRoot";
    root.local_transform = glm::translate(glm::mat4(1.0f), glm::vec3(1, 0, 0));
    root.local_bounds = Aabb(glm::vec3(-1.0f), glm::vec3(1.0f));
    ModelNode machine;
    machine.name = "Machine";
    machine.parent_index = 0;
    machine.children = {2};
    machine.mesh_refs = model->mesh_refs;
    machine.source_node_path = "FactoryRoot/Machine";
    machine.local_transform = glm::translate(glm::mat4(1.0f), glm::vec3(0, 2, 0));
    machine.local_bounds = Aabb(glm::vec3(-0.5f), glm::vec3(0.5f));
    ModelNode part;
    part.name = "Part";
    part.parent_index = 1;
    part.source_node_path = "FactoryRoot/Machine/Part";
    part.local_transform = glm::translate(glm::mat4(1.0f), glm::vec3(0, 0, 3));
    part.local_bounds = Aabb(glm::vec3(-0.25f), glm::vec3(0.25f));
    model->nodes = {root, machine, part};

    ModelInstanceCreateInfo create_info;
    create_info.model = model;
    create_info.transform.position = glm::vec3(10, 0, 0);
    create_info.meshes.emplace("mesh-a",cpu_binding("mesh-a"));
    create_info.meshes.emplace("mesh-b",cpu_binding("mesh-b"));
    auto material = std::make_shared<sentwin::assets::MaterialAsset>();
    material->handle.uuid = "material-a";
    material->base_color = glm::vec4(0.8f, 0.1f, 0.2f, 0.6f);
    material->metallic = 0.7f;
    material->roughness = 0.25f;
    material->alpha_mode = AlphaMode::Blend;
    material->double_sided = true;
    const auto add_texture = [&](MaterialTextureSemantic semantic,
                                 const char* uuid) {
        MaterialTextureBinding binding;
        binding.semantic = semantic;
        binding.texture_ref.uuid = uuid;
        material->textures.push_back(std::move(binding));
    };
    add_texture(MaterialTextureSemantic::BaseColor, "texture-base");
    add_texture(MaterialTextureSemantic::Normal, "texture-normal");
    add_texture(
        MaterialTextureSemantic::MetallicRoughness, "texture-mr");
    add_texture(MaterialTextureSemantic::Occlusion, "texture-ao");
    add_texture(MaterialTextureSemantic::Emissive, "texture-emissive");
    material->textures[0].texcoord_set = 1;
    material->textures[0].uv_transform[0][0] = 2.0f;
    material->textures[0].uv_transform[1][1] = 3.0f;
    material->textures[0].uv_transform[2][0] = 0.25f;
    material->textures[0].uv_transform[2][1] = -0.5f;
    material->textures[1].uv_transform[0][0] = 0.5f;
    material->textures[2].texcoord_set = 1;
    material->textures[2].uv_transform[2][0] = 0.75f;
    create_info.materials.push_back(material);

    std::string error;
    std::unique_ptr<ModelInstance> instance =
        ModelInstance::create(std::move(create_info), &error);
    if (!require(instance != nullptr, error.c_str())) return 1;

    passed &= require(instance->nodes().size() == 3,
        "ModelInstance did not preserve all nodes");
    passed &= require(instance->nodes()[1].name == "Machine" &&
        instance->nodes()[1].parent_index == 0 &&
        instance->nodes()[1].children == std::vector<uint32_t>{2},
        "ModelInstance did not preserve node hierarchy or names");
    passed &= require(instance->nodes()[1].meshes.size() == 2,
        "ModelInstance node did not retain multiple Mesh bindings");
    const ModelInstanceMaterial& instance_material =
        instance->material(AssetHandle{"material-a"});
    passed &= require(!instance_material.use_vertex_colors &&
        (static_cast<unsigned>(sentwin::rhi::vulkan::model_material_flags(instance_material, true)) &
            sentwin::rhi::vulkan::kIgnoreModelVertexColors) != 0,
        "Default model draw must bypass auxiliary black vertex colors");
    auto tinted_material = instance_material;
    tinted_material.use_vertex_colors = true;
    const auto plain_flags = static_cast<unsigned>(
        sentwin::rhi::vulkan::model_material_flags(instance_material, true));
    const auto tinted_flags = static_cast<unsigned>(
        sentwin::rhi::vulkan::model_material_flags(tinted_material, true));
    passed &= require((plain_flags ^ tinted_flags) == sentwin::rhi::vulkan::kIgnoreModelVertexColors &&
        (plain_flags & 8) == 0,
        "Vertex tint flag must not alter texture, alpha, sidedness or instancing bits");
    passed &= require(
        near(instance_material.base_color.r, 0.8f) &&
        near(instance_material.base_color.a, 0.6f) &&
        near(instance_material.metallic, 0.7f) &&
        near(instance_material.roughness, 0.25f) &&
        instance_material.alpha_mode == AlphaMode::Blend &&
        instance_material.double_sided &&
        instance_material.base_color_texture_ref.uuid == "texture-base" &&
        instance_material.normal_texture_ref.uuid == "texture-normal" &&
        instance_material.metallic_texture_ref.uuid == "texture-mr" &&
        instance_material.roughness_texture_ref.uuid == "texture-mr" &&
        instance_material.packed_metallic_roughness &&
        instance_material.occlusion_texture_ref.uuid == "texture-ao" &&
        instance_material.emissive_texture_ref.uuid ==
            "texture-emissive",
        "ModelInstance did not preserve imported basic material semantics");
    passed &= require(
        instance_material.base_color_uv.texcoord_set == 1 &&
        near(instance_material.base_color_uv.transform[0][0], 2.0f) &&
        near(instance_material.base_color_uv.transform[1][1], 3.0f) &&
        near(instance_material.base_color_uv.transform[2][0], 0.25f) &&
        near(instance_material.base_color_uv.transform[2][1], -0.5f) &&
        instance_material.normal_uv.texcoord_set == 0 &&
        near(instance_material.normal_uv.transform[0][0], 0.5f) &&
        instance_material.metallic_uv.texcoord_set == 1 &&
        instance_material.roughness_uv.texcoord_set == 1 &&
        near(instance_material.metallic_uv.transform[2][0], 0.75f) &&
        near(instance_material.roughness_uv.transform[2][0], 0.75f),
        "ModelInstance did not preserve independent texture UV sets and transforms");

    const glm::vec3 root_position = glm::vec3(instance->nodes()[0].world_transform[3]);
    const glm::vec3 machine_position = glm::vec3(instance->nodes()[1].world_transform[3]);
    const glm::vec3 part_position = glm::vec3(instance->nodes()[2].world_transform[3]);
    passed &= require(near(root_position.x, 11.0f),
        "Instance transform was not applied to root node");
    passed &= require(near(machine_position.x, 11.0f) && near(machine_position.y, 2.0f),
        "Parent and local transforms were not accumulated");
    passed &= require(near(part_position.x, 11.0f) &&
        near(part_position.y, 2.0f) && near(part_position.z, 3.0f),
        "Nested node world transform is incorrect");

    const uint64_t stable_root_local_generation =
        instance->nodes()[0].transform_generation;
    const uint64_t stable_root_world_generation =
        instance->nodes()[0].world_transform_generation;
    const uint64_t stable_machine_local_generation =
        instance->nodes()[1].transform_generation;
    const uint64_t stable_machine_world_generation =
        instance->nodes()[1].world_transform_generation;
    const uint64_t stable_part_world_generation =
        instance->nodes()[2].world_transform_generation;
    const uint64_t stable_machine_bounds_generation =
        instance->nodes()[1].bounds_generation;
    {
        namespace fd = sentwin::core::diagnostics;
        fd::Frame stationary(true, nullptr);
        instance->update_world_transforms();
        passed &= require(instance->last_updated_nodes().empty() &&
            fd::state.counters[static_cast<size_t>(fd::Counter::ModelWorldRecompute)] == 0 &&
            fd::state.counters[static_cast<size_t>(fd::Counter::ModelBoundsRecompute)] == 0,
            "Stationary update recomputed World Transform or Bounds");
    }
    passed &= require(
        instance->nodes()[0].transform_generation ==
            stable_root_local_generation &&
        instance->nodes()[0].world_transform_generation ==
            stable_root_world_generation &&
        instance->nodes()[1].world_transform_generation ==
            stable_machine_world_generation,
        "Stable ModelNode Transform unexpectedly changed Generation");
    instance->nodes()[1].local_transform = glm::translate(
        glm::mat4(1.0f), glm::vec3(0, 4, 0));
    instance->nodes()[1].mark_transform_dirty();
    instance->update_world_transforms();
    passed &= require(
        instance->nodes()[0].transform_generation ==
            stable_root_local_generation &&
        instance->nodes()[0].world_transform_generation ==
            stable_root_world_generation &&
        instance->nodes()[1].transform_generation ==
            stable_machine_local_generation + 1 &&
        instance->nodes()[1].world_transform_generation ==
            stable_machine_world_generation + 1 &&
        instance->nodes()[2].world_transform_generation ==
            stable_part_world_generation + 1 &&
        instance->nodes()[1].bounds_generation >
            stable_machine_bounds_generation &&
        !instance->nodes()[1].transform_dirty &&
        !instance->nodes()[1].world_transform_dirty &&
        !instance->nodes()[1].bounds_dirty,
        "ModelNode Dirty propagation or Generation update is invalid");

    std::unique_ptr<ModelInstance> duplicate =
        instance->clone("Factory Copy");
    duplicate->transform().position = glm::vec3(20.0f, 0.0f, 0.0f);
    duplicate->update_world_transforms();
    passed &= require(
        duplicate->name() == "Factory Copy" &&
        duplicate->model_ref().uuid == instance->model_ref().uuid,
        "Duplicated ModelInstance did not retain ModelRef or its new name");
    passed &= require(
        near(instance->transform().position.x, 10.0f) &&
        near(duplicate->transform().position.x, 20.0f),
        "Duplicated ModelInstance Transform is not independent");
    passed &= require(
        near(glm::vec3(duplicate->nodes()[0].world_transform[3]).x, 21.0f),
        "Duplicated ModelInstance did not refresh node World Transform");
    instance->set_active(false);
    std::unique_ptr<ModelInstance> inactive_duplicate =
        instance->clone("Inactive Factory Copy");
    passed &= require(
        !inactive_duplicate->active(),
        "Duplicated ModelInstance did not preserve Active state");

    // Scene clones share only immutable CPU metadata, never a GPU lease.
    std::unique_ptr<ModelInstance> shared_instance_a =
        instance->clone("Shared Instance A");
    std::unique_ptr<ModelInstance> shared_instance_b =
        instance->clone("Shared Instance B");
    std::weak_ptr<const sentwin::assets::MeshRenderMetadata>
        shared_instance_mesh =
            shared_instance_a->nodes()[1].meshes[0].metadata;
    const long shared_owner_count = shared_instance_mesh.use_count();
    shared_instance_a.reset();
    passed &= require(
        !shared_instance_mesh.expired() &&
        shared_instance_mesh.use_count() == shared_owner_count - 1,
        "Deleting one shared Model Instance released its CPU metadata");
    shared_instance_b.reset();
    passed &= require(
        !shared_instance_mesh.expired() &&
        shared_instance_mesh.use_count() == shared_owner_count - 2,
        "Deleting the last additional shared Model Instance corrupted "
        "the original instance CPU metadata ownership");

    GameObject model_object("Factory Adapter");
    TransformComponent* adapter_transform =
        model_object.add_component<TransformComponent>(
            instance->transform());
    ModelComponent* model_component =
        model_object.add_component<ModelComponent>(
            instance->model_ref(),
            instance.get());
    passed &= require(
        adapter_transform != nullptr &&
        model_component != nullptr &&
        model_component->model_ref() == instance->model_ref() &&
        model_component->runtime_instance() == instance.get(),
        "ModelComponent did not preserve ModelRef/runtime association");
    passed &= require(
        model_component->runtime_instance()->nodes().size() == 3 &&
        model_component->runtime_instance()->nodes()[1].meshes.size() == 2,
        "ModelComponent did not retain access to ModelNode/GPU Mesh bindings");
    ModelRenderProxy render_proxy =
        extract_model_render_proxy(model_object, *model_component);
    passed &= require(
        render_proxy.game_object_id == model_object.id() &&
        render_proxy.selection_id.game_object_id == model_object.id() &&
        !render_proxy.selection_id.selects_model_node() &&
        render_proxy.model_ref == instance->model_ref() &&
        render_proxy.runtime_instance == instance.get() &&
        render_proxy.nodes.size() == instance->nodes().size() &&
        render_proxy.nodes[1].node_index == 1 &&
        render_proxy.nodes[1].name == instance->nodes()[1].name &&
        render_proxy.nodes[1].source_node_path ==
            instance->nodes()[1].source_node_path &&
        render_proxy.nodes[1].mesh_range_begin == 0 &&
        render_proxy.nodes[1].mesh_range_count == 2 &&
        render_proxy.mesh_ranges.size() == 2 &&
        render_proxy.mesh_ranges[0].mesh_ref.uuid == "mesh-a" &&
        render_proxy.mesh_ranges[1].mesh_ref.uuid == "mesh-b" &&
        !render_proxy.mesh_ranges[0].gpu_mesh && render_proxy.mesh_ranges[0].metadata ==
            instance->nodes()[1].meshes[0].metadata &&
        near(glm::vec3(render_proxy.nodes[1].transform[3]).x, 11.0f) &&
        near(glm::vec3(render_proxy.nodes[1].transform[3]).y, 4.0f) &&
        render_proxy.nodes[1].transform_generation ==
            instance->nodes()[1].transform_generation &&
        render_proxy.nodes[1].world_transform_generation ==
            instance->nodes()[1].world_transform_generation &&
        render_proxy.nodes[1].bounds_generation ==
            instance->nodes()[1].bounds_generation &&
        render_proxy.nodes[1].world_bounds.valid() &&
        render_proxy.nodes[1].hierarchy_world_bounds.valid(),
        "RenderProxy did not flatten ModelNode Transform/Mesh ranges");
    passed &= require(
        render_proxy.node_from_source_path(
            instance->nodes()[1].source_node_path) ==
            &render_proxy.nodes[1],
        "RenderProxy lost the source/business ModelNode mapping");
    passed &= require(
        render_proxy.node_selection(1).selects_model_node() &&
        render_proxy.node_selection(1).model_node_index == 1 &&
        render_proxy.node_selection(99) == render_proxy.selection_id,
        "RenderProxy ModelNode SelectionId mapping is invalid");
    const auto* stable_mesh_range_storage =
        render_proxy.mesh_ranges.data();
    const uint64_t stable_proxy_source_generation =
        render_proxy.source_update_generation;
    passed &= require(
        !update_model_render_proxy(
            render_proxy, model_object, *model_component) &&
        render_proxy.mesh_ranges.data() == stable_mesh_range_storage &&
        render_proxy.source_update_generation ==
            stable_proxy_source_generation,
        "Static Model RenderProxy was rebuilt instead of reused");
    const uint64_t state_generation = instance->update_generation();
    const std::string preserved_business_path =
        instance->nodes()[1].source_node_path;
    const bool toggled_active = !instance->active();
    instance->set_name("Factory Adapter Renamed");
    instance->set_active(toggled_active);
    update_model_render_proxy(
        render_proxy, model_object, *model_component);
    passed &= require(
        instance->update_generation() == state_generation + 2,
        "Model name/Active changes did not advance Generation");
    passed &= require(
        render_proxy.source_update_generation ==
            instance->update_generation(),
        "RenderProxy did not consume the Model state Generation");
    passed &= require(
        instance->nodes()[1].source_node_path == preserved_business_path,
        "Model state change altered the business node path");
    passed &= require(
        instance->nodes()[1].name == "Machine",
        "Model state change altered the imported node name");
    const uint64_t proxy_part_world_generation =
        render_proxy.nodes[2].world_transform_generation;
    instance->nodes()[2].local_transform = glm::translate(
        glm::mat4(1.0f), glm::vec3(0, 0, 5));
    instance->nodes()[2].mark_transform_dirty();
    passed &= require(
        instance->update_world_transforms() &&
        update_model_render_proxy(
            render_proxy, model_object, *model_component) &&
        render_proxy.mesh_ranges.data() == stable_mesh_range_storage &&
        render_proxy.nodes[2].world_transform_generation ==
            proxy_part_world_generation + 1 &&
        near(glm::vec3(render_proxy.nodes[2].transform[3]).z, 5.0f),
        "Dirty ModelNode did not incrementally update RenderProxy");
    std::unique_ptr<Component> cloned_model_component =
        model_component->clone();
    const auto* cloned_model =
        dynamic_cast<const ModelComponent*>(cloned_model_component.get());
    passed &= require(
        cloned_model != nullptr &&
        cloned_model->model_ref() == instance->model_ref() &&
        cloned_model->runtime_instance() == nullptr,
        "ModelComponent clone aliased Scene-owned runtime state");

    sentwin::rhi::vulkan::GpuMeshCache gpu_cache;
    const sentwin::rhi::vulkan::GpuMeshCacheKey version_one{
        "shared-mesh", "5:content-a",
        sentwin::rhi::vulkan::kGpuMeshLayoutVersion};
    bool first_hit = true;
    auto shared_a = gpu_cache.acquire(
        version_one, 4096, 1,
        [] { return std::make_shared<sentwin::rhi::vulkan::GpuMesh>(); },
        &first_hit);
    bool second_hit = false;
    const auto populated_generation = gpu_cache.topology_generation();
    auto shared_b = gpu_cache.acquire(
        version_one, 4096, 1,
        [] { return std::make_shared<sentwin::rhi::vulkan::GpuMesh>(); },
        &second_hit);
    passed &= require(
        shared_a && shared_a == shared_b && !first_hit && second_hit &&
        gpu_cache.statistics().upload_count == 1 &&
        gpu_cache.topology_generation() == populated_generation,
        "GpuMeshCache did not share one upload between instances");

    sentwin::rhi::vulkan::GpuMeshCache deletion_cache;
    {
        sentwin::rhi::vulkan::GpuMeshCache many;
        for (size_t index = 0; index < 512; ++index)
            many.acquire({"unrelated-" + std::to_string(index), "a", 4}, 1, 1,
                [] { return std::make_shared<sentwin::rhi::vulkan::GpuMesh>(); });
        auto old = many.acquire({"target", "a", 4}, 1, 1,
            [] { return std::make_shared<sentwin::rhi::vulkan::GpuMesh>(); });
        auto replacement = many.acquire({"target", "b", 4}, 1, 2,
            [] { return std::make_shared<sentwin::rhi::vulkan::GpuMesh>(); });
        passed &= require(old && replacement && old != replacement &&
            many.statistics().stale_version_checks == 1 && many.statistics().active_entries == 513 &&
            many.statistics().retired_entries == 1,
            "GPU cache version retirement visited unrelated Meshes or changed replacement lifetime");
    }
    auto deleted_instance_a = deletion_cache.acquire(
        version_one, 4096, 1,
        [] { return std::make_shared<sentwin::rhi::vulkan::GpuMesh>(); });
    auto deleted_instance_b = deletion_cache.acquire(
        version_one, 4096, 1,
        [] { return std::make_shared<sentwin::rhi::vulkan::GpuMesh>(); });
    passed &= require(
        deletion_cache.detailed_statistics().reference_count == 2,
        "Shared deletion test did not begin with two instance references");
    deleted_instance_a.reset();
    passed &= require(
        deletion_cache.detailed_statistics().reference_count == 1 &&
        deletion_cache.statistics().active_entries == 1,
        "Deleting one Model Instance did not preserve the shared cache entry");
    deleted_instance_b.reset();
    passed &= require(
        deletion_cache.detailed_statistics().reference_count == 0 &&
        deletion_cache.statistics().active_entries == 1,
        "Deleting the last shared Model Instance left a runtime reference");

    std::weak_ptr<sentwin::rhi::vulkan::GpuMesh> old_version = shared_a;
    const sentwin::rhi::vulkan::GpuMeshCacheKey version_two{
        "shared-mesh", "5:content-b",
        sentwin::rhi::vulkan::kGpuMeshLayoutVersion};
    auto replacement = gpu_cache.acquire(
        version_two, 8192, 10,
        [] { return std::make_shared<sentwin::rhi::vulkan::GpuMesh>(); });
    shared_a.reset();
    gpu_cache.collect_garbage(100);
    passed &= require(
        replacement && !old_version.expired() &&
        gpu_cache.topology_generation() > populated_generation &&
        gpu_cache.statistics().retired_entries == 1,
        "Version replacement destroyed a GpuMesh still used by an instance");
    shared_b.reset();
    gpu_cache.collect_garbage(100);
    passed &= require(
        old_version.expired() &&
        gpu_cache.statistics().retired_entries == 0 &&
        gpu_cache.statistics().eviction_count == 1,
        "Unused retired GpuMesh was not destroyed after the safety epoch");
    std::weak_ptr<sentwin::rhi::vulkan::GpuMesh> active_version = replacement;
    gpu_cache.clear();
    passed &= require(
        !active_version.expired(),
        "Clearing the cache destroyed an instance-owned GpuMesh");
    replacement.reset();
    passed &= require(
        active_version.expired(),
        "GpuMesh survived after cache and all instance references were released");

    sentwin::rhi::vulkan::GpuMeshCache cleanup_cache;
    const sentwin::rhi::vulkan::GpuMeshCacheKey cleanup_key_a{
        "cleanup-a", "5:a",
        sentwin::rhi::vulkan::kGpuMeshLayoutVersion};
    const sentwin::rhi::vulkan::GpuMeshCacheKey cleanup_key_b{
        "cleanup-b", "5:b",
        sentwin::rhi::vulkan::kGpuMeshLayoutVersion};
    auto cleanup_a = cleanup_cache.acquire(
        cleanup_key_a, 1024, 1,
        [] { return std::make_shared<sentwin::rhi::vulkan::GpuMesh>(); });
    auto cleanup_b = cleanup_cache.acquire(
        cleanup_key_b, 2048, 1,
        [] { return std::make_shared<sentwin::rhi::vulkan::GpuMesh>(); });
    cleanup_cache.invalidate("cleanup-a", 1, 2);
    cleanup_cache.invalidate("cleanup-b", 1, 2);
    cleanup_a.reset();
    cleanup_b.reset();
    passed &= require(
        cleanup_cache.collect_garbage(2, 16, 64 * 1024 * 1024)
                .resources == 0,
        "Retired GpuMesh was released before the in-flight safety epoch");
    const auto first_cleanup =
        cleanup_cache.collect_garbage(3, 1, 64 * 1024 * 1024);
    passed &= require(
        first_cleanup.resources == 1 &&
        cleanup_cache.statistics().retired_entries == 1,
        "GpuMesh cleanup did not obey the per-frame resource budget");
    const auto second_cleanup =
        cleanup_cache.collect_garbage(4, 16, 64 * 1024 * 1024);
    passed &= require(
        second_cleanup.resources == 1 &&
        cleanup_cache.statistics().retired_entries == 0,
        "GpuMesh cleanup did not finish on a later frame");
    namespace fd = sentwin::core::diagnostics;
    uint64_t material_signature = 0;
    {
        fd::Frame profile(true, nullptr);
        material_signature = instance->visibility_material_signature();
        for (int i = 0; i < 100; ++i)
            passed &= require(instance->visibility_material_signature() == material_signature,
                "Static material signature was not stable");
        passed &= require(fd::state.counters[static_cast<size_t>(fd::Counter::VisibilityMaterialRebuild)] == 1 &&
            fd::state.counters[static_cast<size_t>(fd::Counter::VisibilityMaterialReuse)] == 100,
            "Static material signature rebuilt its table on cache hits");
    }
    const auto binding_version = instance->resource_binding_version();
    instance->transform().position.x += 1;
    instance->update_world_transforms();
    instance->set_name("Renamed without rebinding");
    instance->set_active(!instance->active());
    passed &= require(instance->resource_binding_version() == binding_version,
        "Ordinary Transform/name/Active changes invalidated resource membership");
    auto version_clone = instance->clone("Undo replacement");
    passed &= require(instance->visibility_material_signature() == material_signature &&
        version_clone->visibility_material_signature() == material_signature,
        "Transform or Undo clone changed immutable material contents");
    passed &= require(version_clone->resource_binding_version() != binding_version,
        "Replacement/Undo clone reused an old resource binding version");
    instance->mark_resource_bindings_changed();
    {
        fd::Frame profile(true, nullptr);
        passed &= require(instance->visibility_material_signature() == material_signature &&
            fd::state.counters[static_cast<size_t>(fd::Counter::VisibilityMaterialRebuild)] == 1,
            "Explicit binding version did not invalidate material signature");
    }
    material->use_vertex_colors = true;
    ModelInstanceCreateInfo material_replacement_info;
    material_replacement_info.model = model;
    material_replacement_info.meshes.emplace("mesh-a",cpu_binding("mesh-a"));
    material_replacement_info.meshes.emplace("mesh-b",cpu_binding("mesh-b"));
    material_replacement_info.materials.push_back(material);
    std::string replacement_error;
    auto material_replacement = ModelInstance::create(std::move(material_replacement_info), &replacement_error);
    passed &= require(material_replacement != nullptr, replacement_error.c_str());
    passed &= require(material_replacement &&
        material_replacement->material(AssetHandle{"material-a"}).use_vertex_colors &&
        material_replacement->visibility_material_signature() != material_signature &&
        instance->visibility_material_signature() == material_signature,
        "Material replacement kept an old signature or mutated immutable old instance");
    sentwin::rhi::vulkan::GpuMesh replacement_a, replacement_b;
    const auto original_gpu_identity = replacement_a.resource_identity();
    replacement_a.destroy();
    passed &= require(replacement_a.resource_identity() != original_gpu_identity &&
        replacement_a.resource_identity() != replacement_b.resource_identity(),
        "GPU replacement/reimport could reuse an old key identity");
    {
        using namespace sentwin::rhi::vulkan;
        SceneRenderData snapshot;
        snapshot.extraction_scope = next_scene_render_scope();
        snapshot.models.emplace_back();
        auto& proxy = snapshot.models.back();
        proxy.game_object_id = GameObjectId::generate();
        proxy.runtime_instance = instance.get();
        proxy.nodes.emplace_back();
        proxy.nodes[0].world_transform_generation = 1;
        proxy.nodes[0].bounds_generation = 1;
        VulkanVisibilityViewInput view;
        view.camera.viewport_width = 640;
        view.camera.viewport_height = 480;
        const auto key = make_visibility_cache_key(snapshot, view, 1);
        GpuMeshChunk chunk;
        VisibilityFrameCacheKey chunk_key;
        append_visibility_chunk_key(chunk_key, chunk, 0);
        chunk.vertex_range.generation = 1;
        VisibilityFrameCacheKey modified_chunk_key;
        append_visibility_chunk_key(modified_chunk_key, chunk, 0);
        passed &= require(modified_chunk_key != chunk_key,
            "Range Generation did not change visibility key");
        chunk_key = modified_chunk_key;
        ++chunk.vertex_range.offset;
        modified_chunk_key = {};
        append_visibility_chunk_key(modified_chunk_key, chunk, 0);
        passed &= require(modified_chunk_key != chunk_key,
            "Range replacement with equal generation did not invalidate visibility key");
        chunk_key = modified_chunk_key;
        chunk.residency = GpuMeshChunk::ResidencyState::Resident;
        modified_chunk_key = {};
        append_visibility_chunk_key(modified_chunk_key, chunk, 0);
        passed &= require(modified_chunk_key != chunk_key,
            "Residency completion did not invalidate visibility key");
        ++snapshot.generation; // unrelated Scene edits are not membership changes
        ++view.scene_generation;
        passed &= require(make_visibility_cache_key(snapshot, view, 1) == key,
            "General Scene generation invalidated unchanged visibility contents");
        view.camera.view_projection[3][0] += 1;
        passed &= require(make_visibility_cache_key(snapshot, view, 1) != key,
            "Camera change failed to invalidate visibility key");
        view.camera.view_projection[3][0] -= 1;
        ++view.camera.viewport_width;
        passed &= require(make_visibility_cache_key(snapshot, view, 1) != key,
            "Viewport resize failed to invalidate visibility key");
        --view.camera.viewport_width;
        view.depth_history_valid = !view.depth_history_valid;
        passed &= require(make_visibility_cache_key(snapshot, view, 1) != key,
            "Hi-Z history validity was frozen");
        view.depth_history_valid = !view.depth_history_valid;
        ++proxy.nodes[0].bounds_generation;
        passed &= require(make_visibility_cache_key(snapshot, view, 1) != key,
            "Bounds change failed to invalidate visibility key");
        --proxy.nodes[0].bounds_generation;
        ++proxy.nodes[0].world_transform_generation;
        passed &= require(make_visibility_cache_key(snapshot, view, 1) != key,
            "Transform change failed to invalidate visibility key");
        --proxy.nodes[0].world_transform_generation;
        proxy.active = !proxy.active;
        passed &= require(make_visibility_cache_key(snapshot, view, 1) != key,
            "Active change failed to invalidate visibility key");
        proxy.active = !proxy.active;
        auto saved = snapshot.models;
        snapshot.models.clear();
        passed &= require(make_visibility_cache_key(snapshot, view, 1) != key,
            "Deleted model retained old visibility membership");
        snapshot.models = std::move(saved);
        snapshot.models[0].runtime_instance = version_clone.get();
        passed &= require(make_visibility_cache_key(snapshot, view, 1) != key,
            "Undo replacement retained old instance identity");
        snapshot.models[0].runtime_instance = instance.get();
        snapshot.extraction_scope = next_scene_render_scope();
        passed &= require(make_visibility_cache_key(snapshot, view, 1) != key,
            "Scene switch retained old extraction scope");
    }
    passed &= require(instance->resource_binding_version() != binding_version,
        "Explicit resource binding mutation did not invalidate its collection");
    {
        auto branch = instance->clone("Local subtree verification");
        ModelInstanceNode sibling;
        sibling.parent_index = 0;
        sibling.local_bounds = Aabb(glm::vec3(-0.5f), glm::vec3(0.5f));
        sibling.local_transform = glm::translate(glm::mat4(1), glm::vec3(100, 0, 0));
        branch->nodes().push_back(sibling);
        branch->nodes()[0].children.push_back(3);
        branch->update_world_transforms();
        const auto sibling_world = branch->nodes()[3].world_transform_generation;
        const auto sibling_bounds = branch->nodes()[3].bounds_generation;
        branch->nodes()[1].local_transform[3][0] += 2;
        branch->nodes()[1].mark_transform_dirty();
        {
            fd::Frame profile(true, nullptr);
            branch->update_world_transforms();
            passed &= require(fd::state.counters[static_cast<size_t>(fd::Counter::ModelWorldRecompute)] == 2 &&
                branch->nodes()[3].world_transform_generation == sibling_world &&
                branch->nodes()[3].bounds_generation == sibling_bounds,
                "Parent edit recomputed an unrelated sibling subtree");
        }
        branch->nodes()[1].local_transform = glm::scale(glm::mat4(1), glm::vec3(-2, 3, 1));
        branch->nodes()[1].mark_transform_dirty();
        branch->update_world_transforms();
        passed &= require(branch->nodes()[1].world_bounds.valid() && branch->nodes()[2].world_bounds.valid() &&
            branch->nodes()[3].world_transform_generation == sibling_world,
            "Negative scale broke Bounds or unrelated subtree isolation");
    }
    render_proxy = extract_model_render_proxy(model_object, *model_component);
    const auto old_binding = instance->nodes()[1].meshes[0].metadata;
    const auto unchanged_pose = instance->update_generation();
    instance->nodes()[1].meshes[0].metadata=cpu_binding("mesh-a").metadata;
    instance->mark_resource_bindings_changed();
    passed &= require(update_model_render_proxy(render_proxy, model_object, *model_component) &&
        instance->update_generation() == unchanged_pose &&
        render_proxy.source_resource_binding_version == instance->resource_binding_version() &&
        !render_proxy.mesh_ranges[0].gpu_mesh &&
        render_proxy.mesh_ranges[0].metadata == instance->nodes()[1].meshes[0].metadata,
        "Binding replacement without pose change retained old RenderProxy ranges");
    instance->nodes()[1].meshes[0].metadata = old_binding;
    instance->mark_resource_bindings_changed();
    {
    const auto material_bindings=instance->resource_binding_version(),material_pose=instance->update_generation();
    const auto material_publication_before=instance->material_generation();
    auto replacement=*material;replacement.base_color={.1f,.2f,.3f,.7f};replacement.alpha_mode=AlphaMode::Mask;
    auto material_duplicate=instance->clone("shared material duplicate");
    passed &= require(instance->publish_material(material->handle.uuid,replacement)&&material_duplicate->publish_material(material->handle.uuid,replacement),"Shared material update did not reach both derived instances");
    passed &= require(instance->material_generation()==material_publication_before+1 && instance->resource_binding_version()==material_bindings && instance->update_generation()==material_pose,
        "Material publication changed geometry bindings or pose");
    passed &= require(instance->material(material->handle).base_color==replacement.base_color && !instance->publish_material(material->handle.uuid,replacement),"Material update not visible or unchanged update advanced generation");
    passed &= require(!instance->publish_material("other-uuid",replacement),"Material update crossed identity");
    passed &= require(instance->publish_material(material->handle.uuid,*material)&&instance->material(material->handle).base_color==material->base_color,"Cancel did not restore derived material");
    auto remapped_model=std::make_shared<ModelAsset>(*model);remapped_model->material_remaps[material->handle.uuid]="authored-shared";
    ModelInstanceCreateInfo remapped_info;remapped_info.model=remapped_model;remapped_info.materials={material};
    remapped_info.meshes.emplace("mesh-a",cpu_binding("mesh-a"));remapped_info.meshes.emplace("mesh-b",cpu_binding("mesh-b"));
    auto remapped_instance=ModelInstance::create(std::move(remapped_info),&error);
    passed &= require(remapped_instance && remapped_instance->publish_material("authored-shared",replacement) &&
        remapped_instance->material(material->handle).base_color==replacement.base_color && !remapped_instance->publish_material(material->handle.uuid,*material),
        "Authored UUID update lost stable imported slot mapping");
    }
    {
        auto slots_model=std::make_shared<ModelAsset>(*model);
        auto geometry=std::make_shared<MeshRenderMetadata>();geometry->handle.uuid="mesh-a";geometry->texcoord_set_count=2;
        SubMesh a;a.first_index=0;a.index_count=3;a.material_ref=material->handle;
        SubMesh b=a;b.first_index=3;
        geometry->submeshes={a,b};
        ModelInstanceCreateInfo info;info.model=slots_model;info.materials={material};
        info.source_materials.emplace(material->handle.uuid,*material);
        info.meshes.emplace("mesh-a",ModelInstanceMeshBinding{geometry->handle,geometry,"content-A"});
        info.meshes.emplace("mesh-b",cpu_binding("mesh-b"));
        auto first=ModelInstance::create(info,&error);auto second=ModelInstance::create(info,&error);
        passed &= require(first&&second&&first->material_slots().size()==2,"Real submesh slots not extracted");
        if(!first||!second)return 1;
        const auto id=first->material_slots()[0].id;
        passed &= require(first->material_slot(id)&&second->material_slot(id)&&id!=first->material_slots()[1].id,
            "Slot identity is not stable or distinct for submesh ranges");
        const auto geometry_generation=first->resource_binding_version();
        first->set_material_overrides({{id,"custom"}});
        auto custom=*material;custom.base_color={0,1,0,1};custom.textures[0].texture_ref.uuid="new-override-texture";
        first->publish_material("custom",custom);
        passed &= require(first->material(1,"mesh-a",0,material->handle).base_color==custom.base_color &&
            first->material(1,"mesh-a",1,material->handle).base_color==material->base_color &&
            second->material(1,"mesh-a",0,material->handle).base_color==material->base_color &&
            first->material_source_uuid(1,"mesh-a",0,material->handle)=="custom",
            "Object/slot override leaked into a sibling or shared instance");
        passed &= require(first->resource_binding_version()==geometry_generation,"Material assignment rebuilt geometry");
        std::vector<ModelRuntimeResourceKey> texture_references;
        first->append_material_texture_references(texture_references);
        passed &= require(std::any_of(texture_references.begin(),texture_references.end(),[](const auto& ref){return ref.uuid=="new-override-texture";}),
            "Override texture missing from existing runtime resource reference collection");
        auto changed=info;changed.meshes.at("mesh-a").content_version="content-B";
        auto reimported=ModelInstance::create(changed,&error);reimported->set_material_overrides({{id,"custom"}});
        passed &= require(!reimported->material_slot(id)&&!reimported->publish_material("custom",custom)&&
            reimported->material(1,"mesh-a",0,material->handle).base_color==material->base_color,
            "Unmatched reimport applied an orphan override to a new slot");
        changed=info;changed.source_materials.at(material->handle.uuid).name="different-source";
        auto reordered=ModelInstance::create(changed,&error);
        passed &= require(!reordered->material_slot(id),"Reused ordinal material UUID silently matched different source");
        first->set_material_overrides({});
        texture_references.clear();first->append_material_texture_references(texture_references);
        passed &= require(std::none_of(texture_references.begin(),texture_references.end(),[](const auto& ref){return ref.uuid=="new-override-texture";}),
            "Cleared override still retained by current instance resource collection");
        passed &= require(first->material(1,"mesh-a",0,material->handle).base_color==material->base_color,
            "Clearing override did not inherit original material");
        auto duplicate=first->clone("copy");
        passed &= require(duplicate->source_material(id)&&duplicate->source_material(id)->name==material->name,
            "Clone lost read-only source material");
    }
    return passed ? 0 : 1;
}
