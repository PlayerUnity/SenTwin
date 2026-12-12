#include "rhi/vulkan/VulkanModelBindings.h"
#include "scene/GameObject.h"
#include "scene/ModelComponent.h"
#include "assets/AsyncRequestIdentity.h"
#include "core/Log.h"
#include <iostream>
#include <stdexcept>

using namespace sentwin::rhi::vulkan;
using namespace sentwin::assets;
namespace {
void check(bool value,const char* why){if(!value)throw std::runtime_error(why);}
}
int main() try {
    Log::init(std::filesystem::temp_directory_path()/"SenTwinModelBindingsTestLogs","SenTwinModelBindingsTests",false);
    struct Logs { ~Logs(){Log::shutdown();} } logs;
    auto metadata=std::make_shared<MeshRenderMetadata>();metadata->handle.uuid="mesh";
    metadata->submeshes.push_back({0,3,0,AssetHandle{"material"},Aabb({-1,-1,-1},{1,1,1})});
    metadata->index_count=3;metadata->chunks.push_back({metadata->submeshes[0].bounds,2});
    auto model=std::make_shared<ModelAsset>();model->handle.uuid="model";model->name="fixture";model->root_node=0;
    model->bounds=metadata->submeshes[0].bounds;
    ModelNode node;node.name="root";node.mesh_refs={metadata->handle};node.local_bounds=metadata->submeshes[0].bounds;
    model->nodes={node};model->mesh_refs=node.mesh_refs;
    ModelInstanceCreateInfo info;info.model=model;info.meshes.emplace("mesh",ModelInstanceMeshBinding{metadata->handle,metadata,"v1"});
    auto instance=ModelInstance::create(info);check(instance!=nullptr,"CPU-only creation");
    check(!instance->render_ready(),"CPU construction must not forge GPU residency");
    GameObject object("fixture");auto* component=object.add_component<ModelComponent>(model->handle,instance.get());
    SceneRenderData scene;scene.extraction_scope=1;scene.generation=1;
    scene.models={extract_model_render_proxy(object,*component)};
    check(!scene.models[0].mesh_ranges[0].gpu_mesh,"Scene must not own GPU binding");
    instance->transform().position={3,2,1};instance->transform().scale={-2,3,4};instance->update_world_transforms();
    check(update_model_render_proxy(scene.models[0],object,*component),"CPU pose publication");
    const auto& cpu_bounds=scene.models[0].mesh_ranges[0].chunk_world_bounds[0];
    check(cpu_bounds.min==glm::vec3(1,-1,-3) && cpu_bounds.max==glm::vec3(5,5,5),
        "CPU Chunk bounds must apply mirrored/nonuniform world transform exactly once");
    GpuMeshCache cache;VulkanModelBindings bindings;
    auto gpu=cache.acquire({"mesh","v1",4},1,1,[]{return std::make_shared<GpuMesh>();});
    std::weak_ptr<GpuMesh> old=gpu;
    const auto& resolved=bindings.resolve(scene,cache);
    check(resolved.models[0].mesh_ranges[0].gpu_mesh==gpu,"exact resource resolution");
    const auto* ranges=resolved.models[0].mesh_ranges.data();
    check(instance->mark_initial_chunk_resident("mesh",0,0) && bindings.resolve(scene,cache).models[0].render_ready,
        "renderer completion feedback updates readiness without Scene revision");
    bindings.resolve(scene,cache);
    check(resolved.models[0].mesh_ranges.data()==ranges && !scene.models[0].mesh_ranges[0].gpu_mesh,"static reuse without mutating Scene");
    const auto owners=gpu.use_count();auto clone=instance->clone("copy");
    check(gpu.use_count()==owners && clone->nodes()[0].meshes[0].metadata==metadata,"cloning must not acquire a GPU resource");
    GameObject copy_object("copy");auto* copy_component=copy_object.add_component<ModelComponent>(model->handle,clone.get());
    scene.models.push_back(extract_model_render_proxy(copy_object,*copy_component));++scene.generation;
    const auto& shared=bindings.resolve(scene,cache);
    check(shared.models[0].mesh_ranges[0].gpu_mesh==shared.models[1].mesh_ranges[0].gpu_mesh &&
        cache.statistics().upload_count==1,"rendered clone shares the existing cache resource");
    scene.models.pop_back();++scene.generation;bindings.resolve(scene,cache);
    check(!old.expired(),"deleting one rendered clone must preserve the other GPU lease");
    auto newest=cache.acquire({"mesh","v2",4},1,2,[]{return std::make_shared<GpuMesh>();});
    gpu.reset();cache.collect_garbage(100);
    check(!old.expired() && bindings.resolve(scene,cache).models[0].mesh_ranges[0].gpu_mesh==old.lock(),"old publication keeps retired exact version");
    scene.models[0].mesh_ranges[0].content_version="missing";
    ++scene.models[0].source_resource_binding_version;++scene.generation;
    check(!bindings.resolve(scene,cache).models[0].mesh_ranges[0].gpu_mesh,"missing version must not bind newer UUID");
    cache.collect_garbage(100);check(old.expired(),"old lease released after publication replacement and safety epoch");
    scene.models[0].mesh_ranges[0].content_version="v2";
    ++scene.models[0].source_resource_binding_version;++scene.generation;
    check(bindings.resolve(scene,cache).models[0].mesh_ranges[0].gpu_mesh==newest,"new exact content rebind");
    const auto transform=glm::translate(glm::mat4(1),glm::vec3(5,6,7));
    scene.models[0].nodes[0].transform=transform;++scene.models[0].nodes[0].world_transform_generation;
    ++scene.models[0].published_pose_generation;++scene.generation;
    check(bindings.resolve(scene,cache).models[0].nodes[0].transform==transform,"render-only pose propagated without instance generation");
    scene.models[0].nodes[0].transform[3].x+=1;
    ++scene.models[0].published_pose_generation;++scene.generation;
    check(bindings.resolve(scene,cache).models[0].nodes[0].transform==scene.models[0].nodes[0].transform,
        "render-pose and authoritative generation collision must not retain old transform");
    auto posed = std::make_shared<std::vector<glm::mat4>>(2, glm::mat4(1));
    (*posed)[1][3].x = 1;
    scene.models[0].mesh_ranges[0].skin_palette = posed;
    ++scene.models[0].nodes[0].bounds_generation;
    ++scene.models[0].source_update_generation;
    ++scene.generation;
    const auto& skinned = bindings.resolve(scene, cache).models[0].mesh_ranges[0];
    check(skinned.skin_palette == posed && skinned.gpu_mesh == newest,
        "Joint pose publication must refresh the palette without replacing geometry");
    cache.invalidate("mesh",3);bindings.resolve(scene,cache);
    check(resolved.models[0].mesh_ranges[0].gpu_mesh==newest,"invalidation retains leased exact content");
    scene.extraction_scope=2;++scene.generation;scene.models.clear();
    check(bindings.resolve(scene,cache).models.empty(),"new empty Scene removes all model leases");
    newest.reset();cache.collect_garbage(100);check(cache.statistics().retired_entries==0,"retirement after Scene switch");
    auto replacement=cache.acquire({"mesh","v2",4},1,101,[]{return std::make_shared<GpuMesh>();});
    scene.models={extract_model_render_proxy(object,*component)};scene.models[0].mesh_ranges[0].content_version="v2";++scene.generation;
    check(bindings.resolve(scene,cache).models[0].mesh_ranges[0].gpu_mesh==replacement,"fresh upload binding after cache invalidation");
    clone.reset();instance.reset();scene.models.clear();++scene.generation;bindings.resolve(scene,cache);
    bindings.clear();replacement.reset();cache.clear();
    {
        GpuUploadQueue uploads;uploads.init_for_testing(16ull*1024*1024);
        VulkanBufferPagePool pages;pages.init_for_testing(VulkanBufferPagePool::default_config());
        MeshAsset triangle;triangle.handle.uuid="async";triangle.name="async";
        triangle.geometry.vertices.positions={{0,0,0},{1,0,0},{0,1,0}};
        triangle.geometry.indices={0,1,2};triangle.lod_indices={0,1,2};triangle.bounds=Aabb({0,0,0},{1,1,0});
        triangle.submeshes.push_back({0,3,0,{},triangle.bounds});
        MeshChunk chunk;chunk.index_count=3;chunk.unique_vertex_count=3;chunk.bounds=triangle.bounds;
        MeshChunk::Lod lod;lod.index_count=3;chunk.lods.push_back(lod);triangle.chunks.push_back(chunk);
        GpuMeshCache pending_cache;std::string error;
        auto pending=pending_cache.acquire({"async","v1",4},256,1,[&]{
            auto mesh=std::make_shared<GpuMesh>();
            check(mesh->enqueue_upload(VK_NULL_HANDLE,VK_NULL_HANDLE,uploads,pages,triangle,&error),error.c_str());return mesh;
        });
        check(!pending->upload_complete(),"fixture must still be uploading");
        sentwin::assets::AsyncRequestIdentity request;
        request.project_uuid="project";request.scene_identity="scene";request.scene_generation=1;
        request.game_object_id="object";request.asset_uuid="async";request.request_generation=1;request.artifact_generation=1;
        auto current=request;++current.scene_generation;
        check(!sentwin::assets::validate_async_request_identity(request,current).success(),"Scene switch must reject pending publication");
        current=request;++current.request_generation;
        check(!sentwin::assets::validate_async_request_identity(request,current).success(),"deleted target generation must reject publication");
        current=request;current.project_uuid="new-project";
        check(!sentwin::assets::validate_async_request_identity(request,current).success(),"Project switch must reject pending publication");
        // Same cancellation order as Renderer: stop/drain pending uploads, drop
        // render-owned leases, collect only at a completed safety boundary.
        uploads.begin_shutdown();check(uploads.drain().success,"cancelled upload drain");
        pending.reset();pending_cache.invalidate("async",1);pending_cache.collect_garbage(100);
        check(pending_cache.statistics().retired_entries==0,"cancelled pending lease retirement");
        pending_cache.clear();uploads.shutdown();check(pages.shutdown(),"pending cancellation leaked GPU ranges");
    }
    std::cout<<"CPU-only model creation/clone, exact version binding, retirement, scope, cache reuse/rebind and shutdown passed\n";
    return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
