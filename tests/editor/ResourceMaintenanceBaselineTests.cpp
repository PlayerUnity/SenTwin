#include "scene/Scene.h"
#include "scene/ModelComponent.h"
#include "scene/ModelRuntimeResourceReferences.h"
#include "rhi/vulkan/GpuMeshCache.h"
#include "rhi/vulkan/VulkanVisibilitySystem.h"
#include "rhi/vulkan/TextureResidencyManager.h"
#include "core/FrameDiagnostics.h"
#include "core/Log.h"
#include "assets/import/AssimpMeshImporter.h"
#include "assets/import/ModelImportTransaction.h"
#include "assets/AssetUuid.h"
#include "assets/CpuAssetCache.h"
#include "scene/ShadowCasterCollector.h"
#include "assets/registry/ArtifactRegistryScanner.h"
#include <fstream>
#include <iostream>
#include <atomic>
#include <thread>
#include <limits>
#ifdef _MSC_VER
#include <crtdbg.h>
#endif

namespace {
using namespace sentwin;
using namespace sentwin::rhi::vulkan;
namespace fd=core::diagnostics;
void check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
uint64_t visits(fd::Counter c){return fd::state.counters[size_t(c)];}
assets::MeshAsset geometry(int id) {
    assets::MeshAsset m;m.handle.uuid="mesh:baseline:"+std::to_string(id);m.name="Baseline triangle";
    m.geometry.vertices.positions={{0,0,0},{1,0,0},{0,1,0}};
    m.geometry.indices={0,1,2,0,1,2};m.lod_indices=m.geometry.indices;m.recalculate_bounds();
    m.submeshes={{0,6,0,{},m.bounds}};
    for(uint32_t i=0;i<2;++i){assets::MeshChunk c;c.first_index=i*3;c.index_count=3;c.submesh_index=0;c.bounds=m.bounds;c.unique_vertex_count=3;
        assets::MeshChunk::Lod lod;lod.first_index=i*3;lod.index_count=3;c.lods.push_back(lod);m.chunks.push_back(c);}
    return m;
}
ModelInstanceCreateInfo model(const assets::MeshAsset& m,int id) {
    ModelInstanceCreateInfo info;auto asset=std::make_shared<assets::ModelAsset>();
    asset->handle.uuid="model:baseline:"+std::to_string(id);asset->name="Baseline model";asset->bounds=m.bounds;asset->root_node=0;asset->mesh_refs={m.handle};
    assets::ModelNode node;node.name=node.source_node_path="Root";node.mesh_refs={m.handle};node.local_bounds=node.hierarchy_bounds=m.bounds;asset->nodes={node};
    info.model=asset;info.meshes.emplace(m.handle.uuid,ModelInstanceMeshBinding{m.handle,assets::make_mesh_render_metadata(m),"baseline:v1"});return info;
}
void run(size_t n) {
    GpuUploadQueue queue;queue.init_for_testing(1024*1024);
    VulkanBufferPagePool pool;auto config=VulkanBufferPagePool::default_config();
    for(auto& c:config){c.page_size=1024*1024;c.maximum_budget=8*1024*1024;}pool.init_for_testing(config);
    GpuMeshCache cache;cache.set_residency_budget(1024*1024*1024,0);
    TextureResidencyManager textures(1024*1024*1024,0);
    ModelRuntimeResourceReferenceTracker references;Scene scene;scene.create_empty_scene();
    VulkanVisibilitySystem visibility;
    visibility.init_for_testing(queue);
    std::vector<GpuMeshCacheKey> keys;std::vector<GameObjectId> ids;
    std::string error;
    const auto steady=[&](Scene& empty_scene,const char* label,uint64_t first_frame) {
        fd::Window measured;
        for(uint64_t i=0;i<512;++i) {
            {fd::Frame frame(true,nullptr);
                VulkanVisibilityFrameInput idle;idle.scene=&empty_scene.extract_render_data();idle.frame=first_frame+i;idle.warm_cache_meshes=cache.active_entries();
                visibility.update(idle);cache.statistics();cache.collect_unused(first_frame+i);cache.collect_garbage(first_frame+i);
                textures.begin_frame(first_frame+i);textures.update();textures.take_ready_uploads();textures.collect_evictions();textures.statistics();
                scene::DirectionalShadowView shadow;shadow.valid=true;
                check(scene::ShadowCasterCollector::collect({*idle.scene,shadow,{}}).casters.empty(),"Empty Scene shadow caster remained");
                check(!visibility.statistics().demand.active_demand_meshes && !visibility.statistics().demand.chunk_candidates && queue.idle(),"Steady Scene has pending demand/work");
                check(visits(fd::Counter::MeshStatisticsVisit)==0 && visits(fd::Counter::MeshBudgetVisit)==0 &&
                    visits(fd::Counter::TextureStatisticsVisit)==0 && visits(fd::Counter::TextureBudgetVisit)==0 &&
                    visits(fd::Counter::ShadowMeshVisit)==0 && visits(fd::Counter::ShadowModelVisit)==0,"Steady maintenance grew with warm history");}
            const auto& sample=fd::host_history.at(fd::host_history.size-1);measured.record(sample.host_span_ms,sample.exclusive,sample.counters);
        }
        const auto time=measured.summary(0);
        std::cout<<"LONG_EMPTY_MAINTENANCE Phase="<<label<<" WarmMesh="<<cache.active_entries()<<" Frames=512 HistoryVisits=0 ShadowCandidates=0 SimulatedCpuP50Ms="
            <<time.p50<<" P95Ms="<<time.p95<<" MaxMs="<<time.maximum<<" (Debug CPU fixture, not Editor FPS)\n";
    };
    steady(scene,"startup",100);
    for(size_t i=0;i<n;++i) {
        auto cpu=geometry(int(i));keys.push_back({cpu.handle.uuid,"baseline:v1",kGpuMeshLayoutVersion});
        auto mesh=cache.acquire(keys.back(),512,1,[&]{auto value=std::make_shared<GpuMesh>();
            check(value->enqueue_upload(VK_NULL_HANDLE,VK_NULL_HANDLE,queue,pool,cpu,&error),error.c_str());return value;});
        check(bool(mesh),"GPU cache acquire");
        auto* instance=scene.create_model_instance(model(cpu,int(i)),&error);check(instance,error.c_str());
        ids.push_back(scene.game_object_for_model(instance)->id());
        const auto resources=std::vector<ModelRuntimeResourceKey>{{ModelRuntimeResourceType::Mesh,cpu.handle.uuid},
            {ModelRuntimeResourceType::Chunk,cpu.handle.uuid,0},{ModelRuntimeResourceType::Chunk,cpu.handle.uuid,1}};
        references.set_owner_references(ModelRuntimeReferenceClass::Instance,ids.back().value(),resources);
        references.set_owner_references(ModelRuntimeReferenceClass::CacheWarm,cpu.handle.uuid,resources);
        auto t=std::make_shared<assets::TextureAsset>();t->handle.uuid="texture:baseline:"+std::to_string(i);t->mip_count=1;
        TextureResidencyKey tk{t->handle.uuid,1,"baseline",0};textures.register_decoded(tk,"unused.texture",t);
        check(textures.mark_uploading(tk) && textures.mark_resident(tk,16,1),"Texture resident fixture");
    }
    while(!queue.idle())queue.process_frame();
    for(const auto& key:keys)check(cache.find(key)->upload_complete(),"Initial upload did not settle");
    auto* original=scene.model_instances().front().get();auto* duplicate=scene.duplicate_model_instance(original);
    check(duplicate && duplicate->model_ref()==original->model_ref(),"Shared instance duplicate");
    check(cache.statistics().active_entries==n,"Duplicate created another mesh cache entry");
    const auto duplicate_id=scene.game_object_for_model(duplicate)->id();
    references.set_owner_references(ModelRuntimeReferenceClass::Instance,duplicate_id.value(),{{ModelRuntimeResourceType::Mesh,keys[0].mesh_uuid}});
    check(scene.remove_model_instance(original),"Shared first deletion");references.remove_owner(ModelRuntimeReferenceClass::Instance,ids[0].value());
    check(references.find({ModelRuntimeResourceType::Mesh,keys[0].mesh_uuid}).instance_references==1,"Shared deletion lost other owner");

    // Submitted frame lease survives Scene removal until its simulated fence boundary.
    auto in_flight=cache.find(keys[0]);
    references.set_prepared_owner_references(ModelRuntimeReferenceClass::RendererInFlight,"frame:0",
        ModelRuntimeResourceReferenceTracker::prepare({{ModelRuntimeResourceType::Mesh,keys[0].mesh_uuid}}));
    while(!scene.model_instances().empty())check(scene.remove_model_instance(scene.model_instances().back().get()),"Delete model");
    for(const auto& id:ids)references.remove_owner(ModelRuntimeReferenceClass::Instance,id.value());
    references.remove_owner(ModelRuntimeReferenceClass::Instance,duplicate_id.value());
    check(references.find({ModelRuntimeResourceType::Mesh,keys[0].mesh_uuid}).renderer_in_flight_references==1,"In-flight lease was lost");
    references.remove_owner(ModelRuntimeReferenceClass::RendererInFlight,"frame:0");in_flight.reset();
    for(const auto& key:keys) {
        auto mesh=cache.find(key);
        check(references.find({ModelRuntimeResourceType::Mesh,key.mesh_uuid}).runtime_reference_count()==0,"Runtime owner remains");
        for(size_t c=0;c<mesh->chunks().size();++c)check(mesh->set_chunk_resident(c,false,VK_NULL_HANDLE,VK_NULL_HANDLE,queue,&error),error.c_str());
    }
    check(queue.idle() && pool.statistics().used_bytes==0,"Cleanup did not drain actual allocations");
    Scene second_empty;second_empty.create_empty_scene();
    check(scene.extract_render_data().models.empty() && second_empty.extract_render_data().models.empty(),"Empty Scene publication contains models");
    check(scene.extract_render_data().extraction_scope!=second_empty.extract_render_data().extraction_scope,"Scene switch did not change scope");
    VulkanVisibilityFrameInput input;input.scene=&second_empty.extract_render_data();input.warm_cache_meshes=n;input.frame=1000;
    visibility.update(input);visibility.update(input);
    check(visibility.statistics().demand.active_demand_meshes==0 && visibility.statistics().demand.chunk_candidates==0,"Warm cache became active demand");
    {
        fd::Frame frame(true,nullptr);
        check(cache.collect_unused(1000).resources==0,"Below-budget warm cache unexpectedly evicted");
        const auto a=cache.statistics(),b=cache.statistics();
        check(a.active_entries==n && b.pending_upload_count==0 && b.pending_ticket_count==0 &&
            b.recorded_allocation_bytes==0 && !b.references_sampled && !b.residency_sampled,"Cold metadata count/label mismatch");
        textures.begin_frame(1000);textures.update();textures.take_ready_uploads();textures.collect_evictions();textures.statistics();textures.statistics();
        check(visits(fd::Counter::MeshStatisticsCalls)==2 && visits(fd::Counter::MeshStatisticsVisit)==0 &&
            visits(fd::Counter::MeshBudgetVisit)==0 && visits(fd::Counter::MeshUploadCompleteCalls)==0 &&
            visits(fd::Counter::MeshUploadChunkVisit)==0,"Light Mesh maintenance visited historical resources");
        check(visits(fd::Counter::TextureResetVisit)==0 && visits(fd::Counter::TextureUpdateVisit)==0 &&
            visits(fd::Counter::TextureReadyVisit)==0 && visits(fd::Counter::TextureBudgetVisit)==0 &&
            visits(fd::Counter::TextureStatisticsVisit)==0,"Idle Texture maintenance visited history");
        check(textures.debug_validate(),"Texture incremental counters drifted after model deletion");
        check(visits(fd::Counter::DiagnosticMeshVisit)==0,"Expensive diagnostic snapshot ran on every statistics call");
    }
    const auto d=cache.diagnostic_snapshot();
    check(d.unloaded_chunks==2*n && d.incomplete_tickets==0 && d.recorded_allocation_bytes==0,"Unloaded chunks were classified as pending/allocated");
    check(cache.debug_validate(),"Cold incremental accounting drift");
    const auto sampled=cache.detailed_statistics();
    check(sampled.not_fully_resident_count==n && sampled.pending_upload_count==0,"Unloaded is not Pending Upload");
    {fd::Frame frame(true,nullptr);
        for(int pass=0;pass<12;++pass){const auto scope=second_empty.extract_render_data().extraction_scope;
            second_empty.clear();second_empty.create_empty_scene();
            check(second_empty.extract_render_data().extraction_scope!=scope,"Repeated empty Scene reused scope");
            input.scene=&second_empty.extract_render_data();input.frame=1001+pass;visibility.update(input);
            cache.statistics();cache.collect_unused(1001+pass);
            check(visibility.statistics().demand.active_demand_meshes==0 && cache.active_entries()==n,"Scene switch activated Warm Mesh");}
        check(visits(fd::Counter::MeshStatisticsVisit)==0 && visits(fd::Counter::MeshBudgetVisit)==0 &&
            visits(fd::Counter::MeshUploadCompleteCalls)==0,"Repeated empty Scene swept historical Meshes");}
    steady(scene,"after_models_deleted_and_drained",4000);
    steady(second_empty,"another_empty_scene",5000);
    std::cout<<"EMPTY_MAINTENANCE_BASELINE MeshEntries="<<n<<" LiveModels=0 ChunkCandidate=0 ActualQueue=0 PoolUsed=0 MeshStatisticsVisit="
        <<0<<" MeshBudgetVisit=0 TextureHistoryVisits=0"<<'\n';
    // Cache invalidation still respects external GPU leases and retirement epochs.
    auto held=cache.find(keys.front());cache.invalidate(keys.front().mesh_uuid,1000);
    check(cache.collect_garbage(2000).resources==0,"Retired leased resource destroyed early");held.reset();
    check(cache.collect_garbage(2000).resources==1,"Retired unleased resource did not collect");
    cache.set_residency_budget(0,0);
    const auto eviction=cache.collect_unused(2001);
    check(eviction.resources==std::min<uint64_t>(n-1,16) && eviction.inspected<=64,"Cold Mesh could not retire within work cap");
    check(cache.debug_validate(),"Retirement incremental accounting drift");
    cache.clear();textures.clear();references.clear();queue.drain();pool.shutdown();
}
void cache_regressions() {
    GpuMeshCache cache;cache.set_residency_budget(4096,0);
    const auto factory=[&]{(void)cache.statistics();return std::make_shared<GpuMesh>();};
    const GpuMeshCacheKey key{"mesh:accounting","v1"};
    auto first=cache.acquire(key,100,1,factory);
    check(first && cache.debug_validate(),"Admission accounting");
    bool hit=false;auto shared=cache.acquire(key,200,2,factory,&hit);
    check(hit && shared==first && cache.statistics().resident_bytes==100,"Cache sharing counted twice");
    auto replacement=cache.acquire({key.mesh_uuid,"v2"},200,3,factory);
    check(cache.statistics().active_estimated_bytes==200 && cache.statistics().retired_estimated_bytes==100 &&
        cache.debug_validate(),"Version replacement accounting");
    check(!cache.acquire({key.mesh_uuid,"v3"},300,4,[]{return std::shared_ptr<GpuMesh>{};}),"Failed factory accepted");
    try {cache.acquire({key.mesh_uuid,"v3"},300,4,[]()->std::shared_ptr<GpuMesh>{throw std::runtime_error("expected");});}
    catch(const std::runtime_error&){}
    check(cache.find({key.mesh_uuid,"v2"})==replacement && cache.debug_validate(),"Failure retired current version");
    cache.invalidate(key.mesh_uuid,5);cache.invalidate(key.mesh_uuid,5);
    check(cache.statistics().active_entries==0 && cache.statistics().retired_entries==2 && cache.debug_validate(),"Duplicate invalidation accounting");
    check(cache.collect_garbage(100).resources==0,"External/shared leases collected");
    first.reset();shared.reset();replacement.reset();
    check(cache.collect_garbage(7).resources==1 && cache.collect_garbage(8).resources==1 &&
        cache.statistics().resident_bytes==0 && cache.debug_validate(),"Epoch/GC accounting");

    // Fair bounded work: a held prefix cannot starve unrelated cold candidates.
    std::vector<std::shared_ptr<GpuMesh>> held;
    for(int i=0;i<1024;++i) {
        auto m=cache.acquire({"mesh:history:"+std::to_string(10000+i),"v1"},1,1,factory);
        if(i<100)held.push_back(m);
    }
    {fd::Frame frame(true,nullptr);
        for(int i=0;i<100;++i){check(cache.active_entries()==1024,"Light active entries");cache.statistics();cache.collect_unused(1000);}
        check(visits(fd::Counter::MeshStatisticsVisit)==0 && visits(fd::Counter::MeshBudgetVisit)==0 &&
            visits(fd::Counter::MeshUploadCompleteCalls)==0,"Historical Mesh visited below budget");}
    cache.set_residency_budget(0,0);
    uint64_t retired=0;
    for(int i=0;i<40;++i){const auto r=cache.collect_unused(1000,1000,1000000,1000);
        check(r.inspected<=64,"Eviction check cap exceeded");retired+=r.resources;}
    check(retired==924 && cache.statistics().active_entries==100 && cache.debug_validate(),"Held prefix starved eviction");
    auto rebound=cache.find({"mesh:history:10100","v1"});check(bool(rebound),"Exact retired lookup");
    uint64_t freed=0;
    for(int i=0;i<40;++i){auto r=cache.collect_garbage(2000,1000,1000000,1000);
        check(r.inspected<=64,"Retirement check cap exceeded");freed+=r.resources;}
    check(freed==923 && cache.debug_validate(),"Retired lease/fair GC");
    rebound.reset();check(cache.collect_garbage(2000).resources==1,"Rapid rebind lease never released");
    held.clear();cache.clear();check(cache.debug_validate() && cache.statistics().resident_bytes==0,"Clear accounting");
    const auto max=std::numeric_limits<uint64_t>::max();
    check(bool(cache.acquire({"mesh:overflow","v1"},max,0,factory)),"Max byte admission");
    check(!cache.acquire({"mesh:overflow2","v1"},1,0,factory) && cache.debug_validate(),"Byte overflow not rejected");
    cache.clear();
    std::atomic<int> factories=0;
    std::vector<std::shared_ptr<GpuMesh>> results(8);std::vector<std::thread> threads;
    for(size_t i=0;i<results.size();++i)threads.emplace_back([&,i]{results[i]=cache.acquire(key,10,1,[&]{
        ++factories;(void)cache.statistics();std::this_thread::yield();return std::make_shared<GpuMesh>();});});
    for(auto& t:threads)t.join();
    check(factories==1 && cache.debug_validate(),"Concurrent same-key factories not coalesced");
    for(const auto& m:results)check(m==results.front(),"Concurrent acquire returned different resources");
    cache.clear();
    check(!cache.acquire(key,10,1,[&]{cache.invalidate(key.mesh_uuid,2);return factory();}) &&
        cache.active_entries()==0 && cache.debug_validate(),"Late invalidated factory republished");
    check(!cache.acquire(key,10,1,[&]{cache.clear();return factory();}) && cache.debug_validate(),"Late pre-clear factory republished");
    std::cout<<"MESH_CACHE_REGRESSIONS History=1024 LightVisits=0 MaximumChecks=64 passed\n";
}
void cpu_cache_regressions() {
    const auto root=std::filesystem::temp_directory_path()/("SenTwinCpuMaintenance-"+generate_asset_uuid());
    std::filesystem::create_directories(root);
    assets::CpuAssetCache cache;cache.set_residency_budget(1ull<<30,0);
    std::vector<std::shared_ptr<assets::MeshAsset>> held;
    std::vector<std::filesystem::path> paths;std::string error;
    for(int i=0;i<192;++i){auto mesh=geometry(20000+i);const auto path=root/(std::to_string(i)+".mesh");
        check(assets::ModelArtifactWriter::write(mesh,path,&error),error.c_str());paths.push_back(path);
        auto asset=cache.load_mesh(path,nullptr,nullptr,&error);check(bool(asset),error.c_str());if(i<80)held.push_back(asset);}
    check(cache.debug_validate(),"CPU cache incremental admission accounting");
    {fd::Frame frame(true,nullptr);for(int i=0;i<2048;++i){cache.statistics();cache.statistics();cache.collect_unused(1000+i);}
        check(visits(fd::Counter::CpuStatisticsVisit)==0 && visits(fd::Counter::CpuBudgetVisit)==0,"CPU idle cache walked history");}
    check(!cache.statistics().references_sampled && cache.detailed_statistics().reference_count>=80,"CPU references were fabricated by lightweight statistics");
    cache.set_residency_budget(0,0);uint64_t evicted=0;
    for(int i=0;i<12;++i){fd::Frame frame(true,nullptr);evicted+=cache.collect_unused(4000+i,1000,1ull<<30,1000);
        check(visits(fd::Counter::CpuBudgetVisit)<=64,"CPU check budget only bounded releases");}
    check(evicted==112 && cache.statistics().mesh_entries==80 && cache.debug_validate(),"CPU held prefix starved fair cursor");
    // Reappearing demand reacquires the immutable cached asset before the final release check.
    auto rebound=cache.load_mesh(paths[0],nullptr,nullptr,&error);held.clear();
    for(int i=0;i<4;++i)cache.collect_unused(5000+i,1000,1ull<<30);
    check(cache.statistics().mesh_entries==1 && rebound && cache.debug_validate(),"CPU reappearing reference was evicted");
    rebound.reset();check(cache.collect_unused(6000,0)==0 && cache.collect_unused(6000,1,0)==0,"CPU zero allowance was ignored");
    check(cache.collect_unused(6001,1,1)==1 && cache.statistics().resident_bytes==0 && cache.debug_validate(),"CPU oversized atomic step never progressed");
    auto old=cache.load_mesh(paths[1],nullptr,nullptr,&error);auto changed=*old;changed.name="Changed CPU generation";
    check(assets::ModelArtifactWriter::write(changed,paths[1],&error),error.c_str());cache.invalidate(old->handle.uuid);
    auto fresh=cache.load_mesh(paths[1],nullptr,nullptr,&error);
    check(fresh && fresh!=old && fresh->name==changed.name && cache.debug_validate(),"CPU invalidation reused stale content/accounting");
    cache.clear();check(cache.debug_validate()&&cache.statistics().resident_bytes==0,"CPU clear accounting");
    std::cout<<"CPU_MAINTENANCE History=192 IdleFrames=2048 StatisticsVisit=0 BudgetVisit=0 PressureChecks<=64 HeldPrefix=80 FairEvictions=112 passed\n";
}
void upload_events() {
    GpuUploadQueue queue;queue.init_for_testing(1024*1024);
    VulkanBufferPagePool pool;auto config=VulkanBufferPagePool::default_config();
    for(auto& c:config){c.page_size=1024*1024;c.maximum_budget=8*1024*1024;}pool.init_for_testing(config);
    GpuMeshCache cache;cache.set_residency_budget(0,0);std::string error;
    const GpuMeshCacheKey key{"mesh:events","v1"};auto cpu=geometry(999);
    auto m=cache.acquire(key,512,1,[&]{auto value=std::make_shared<GpuMesh>();
        check(value->enqueue_upload(VK_NULL_HANDLE,VK_NULL_HANDLE,queue,pool,cpu,&error),error.c_str());return value;});
    auto s=cache.statistics();
    check(s.pending_upload_count==1 && s.pending_ticket_count>0 && s.recorded_allocation_bytes==pool.statistics().used_bytes &&
        cache.debug_validate(),"Pending admission/allocation event");
    std::weak_ptr<GpuMesh> weak=m;m.reset();
    check(cache.collect_unused(100).resources==0,"Pending upload evicted");
    while(!queue.idle())queue.process_frame();
    check(cache.statistics().pending_ticket_count==0 && cache.debug_validate(),"Completion event did not remove pending");
    m=cache.find(key);
    for(size_t c=0;c<m->chunks().size();++c)check(m->set_chunk_resident(c,false,VK_NULL_HANDLE,VK_NULL_HANDLE,queue,&error),error.c_str());
    check(cache.statistics().recorded_allocation_bytes==0 && cache.statistics().pending_upload_count==0 && cache.debug_validate(),"Chunk release is not Pending Upload");
    check(m->set_chunk_resident(0,true,VK_NULL_HANDLE,VK_NULL_HANDLE,queue,&error),error.c_str());
    check(cache.statistics().pending_ticket_count>0 && cache.debug_validate(),"Reload event not tracked");
    m.reset();cache.clear();
    check(!weak.expired() && cache.statistics().pending_ticket_count==0 && cache.debug_validate(),"Clear destroyed pending parent or leaked old accounting");
    queue.begin_shutdown();const auto shutdown=queue.drain();queue.shutdown();
    check(shutdown.success && weak.expired() && pool.statistics().used_bytes==0 && cache.debug_validate(),"Cancelled upload lease not released");
    queue.init_for_testing(1024*1024);
    {GpuMeshCache temporary;auto pending=temporary.acquire(key,512,1,[&]{auto value=std::make_shared<GpuMesh>();
        check(value->enqueue_upload(VK_NULL_HANDLE,VK_NULL_HANDLE,queue,pool,cpu,&error),error.c_str());return value;});weak=pending;}
    check(!weak.expired(),"Destroyed cache lost pending upload lease");queue.drain();
    check(weak.expired() && pool.statistics().used_bytes==0,"Late completion leaked parent/pages");
    queue.shutdown();queue.init_for_testing(1024*1024,1);
    check(!cache.acquire(key,512,1,[&]()->std::shared_ptr<GpuMesh>{auto value=std::make_shared<GpuMesh>();weak=value;
        check(!value->enqueue_upload(VK_NULL_HANDLE,VK_NULL_HANDLE,queue,pool,cpu,&error),"Injected partial upload succeeded");
        check(value->upload_failed() && !value->upload_error().empty(),"Real upload failure was hidden");return {};}) &&
        !weak.expired() && cache.debug_validate(),"Rejected partial candidate lost upload lease");
    while(!queue.idle())queue.process_frame();
    check(weak.expired() && pool.statistics().used_bytes==0,"Partial factory failure leaked allocations/pending pages");
    queue.shutdown();queue.init_for_testing(1024*1024);
    m=cache.acquire(key,512,1,[&]{auto value=std::make_shared<GpuMesh>();
        check(value->enqueue_upload(VK_NULL_HANDLE,VK_NULL_HANDLE,queue,pool,cpu,&error),error.c_str());return value;});
    queue.drain();
    check(cache.statistics().pending_ticket_count==0 && m->upload_failed() && !m->upload_complete() &&
        m->diagnostic_snapshot().cancelled_tickets>0 && cache.debug_validate(),"Cancellation forged successful upload");
    m->destroy();check(cache.statistics().recorded_allocation_bytes==0 && cache.debug_validate(),"Destroy accounting");
    m.reset();cache.clear();queue.shutdown();
    // Staged outline -> detail upgrade owns old + new ranges until retirement;
    // slot ownership transfers must neither double-count nor drop allocations.
    queue.init_for_testing(1024*1024);auto detailed=geometry(1000);
    const auto prototype=detailed.chunks[0];detailed.chunks.clear();
    detailed.geometry.indices.clear();detailed.lod_indices.clear();
    for(uint32_t i=0;i<33;++i){auto c=prototype;c.first_index=i*3;c.lods[0].first_index=i*3;
        const auto base=c.lods[0];auto low=base;low.level=1;c.lods.push_back(low);detailed.chunks.push_back(c);
        detailed.geometry.indices.insert(detailed.geometry.indices.end(),{0,1,2});
        detailed.lod_indices.insert(detailed.lod_indices.end(),{0,1,2});}
    detailed.submeshes[0].index_count=99;
    m=cache.acquire({"mesh:detail","v1"},1024,1,[&]{auto value=std::make_shared<GpuMesh>();
        check(value->enqueue_upload(VK_NULL_HANDLE,VK_NULL_HANDLE,queue,pool,detailed,&error),error.c_str());return value;});
    while(!queue.idle())queue.process_frame();
    for(int pass=0;pass<100 && !m->full_detail_ready();++pass){m->request_full_detail(4,queue,&error);
        while(!queue.idle())queue.process_frame();
        check(cache.debug_validate(),"Upgrade allocation accounting drift");}
    check(m->full_detail_ready() && cache.debug_validate() &&
        cache.statistics().recorded_allocation_bytes==pool.statistics().used_bytes,"Promoted allocation counted twice");
    for(size_t c=0;c<m->chunks().size();++c)check(m->set_chunk_resident(c,false,VK_NULL_HANDLE,VK_NULL_HANDLE,queue,&error),error.c_str());
    check(cache.statistics().recorded_allocation_bytes==0 && cache.debug_validate(),"Upgraded/retired slot release drift");
    m.reset();cache.clear();queue.shutdown();
    pool.shutdown();std::cout<<"MESH_UPLOAD_EVENTS completion/cancel/clear/cache destruction passed\n";
}
void startup_and_loading() {
    namespace rd=assets::diagnostics;
    // This is a new, exclusively test-owned project, never an existing user Library.
    const auto root=std::filesystem::temp_directory_path()/("SenTwinResourceBaseline-"+generate_asset_uuid());
    const auto project=core::ProjectContext::legacy_development(root,"Resource baseline",generate_asset_uuid());
    check(project.ensure_writable_directories(),"Registry fixture directories");
    const auto source=project.assets_root/"Triangle.obj";
    {std::ofstream f(source);f<<"o Triangle\nv 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";check(bool(f),"Source fixture write");}
    assets::AssimpMeshImporter importer;assets::MeshImportSettings settings;settings.import_textures=false;
    auto imported=importer.import(source,settings);check(imported.success,"Registry fixture import");
    assets::ModelImportTransaction transaction;assets::ModelImportCommitResult result;std::string error;
    check(transaction.commit(source,settings,imported,result,&error,project.artifact_root(),project.artifact_registry_path()),error.c_str());
    // Deliberately reproduce the old helpers as a before baseline; current
    // AssetManager startup must NOT use this double-discovery sequence.
    for(int attempt=0;attempt<2;++attempt) {
        rd::Session telemetry(true);
        telemetry.phase(rd::Phase::Scan);
        const auto scan=assets::scan_artifact_registry(project.artifact_root());
        check(!scan.has_issues() && scan.registered_asset_count>0,"Artifact scan");
        telemetry.phase(rd::Phase::Load);
        assets::PersistentArtifactRegistry registry;check(registry.load(project.artifact_registry_path(),&error),error.c_str());
        telemetry.phase(rd::Phase::Repair);
        const auto cutoff=std::filesystem::last_write_time(project.artifact_registry_path());
        check(registry.repair_from_disk(project.assets_root,project.artifact_root(),&error,cutoff),error.c_str());
        const auto report=telemetry.finish();const auto n=scan.registered_asset_count;
        check(report.phases[size_t(rd::Phase::Scan)].work[size_t(rd::Work::IdentityRequests)]==n &&
            report.phases[size_t(rd::Phase::Repair)].work[size_t(rd::Work::IdentityRequests)]==n,"Warm startup did not measure both identity traversals");
        check(report.phases[size_t(rd::Phase::Load)].work[size_t(rd::Work::FileOpenAttempts)]==1 &&
            report.phases[size_t(rd::Phase::Repair)].work[size_t(rd::Work::SourceMetaReads)]==1,"Persistent/meta read accounting");
        check(registry.last_dependency_rebuild_count()==0,"Unchanged metadata unexpectedly decoded dependencies");
        std::cout<<"REGISTRY_BASELINE Pass="<<attempt<<" Artifacts="<<n<<" IdentityRequests="<<2*n
            <<" PersistentOpens=1 MetaReads=1 DependencyRebuilt=0 CpuMs="<<report.total_ms<<'\n';
    }
    check(rd::active==nullptr,"Registry diagnostics escaped synchronous scope");
    {rd::Session disabled(false);rd::count(rd::Work::FileOpenAttempts);
        check(!disabled.finish().enabled,"Disabled registry diagnostics activated");}
    Scene loading;loading.set_project_context(project);loading.initialize_asset_manager();
    loading.initialize_asset_registry();loading.initialize_artifact_registry();
    {AssetManager indexed;indexed.init(project);
        check(indexed.registry_maintenance_status().fast_start,"Repeated current startup did not use persisted identities");
        const auto& stages=indexed.last_registry_diagnostics().phases;
        for(const auto& stage:stages)check(stage.work[size_t(rd::Work::IdentityRequests)]==0 &&
            stage.work[size_t(rd::Work::FileWriteOpenAttempts)]==0,"Current startup repeated old scan/save baseline");}
    auto snapshot=loading.make_game_object_snapshot(GameObjectSnapshotKind::Model);
    snapshot.model->model_ref=imported.model->handle;
    check(loading.restore_game_object_snapshot(snapshot),"Loading model restore");
    loading.queue_restored_model_runtime(snapshot.id);
    auto pending=loading.take_pending_model_instances();check(pending.size()==1,"Pending restore request");
    const auto old=pending.front();
    check(loading.remove_game_object_for_command(snapshot.id),"Loading delete");
    check(loading.restore_game_object_snapshot(snapshot),"Undo snapshot restore");
    loading.queue_restored_model_runtime(snapshot.id);
    check(loading.model_runtime_generation(snapshot.id)>old.runtime_generation,"Undo reused stale request generation");
    loading.mark_model_missing(old);check(loading.missing_model_instances().empty(),"Stale load changed restored object");
    check(loading.remove_game_object_for_command(snapshot.id),"Redo delete");
    check(loading.take_pending_model_instances().empty(),"Redo retained old pending request");
    const auto scope=loading.extract_render_data().extraction_scope;loading.clear();
    check(loading.extract_render_data().extraction_scope!=scope,"Scene clear retained async extraction scope");
    std::cout<<"Loading delete/snapshot Undo/Redo and scope rejection passed; fixture="<<root.string()<<'\n';
}
}
int main() try {
#ifdef _MSC_VER
    _set_error_mode(_OUT_TO_STDERR);
    _set_abort_behavior(0,_WRITE_ABORT_MSG|_CALL_REPORTFAULT);
    _CrtSetReportHook(+[](int type,char* message,int*)->int {
        if(type==_CRT_ERROR || type==_CRT_ASSERT){std::cerr<<message;std::_Exit(3);}
        return 0;
    });
    _CrtSetReportMode(_CRT_ERROR,_CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ERROR,_CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ASSERT,_CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT,_CRTDBG_FILE_STDERR);
#endif
    Log::init(std::filesystem::temp_directory_path()/"SenTwinResourceMaintenanceBaseline");
    run(4);run(32);cache_regressions();cpu_cache_regressions();upload_events();startup_and_loading();Log::shutdown();return 0;
} catch(const std::exception& e){std::cerr<<e.what()<<'\n';Log::shutdown();return 1;}
