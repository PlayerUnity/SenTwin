// Acceptance/measurement over the SAME production coordinators and mesh shader.
// Fences, timestamp readback and collector replay below belong to TESTS only.
#include "rhi/vulkan/VulkanSceneLightingBindings.h"

namespace {
void Fixture::local_shadow_acceptance() {
    check(point_supported_);using namespace sentwin::assets;
    using Clock=std::chrono::steady_clock;
    const auto parent=std::filesystem::weakly_canonical(std::filesystem::temp_directory_path());
    const auto root=parent/("SenTwinShadowAcceptance-"+generate_asset_uuid());
    struct Temp {std::filesystem::path root,parent;~Temp(){std::error_code ec;auto p=std::filesystem::weakly_canonical(root,ec);
        if(!ec&&p.parent_path()==parent&&p.filename().string().starts_with("SenTwinShadowAcceptance-"))std::filesystem::remove_all(p,ec);}} temp{root,parent};
    auto project=sentwin::core::ProjectContext::legacy_development(root,"Shadow acceptance",generate_asset_uuid());std::string error;
    check(project.ensure_writable_directories(&error));project.packaged_artifact_root=project.artifact_root();project.runtime_read_only=true;
    project.logs_root=parent/(root.filename().string()+"-logs");project.temp_root=parent/(root.filename().string()+"-temp");
    RuntimeAssetRegistrySnapshot snapshot;snapshot.project_uuid=project.project_uuid;AssetManager manager;
    check(manager.install_runtime_registry_snapshot(project,std::move(snapshot),&error));
    GpuUploadQueue uploads;check(uploads.init(physical_,device_,command_pool_,queue_,GpuUploadQueue::kDefaultFrameBudget,&error,false));
    VulkanTextureSystem textures;check(textures.init(physical_,device_,uploads,manager,&error));
    auto mesh=std::make_shared<::MeshAsset>("mesh:primitive:acceptance-cube","Owned cube",PrimitiveMeshType::Cube);mesh->create_gpu_resources(physical_,device_);
    MeshRendererComponent component({mesh->handle(),mesh});
    SceneRenderData data;data.extraction_scope=910;data.local_lighting_generation=data.generation=1;uint64_t serial=1,lifetime=1;
    for(auto d:point_shadow_directions)for(int i=0;i<4;++i){SceneMeshRenderData c;c.game_object_id=GameObjectId::generate();c.component=&component;c.mesh_ref=mesh->handle();c.mesh_ready=true;
        auto up=std::abs(d.y)>.9f?glm::vec3(0,0,1):glm::vec3(0,1,0);const auto right=glm::cross(d,up);
        const auto p=i?d*2.f+right*((i&1)?.5f:-.5f)+up*((i&2)?.5f:-.5f):d*2.f;
        c.world_transform=glm::translate(glm::mat4(1),p)*glm::scale(glm::mat4(1),glm::vec3(.5f));c.world_bounds=mesh->local_bounds().transformed(c.world_transform);data.mesh_renderers.push_back(c);}
    const auto casters=data.mesh_renderers;
    LocalLightRenderData point;point.game_object_id=GameObjectId("accept-point-a");point.component_identity=1;point.light.range=10;point.light.intensity=20;
    point.light.color={1,0,0};point.light.shadow={true,1,0,0,512};
    std::vector<LocalLightRenderData> all{point};
    for(int i=0;i<5;++i){auto s=point;s.kind=LocalLightKind::Spot;s.game_object_id=GameObjectId("accept-spot-"+std::to_string(i));s.component_identity=i+2;
        s.light.color={0,0,1};s.spot_angles={90,120};all.push_back(s);}
    auto extra=point;extra.game_object_id=GameObjectId("accept-point-z");extra.component_identity=8;all.push_back(extra);
    VulkanLocalShadowResources pool;check(pool.initialize(physical_,device_,2));
    struct Drain {VulkanLocalShadowResources& p;~Drain(){p.shutdown(true);}} drain{pool};
    VulkanSpotShadowSystem spots;check(spots.initialize(physical_,device_,3,2,textures.descriptor_set_layout(),pool.fallback(),shader_root_));
    VulkanPointShadowSystem points;check(points.initialize(physical_,device_,2,textures.descriptor_set_layout(),pool.fallback(),shader_root_,&error));
    points.initialize_receiver(physical_,device_,3,true);
    VkQueryPool queries{};if(benchmark_){VkQueryPoolCreateInfo q{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};q.queryType=VK_QUERY_TYPE_TIMESTAMP;q.queryCount=3;require(vkCreateQueryPool(device_,&q,nullptr,&queries));}
    CameraUniform cam;cam.view=glm::mat4(1);cam.projection=glm::perspectiveRH_ZO(glm::radians(50.f),1.f,.05f,20.f);cam.projection[1][1]*=-1;cam.position={0,0,0,0};cam.color={.2f,.2f,.2f,1};camera(cam);
    const LocalLightView view{cam.projection,{},extent_,extent_,true};
    LocalLightView game_view = view;
    const SceneLightingViewBinding scene_receiver{RenderView::Scene, 0, camera_sets_[0]};
    const SceneLightingViewBinding game_receiver{RenderView::Game, 1, camera_sets_[4]};
    const std::vector<Vertex> quad{{{-1,-1,0},{1,1,1},{0,0,1},{},{}},{{1,-1,0},{1,1,1},{0,0,1},{},{}},{{1,1,0},{1,1,1},{0,0,1},{},{}},{{-1,1,0},{1,1,1},{0,0,1},{},{}}};
    set_geometry(quad,{0,1,2,0,2,3});PushConstantObject receiver;receiver.model=glm::translate(glm::mat4(1),{0,0,-4});receiver.normal_matrix=glm::mat4(1);
    receiver.base_color={.2f,.2f,.2f,1};receiver.material_factors={0,.5f,.5f,2048};
    double record_ms=0,collect_ms=0,spot_gpu=0,point_gpu=0;unsigned collector_calls=0,spot_draws=0;
    auto publish=[&](const SceneLightingViewBinding& binding, const LocalLightView& camera_view){
        const auto& selected=lights.update(binding.view_index(),binding.image_index,
            data.local_lights,data.extraction_scope,data.local_lighting_generation,camera_view);
        write_local_shadow_receivers(binding,selected,pool.fallback(),pool,spots,points,serial);
    };
    auto frame=[&](bool replay=false){textures.begin_frame(serial);pool.update(data.local_lights,data.extraction_scope,lifetime,data.local_lighting_generation,serial,serial-1);
        collector_calls=0;const auto cb=Clock::now();
        if(replay)for(const auto& l:data.local_lights)if(pool.token(l.game_object_id,l.kind)){
            if(l.kind==LocalLightKind::Spot){auto g=collect_spot_shadow_geometry(data,build_spot_shadow_view(l).depth,textures);check(!g.overflow);++collector_calls;}
            else {const auto v=build_point_shadow_view(l);for(const auto& face:v.faces){auto g=collect_spot_shadow_geometry(data,face,textures);check(!g.overflow);++collector_calls;}}}
        collect_ms=std::chrono::duration<double,std::milli>(Clock::now()-cb).count();
        VkCommandBufferAllocateInfo a{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};a.commandPool=command_pool_;a.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;a.commandBufferCount=1;
        VkCommandBuffer cmd;require(vkAllocateCommandBuffers(device_,&a,&cmd));VkCommandBufferBeginInfo b{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};require(vkBeginCommandBuffer(cmd,&b));
        if(queries){vkCmdResetQueryPool(cmd,queries,0,3);vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,queries,0);}
        const auto begin=Clock::now();spots.record(cmd,0,data,lifetime,serial,pool,textures,true);
        if(queries)vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,queries,1);
        points.record(cmd,0,data,lifetime,serial,pool,textures,true);
        record_ms=std::chrono::duration<double,std::milli>(Clock::now()-begin).count();
        if(queries)vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,queries,2);run(cmd);
        if(queries){uint64_t ticks[3]{};require(vkGetQueryPoolResults(device_,queries,0,3,sizeof(ticks),ticks,sizeof(ticks[0]),VK_QUERY_RESULT_64_BIT));
            const auto mask=timestamp_bits_==64?~uint64_t(0):((uint64_t(1)<<timestamp_bits_)-1);
            spot_gpu=double((ticks[1]-ticks[0])&mask)*timestamp_period_/1.e6;point_gpu=double((ticks[2]-ticks[1])&mask)*timestamp_period_/1.e6;}
        spot_draws=0;for(const auto& l:data.local_lights)if(l.kind==LocalLightKind::Spot)spot_draws+=spots.status(l,data.extraction_scope,lifetime).draw_calls;
        publish(scene_receiver, view);
        publish(game_receiver, game_view);
        ++serial;};
    auto configure=[&](int mode,unsigned resolution){data.local_lights=all;for(auto& l:data.local_lights){l.light.shadow.resolution=resolution;
        l.light.shadow.cast_shadows=mode==3||(mode==1&&l.game_object_id==all[1].game_object_id)||(mode==2&&l.game_object_id==point.game_object_id);}++data.local_lighting_generation;};
    auto reset_bindings=[&]{for(unsigned i=0;i<6;++i){const SpotShadowUniform s;const PointShadowUniform p;
        std::memcpy(spot_buffers_[i].mapped,&s,sizeof(s));std::array<VkDescriptorImageInfo,4> si;si.fill(shadow_fallback_);write_spot_shadow_binding(device_,camera_sets_[i],{spot_buffers_[i].buffer,0,sizeof(s)},si);
        std::memcpy(point_buffers_[i].mapped,&p,sizeof(p));std::array<VkDescriptorImageInfo,6> pi;pi.fill(shadow_fallback_);write_point_shadow_binding(device_,camera_sets_[i],{point_buffers_[i].buffer,0,sizeof(p)},pi);}};
    if(!benchmark_){
        for(unsigned resolution:{256u,512u,1024u})for(int mode=0;mode<4;++mode){configure(mode,resolution);frame();frame();
            check(pool.statistics().selected==unsigned(mode==3?5:mode?1:0));check(pool.statistics().faces==unsigned(mode==3?10:mode==2?6:mode));
            if(mode==3)check(pool.statistics().budget_dropped==2);
            check(pool.statistics().images<=VulkanLocalShadowResources::kMaxImages&&pool.statistics().allocated_bytes<=VulkanLocalShadowResources::kTotalBudget);
            const auto allocations=pool.statistics().allocation_attempts;frame();check(pool.statistics().allocation_attempts==allocations);
            if(mode>=2)check(points.statistics().depth_reused&&points.statistics().faces_recorded==0);
            const auto pixel=draw(0,0,false,false,&receiver);near(draw(1,1,false,false,&receiver),pixel);
            for(unsigned c=0;c<4;++c)check(std::isfinite(pixel[c]));
        }
        // Simultaneously active Directional, Spot and Point SHADOWS. Switching
        // directional visibility must not change the Point/Spot shadow delta.
        configure(3,512);frame();const auto shadowed=draw(0,0,false,false,&receiver);
        reset_bindings();const auto local_lit=draw(0,0,false,false,&receiver);
        cam.shadow.world_to_shadow=glm::mat4(0);cam.shadow.world_to_shadow[3]={.5f,.5f,.5f,1};cam.shadow.parameters={1,0,0,0};cam.shadow.state={100,1,0,1};camera(cam);
        const auto sun_dark_local_lit=draw(0,0,false,false,&receiver);frame();const auto all_shadowed=draw(0,0,false,false,&receiver);
        near(local_lit-shadowed,sun_dark_local_lit-all_shadowed);check(local_lit.r>shadowed.r+.01f&&local_lit.b>shadowed.b+.01f);
        check(glm::length(glm::vec3(shadowed-all_shadowed))>.01f);
        cam.shadow={};camera(cam);

        // A light outside attenuation range at the receiver, but selected by
        // Game's wider frustum, shifts both Point and Spot receiver indices.
        // Reusing Scene's mapping for Game would lose visible shadowing.
        auto decoy = point;
        decoy.game_object_id = GameObjectId("000-game-only");
        decoy.component_identity = 99;
        decoy.world_transform[3] = {20,0,-4,1};
        decoy.light.range = 1;
        decoy.light.shadow.cast_shadows = false;
        data.local_lights.push_back(decoy);
        ++data.local_lighting_generation;
        game_view.view_projection = glm::orthoRH_ZO(-30.0f,30.0f,-30.0f,30.0f,.05f,20.0f);
        frame();
        const auto& ss = lights.statistics(scene_receiver.view_index());
        const auto& gs = lights.statistics(game_receiver.view_index());
        check(gs.uploaded == ss.uploaded + 1 && gs.selected_ids[0] == decoy.game_object_id);
        near(draw(0,0,false,false,&receiver),shadowed);
        near(draw(1,1,false,false,&receiver),shadowed);

        // Producer metadata can still say Ready, but revoked pool readiness
        // must win. Keep Spot direct light and do not disturb Point.
        for (const auto& l : data.local_lights)
            if (l.kind == LocalLightKind::Spot)
                if (const auto token = spots.ready_token(l.game_object_id))
                    check(pool.invalidate_ready(*token));
        publish(game_receiver, game_view);
        const auto no_spot_shadow = draw(1,1,false,false,&receiver);
        check(std::abs(no_spot_shadow.r-shadowed.r)<1.e-5f && no_spot_shadow.b>shadowed.b+.01f);

        // An invalid Game camera produces an empty light list and fallback
        // bindings; publishing it cannot change Scene's image or light list.
        publish(game_receiver, {});
        check(lights.statistics(game_receiver.view_index()).uploaded == 0);
        near(draw(0,0,false,false,&receiver),shadowed);
        data.local_lights.pop_back();
        ++data.local_lighting_generation;
        game_view = view;
        frame();
        near(draw(1,1,false,false,&receiver),shadowed);
        // Active transitions and source order cannot swap owners randomly.
        const auto previous=*points.ready_token();data.local_lights[0].active=false;++data.local_lighting_generation;frame();check(!pool.ready(previous));
        data.local_lights[0].active=true;++data.local_lighting_generation;frame();check(points.ready_token().has_value());
        const auto owner=*points.ready_token();std::reverse(data.local_lights.begin(),data.local_lights.end());++data.local_lighting_generation;frame();check(points.ready_token()->generation==owner.generation);
        for(auto& c:data.mesh_renderers)c.world_transform[3].y+=.1f;++data.generation;frame();check(points.statistics().faces_recorded==6);
        // Empty Scene after history: no old source, faces, draws, queued demand.
        data.mesh_renderers.clear();data.local_lights.clear();++data.extraction_scope;++lifetime;++data.local_lighting_generation;frame();frame();
        check(pool.statistics().selected==0&&pool.statistics().retired_images==0&&pool.statistics().images==1&&spot_draws==0&&points.statistics().faces_recorded==0);
        const auto attempts=pool.statistics().allocation_attempts;for(int n=0;n<1000;++n)frame();
        check(pool.statistics().allocation_attempts==attempts&&uploads.idle());
        std::cout<<"Local shadow acceptance: no/Spot/Point/mixed 256/512/1024, 4+1 stable slots and 10-face cap, distinct view/image and light order, revoked receiver readiness, invalid Game camera, directional isolation, active/order/motion and 1000 empty frames passed\n";
    }else{
        check(std::string_view(SENTWIN_TEST_CONFIGURATION)=="Release");
        std::cout<<"SHADOW_SCOPE,config=Release,color=512x512_RGBA32F,MSAA=1,UI=none,VSync=none,validation=OFF,casters=24_owned_cubes,lights=2_Point+5_Spot,directional=fixed_unshadowed,shadow_resolution=512,warmup=40,samples=200\n";
        auto report=[](const std::string& group,const char* stage,std::vector<double> v){std::sort(v.begin(),v.end());std::cout<<"SHADOW_PERF,"<<group<<','<<stage<<",p50_ms="<<std::fixed<<std::setprecision(6)<<v[v.size()/2]<<",p95_ms="<<v[v.size()*95/100]<<'\n';};
        data.mesh_renderers.clear();std::vector<double> initial_empty;
        for(int n=0;n<240;++n){frame(true);if(n>=40)initial_empty.push_back(record_ms);}report("empty_before_history","record_cpu",initial_empty);
        for(int group=0;group<6;++group){const int mode=group<4?group:group==4?2:3;const bool dynamic=group==2||group==3;
            configure(mode,512);data.mesh_renderers=casters;const std::string name=group==0?"none":group==1?"one_spot":group==2?"one_point_dynamic":group==3?"max_dynamic":group==4?"one_point_static":"max_static";
            std::array<std::vector<double>,5> samples;uint64_t attempts=0,descriptors=0,images=0;unsigned point_faces=0,point_draws=0;
            for(int n=0;n<240;++n){if(dynamic){data.mesh_renderers[0].world_transform[3].y=casters[0].world_transform[3].y+(n&1?.01f:0.f);++data.generation;}
                frame(true);point_faces=points.statistics().faces_recorded;point_draws=points.statistics().draw_calls;
                draw(0,0,false,false,&receiver);
                if(n==39){attempts=pool.statistics().allocation_attempts;descriptors=textures.statistics().descriptor_count;images=textures.statistics().gpu_cache_entries;}
                if(n>=40){check(pool.statistics().allocation_attempts==attempts&&textures.statistics().descriptor_count==descriptors&&textures.statistics().gpu_cache_entries==images);
                    samples[0].push_back(collect_ms);samples[1].push_back(record_ms);samples[2].push_back(spot_gpu);samples[3].push_back(point_gpu);samples[4].push_back(last_gpu_ms);}}
            const char* stages[]{"collector_replay_cpu","record_including_collection_cpu","spot_depth_gpu","point_depth_gpu","receiver_shader_gpu"};for(int s=0;s<5;++s)report(name,stages[s],samples[s]);
            const auto st=pool.statistics();std::cout<<"SHADOW_WORK,"<<name<<",collector_calls="<<collector_calls<<",input_meshes_per_call="<<data.mesh_renderers.size()<<",spot_draws="<<spot_draws<<",point_faces="<<point_faces<<",point_draws="<<point_draws<<",new_map_allocations_during_samples=0,stable_texture_cache_entries="<<images<<",stable_material_descriptors="<<descriptors<<",current_map_bytes="<<st.allocated_bytes-st.retired_bytes<<",retired_bytes="<<st.retired_bytes<<",map_images="<<st.images<<",instance_arenas_bytes=20971520,receiver_UBOs_bytes=5664\n";
        }
        // Same process/cache, no Scene demand after deletion; compare 0 vs 24
        // historical Casters WITHOUT forcibly destroying their shared GPU Mesh.
        data.mesh_renderers.clear();data.local_lights.clear();++data.extraction_scope;++lifetime;++data.local_lighting_generation;frame();frame();
        std::vector<double> empty;for(int n=0;n<240;++n){frame(true);if(n>=40)empty.push_back(record_ms);}
        report("empty_after_history","record_cpu",empty);check(uploads.idle()&&pool.statistics().selected==0&&pool.statistics().retired_bytes==0&&pool.statistics().images==1);
        std::cout<<"SHADOW_WORK,empty_after_history,Scene_sources=0,collector_calls="<<collector_calls<<",spot_draws="<<spot_draws<<",point_faces="<<points.statistics().faces_recorded<<",retired_bytes=0,retained_maps=1,shared_mesh_cache_retained=1\n";
        std::cout<<"SHADOW_SCOPE,collector_replay_is_separate_test_probe_not_frame_overhead; GPU timestamps exclude CPU/waits/readback; no full-frame/FPS claim; no OS-cold-cache claim; fixed sequential groups in one warm process\n";
    }
    reset_bindings();points.cleanup();spots.cleanup();pool.shutdown(true);if(queries)vkDestroyQueryPool(device_,queries,nullptr);
    mesh->destroy_gpu_resources();textures.begin_shutdown();check(uploads.drain().success);uploads.shutdown();textures.shutdown();manager.cleanup();
}
}
