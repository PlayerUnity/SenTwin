// Deterministic current-value invalidation, through the actual depth systems.
namespace {
void Fixture::shadow_candidate_reuse_tests() {
    namespace fd=sentwin::core::diagnostics;
    using State=PointShadowGenerationState;
    const auto parent=std::filesystem::weakly_canonical(std::filesystem::temp_directory_path());
    const auto root=parent/("SenTwinShadowReuse-"+generate_asset_uuid());
    struct Temp {std::filesystem::path root,parent;~Temp(){std::error_code ec;auto p=std::filesystem::weakly_canonical(root,ec);
        if(!ec&&p.parent_path()==parent&&p.filename().string().starts_with("SenTwinShadowReuse-"))std::filesystem::remove_all(p,ec);}} temp{root,parent};
    auto project=sentwin::core::ProjectContext::legacy_development(root,"Shadow reuse",generate_asset_uuid());std::string error;
    check(project.ensure_writable_directories(&error));project.packaged_artifact_root=project.artifact_root();project.runtime_read_only=true;
    project.logs_root=parent/(root.filename().string()+"-logs");project.temp_root=parent/(root.filename().string()+"-temp");
    sentwin::assets::RuntimeAssetRegistrySnapshot registry;registry.project_uuid=project.project_uuid;AssetManager manager;
    check(manager.install_runtime_registry_snapshot(project,std::move(registry),&error));
    GpuUploadQueue uploads;check(uploads.init(physical_,device_,command_pool_,queue_,GpuUploadQueue::kDefaultFrameBudget,&error,false));
    VulkanTextureSystem textures;check(textures.init(physical_,device_,uploads,manager,&error));
    auto mesh=std::make_shared<::MeshAsset>("mesh:primitive:shadow-reuse","Owned cube",PrimitiveMeshType::Cube);mesh->create_gpu_resources(physical_,device_);
    auto material=std::make_shared<::MaterialAsset>();MeshRendererComponent component({mesh->handle(),mesh});component.material_ref().asset=material;
    SceneRenderData data;data.extraction_scope=2201;data.generation=data.local_lighting_generation=1;uint64_t serial=1,lifetime=1;
    LocalLightRenderData point;point.game_object_id=GameObjectId("reuse-point");point.component_identity=1;
    point.light.range=10;point.light.shadow={true,1,0,0,256};
    auto spot=point;spot.kind=LocalLightKind::Spot;spot.game_object_id=GameObjectId("reuse-spot");spot.component_identity=2;
    spot.spot_angles={70,90};data.local_lights={point,spot};
    for(auto direction:point_shadow_directions){SceneMeshRenderData c;c.game_object_id=GameObjectId::generate();c.component=&component;
        c.mesh_ref=mesh->handle();c.mesh_ready=true;c.world_transform=glm::translate(glm::mat4(1),direction*2.f)*glm::scale(glm::mat4(1),glm::vec3(.5f));
        c.world_bounds=mesh->local_bounds().transformed(c.world_transform);data.mesh_renderers.push_back(c);}
    const auto original=data.mesh_renderers;
    VulkanLocalShadowResources pool;check(pool.initialize(physical_,device_,2));
    struct Drain {VulkanLocalShadowResources& pool;~Drain(){pool.shutdown(true);}} drain{pool};
    VulkanPointShadowSystem points;check(points.initialize(physical_,device_,2,textures.descriptor_set_layout(),pool.fallback(),shader_root_,&error));
    VulkanSpotShadowSystem spots;check(spots.initialize(physical_,device_,3,2,textures.descriptor_set_layout(),pool.fallback(),shader_root_));
    std::array<uint64_t,fd::counter_count> counters{};size_t candidate_count=0;fd::set_capture(true,true);
    auto frame=[&]{fd::Frame capture(true,nullptr);textures.begin_frame(serial);
        pool.update(data.local_lights,data.extraction_scope,lifetime,data.local_lighting_generation,serial,serial-1);
        VkCommandBufferAllocateInfo a{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};a.commandPool=command_pool_;a.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;a.commandBufferCount=1;
        VkCommandBuffer cmd;require(vkAllocateCommandBuffers(device_,&a,&cmd));VkCommandBufferBeginInfo b{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};require(vkBeginCommandBuffer(cmd,&b));
        ShadowGeometrySnapshot snapshot(data,textures,ShadowGeometryPath::Indexed);
        spots.record(cmd,uint32_t(serial%2),data,lifetime,serial,pool,textures,true,nullptr,&snapshot);
        points.record(cmd,uint32_t(serial%2),data,lifetime,serial,pool,textures,true,nullptr,&snapshot);
        candidate_count=snapshot.candidates().casters.size();counters=fd::state.counters;run(cmd);
        check(counters[size_t(fd::Counter::ShadowSnapshotBuilds)]==1);
        check(counters[size_t(fd::Counter::ShadowMeshVisit)]==data.mesh_renderers.size());
        check(counters[size_t(fd::Counter::ShadowOwningCasterCopy)]==0&&counters[size_t(fd::Counter::ShadowKeyedResolveLookup)]==0);
        ShadowGeometrySnapshot reference(data,textures,ShadowGeometryPath::Reference);
        ShadowGeometrySnapshot indexed(data,textures,ShadowGeometryPath::Indexed);
        const auto spot_view=build_spot_shadow_view(data.local_lights[1]).depth;
        check_shadow_geometry_equivalence(data,textures,reference,indexed,spot_view,ShadowGeometryMode::DirectionalOpaqueFastPath);
        check_shadow_geometry_equivalence(data,textures,reference,indexed,spot_view);
        for(const auto& face:build_point_shadow_view(data.local_lights[0]).faces)
            check_shadow_geometry_equivalence(data,textures,reference,indexed,face);
        ++serial;};
    const std::vector<Vertex> quad{{{-1,-1,0},{1,1,1},{0,0,1},{},{}},{{1,-1,0},{1,1,1},{0,0,1},{},{}},
        {{1,1,0},{1,1,1},{0,0,1},{},{}},{{-1,1,0},{1,1,1},{0,0,1},{},{}}};set_geometry(quad,{0,1,2,0,2,3});
    auto depth=[&](unsigned face){const auto token=pool.token(data.local_lights[0].game_object_id,LocalLightKind::Point);check(bool(token));
        const auto* target=pool.target(*token,face);check(target!=nullptr);
        return point_depth_sample({sampler_,target->depth_view,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL},{.5f,.5f});};
    auto hit=[&]{frame();check(points.statistics().depth_reused&&points.statistics().faces_recorded==0);
        check(counters[size_t(fd::Counter::PointShadowEarlyReuse)]==1);
        // One Spot filter only; Point did NOT first collect six lists.
        check(counters[size_t(fd::Counter::ShadowCandidateFilterVisit)]==candidate_count);};
    frame();check(points.statistics().state==State::Ready&&points.statistics().faces_recorded==6);hit();
    data.camera.transform.position={500,100,100};++data.camera_generation;++data.generation;hit();
    data.local_lights[0].light.color={.1f,.5f,1};data.local_lights[0].light.intensity=42;
    data.local_lights[0].light.shadow.strength=.3f;data.local_lights[0].light.shadow.depth_bias=.02f;data.local_lights[0].light.shadow.normal_bias=.1f;
    ++data.local_lighting_generation;hit(); // receiver-only values
    // Changes with a proven disjoint influence volume do not dirty this Point.
    auto outside=original.front();outside.game_object_id=GameObjectId("outside-point");outside.world_transform[3].x=100;
    outside.world_bounds=mesh->local_bounds().transformed(outside.world_transform);data.mesh_renderers.push_back(outside);hit();
    data.mesh_renderers.back().world_transform[3].x=101;data.mesh_renderers.back().world_bounds=mesh->local_bounds().transformed(data.mesh_renderers.back().world_transform);hit();
    data.mesh_renderers.pop_back();hit();
    data.local_lights[0].world_transform[3].x=.1f;++data.local_lighting_generation;
    frame();check(points.statistics().faces_recorded==6);hit();
    data.local_lights[0].world_transform[3].x=0;++data.local_lighting_generation;
    frame();check(points.statistics().faces_recorded==6);hit();
    data.mesh_renderers[0].world_transform[3].x+=.2f;data.mesh_renderers[0].world_bounds=mesh->local_bounds().transformed(data.mesh_renderers[0].world_transform);
    frame();check(points.statistics().faces_recorded==6);hit();
    data.mesh_renderers[0].active=false;frame();check(points.statistics().faces_recorded==6&&depth(0)>.99f);hit();
    data.mesh_renderers[0].active=true;frame();check(points.statistics().faces_recorded==6&&depth(0)<.99f);
    material->alpha_mode=sentwin::assets::AlphaMode::Mask;material->opacity=.4f;material->alpha_cutoff=.5f;
    frame();check(points.statistics().faces_recorded==6&&depth(0)>.99f);hit();
    material->alpha_cutoff=.2f;frame();check(points.statistics().faces_recorded==6&&depth(0)<.99f);
    auto replacement=std::make_shared<::MaterialAsset>(*material);replacement->alpha_cutoff=.8f;
    component.material_ref().asset=replacement;
    frame();check(points.statistics().faces_recorded==6&&depth(0)>.99f);hit();
    component.material_ref().asset=material;
    frame();check(points.statistics().faces_recorded==6&&depth(0)<.99f);
    material->textures.resize(1);material->textures[0].texture_ref.uuid="missing-reuse-alpha";
    frame();check(points.statistics().state==State::AlphaUnavailable&&!points.ready_token());
    material->textures.clear();frame();check(points.statistics().state==State::Ready);hit();
    // Removing the LAST caster clears the real six images, not just UI state.
    data.mesh_renderers.resize(1);frame();check(points.statistics().faces_recorded==6);data.mesh_renderers.clear();
    frame();check(points.statistics().state==State::NoCasters&&points.statistics().faces_recorded==6&&depth(0)>.99f);hit();
    data.mesh_renderers=original;frame();check(points.statistics().state==State::Ready);
    const auto old=*points.ready_token();data.local_lights[0].component_identity++;data.local_lights[0].game_object_id=GameObjectId("reuse-new-owner");
    ++data.local_lighting_generation;frame();check(points.statistics().faces_recorded==6&&!pool.complete_faces(old,63));
    const auto previous=*points.ready_token();++data.extraction_scope;++lifetime;data.mesh_renderers.clear();
    frame();check(points.statistics().state==State::NoCasters&&points.statistics().faces_recorded==6&&!pool.complete_faces(previous,63));
    check(counters[size_t(fd::Counter::ShadowCandidateFilterVisit)]==0);
    points.cleanup();spots.cleanup();pool.shutdown(true);mesh->destroy_gpu_resources();textures.begin_shutdown();check(uploads.drain().success);
    uploads.shutdown();textures.shutdown();manager.cleanup();fd::set_capture(false,false);
    std::cout<<"Shadow candidate reuse: single enumeration, pre-face static hit, receiver/camera exclusion, disjoint changes, transform/Active/Mask/Missing, last removal, slot owner/scope and both frame slots passed\n";
}
}
