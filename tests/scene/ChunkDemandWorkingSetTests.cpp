#include "../../src/rhi/vulkan/VulkanVisibilitySystem.h"
#include "../../src/core/FrameDiagnostics.h"
#include "../../src/core/Log.h"
#include <glm/gtc/matrix_transform.hpp>
#include <iostream>

using namespace sentwin::rhi::vulkan;
using namespace sentwin::assets;
namespace fd = sentwin::core::diagnostics;

namespace {
bool check(bool value, const char* message) {
    if (!value) std::cerr << message << '\n';
    return value;
}
MeshAsset triangle() {
    MeshAsset mesh;
    mesh.handle.uuid = "demand-test-mesh";
    mesh.name = "Triangle";
    mesh.geometry.vertices.positions = {{-1,0,0},{1,0,0},{0,1,0}};
    mesh.geometry.indices = {0,1,2};
    mesh.lod_indices = {0,1,2};
    mesh.bounds = Aabb({-1,0,0},{1,1,0});
    mesh.submeshes.push_back({0,3,0,{},mesh.bounds});
    MeshChunk chunk;
    chunk.first_index = 0; chunk.index_count = 3; chunk.unique_vertex_count = 3;
    chunk.bounds = mesh.bounds;
    MeshChunk::Lod lod;
    lod.level = 0; lod.first_index = 0; lod.index_count = 3;
    chunk.lods.push_back(lod);
    mesh.chunks.push_back(chunk);
    return mesh;
}
std::unique_ptr<ModelInstance> instance(std::shared_ptr<GpuMesh> mesh, const char* id) {
    auto model = std::make_shared<ModelAsset>();
    model->handle.uuid = "demand-test-model";
    model->name = "Demand test model";
    model->root_node = 0;
    model->bounds = triangle().bounds;
    ModelNode node;
    node.name = "Root"; node.mesh_refs = {mesh->source_handle()}; node.local_bounds = model->bounds;
    model->nodes.push_back(node);
    model->mesh_refs = node.mesh_refs;
    ModelInstanceCreateInfo info;
    info.model = model; info.game_object_id = GameObjectId(id);
    info.meshes.emplace(mesh->source_handle().uuid,ModelInstanceMeshBinding{mesh->source_handle(),mesh->metadata(),"test-v1"});
    auto result=ModelInstance::create(std::move(info));
    for(std::size_t i=0;i<mesh->chunks().size();++i)if(mesh->chunk_resident(i)) {
        std::uint32_t lod=0;
        if(result->initial_coverage_mode()==InitialCoverageMode::VisibleLowLodOutline)
            for(const auto& level:mesh->chunks()[i].lods)lod=std::max(lod,level.level);
        result->mark_initial_chunk_resident(mesh->source_handle().uuid,static_cast<std::uint32_t>(i),lod);
    }
    return result;
}
ModelRenderProxy proxy(const ModelInstance& instance,const std::shared_ptr<GpuMesh>& mesh) {
    ModelRenderProxy p;
    p.game_object_id = instance.game_object_id();
    p.runtime_instance = &instance;
    p.source_update_generation = instance.update_generation();
    p.source_resource_binding_version = instance.resource_binding_version();
    const auto& source = instance.nodes()[0];
    RenderProxyNode n;
    n.node_index = 0; n.transform = source.world_transform;
    n.world_transform_generation = source.world_transform_generation;
    n.bounds_generation = source.bounds_generation; n.mesh_range_count = 1;
    p.nodes.push_back(n);
    RenderProxyMeshRange range;
    range.gpu_mesh = mesh;
    range.node_index = 0;
    range.chunk_world_bounds.push_back(triangle().bounds.transformed(n.transform));
    p.mesh_ranges.push_back(std::move(range));
    return p;
}
using Counts = std::array<uint64_t, fd::counter_count>;
Counts tick(VulkanVisibilitySystem& system, VulkanVisibilityFrameInput& input) {
    fd::Frame frame(true, nullptr);
    ++input.frame;
    system.update(input);
    return fd::state.counters;
}
uint64_t count(const Counts& c, fd::Counter key) { return c[static_cast<size_t>(key)]; }
}

int main() {
    Log::init(std::filesystem::temp_directory_path() / "ChunkDemandWorkingSetTestLogs");
    bool ok = true;
    GpuUploadQueue queue;
    queue.init_for_testing(16ull * 1024 * 1024);
    auto config = VulkanBufferPagePool::default_config();
    for (auto& type : config) { type.page_size = 1024 * 1024; type.maximum_budget = 16 * 1024 * 1024; }
    VulkanBufferPagePool pool;
    pool.init_for_testing(config);
    auto mesh = std::make_shared<GpuMesh>();
    std::string error;
    ok &= check(mesh->enqueue_upload(VK_NULL_HANDLE,VK_NULL_HANDLE,queue,pool,triangle(),&error), "Upload setup failed");
    auto a = instance(mesh, "object-a"), b = instance(mesh, "object-b");
    if (!a || !b) return 1;
    SceneRenderData scene;
    scene.extraction_scope = next_scene_render_scope();
    scene.models = {proxy(*a,mesh), proxy(*b,mesh)};
    VulkanVisibilityFrameInput input;
    input.scene = &scene;
    input.game_view.enabled = false;
    input.scene_view.viewport_width = 1280; input.scene_view.viewport_height = 720;
    input.scene_view.camera_position = {0,2,6};
    auto projection = glm::perspective(glm::radians(60.f),1280.f/720.f,.1f,100.f);
    projection[1][1] *= -1;
    input.scene_view.view_projection = projection * glm::lookAt(glm::vec3(0,2,6),glm::vec3(0),glm::vec3(0,1,0));
    VulkanVisibilitySystem system;
    system.init_for_testing(queue);
    const auto cold = tick(system,input);
    ok &= check(count(cold,fd::Counter::DemandSourceVisit)==2 && count(cold,fd::Counter::DemandPriorityEvaluate)==2 &&
        system.statistics().demand.chunk_candidates==1, "Cold multi-instance working set was not shared");
    const auto epoch = GpuMesh::topology_epoch();
    queue.process_frame();
    const auto stationary = tick(system,input);
    ok &= check(GpuMesh::topology_epoch()==epoch && count(stationary,fd::Counter::DemandSourceVisit)==0 &&
        count(stationary,fd::Counter::DemandPriorityEvaluate)==0 && count(stationary,fd::Counter::DemandWorkingSetRebuild)==0 &&
        count(stationary,fd::Counter::DemandWorkingSetReuse)==1 && count(stationary,fd::Counter::DemandResidencyChecks)==1,
        "Stationary/upload completion rebuilt topology or skipped residency");
    ++scene.generation; // Camera/lighting/general Scene notification is not a dependency.
    const auto general = tick(system,input);
    ok &= check(count(general,fd::Counter::DemandSourceVisit)==0 && count(general,fd::Counter::DemandPriorityEvaluate)==0,
        "Scene total generation invalidated demand");
    const auto stable_budget = tick(system,input);
    ok &= check(count(stable_budget,fd::Counter::BudgetPlanReuse)==1 &&
        count(stable_budget,fd::Counter::BudgetPlanRebuild)==0 &&
        count(stable_budget,fd::Counter::BudgetSortItems)==0 &&
        count(stable_budget,fd::Counter::BudgetDesiredApply)==0 &&
        count(stable_budget,fd::Counter::DemandResidencyChecks)==1,
        "Stable budget rebuilt or suppressed fresh Residency checks");
    input.scene_view.camera_position.x += 1;
    const auto moving = tick(system,input);
    ok &= check(count(moving,fd::Counter::DemandSourceVisit)==0 && count(moving,fd::Counter::DemandPriorityEvaluate)==2 &&
        count(moving,fd::Counter::DemandWorkingSetRebuild)==0, "Camera rebuilt member topology or froze geometry");
    tick(system,input); // Velocity becomes zero; settle the view key.
    a->transform().position.x += 1; a->update_world_transforms();
    scene.models[0] = proxy(*a,mesh);
    const auto transformed = tick(system,input);
    ok &= check(count(transformed,fd::Counter::DemandPriorityEvaluate)==1 && count(transformed,fd::Counter::DemandSourceVisit)==0 &&
        count(transformed,fd::Counter::DemandWorkingSetRebuild)==0, "Single transform invalidated unrelated instance");
    b->transform().position.x += 1; b->update_world_transforms();
    const auto unextracted_pose = tick(system,input);
    ok &= check(count(unextracted_pose,fd::Counter::DemandPriorityEvaluate)==0,
        "New live pose version was attached to an old proxy snapshot");
    scene.models[1] = proxy(*b,mesh);
    const auto extracted_pose = tick(system,input);
    ok &= check(count(extracted_pose,fd::Counter::DemandPriorityEvaluate)==1,
        "Late proxy extraction reused geometry from the previous snapshot");
    scene.models[0].active = false;
    const auto inactive = tick(system,input);
    ok &= check(count(inactive,fd::Counter::DemandPriorityEvaluate)==0 && system.statistics().demand.chunk_candidates==1 &&
        system.statistics().demand.scene_sources==1, "Active removal lost shared demand or rebuilt unrelated geometry");
    scene.models[0].active = true;
    const auto active = tick(system,input);
    ok &= check(count(active,fd::Counter::DemandPriorityEvaluate)==0 && system.statistics().demand.scene_sources==2,
        "Active restoration did not reuse unchanged geometry");
    input.game_view = input.scene_view; input.game_view.enabled = true;
    const auto two_views = tick(system,input);
    ok &= check(count(two_views,fd::Counter::DemandPriorityEvaluate)==2 && count(two_views,fd::Counter::DemandSourceVisit)==0 &&
        system.statistics().demand.chunk_candidates==1, "Multiple views duplicated residency or froze geometry");
    input.scene_view.viewport_width += 1;
    const auto resize = tick(system,input);
    ok &= check(count(resize,fd::Counter::DemandPriorityEvaluate)==2 && count(resize,fd::Counter::DemandWorkingSetRebuild)==0,
        "Viewport invalidation rebuilt topology");
    // A second generation with the same UUID must not alias the old GPU resource.
    auto replacement = std::make_shared<GpuMesh>();
    ok &= check(replacement->enqueue_upload(VK_NULL_HANDLE,VK_NULL_HANDLE,queue,pool,triangle(),&error), "Replacement upload failed");
    const auto unrelated_metadata = tick(system,input);
    ok &= check(count(unrelated_metadata,fd::Counter::DemandPriorityEvaluate)==0,
        "Unrelated metadata event invalidated unchanged instance geometry");
    auto c = instance(replacement,"object-c");
    scene.models.push_back(proxy(*c,replacement));
    const auto added = tick(system,input);
    ok &= check(count(added,fd::Counter::DemandPriorityEvaluate)==1 && system.statistics().demand.chunk_candidates==2 &&
        count(added,fd::Counter::DemandSourceVisit)==1,
        "Replacement generation aliased shared identity or invalidated other geometry");
    scene.models.erase(scene.models.begin()+2);
    const auto removed = tick(system,input);
    ok &= check(count(removed,fd::Counter::DemandPriorityEvaluate)==0 && system.statistics().demand.chunk_candidates==1,
        "Deletion invalidated unrelated geometry or retained old candidate");
    a->nodes()[0].meshes[0].metadata = replacement->metadata();
    a->mark_resource_bindings_changed();
    const auto unextracted_binding = tick(system,input);
    ok &= check(count(unextracted_binding,fd::Counter::DemandSourceVisit)==0 &&
        count(unextracted_binding,fd::Counter::DemandPriorityEvaluate)==0,
        "New live bindings were attached to an old proxy snapshot");
    scene.models[0] = proxy(*a,replacement);
    const auto rebound = tick(system,input);
    ok &= check(count(rebound,fd::Counter::DemandPriorityEvaluate)==1 && count(rebound,fd::Counter::DemandSourceVisit)==1 &&
        system.statistics().demand.chunk_candidates==2, "Single binding replacement rebuilt unrelated source");
    mesh->destroy();
    auto modified = triangle(); modified.chunks[0].lods[0].geometric_error = 2.f;
    ok &= check(mesh->enqueue_upload(VK_NULL_HANDLE,VK_NULL_HANDLE,queue,pool,modified,&error), "Metadata replacement failed");
    const auto metadata = tick(system,input);
    ok &= check(count(metadata,fd::Counter::DemandPriorityEvaluate)==1 && system.statistics().demand.chunk_candidates==2,
        "LOD metadata/resource replacement retained stale geometry or duplicated shared chunks");
    scene.models.push_back(proxy(*c,replacement)); tick(system,input); // Reuse returned slots (Undo-like identity restoration).
    input.warm_cache_meshes = 100000; // diagnostic cache history is never a demand source
    scene.models.clear(); tick(system,input);
    ok &= check(system.statistics().demand.chunk_candidates==0, "Empty scene retained demand");
    system.register_preload(replacement); tick(system,input);
    ok &= check(system.statistics().demand.preload_sources > 0, "Explicit preload not registered");
    ++scene.extraction_scope; tick(system,input);
    ok &= check(system.statistics().demand.preload_sources == 0 && system.statistics().demand.chunk_candidates == 0,
        "Old Scene preload leaked into another empty Scene");
    ++scene.extraction_scope; system.register_preload(replacement, scene.extraction_scope); tick(system,input);
    ok &= check(system.statistics().demand.preload_sources > 0, "New scoped preload registered before update was discarded");
    system.unregister_preload(replacement->source_handle().uuid); tick(system,input);
    scene.models = {proxy(*a,replacement),proxy(*b,mesh)}; tick(system,input);
    ++scene.extraction_scope;
    const auto switched = tick(system,input);
    ok &= check(count(switched,fd::Counter::DemandPriorityEvaluate)==2 && count(switched,fd::Counter::DemandSourceVisit)==2,
        "Scene switch reused stale source identities");
    system.shutdown(); scene.models.clear(); a.reset(); b.reset(); c.reset(); mesh.reset(); replacement.reset();
    // Exercise the real in-place outline -> full LOD publication path. Its
    // descriptor mutation does not call destroy or change resource_identity.
    auto staged_cpu = triangle();
    staged_cpu.lod_indices.insert(staged_cpu.lod_indices.end(),{0,1,2});
    auto low = staged_cpu.chunks[0].lods[0];
    low.level = 1; low.first_index = 3; low.geometric_error = 1.f;
    staged_cpu.chunks[0].lods.push_back(low);
    staged_cpu.chunks.resize(33,staged_cpu.chunks[0]);
    staged_cpu.geometry.indices.clear();
    for (uint32_t i = 0; i < 33; ++i) {
        staged_cpu.geometry.indices.insert(staged_cpu.geometry.indices.end(),{0,1,2});
        staged_cpu.chunks[i].first_index = i * 3;
    }
    staged_cpu.submeshes[0].index_count = 99;
    auto staged_mesh = std::make_shared<GpuMesh>();
    const bool staged_ok = staged_mesh->enqueue_upload(VK_NULL_HANDLE,VK_NULL_HANDLE,queue,pool,staged_cpu,&error);
    if (!staged_ok) std::cerr << error << '\n';
    ok &= check(staged_ok, "Staged upload setup failed");
    queue.process_frame();
    auto staged_instance = instance(staged_mesh,"staged-object");
    if (!staged_instance) return 1;
    scene.models = {proxy(*staged_instance,staged_mesh)};
    system.init_for_testing(queue);
    tick(system,input);
    const auto outline_identity = staged_mesh->resource_identity();
    const auto outline_epoch = GpuMesh::topology_epoch();
    ok &= check(staged_mesh->staged_outline() && staged_mesh->request_full_detail(33,queue,&error)>0,
        "Outline did not schedule full-detail upgrade");
    queue.process_frame();
    ok &= check(staged_mesh->full_detail_ready() && GpuMesh::topology_epoch()!=outline_epoch &&
        staged_mesh->resource_identity()==outline_identity, "LOD promotion missed metadata notification or replaced resource identity");
    const auto promoted = tick(system,input);
    ok &= check(count(promoted,fd::Counter::DemandPriorityEvaluate)==33 &&
        count(promoted,fd::Counter::DemandLodMetadataMiss)>0, "Outline promotion reused old LOD geometry");
    const auto promoted_hit = tick(system,input);
    ok &= check(count(promoted_hit,fd::Counter::DemandSourceVisit)==0 &&
        count(promoted_hit,fd::Counter::DemandPriorityEvaluate)==0, "Promoted metadata never returned to a stable hit");
    system.shutdown(); scene.models.clear(); staged_instance.reset(); staged_mesh.reset();
    queue.process_frame(); queue.shutdown(); pool.shutdown();
    std::cout << "Stationary SourceVisit=" << count(stationary,fd::Counter::DemandSourceVisit)
              << " GeometryEvaluate=" << count(stationary,fd::Counter::DemandPriorityEvaluate)
              << " CandidateReset=" << count(stationary,fd::Counter::DemandCandidateReset)
              << " WorkingSetReuse=" << count(stationary,fd::Counter::DemandWorkingSetReuse) << '\n';
    return ok ? 0 : 1;
}
