// Included only by the existing real-Vulkan Scene/texture validation fixture.
#include "rhi/vulkan/VulkanPointShadowSystem.h"
#include "rhi/vulkan/SpotShadowGeometry.h"

namespace {
struct PointControlledBackend final : IDirectionalShadowResourceBackend {
    std::unique_ptr<IDirectionalShadowResourceBackend> real=make_shadow_resource_backend();
    ShadowMapResourceStatus injected=ShadowMapResourceStatus::CreationFailed;
    unsigned attempts=0,fail_at=4; // fallback + first two real faces, then fail
    ShadowMapResourceResult create(VkPhysicalDevice p,VkDevice d,uint32_t r,uint32_t f,ShadowMapResources& out) override {
        return create_bounded(p,d,r,f,UINT64_MAX,out);
    }
    ShadowMapResourceResult create_bounded(VkPhysicalDevice p,VkDevice d,uint32_t r,uint32_t f,uint64_t budget,ShadowMapResources& out) override {
        if(++attempts==fail_at)return {injected,"Test-injected third-face admission failure"};
        return real->create_bounded(p,d,r,f,budget,out);
    }
    void destroy(VkDevice d,ShadowMapResources& resources) override {real->destroy(d,resources);}
};
float Fixture::point_depth_sample(VkDescriptorImageInfo image,glm::vec2 uv) {
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};w.dstSet=camera_sets_[0];w.dstBinding=10;
    w.descriptorCount=1;w.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;w.pImageInfo=&image;
    vkUpdateDescriptorSets(device_,1,&w,0,nullptr);
    PushConstantObject object{glm::mat4(1),glm::mat4(1),{uv,0,1},{0,1,.5f,2048}};
    return draw(0,0,false,false,&object,false,false,true).r;
}
void Fixture::point_shadow_generation_tests() {
    using namespace sentwin::assets;
    using State=PointShadowGenerationState;
    const auto parent=std::filesystem::weakly_canonical(std::filesystem::temp_directory_path());
    const auto root=parent/("SenTwinPointShadow-"+generate_asset_uuid());
    struct Temp {std::filesystem::path root,parent;~Temp(){
        std::error_code ec;const auto resolved=std::filesystem::weakly_canonical(root,ec);
        if(!ec&&resolved.parent_path()==parent&&resolved.filename().string().starts_with("SenTwinPointShadow-"))std::filesystem::remove_all(resolved,ec);
    }} temp{root,parent};
    auto project=sentwin::core::ProjectContext::legacy_development(root,"Point shadow fixture",generate_asset_uuid());
    std::string error;check(project.ensure_writable_directories(&error));
    RuntimeAssetRegistrySnapshot snapshot;snapshot.project_uuid=project.project_uuid;
    project.packaged_artifact_root=project.artifact_root();project.runtime_read_only=true;
    project.logs_root=parent/(root.filename().string()+"-logs");project.temp_root=parent/(root.filename().string()+"-temp");
    AssetManager manager;if(!manager.install_runtime_registry_snapshot(project,std::move(snapshot),&error))throw std::runtime_error(error);
    GpuUploadQueue uploads;check(uploads.init(physical_,device_,command_pool_,queue_,GpuUploadQueue::kDefaultFrameBudget,&error,false));
    VulkanTextureSystem textures;check(textures.init(physical_,device_,uploads,manager,&error));
    auto mesh=std::make_shared<::MeshAsset>("mesh:primitive:point-cube","Owned cube",PrimitiveMeshType::Cube);
    mesh->create_gpu_resources(physical_,device_);
    MeshRendererComponent component({mesh->handle(),mesh});
    SceneRenderData data;data.extraction_scope=410;data.generation=data.local_lighting_generation=1;
    LocalLightRenderData light;light.game_object_id=GameObjectId("point-a");light.component_identity=1;
    light.light.shadow.cast_shadows=true;light.light.shadow.resolution=256;light.light.range=10;
    auto other=light;other.game_object_id=GameObjectId("point-z");other.component_identity=2;other.world_transform[3]={40,0,0,1};
    auto spot=light;spot.game_object_id=GameObjectId("spot-preserved");spot.kind=LocalLightKind::Spot;
    data.local_lights={light,other,spot};
    auto cube=[&](glm::vec3 center,glm::vec3 scale=glm::vec3(.4f)) {
        SceneMeshRenderData c;c.game_object_id=GameObjectId::generate();c.mesh_ref=mesh->handle();c.mesh_ready=true;c.component=&component;
        c.world_transform=glm::translate(glm::mat4(1),center)*glm::scale(glm::mat4(1),scale);
        c.world_bounds=mesh->local_bounds().transformed(c.world_transform);return c;
    };
    for(unsigned i=0;i<6;++i)data.mesh_renderers.push_back(cube(point_shadow_directions[i]*(2.f+i*.4f)));
    VulkanLocalShadowResources pool;check(pool.initialize(physical_,device_,2));
    struct PoolDrain {VulkanLocalShadowResources& pool;~PoolDrain(){pool.shutdown(true);}} pool_drain{pool};
    VulkanPointShadowSystem points;check(points.initialize(physical_,device_,2,textures.descriptor_set_layout(),pool.fallback(),POINT_SHADER_DIR,&error));
    uint64_t serial=1;
    auto render=[&](VulkanPointShadowSystem& system,bool admit=true,bool enabled=true) {
        textures.begin_frame(serial);if(admit)pool.update(data.local_lights,data.extraction_scope,1,data.local_lighting_generation,serial,serial-1);
        VkCommandBufferAllocateInfo a{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};a.commandPool=command_pool_;a.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;a.commandBufferCount=1;
        VkCommandBuffer cmd;require(vkAllocateCommandBuffers(device_,&a,&cmd));VkCommandBufferBeginInfo b{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};require(vkBeginCommandBuffer(cmd,&b));
        using namespace sentwin::core::diagnostics;
        GpuFrameIdentity tag;tag.renderer=1;tag.render_frame=serial;tag.scene_scope=data.extraction_scope;tag.scene_lifetime=1;tag.queue_family=queue_family_;
        pass_timestamps_.begin_frame(cmd,0,tag,true);const auto root=pass_timestamps_.begin(cmd,GpuPass::Frame);
        ShadowGeometrySnapshot indexed(data,textures,ShadowGeometryPath::Indexed);
        system.record(cmd,0,data,1,serial,pool,textures,enabled,&pass_timestamps_,&indexed);
        pass_timestamps_.end(cmd,root);pass_timestamps_.seal();run(cmd,&pass_timestamps_,serial);
        const auto timing=pass_timestamps_.collect(0,true,serial,0,monotonic_nanoseconds());check(bool(timing));
        if(timing->state==GpuSampleState::Valid){check(timing->count==system.statistics().faces_recorded+1);
            for(uint32_t i=1;i<timing->count;++i){const auto& row=timing->passes[i];check(row.pass==GpuPass::PointShadow&&row.identity.face==i-1);
                check(row.identity.owner==std::hash<GameObjectId>{}(light.game_object_id)||row.identity.owner==std::hash<GameObjectId>{}(other.game_object_id));
                check(row.state==GpuSampleState::Valid);}
            if(!system.statistics().faces_recorded)check(timing->pass_state(GpuPass::PointShadow)==GpuSampleState::NotExecuted);
        }
        // Run the equivalent reference selection after GPU/recording checks,
        // including face edges, texture reload, material overrides and LOD.
        const auto& view=system.view();
        if(view.valid){
            ShadowGeometrySnapshot reference(data,textures,ShadowGeometryPath::Reference);
            for(const auto& face:view.faces)check_shadow_geometry_equivalence(data,textures,reference,indexed,face);
        }
        ++serial;
    };
    const std::vector<Vertex> quad{{{-1,-1,.5f},{1,1,1},{0,0,1},{},{}},{{1,-1,.5f},{1,1,1},{0,0,1},{},{}},
        {{1,1,.5f},{1,1,1},{0,0,1},{},{}},{{-1,1,.5f},{1,1,1},{0,0,1},{},{}}};
    set_geometry(quad,{0,1,2,0,2,3});camera(CameraUniform{});
    render(points);check(points.statistics().state==State::Ready&&points.statistics().complete_mask==63&&points.statistics().faces_recorded==6);
    check(points.statistics().casters==6&&points.statistics().draw_calls==6); // NOT six objects x six faces
    check(pool.statistics().selected==2&&pool.statistics().budget_dropped==1);check(!pool.token(other.game_object_id,LocalLightKind::Point));
    auto token=*points.ready_token();const auto spot_token=*pool.token(spot.game_object_id,LocalLightKind::Spot);
    check(pool.complete_faces(spot_token,1));const auto spot_descriptor=pool.descriptor(spot_token)->imageView;
    const auto sample=[&](unsigned face,glm::vec2 uv=glm::vec2(.5f)) {
        const auto* target=pool.target(*points.ready_token(),face);check(target!=nullptr);
        return point_depth_sample({sampler_,target->depth_view,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL},uv);
    };
    for(unsigned f=0;f<6;++f) {
        check(points.statistics().face_casters[f]==1);
        const auto actual=sample(f);const auto expected=point_shadow_projected_depth(2.f+f*.4f-.2f,points.view().near_plane,points.view().far_plane);
        check(std::abs(actual-expected)<2.e-5);std::cout<<"Point face "<<f<<" center ZO="<<actual<<" reference="<<expected<<'\n';
    }
    // Independent known UV=(2/3,2/3), different world directions for each face.
    const std::array<glm::vec3,6> rays{{{3,1,-1},{-3,1,1},{1,3,-1},{1,-3,1},{1,1,3},{-1,1,-3}}};
    for(unsigned f=0;f<6;++f)data.mesh_renderers.push_back(cube(glm::normalize(rays[f])*(3.8f+.2f*f)));
    ++data.generation;render(points);check(points.statistics().casters==12);
    for(unsigned f=0;f<6;++f) {
        const float axis=3.f/std::sqrt(11.f)*(3.8f+.2f*f);
        check(std::abs(sample(f,{2.f/3,2.f/3})-point_shadow_projected_depth(axis-.2f,points.view().near_plane,10))<2.e-5);
    }
    const auto original=data.mesh_renderers;
    // All twelve edges: both adjacent faces must contain the same asymmetric
    // box; sample on each side using the agreed face/UV mapping.
    for(int a=0;a<3;++a)for(int b=a+1;b<3;++b)for(float sa:{-1.f,1.f})for(float sb:{-1.f,1.f}) {
        glm::vec3 ray(0);ray[a]=sa;ray[b]=sb;const auto center=glm::normalize(ray)*4.f;
        data.mesh_renderers={cube(center,{.8f,.8f,.8f})};++data.generation;render(points);
        check(points.statistics().state==State::Ready);float previous=0;
        for(float offset:{-.0001f,.0001f}) {
            auto direction=ray;direction[a]*=1+offset;const auto address=point_shadow_address(points.view(),glm::normalize(direction)*5.f);
            check(address.valid);const auto z=sample(address.face,glm::vec2(address.uv_depth));check(std::isfinite(z)&&z<.999f);
            if(previous)check(std::abs(previous-z)<.0003f);previous=z;
        }
    }
    for(float x:{-1.f,1.f})for(float y:{-1.f,1.f})for(float z:{-1.f,1.f}) {
        const glm::vec3 ray{x,y,z};data.mesh_renderers={cube(glm::normalize(ray)*4.f,{.8f,.8f,.8f})};++data.generation;render(points);
        check(points.statistics().state==State::Ready);float previous=0;
        for(unsigned major=0;major<3;++major){auto direction=ray;direction[major]*=1.0001f;
            const auto address=point_shadow_address(points.view(),glm::normalize(direction)*5.f);check(address.valid);
            const auto depth=sample(address.face,glm::vec2(address.uv_depth));check(std::isfinite(depth)&&depth<.999f);
            if(previous)check(std::abs(previous-depth)<.0005f);previous=depth;}
    }
    // Mirrors use the same actual CCW/CW/DoubleSided depth pipelines.
    data.mesh_renderers=original;for(auto& c:data.mesh_renderers)c.world_transform[0]*=-1;
    ++data.generation;render(points);check(points.statistics().casters==12);
    for(unsigned f=0;f<6;++f)check(sample(f)<1);
    // Mask alpha uses the existing material and texture interpretation.
    auto mask=std::make_shared<::MaterialAsset>();mask->alpha_mode=AlphaMode::Mask;mask->opacity=0;component.material_ref().asset=mask;
    render(points);check(points.statistics().state==State::Ready);
    for(unsigned f=0;f<6;++f)check(std::abs(sample(f)-1)<1.e-6);
    mask->opacity=1;mask->double_sided=true;render(points);for(unsigned f=0;f<6;++f)check(sample(f)<1);
    auto alpha=std::make_shared<TextureAsset>();alpha->handle.uuid="point-mask-alpha-zero";alpha->name="Owned alpha fixture";
    alpha->width=alpha->height=1;alpha->format=PixelFormat::Rgba8Srgb;alpha->color_space=ColorSpace::Srgb;
    alpha->data={std::byte{255},std::byte{255},std::byte{255},std::byte{0}};alpha->mip_levels={{1,1,1,0,0,0,4}};
    check(textures.register_texture(alpha));MaterialTextureBinding alpha_binding;alpha_binding.semantic=MaterialTextureSemantic::BaseColor;alpha_binding.texture_ref=alpha->handle;mask->textures={alpha_binding};
    render(points);check(points.statistics().state==State::AlphaUnavailable&&points.statistics().faces_recorded==0);
    const auto alpha_deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
    do{uploads.process_frame();render(points);check(std::chrono::steady_clock::now()<alpha_deadline);}while(points.statistics().state==State::AlphaUnavailable);
    check(points.statistics().state==State::Ready);for(unsigned f=0;f<6;++f)check(std::abs(sample(f)-1)<1.e-6);
    auto solid=std::make_shared<TextureAsset>(*alpha);solid->handle.uuid="point-mask-alpha-one";solid->data[3]=std::byte{255};check(textures.register_texture(solid));
    mask->textures[0].texture_ref=solid->handle;
    do{uploads.process_frame();render(points);check(std::chrono::steady_clock::now()<alpha_deadline);}while(points.statistics().state==State::AlphaUnavailable);
    check(points.statistics().state==State::Ready);for(unsigned f=0;f<6;++f)check(sample(f)<1);
    render(points);check(points.statistics().depth_reused&&points.statistics().faces_recorded==0);
    mask->textures[0].texcoord_set=1;mask->textures[0].uv_transform[2].x=.25f;
    render(points);check(points.statistics().faces_recorded==6); // real current Mask UV, not Scene revision
    const auto previous_alpha=textures.shadow_texture_generation(solid->handle);
    textures.invalidate(solid->handle.uuid,"Point cached depth Alpha generation regression");
    render(points);check(points.statistics().state==State::AlphaUnavailable&&!points.ready_token());
    auto replacement=std::make_shared<TextureAsset>(*solid);replacement->data[3]=std::byte{0};check(textures.register_texture(replacement));
    do{uploads.process_frame();render(points);check(std::chrono::steady_clock::now()<alpha_deadline);}while(points.statistics().state==State::AlphaUnavailable);
    check(textures.shadow_texture_generation(solid->handle)>previous_alpha&&points.statistics().faces_recorded==6);
    for(unsigned f=0;f<6;++f)check(sample(f)>.99f);
    mask->alpha_mode=AlphaMode::Blend;render(points);check(points.statistics().state==State::NoCasters&&!points.ready_token());
    component.material_ref().asset.reset();render(points);token=*points.ready_token();
    {
        AssimpMeshImporter importer;MeshImportSettings options;options.import_textures=false;options.generate_lods=false;options.max_triangles_per_chunk=1;
        auto imported=importer.import(POINT_MODEL_FIXTURE,options);check(imported.success&&imported.meshes.size()==1);
        for(auto& material:imported.materials)material->double_sided=false;
        const auto& source=*imported.meshes.front();const auto metadata=make_mesh_render_metadata(source);
        ModelInstanceCreateInfo info;info.model=imported.model;info.materials=imported.materials;
        for(const auto& material:imported.materials)info.source_materials.emplace(material->handle.uuid,*material);
        info.meshes.emplace(source.handle.uuid,ModelInstanceMeshBinding{source.handle,metadata,"point-v1"});info.transform.position={0,0,3};
        info.transform.set_euler_radians({0,glm::pi<float>(),0});
        auto instance=ModelInstance::create(std::move(info),&error);check(bool(instance));
        auto nonpaged=std::make_shared<GpuMesh>();check(nonpaged->upload(physical_,device_,command_pool_,queue_,source,&error));
        for(uint32_t i=0;i<source.chunks.size();++i)instance->mark_initial_chunk_resident(source.handle.uuid,i,0);
        GameObject object("Point Model caster");auto* model=object.add_component<ModelComponent>(imported.model->handle,instance.get());
        auto proxy=extract_model_render_proxy(object,*model);proxy.render_ready=true;
        for(auto& range:proxy.mesh_ranges){range.gpu_mesh=nonpaged;range.geometry_ready=true;}
        data.mesh_renderers.clear();data.models={proxy};++data.generation;render(points);
        check(points.statistics().state==State::Ready&&points.statistics().casters==2);
        const float expected=point_shadow_projected_depth(2.5,points.view().near_plane,points.view().far_plane);
        check(std::abs(sample(4)-expected)<2.e-5);
        render(points);check(points.statistics().depth_reused&&points.statistics().faces_recorded==0);
        ModelMaterialOverrides overrides;for(const auto& slot:instance->material_slots())if(slot.bindable)overrides[slot.id]="point-object-mask";
        check(!overrides.empty()&&instance->set_material_overrides(overrides));
        auto overridden=*imported.materials.front();overridden.alpha_mode=AlphaMode::Mask;overridden.base_color.a=0;overridden.double_sided=true;
        check(instance->publish_material("point-object-mask",overridden));render(points);
        check(points.statistics().faces_recorded==6&&sample(4)>.99f);
        check(instance->set_material_overrides({}));render(points);check(points.statistics().faces_recorded==6&&sample(4)<.99f);
        auto shared=proxy;shared.game_object_id=GameObjectId("point-shared-instance");data.models.push_back(shared);render(points);
        check(points.statistics().casters==4&&points.statistics().draw_calls==2);
        VulkanBufferPagePool pages;check(pages.init(physical_,device_,VulkanBufferPagePool::default_config(),&error));
        auto paged=std::make_shared<GpuMesh>();check(paged->enqueue_upload(physical_,device_,uploads,pages,source,&error));
        // Remove the Scene consumers while real paged uploads are outstanding.
        // Completion must not re-publish the removed proxy or ghost Casters.
        check(!uploads.idle());data.models.clear();++data.generation;render(points);
        check(points.statistics().state==State::NoCasters&&!points.ready_token());
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
        while(!paged->upload_complete()){uploads.process_frame();check(std::chrono::steady_clock::now()<deadline);}check(!paged->upload_failed());
        render(points);check(points.statistics().state==State::NoCasters&&points.statistics().casters==0&&!points.ready_token());
        data.models={proxy,shared};++data.generation;
        for(auto& p:data.models)for(auto& range:p.mesh_ranges)range.gpu_mesh=paged;
        render(points);check(points.statistics().casters==4&&std::abs(sample(4)-expected)<2.e-5);
        render(points);check(points.statistics().depth_reused);
        check(paged->set_chunk_resident(0,false,physical_,device_,uploads,&error));render(points);check(points.statistics().casters==2&&uploads.idle());
        check(points.statistics().faces_recorded==6);render(points);check(points.statistics().depth_reused);
        check(paged->set_chunk_resident(0,true,physical_,device_,uploads,&error));
        while(!paged->upload_complete()){uploads.process_frame();check(std::chrono::steady_clock::now()<deadline);}
        render(points);check(points.statistics().casters==4&&points.statistics().faces_recorded==6);
        // A real replacement with two legal LOD representations. The current
        // policy selects resident LOD1; this is not a camera-generation shortcut.
        auto lod_source=source;lod_source.lod_indices.clear();
        for(auto& chunk:lod_source.chunks){chunk.lods.clear();for(uint32_t level=0;level<2;++level){
            sentwin::assets::MeshChunk::Lod lod;lod.level=level;lod.first_index=uint32_t(lod_source.lod_indices.size());lod.index_count=chunk.index_count;
            lod_source.lod_indices.insert(lod_source.lod_indices.end(),source.geometry.indices.begin()+chunk.first_index,
                source.geometry.indices.begin()+chunk.first_index+chunk.index_count);chunk.lods.push_back(lod);}}
        auto lod_gpu=std::make_shared<GpuMesh>();check(lod_gpu->upload(physical_,device_,command_pool_,queue_,lod_source,&error));
        for(auto& p:data.models)for(auto& range:p.mesh_ranges)range.gpu_mesh=lod_gpu;
        render(points);check(points.statistics().faces_recorded==6&&points.statistics().casters==4);
        const auto lod_draws=collect_spot_shadow_geometry(data,points.view().faces[4],textures);check(!lod_draws.draws.empty());
        for(const auto& draw:lod_draws.draws)check(draw.geometry_lod==1);
        render(points);check(points.statistics().depth_reused);
        for(auto& p:data.models)for(auto& range:p.mesh_ranges)range.gpu_mesh=paged;
        render(points);check(points.statistics().faces_recorded==6);lod_gpu->destroy();
        data.models.clear();paged->destroy();check(pages.shutdown());nonpaged->destroy();
    }
    data.mesh_renderers=original;render(points);token=*points.ready_token();
    points.cancel(pool);check(!points.ready_token());check(pool.descriptor(token)->imageView==pool.fallback().depth_view);
    check(pool.descriptor(spot_token)->imageView==spot_descriptor); // Point cancel does not clear Spot ready
    render(points);token=*points.ready_token();
    pool.invalidate_ready(token);check(!pool.complete_faces(token,31));check(pool.descriptor(token,5)->imageView==pool.fallback().depth_view);
    render(points);
    ++data.local_lighting_generation;++data.generation;render(points,false);check(points.statistics().state==State::Waiting&&points.statistics().complete_mask==0);
    render(points);check(!pool.complete_faces(token,63));check(points.statistics().state==State::Ready);
    // Group admission happens BEFORE any face is recorded; no partial carry.
    {
        VulkanPointShadowSystem limited({5,65536});check(limited.initialize(physical_,device_,2,textures.descriptor_set_layout(),pool.fallback(),POINT_SHADER_DIR,&error));
        render(limited);check(limited.statistics().state==State::Capacity&&limited.statistics().faces_recorded==0&&!limited.ready_token());limited.cleanup();
        VulkanPointShadowSystem tiny({6,5});check(tiny.initialize(physical_,device_,2,textures.descriptor_set_layout(),pool.fallback(),POINT_SHADER_DIR,&error));
        render(tiny);check(tiny.statistics().state==State::Capacity&&tiny.statistics().faces_recorded==0);tiny.cleanup();
    }
    render(points);token=*points.ready_token();
    data.local_lights[0].world_transform[3]={50,0,0,1};++data.local_lighting_generation;render(points);
    check(points.statistics().state==State::NoCasters&&!points.ready_token());check(!pool.complete_faces(token,63));
    data.local_lights[0]=light;data.local_lights[0].light.range=1;++data.local_lighting_generation;render(points);check(points.statistics().state==State::NoCasters);
    data.local_lights[0]=light;++data.local_lighting_generation;render(points);check(points.statistics().state==State::Ready);
    const auto old=*points.ready_token();data.extraction_scope=411;++data.local_lighting_generation;data.mesh_renderers.clear();render(points);
    check(!pool.complete_faces(old,63)&&!points.ready_token());check(points.statistics().caster_generation==data.generation);
    data.local_lights.clear();++data.local_lighting_generation;render(points);check(points.statistics().state==State::NoBudget);render(points,true,false);check(points.statistics().state==State::Disabled);
    // Real first/second face allocations, deterministic third-face failures:
    // rollback must leave ONLY fallback, never a publishable partial bundle.
    for(auto reason:{ShadowMapResourceStatus::CreationFailed,ShadowMapResourceStatus::BudgetExceeded}) {
        auto backend=std::make_unique<PointControlledBackend>();backend->injected=reason;auto* control=backend.get();
        VulkanLocalShadowResources rejected(std::move(backend));check(rejected.initialize(physical_,device_,2));PoolDrain rejected_drain{rejected};
        data.local_lights={light};data.mesh_renderers=original;++data.local_lighting_generation;
        rejected.update(data.local_lights,450,1,data.local_lighting_generation,serial,serial-1);data.extraction_scope=450;
        check(rejected.statistics().images==1&&control->attempts==4);
        for(int i=0;i<1000;++i)rejected.update(data.local_lights,450,1,data.local_lighting_generation,serial,serial-1);
        check(control->attempts==4);
        VkCommandBufferAllocateInfo a{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};a.commandPool=command_pool_;a.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;a.commandBufferCount=1;
        VkCommandBuffer cmd;require(vkAllocateCommandBuffers(device_,&a,&cmd));VkCommandBufferBeginInfo b{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};require(vkBeginCommandBuffer(cmd,&b));
        points.record(cmd,0,data,1,serial++,rejected,textures,true);run(cmd);
        check(points.statistics().state==(reason==ShadowMapResourceStatus::CreationFailed?State::AllocationFailed:State::NoBudget));
        check(points.statistics().faces_recorded==0&&!points.ready_token());
        const auto failed=*rejected.token(light.game_object_id,light.kind);check(!rejected.complete_faces(failed,63)&&!rejected.target(failed,2));
        points.cancel(rejected);rejected.shutdown(true);check(rejected.statistics().allocated_bytes==0);
    }
    // Remove probe descriptors before pool/sampler destruction, test-only waits
    // already completed. Production never reads back or waits in this path.
    VkWriteDescriptorSet reset{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};reset.dstSet=camera_sets_[0];reset.dstBinding=10;reset.descriptorCount=1;
    reset.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;reset.pImageInfo=&shadow_fallback_;vkUpdateDescriptorSets(device_,1,&reset,0,nullptr);
    points.cleanup();pool.shutdown(true);mesh->destroy_gpu_resources();textures.begin_shutdown();check(uploads.drain().success);uploads.shutdown();textures.shutdown();manager.cleanup();
    std::cout<<"Point generation GPU: six asymmetric centers/off-axis, twelve edge crossings/eight corners, per-face culling, projected-depth reference, "
        "real Model indexed/paged Chunk/shared instances, deletion during upload without ghost publication, Mask texture/Blend/mirror/double-sided, third-face failure rollback, "
        "group capacity/cancel/generations/Scene scope and Spot isolation passed. Receiver/PCF integration NOT claimed.\n";
}
} // namespace
