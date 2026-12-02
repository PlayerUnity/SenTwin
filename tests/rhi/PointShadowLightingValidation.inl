#include "rhi/vulkan/VulkanPointShadowSystem.h"
namespace {
void Fixture::point_shadow_lighting_tests() {
    check(point_supported_);
    using namespace sentwin::assets;
    using State=PointShadowGenerationState;
    const auto parent=std::filesystem::weakly_canonical(std::filesystem::temp_directory_path());
    const auto root=parent/("SenTwinPointLighting-"+generate_asset_uuid());
    struct Temp {std::filesystem::path root,parent;~Temp(){std::error_code ec;auto path=std::filesystem::weakly_canonical(root,ec);
        if(!ec&&path.parent_path()==parent&&path.filename().string().starts_with("SenTwinPointLighting-"))std::filesystem::remove_all(path,ec);}} temp{root,parent};
    auto project=sentwin::core::ProjectContext::legacy_development(root,"Point receiver",generate_asset_uuid());std::string error;
    check(project.ensure_writable_directories(&error));project.packaged_artifact_root=project.artifact_root();project.runtime_read_only=true;
    project.logs_root=parent/(root.filename().string()+"-logs");project.temp_root=parent/(root.filename().string()+"-temp");
    RuntimeAssetRegistrySnapshot snapshot;snapshot.project_uuid=project.project_uuid;AssetManager manager;
    check(manager.install_runtime_registry_snapshot(project,std::move(snapshot),&error));
    GpuUploadQueue uploads;check(uploads.init(physical_,device_,command_pool_,queue_,GpuUploadQueue::kDefaultFrameBudget,&error,false));
    VulkanTextureSystem textures;check(textures.init(physical_,device_,uploads,manager,&error));
    auto mesh=std::make_shared<::MeshAsset>("mesh:primitive:point-receiver-cube","Owned cube",PrimitiveMeshType::Cube);mesh->create_gpu_resources(physical_,device_);
    MeshRendererComponent component({mesh->handle(),mesh});
    SceneRenderData data;data.extraction_scope=810;data.generation=data.local_lighting_generation=1;uint64_t lifetime=1,serial=1;
    LocalLightRenderData point;point.game_object_id=GameObjectId("point-a");point.component_identity=1;
    point.light.range=10;point.light.intensity=20;point.light.shadow.cast_shadows=true;point.light.shadow.resolution=256;
    point.light.shadow.depth_bias=point.light.shadow.normal_bias=0;data.local_lights={point};
    const auto cube=[&](glm::vec3 center,glm::vec3 scale){SceneMeshRenderData c;c.game_object_id=GameObjectId::generate();c.component=&component;c.mesh_ref=mesh->handle();c.mesh_ready=true;
        c.world_transform=glm::translate(glm::mat4(1),center)*glm::scale(glm::mat4(1),scale);c.world_bounds=mesh->local_bounds().transformed(c.world_transform);return c;};
    for(auto direction:point_shadow_directions)data.mesh_renderers.push_back(cube(direction*2.f,glm::vec3(.6f)));
    const auto original=data.mesh_renderers;
    VulkanLocalShadowResources pool;check(pool.initialize(physical_,device_,2));
    struct Drain {VulkanLocalShadowResources& pool;~Drain(){pool.shutdown(true);}} drain{pool};
    VulkanPointShadowSystem shadows;check(shadows.initialize(physical_,device_,2,textures.descriptor_set_layout(),pool.fallback(),POINT_SHADER_DIR,&error));
    shadows.initialize_receiver(physical_,device_,3,true);
    auto frame=[&]{textures.begin_frame(serial);pool.update(data.local_lights,data.extraction_scope,lifetime,data.local_lighting_generation,serial,serial-1);
        VkCommandBufferAllocateInfo a{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};a.commandPool=command_pool_;a.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;a.commandBufferCount=1;
        VkCommandBuffer cmd;require(vkAllocateCommandBuffers(device_,&a,&cmd));VkCommandBufferBeginInfo b{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};require(vkBeginCommandBuffer(cmd,&b));
        shadows.record(cmd,0,data,lifetime,serial,pool,textures,true);run(cmd);++serial;};
    const std::vector<Vertex> quad{{{-1,-1,0},{1,1,1},{0,0,1},{},{}},{{1,-1,0},{1,1,1},{0,0,1},{},{}},
        {{1,1,0},{1,1,1},{0,0,1},{},{}},{{-1,1,0},{1,1,1},{0,0,1},{},{}}};set_geometry(quad,{0,1,2,0,2,3});
    CameraUniform cam;PushConstantObject receiver;LocalLightView light_view;
    auto receiver_at=[&](glm::vec3 direction,float distance=4.f){direction=glm::normalize(direction);
        auto up=std::abs(direction.y)>.99f?glm::vec3(0,0,1):glm::vec3(0,1,0);
        cam=CameraUniform{};cam.view=glm::lookAtRH(glm::vec3(0),direction,up);cam.projection=glm::perspectiveRH_ZO(glm::radians(50.f),1.f,std::min(.05f,distance*.01f),20.f);cam.projection[1][1]*=-1;
        cam.position={0,0,0,0}; // w=0 perspective position; w=1 would mean an orthographic view VECTOR
        camera(cam);
        receiver.model=glm::inverse(cam.view)*glm::translate(glm::mat4(1),glm::vec3(0,0,-distance))*glm::scale(glm::mat4(1),glm::vec3(2*std::min(distance,1.f),2*std::min(distance,1.f),1));
        receiver.normal_matrix=glm::transpose(glm::inverse(receiver.model));receiver.base_color={.2f,.2f,.2f,1};receiver.material_factors={0,.5f,.5f,2048};
        light_view={cam.projection*cam.view,{0,0,0},64,64,true};};
    auto disable=[&](unsigned view){const PointShadowUniform empty;auto& b=point_buffers_[view*3];std::memcpy(b.mapped,&empty,sizeof(empty));
        std::array<VkDescriptorImageInfo,6> defaults;defaults.fill(shadow_fallback_);write_point_shadow_binding(device_,camera_sets_[view*3],{b.buffer,0,sizeof(empty)},defaults);};
    auto pixel=[&](bool shadow,unsigned view=0){lights.update(view,0,data.local_lights,data.extraction_scope,data.local_lighting_generation,light_view);
        if(shadow)shadows.write_view(view,0,camera_sets_[view*3],lights.statistics(view),pool.fallback(),pool,serial);else disable(view);
        return draw(view,0,false,false,&receiver);};
    const glm::vec4 ambient{glm::vec3(sentwin::math::pbr::simple_environment(glm::dvec3(.2),0)),1};
    frame();check(shadows.statistics().state==State::Ready&&shadows.statistics().faces_recorded==6);
    for(auto direction:point_shadow_directions){receiver_at(direction);const auto lit=pixel(false),dark=pixel(true);
        std::cout<<"Point receiver direction="<<direction.x<<','<<direction.y<<','<<direction.z<<" lit="<<lit.r<<" shadow="<<dark.r<<" uploaded="<<lights.statistics(0).uploaded<<'\n';
        check(lit.r>dark.r+.01f);near(dark,ambient);near(pixel(true,1),dark);}
    // Near the light (inside shadow near) and outside spherical Range must
    // safely fall back, including the actual formal BRDF evaluation.
    for(float distance:{.001f,11.f}){receiver_at({0,0,-1},distance);const auto a=pixel(false),b=pixel(true);
        for(unsigned c=0;c<4;++c)check(std::isfinite(a[c])&&std::isfinite(b[c]));near(a,b);}
    // Real float Cube/LUT bindings, not the simple-environment fallback. An
    // opaque Point shadow removes only direct light for dielectric AND metal.
    receiver_at({0,0,-1});
    std::vector<std::shared_ptr<GpuTexture>> ibl_images;
    auto upload_ibl=[&](bool cube,const char* uuid,glm::vec4 value){TextureAsset t;t.handle.uuid=uuid;t.name=uuid;
        t.format=PixelFormat::Rgba16Float;t.usage=TextureUsage::Data;t.width=t.height=t.mip_count=1;
        t.dimension=cube?TextureDimension::TextureCube:TextureDimension::Texture2D;t.array_layers=cube?6:1;
        const uint16_t p[]{glm::packHalf1x16(value.r),glm::packHalf1x16(value.g),glm::packHalf1x16(value.b),glm::packHalf1x16(value.a)};
        for(uint32_t f=0;f<t.array_layers;++f){const auto offset=t.data.size();const auto* bytes=reinterpret_cast<const std::byte*>(p);
            t.data.insert(t.data.end(),bytes,bytes+8);t.mip_levels.push_back({1,1,1,f,0,offset,8});}
        auto gpu=std::make_shared<GpuTexture>();auto ticket=gpu->enqueue_upload(physical_,device_,uploads,t,&error);check(bool(ticket));
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
        while(!ticket->complete()){uploads.process_frame();check(std::chrono::steady_clock::now()<deadline);}check(!ticket->failed());ibl_images.push_back(gpu);return gpu;};
    const auto diffuse=upload_ibl(true,"point-ibl-diffuse",{2,3,4,1}),specular=upload_ibl(true,"point-ibl-specular",{1,2,3,1});
    const auto lut=upload_ibl(false,"point-ibl-lut",{.75f,.03125f,0,1});EnvironmentImages environment{{diffuse,specular,lut,specular},1};
    const auto env=environment_uniform(sentwin::scene::EnvironmentLightingSettings{},true,1);
    std::memcpy(environment_buffers_[0].mapped,&env,sizeof(env));
    write_environment_binding(device_,camera_sets_[0],{environment_buffers_[0].buffer,0,sizeof(env)},environment.descriptors());
    for(float metallic:{0.f,1.f}){receiver.material_factors.x=metallic;const auto shadowed=pixel(true),unshadowed=pixel(false);
        data.local_lights[0].light.intensity=0;++data.local_lighting_generation;const auto indirect=pixel(false);
        data.local_lights[0].light.intensity=20;++data.local_lighting_generation;
        near(shadowed,indirect);check(unshadowed.r>shadowed.r+.01f&&indirect.b>ambient.b);}
    receiver.material_factors.x=0;reset_environment();
    // Same Key/geometry: no new GPU depth passes or allocations for ordinary
    // light/receiver parameters, including zero intensity/strength boundaries.
    receiver_at({0,0,-1});const auto lit=pixel(false),dark=pixel(true);const auto attempts=pool.statistics().allocation_attempts;
    const auto redraws=shadows.statistics().redraws;frame();check(shadows.statistics().depth_reused&&shadows.statistics().faces_recorded==0);
    data.local_lights[0].light.shadow.strength=.5f;++data.local_lighting_generation;frame();near(pixel(true),(lit+dark)*.5f);
    check(shadows.statistics().faces_recorded==0&&shadows.statistics().redraws==redraws);
    data.local_lights[0].light.shadow.strength=0;++data.local_lighting_generation;frame();near(pixel(true),lit);check(shadows.statistics().faces_recorded==0);
    data.local_lights[0].light.shadow.strength=1;data.local_lights[0].light.shadow.depth_bias=.05f;++data.local_lighting_generation;frame();near(pixel(true),lit);check(shadows.statistics().faces_recorded==0);
    data.local_lights[0].light.shadow.depth_bias=0;data.local_lights[0].light.shadow.normal_bias=1;++data.local_lighting_generation;frame();receiver_at({0,0,-1},2.5f);
    near(pixel(true),pixel(false));check(shadows.statistics().faces_recorded==0);
    data.local_lights[0].light.shadow.normal_bias=0;data.local_lights[0].light.color={1,0,0};data.local_lights[0].light.intensity=30;++data.local_lighting_generation;frame();
    receiver_at({0,0,-1});near(pixel(true),ambient);check(shadows.statistics().faces_recorded==0);
    data.local_lights[0].light.intensity=0;++data.local_lighting_generation;frame();near(pixel(true),ambient);check(shadows.statistics().faces_recorded==0);
    data.local_lights[0].light.intensity=20;++data.local_lighting_generation;frame();check(shadows.statistics().faces_recorded==0&&pool.statistics().allocation_attempts==attempts);
    // An unshadowed Point, the directional contribution, and emission remain.
    auto other=point;other.game_object_id=GameObjectId("point-z");other.component_identity=2;other.light.color={0,0,1};other.light.shadow.cast_shadows=false;
    data.local_lights.push_back(other);++data.local_lighting_generation;frame();const auto mixed=pixel(true),mixed_lit=pixel(false);
    check(mixed.b>mixed.r+.01f);check(std::abs(mixed.b-mixed_lit.b)<2.e-6);
    cam.color={.3f,.3f,.3f,1};camera(cam);const auto sun_shadow=pixel(true),sun_lit=pixel(false);
    near(sun_shadow-mixed,sun_lit-mixed_lit);cam.color={};camera(cam);
    MaterialUniform material;material.emissive_factor={1,1,1,1};std::memcpy(material_uv_.mapped,&material,sizeof(material));receiver.material_factors.w=2048+512;
    near(pixel(true),mixed+glm::vec4(1,1,1,0));material=MaterialUniform{};std::memcpy(material_uv_.mapped,&material,sizeof(material));receiver.material_factors.w=2048;
    // A view that uploads only the other Point must NOT inherit index zero's
    // map from Scene, even though its light index is also zero.
    lights.update(1,0,{&data.local_lights[1],1},data.extraction_scope,++data.local_lighting_generation,light_view);
    shadows.write_view(1,0,camera_sets_[3],lights.statistics(1),pool.fallback(),pool,serial);
    const auto game_other=draw(1,0,false,false,&receiver);check(game_other.b>game_other.r+.01f);
    data.local_lights.resize(1);data.local_lights[0].light.color={1,1,1};++data.local_lighting_generation;frame();
    // 12 edges x both directions, plus all 8 three-face corners. All nine taps
    // are blocked on either side: no face-border white taps or cross cracks.
    for(int a=0;a<3;++a)for(int b=a+1;b<3;++b)for(float sa:{-1.f,1.f})for(float sb:{-1.f,1.f}) {
        glm::vec3 ray(0);ray[a]=sa;ray[b]=sb;data.mesh_renderers={cube(glm::normalize(ray)*2.f,glm::vec3(.8f))};++data.generation;frame();
        for(float delta:{-.001f,.001f}){auto d=ray;d[a]*=1+delta;receiver_at(d);near(pixel(true),ambient);}
    }
    for(float x:{-1.f,1.f})for(float y:{-1.f,1.f})for(float z:{-1.f,1.f}){
        glm::vec3 ray{x,y,z};data.mesh_renderers={cube(glm::normalize(ray)*2.f,glm::vec3(.8f))};++data.generation;frame();
        for(unsigned major=0;major<3;++major){auto d=ray;d[major]*=1.001f;receiver_at(d);near(pixel(true),ambient);}
    }
    // Light enclosed by six thin opaque walls. Diagnostic receivers are drawn
    // outside the room without the walls in the COLOR pass, isolating shadows.
    data.mesh_renderers.clear();for(unsigned f=0;f<6;++f){glm::vec3 scale(8);scale[f/2]=.2f;data.mesh_renderers.push_back(cube(point_shadow_directions[f]*2.f,scale));}
    ++data.generation;frame();for(auto d:point_shadow_directions){receiver_at(d);near(pixel(true),ambient);}
    data.mesh_renderers=original;++data.generation;frame();receiver_at({0,0,-1});near(pixel(true),ambient);
    // Caster deletion/Undo-like re-publication must clear and regenerate, not
    // retain ghost shadows. Actual command/Prefab/Play history has CPU tests.
    data.mesh_renderers.clear();++data.generation;frame();check(shadows.statistics().state==State::NoCasters);const auto empty=pixel(true);check(empty.r>ambient.r+.01f);
    frame();check(shadows.statistics().faces_recorded==0&&shadows.statistics().depth_reused);
    data.mesh_renderers=original;++data.generation;frame();check(shadows.statistics().faces_recorded==6);near(pixel(true),ambient);
    // Moving light and Range are real depth dependencies, unlike color.
    data.local_lights[0].world_transform[3].x=.2f;++data.local_lighting_generation;frame();check(shadows.statistics().faces_recorded==6);
    data.local_lights[0]=point;data.local_lights[0].light.range=1;++data.local_lighting_generation;frame();check(shadows.statistics().faces_recorded==6&&shadows.statistics().state==State::NoCasters);near(pixel(true),ambient);
    data.local_lights[0]=point;++data.local_lighting_generation;frame();near(pixel(true),ambient);
    // Budget overflow and ownership exchange. Only the selected Point's direct
    // contribution is shadowed, not an identical-position neighboring light.
    other.light.shadow.cast_shadows=true;data.local_lights.push_back(other);data.local_lights[0].light.color={1,0,0};++data.local_lighting_generation;frame();
    check(pool.statistics().budget_dropped==1&&shadows.status(other,data.extraction_scope,lifetime).state==PointShadowState::NoBudget);
    const auto old=*shadows.ready_token();data.local_lights[0].light.shadow.cast_shadows=false;++data.local_lighting_generation;frame();
    check(!pool.ready(old)&&shadows.statistics().faces_recorded==6);const auto exchanged=pixel(true);check(exchanged.r>exchanged.b+.01f);
    std::reverse(data.local_lights.begin(),data.local_lights.end());++data.local_lighting_generation;frame();check(shadows.statistics().faces_recorded==0);near(pixel(true),exchanged);
    // Same IDs in another Scene/lifetime cannot inherit prior publication.
    const auto previous=*shadows.ready_token();++data.extraction_scope;++lifetime;data.mesh_renderers.clear();++data.generation;frame();
    check(!pool.complete_faces(previous,63));check(shadows.statistics().state==State::NoCasters);check(pixel(true).r>ambient.r);
    shadows.cancel(pool);check(!shadows.ready_token());
    for(unsigned v=0;v<2;++v)disable(v);shadows.cleanup();pool.shutdown(true);mesh->destroy_gpu_resources();textures.begin_shutdown();check(uploads.drain().success);uploads.shutdown();textures.shutdown();manager.cleanup();
    std::cout<<"Point receiver: six directions, 12 edges/8 corners, closed room, direction-domain 9-tap filtering, per-light/IBL-fallback/emissive/directional isolation, "
        "real float IBL isolation, near-light/Range fallback, multiview identity, bias/strength, stable light parameters with zero depth redraws, Caster clear/restore, Range/pose, budget exchange and Scene lifetime passed\n";
}
}
