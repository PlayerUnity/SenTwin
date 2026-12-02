// Opt-in audit of the existing production systems, not a new shadow path.
// CPU scopes/counters are the original FrameDiagnostics authority. All waits,
// pixel readback and per-group formatting below belong to this test only.
#include <nlohmann/json.hpp>
#include <map>
namespace {
void Fixture::shadow_cpu_audit(const std::filesystem::path& industrial_source,bool compare,bool indexed_first) {
    namespace fd=sentwin::core::diagnostics;
    using Json=nlohmann::json;
    using Clock=std::chrono::steady_clock;
    check(point_supported_);
    if(benchmark_)check(std::string_view(SENTWIN_TEST_CONFIGURATION)=="Release");
    const auto parent=std::filesystem::weakly_canonical(std::filesystem::temp_directory_path());
    const auto root=parent/("SenTwinShadowAudit-"+generate_asset_uuid());
    struct Temp {std::filesystem::path root,parent;~Temp(){std::error_code ec;const auto p=std::filesystem::weakly_canonical(root,ec);
        if(!ec&&p.parent_path()==parent&&p.filename().string().starts_with("SenTwinShadowAudit-"))std::filesystem::remove_all(p,ec);}} temp{root,parent};
    auto project=sentwin::core::ProjectContext::legacy_development(root,"Shadow audit",generate_asset_uuid());
    std::string error;check(project.ensure_writable_directories(&error));project.packaged_artifact_root=project.artifact_root();project.runtime_read_only=true;
    project.logs_root=parent/(root.filename().string()+"-logs");project.temp_root=parent/(root.filename().string()+"-temp");
    sentwin::assets::RuntimeAssetRegistrySnapshot snapshot;snapshot.project_uuid=project.project_uuid;AssetManager manager;
    if(!manager.install_runtime_registry_snapshot(project,std::move(snapshot),&error))throw std::runtime_error(error);
    GpuUploadQueue uploads;check(uploads.init(physical_,device_,command_pool_,queue_,GpuUploadQueue::kDefaultFrameBudget,&error,false));
    VulkanTextureSystem textures;check(textures.init(physical_,device_,uploads,manager,&error));
    const bool industrial=!industrial_source.empty();
    VulkanBufferPagePool pages; // Outlives the Model/Chunk bindings below.
    std::unique_ptr<ModelInstance> instance;
    std::unique_ptr<GameObject> industrial_object;
    Json industrial_info=nullptr;
    auto mesh=std::make_shared<::MeshAsset>("mesh:primitive:shadow-audit","Owned audit cube",PrimitiveMeshType::Cube);
    mesh->create_gpu_resources(physical_,device_);MeshRendererComponent component({mesh->handle(),mesh});
    SceneRenderData data;data.extraction_scope=20261121;data.generation=data.local_lighting_generation=1;
    for(auto direction:point_shadow_directions)for(int i=0;i<4;++i){SceneMeshRenderData c;c.game_object_id=GameObjectId::generate();
        c.component=&component;c.mesh_ref=mesh->handle();c.mesh_ready=true;
        const auto up=std::abs(direction.y)>.9f?glm::vec3(0,0,1):glm::vec3(0,1,0);const auto right=glm::cross(direction,up);
        const auto p=direction*2.f+right*((i&1)?.35f:-.35f)+up*((i&2)?.35f:-.35f);
        c.world_transform=glm::translate(glm::mat4(1),p)*glm::scale(glm::mat4(1),glm::vec3(.5f));
        c.world_bounds=mesh->local_bounds().transformed(c.world_transform);data.mesh_renderers.push_back(c);}
    if(industrial){
        using namespace sentwin::assets;
        check(benchmark_);
        check(pages.init(physical_,device_,VulkanBufferPagePool::default_config(),&error));
        MeshImportSettings settings;settings.import_textures=false;settings.import_skeleton=false;settings.import_animations=false;
        auto imported=AssimpMeshImporter{}.import(industrial_source,settings);
        if(!imported.success||!imported.model||imported.meshes.empty())throw std::runtime_error("Industrial shadow audit: FBX import failed");
        ModelInstanceCreateInfo info;info.model=imported.model;info.materials=imported.materials;
        for(const auto& material:imported.materials)info.source_materials.emplace(material->handle.uuid,*material);
        std::unordered_map<std::string,std::shared_ptr<GpuMesh>> bindings;
        std::size_t chunks=0,outline_bindings=0;
        const auto deadline=Clock::now()+std::chrono::seconds(90);
        for(const auto& source:imported.meshes){
            auto gpu=std::make_shared<GpuMesh>();
            if(!gpu->enqueue_upload(physical_,device_,uploads,pages,*source,&error))throw std::runtime_error(error);
            while(!gpu->upload_complete()){
                if(gpu->upload_failed())throw std::runtime_error(gpu->upload_error());
                check(Clock::now()<deadline);uploads.process_frame();std::this_thread::yield();
            }
            chunks+=gpu->chunks().size();outline_bindings+=gpu->staged_outline();
            info.meshes.emplace(source->handle.uuid,ModelInstanceMeshBinding{source->handle,make_mesh_render_metadata(*source),"shadow-audit-fbx"});
            bindings.emplace(source->handle.uuid,std::move(gpu));
        }
        instance=ModelInstance::create(std::move(info),&error);if(!instance)throw std::runtime_error(error);
        for(const auto& [uuid,gpu]:bindings)for(uint32_t c=0;c<gpu->chunks().size();++c)
            instance->mark_initial_chunk_resident(uuid,c,gpu->chunks()[c].lods.empty()?0:uint32_t(gpu->chunks()[c].lods.size()-1));
        industrial_object=std::make_unique<GameObject>("Industrial shadow audit caster");
        const auto* component_model=industrial_object->add_component<ModelComponent>(imported.model->handle,instance.get());
        auto proxy=extract_model_render_proxy(*industrial_object,*component_model);proxy.render_ready=true;
        Aabb bounds=Aabb::invalid();
        for(auto& node:proxy.nodes)bounds.expand(node.world_bounds);
        check(bounds.valid()&&chunks>0);
        const glm::vec3 size=bounds.size();const float scale=4.f/std::max({size.x,size.y,size.z});
        check(std::isfinite(scale)&&scale>0);
        const auto normalization=glm::translate(glm::mat4(1),glm::vec3(0,0,-3))*
            glm::scale(glm::mat4(1),glm::vec3(scale))*glm::translate(glm::mat4(1),-bounds.center());
        for(auto& node:proxy.nodes){node.transform=normalization*node.transform;
            node.world_bounds=node.world_bounds.transformed(normalization);
            node.hierarchy_world_bounds=node.hierarchy_world_bounds.transformed(normalization);}
        for(auto& range:proxy.mesh_ranges){range.gpu_mesh=bindings.at(range.mesh_ref.uuid);range.geometry_ready=true;
            for(auto& box:range.chunk_world_bounds)box=box.transformed(normalization);}
        data.mesh_renderers.clear();data.models.push_back(std::move(proxy));
        industrial_info={{"source_bytes",imported.statistics.source_file_bytes},{"meshes",bindings.size()},
            {"nodes",data.models[0].nodes.size()},{"ranges",data.models[0].mesh_ranges.size()},
            {"resident_chunks",chunks},{"staged_outline_meshes",outline_bindings},
            {"source_triangles",imported.statistics.index_count/3},{"normalized_extent",4},
            {"texture_import",false},{"lod_streaming_during_sampling",false}};
    }
    const auto original=data.mesh_renderers;
    const auto original_models=data.models;
    SceneCameraRenderData camera;camera.game_object_id=GameObjectId("audit-camera");camera.transform.position={0,0,8};
    camera.far_plane=20;camera.field_of_view_degrees=60;data.camera=camera;
    data.directional_light.game_object_id=GameObjectId("audit-directional");data.directional_light.shadow_resolution=1024;
    data.directional_light.shadow_distance=20;
    LocalLightRenderData point;point.game_object_id=GameObjectId("audit-point");point.component_identity=1;
    point.light.range=10;point.light.intensity=20;point.light.shadow={true,1,0,0,512};
    std::vector<LocalLightRenderData> all{point};
    for(int i=0;i<4;++i){auto spot=point;spot.kind=LocalLightKind::Spot;spot.game_object_id=GameObjectId("audit-spot-"+std::to_string(i));
        spot.component_identity=i+2;spot.spot_angles={90,120};all.push_back(spot);}
    VulkanLocalShadowResources pool;check(pool.initialize(physical_,device_,2));
    struct Drain {VulkanLocalShadowResources& pool;~Drain(){pool.shutdown(true);}} drain{pool};
    VulkanSpotShadowSystem spots;check(spots.initialize(physical_,device_,3,2,textures.descriptor_set_layout(),pool.fallback(),shader_root_));
    VulkanPointShadowSystem points;check(points.initialize(physical_,device_,2,textures.descriptor_set_layout(),pool.fallback(),shader_root_,&error));
    VulkanDirectionalShadowSystem directional;check(directional.initialize(physical_,device_,1024,2).success());
    check(directional.initialize_depth_pass(shader_root_,textures.descriptor_set_layout()).success());
    fd::set_capture(true,true);
    uint64_t serial=1;double record_ms=0,release_ms=0;
    auto path=ShadowGeometrySnapshot::default_path;
    std::array<double,fd::stage_count> stages{};std::array<bool,fd::stage_count> recorded{};
    std::array<uint64_t,fd::counter_count> counters{};
    fd::GpuFrameSample gpu{};DirectionalShadowView direction_view;
    unsigned directional_draws=0,spot_draws=0;
    auto frame=[&](bool sun){
        fd::Frame capture(true,nullptr);
        textures.begin_frame(serial);
        VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};allocate.commandPool=command_pool_;
        allocate.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;allocate.commandBufferCount=1;VkCommandBuffer command;
        require(vkAllocateCommandBuffers(device_,&allocate,&command));VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};require(vkBeginCommandBuffer(command,&begin));
        fd::GpuFrameIdentity tag;tag.renderer=20261121;tag.render_frame=serial;tag.host_frame=fd::state.frame_id;
        tag.scene_scope=data.extraction_scope;tag.scene_lifetime=1;tag.queue_family=queue_family_;
        check(pass_timestamps_.begin_frame(command,0,tag,true));const auto root_token=pass_timestamps_.begin(command,fd::GpuPass::Frame);
        const auto start=Clock::now();
        std::optional<ShadowGeometrySnapshot> candidates(std::in_place,data,textures,path);
        // Mirrors Renderer: its initialized Directional map is cleared even
        // when the author's directional Cast Shadows is off. It is not a draw.
        direction_view={};
        if(sun){direction_view=DirectionalShadowViewBuilder::build({data.directional_light,data.camera,{},Aabb::invalid(),extent_,extent_,20,1024});
            check(direction_view.valid);}
        {GpuTimestampScope timer(&pass_timestamps_,command,fd::GpuPass::DirectionalShadow,{fd::GpuView::Shared,1,1,data.generation,0,1024,1024});
            const auto result=record_directional_shadow_geometry(*directional.depth_pass(),command,0,data,direction_view,directional.resources(),textures,&*candidates);
            check(result.success&&result.diagnostic.empty());directional_draws=result.statistics.shadow_draw_calls;}
        directional.mark_used(0,serial);
        const auto ready_for_locals=Clock::now();
        pool.update(data.local_lights,data.extraction_scope,1,data.local_lighting_generation,serial,serial-1);
        const auto locals_start=Clock::now();
        spots.record(command,0,data,1,serial,pool,textures,true,&pass_timestamps_,&*candidates);
        spot_draws=unsigned(fd::state.counters[size_t(fd::Counter::ShadowDepthDrawCalls)])-directional_draws;
        points.record(command,0,data,1,serial,pool,textures,true,&pass_timestamps_,&*candidates);
        const auto recorded_at=Clock::now();
        candidates.reset();
        release_ms=std::chrono::duration<double,std::milli>(Clock::now()-recorded_at).count();
        record_ms=std::chrono::duration<double,std::milli>((ready_for_locals-start)+(recorded_at-locals_start)).count();
        stages=fd::state.stages;recorded=fd::state.recorded;counters=fd::state.counters;
        pass_timestamps_.end(command,root_token);pass_timestamps_.seal();run(command,&pass_timestamps_,serial);
        const auto timing=pass_timestamps_.collect(0,true,serial,fd::state.frame_id,fd::monotonic_nanoseconds());check(bool(timing));gpu=*timing;
        check(gpu.state==fd::GpuSampleState::Valid&&gpu.faults==0&&gpu.dropped==0);++serial;
    };
    auto configure=[&](int mode){data.local_lights=all;data.camera=camera;data.mesh_renderers=original;data.models=original_models;
        data.directional_light.transform.rotation=glm::quat(1,0,0,0);
        for(auto& light:data.local_lights)light.light.shadow.cast_shadows=mode==4||(mode==2&&light.game_object_id==all[1].game_object_id)||(mode==3&&light.kind==LocalLightKind::Point);
        ++data.local_lighting_generation;};
    auto summary=[](std::vector<double> values)->Json{if(values.empty())return nullptr;std::sort(values.begin(),values.end());
        return Json{{"n",values.size()},{"p50_ms",values[size_t(std::ceil(values.size()*.5))-1]},
            {"p95_ms",values[size_t(std::ceil(values.size()*.95))-1]},{"max_ms",values.back()}};};
    const unsigned warm=compare?24:benchmark_?40:2,samples=compare?120:benchmark_?200:3;
    VkPhysicalDeviceProperties device_properties{};vkGetPhysicalDeviceProperties(physical_,&device_properties);
    std::cout<<"SHADOW_AUDIT "<<Json{{"event","configuration"},{"configuration",SENTWIN_TEST_CONFIGURATION},{"validation",!benchmark_},
        {"device",device_properties.deviceName},{"driver_version",device_properties.driverVersion},
        {"extent",extent_},{"primitive_casters",original.size()},{"industrial",industrial_info},
        {"directional_resolution",1024},{"local_resolution",512},{"warmup",warm},{"samples",samples},
        {"ab",compare},{"indexed_first",indexed_first},
        {"timestamp_bits",timestamp_bits_},{"timestamp_period_ns",timestamp_period_},{"queue_family",queue_family_},
        {"scope","headless production systems; fixed ready geometry; no UI/Present/receiver; detailed diagnostics ON; admission and test waits excluded from CPU record"}}.dump()<<'\n';
    for(int mode=0;mode<5;++mode)for(int motion=0;motion<4;++motion){
        if(compare&&industrial&&mode<3&&motion!=0&&motion!=3)continue;
        for(int arm=0;arm<(compare?2:1);++arm){configure(mode);
        if(compare)path=(arm==0)==indexed_first?ShadowGeometryPath::Indexed:ShadowGeometryPath::Reference;
        std::map<std::string,std::vector<double>> times;std::array<uint64_t,fd::counter_count> maxima{};uint64_t allocations=0;
        bool reused=false;unsigned point_faces=0,draws=0;
        for(unsigned n=0;n<warm+samples;++n){const auto offset=(n&1)?.05f:-.05f;
            if(motion==1){data.camera.transform.position.x=camera.transform.position.x+offset;++data.camera_generation;++data.generation;}
            if(motion==2){for(auto& light:data.local_lights)light.world_transform[3].x=offset;
                data.directional_light.transform.rotation=glm::angleAxis(offset,glm::vec3(0,1,0));++data.local_lighting_generation;}
            if(motion==3){
                if(industrial){
                    const auto shift=glm::translate(glm::mat4(1),glm::vec3(0,offset,0));
                    auto& model=data.models[0];const auto& base=original_models[0];
                    for(size_t i=0;i<model.nodes.size();++i){model.nodes[i].transform=shift*base.nodes[i].transform;
                        model.nodes[i].world_bounds=base.nodes[i].world_bounds.transformed(shift);
                        model.nodes[i].hierarchy_world_bounds=base.nodes[i].hierarchy_world_bounds.transformed(shift);}
                    for(size_t i=0;i<model.mesh_ranges.size();++i)for(size_t j=0;j<model.mesh_ranges[i].chunk_world_bounds.size();++j)
                        model.mesh_ranges[i].chunk_world_bounds[j]=base.mesh_ranges[i].chunk_world_bounds[j].transformed(shift);
                }else{
                    data.mesh_renderers[0].world_transform=original[0].world_transform;data.mesh_renderers[0].world_transform[3].y+=offset;
                    data.mesh_renderers[0].world_bounds=mesh->local_bounds().transformed(data.mesh_renderers[0].world_transform);
                }
                ++data.generation;
            }
            frame(mode==1||mode==4);
            if(n==warm-1)allocations=pool.statistics().allocation_attempts;
            if(n<warm)continue;
            check(pool.statistics().allocation_attempts==allocations);
            check(counters[size_t(fd::Counter::ShadowSnapshotBuilds)]==(mode?1:0));
            check(counters[size_t(fd::Counter::ShadowMeshVisit)]==(mode?original.size():0));
            check(counters[size_t(fd::Counter::ShadowModelVisit)]==(mode?original_models.size():0));
            check(counters[size_t(fd::Counter::ShadowMaterialResolve)]<=counters[size_t(fd::Counter::ShadowDrawResolveVisit)]);
            times["record_including_collection_cpu"].push_back(record_ms);
            times["record_and_snapshot_release_cpu"].push_back(record_ms+release_ms);
            double collection_cpu=0.;bool collected=false;
            for(auto stage:{fd::Stage::ShadowCasterCollect,fd::Stage::ShadowGeometryPrepare,fd::Stage::ShadowDrawResolve,fd::Stage::ShadowDepthRecord,fd::Stage::PointShadowCompare})
                if(recorded[size_t(stage)]){
                    times[fd::stage_names[size_t(stage)]].push_back(stages[size_t(stage)]);
                    if(stage!=fd::Stage::ShadowDepthRecord){collection_cpu+=stages[size_t(stage)];collected=true;}
                }
            if(collected)times["collection_plus_dependencies_cpu"].push_back(collection_cpu);
            std::map<fd::GpuPass,std::pair<uint64_t,uint64_t>> spans;
            for(unsigned i=0;i<gpu.count;++i){const auto& p=gpu.passes[i];if(p.state==fd::GpuSampleState::Valid)
                {times[std::string("GPU/")+fd::gpu_pass_names[size_t(p.pass)]+"/"+std::to_string(p.identity.owner)+"/face"+std::to_string(p.identity.face)].push_back(p.milliseconds);
                    auto [it,inserted]=spans.try_emplace(p.pass,p.begin_tick,p.end_tick);
                    if(!inserted)it->second.second=p.end_tick;}}
            for(const auto& [pass,span]:spans)times[std::string("GPU/")+fd::gpu_pass_names[size_t(pass)]+"/envelope"].push_back(
                fd::timestamp_milliseconds(span.first,span.second,gpu.valid_bits,gpu.period_ns));
            for(size_t i=0;i<maxima.size();++i)maxima[i]=std::max(maxima[i],counters[i]);
            reused=points.statistics().depth_reused;point_faces=points.statistics().faces_recorded;
            if(mode==3||mode==4){check(reused==(motion<2));check(point_faces==(motion<2?0:6));}
            draws=unsigned(counters[size_t(fd::Counter::ShadowDepthDrawCalls)]);
            check(draws==directional_draws+spot_draws+points.statistics().draw_calls);
            check((directional_draws>0)==(mode==1||mode==4));
            check((spot_draws>0)==(mode==2||mode==4));
            check((points.statistics().draw_calls>0)==((mode==3||mode==4)&&motion>=2));
        }
        Json metrics=Json::object(),counts=Json::object();
        for(auto name:{"ShadowCasterCollect","ShadowGeometryPrepare","ShadowDrawResolve","ShadowDepthRecord","PointShadowCompare",
                       "collection_plus_dependencies_cpu","GPU/SpotShadow/envelope","GPU/PointShadow/envelope"})metrics[name]=nullptr;
        for(const auto& [name,values]:times)metrics[name]=summary(values);
        for(size_t i=size_t(fd::Counter::ShadowCollectCalls);i<fd::counter_count;++i)counts[fd::record_counter_names[i-size_t(fd::Counter::SceneModelPass)]]=maxima[i];
        std::cout<<"SHADOW_AUDIT "<<Json{{"event","measurement"},{"path",path==ShadowGeometryPath::Indexed?"indexed":"reference"},
            {"mode",std::array{"none","directional","spot","point","mixed_max"}[mode]},
            {"motion",std::array{"static","camera","light","caster"}[motion]},{"times",metrics},{"counter_max",counts},
            {"point_reused",reused},{"point_faces",point_faces},{"draws_last",draws},{"new_map_allocations_during_samples",0},
            {"directional_draws",directional_draws},{"spot_draws",spot_draws},{"point_draws",points.statistics().draw_calls},
            {"directional_passes",counters[size_t(fd::Counter::DirectionalShadowFaces)]},{"spot_faces",counters[size_t(fd::Counter::LocalShadowFaces)]-point_faces},
            {"spot_gpu_executed",gpu.pass_state(fd::GpuPass::SpotShadow)==fd::GpuSampleState::Valid},
            {"point_gpu_executed",gpu.pass_state(fd::GpuPass::PointShadow)==fd::GpuSampleState::Valid}}.dump()<<'\n';
        }
    }
    // Minimal real-pixel reproduction: a Mask material with opacity zero must
    // discard all fragments. Report current Directional behavior, not a test
    // that permanently requires this known defect to stay unfixed.
    if(!industrial){
    configure(4);data.mesh_renderers={original[20]}; // -Z face
    auto mask=std::make_shared<::MaterialAsset>();mask->alpha_mode=sentwin::assets::AlphaMode::Mask;mask->opacity=0;
    component.material_ref()={AssetHandle{"material:audit-zero-alpha"},mask};frame(true);
    const auto center=glm::vec3(data.mesh_renderers[0].world_transform[3]);const auto projected=direction_view.world_to_shadow*glm::vec4(center,1);
    const auto spot=std::find_if(data.local_lights.begin(),data.local_lights.end(),[](const auto& l){return l.kind==LocalLightKind::Spot;});
    const auto token=pool.token(spot->game_object_id,spot->kind);check(bool(token));
    const auto local_projected=build_spot_shadow_view(*spot).depth.world_to_shadow*glm::vec4(center,1);
    const std::vector<Vertex> quad{{{-1,-1,0},{1,1,1},{0,0,1},{},{}},{{1,-1,0},{1,1,1},{0,0,1},{},{}},{{1,1,0},{1,1,1},{0,0,1},{},{}},{{-1,1,0},{1,1,1},{0,0,1},{},{}}};
    set_geometry(quad,{0,1,2,0,2,3});
    const float direction_depth=point_depth_sample(directional.resources().raw_descriptor,glm::vec2(projected)/projected.w);
    const VkDescriptorImageInfo local_image{spots.sampler(),pool.target(*token)->depth_view,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    const float local_depth=point_depth_sample(local_image,glm::vec2(local_projected)/local_projected.w);
    check(std::isfinite(direction_depth)&&std::isfinite(local_depth)&&local_depth>.99f);
    std::cout<<"SHADOW_AUDIT "<<Json{{"event","mask_pixels"},{"opacity",0},{"cutoff",.5},{"directional_depth",direction_depth},
        {"spot_depth",local_depth},{"directional_mask_discards",direction_depth>.99f},{"spot_mask_discards",local_depth>.99f}}.dump()<<'\n';
    }
    component.material_ref()={};points.cleanup();spots.cleanup();directional.shutdown(true);pool.shutdown(true);
    mesh->destroy_gpu_resources();textures.begin_shutdown();check(uploads.drain().success);uploads.shutdown();textures.shutdown();manager.cleanup();fd::set_capture(false,false);
}
}
