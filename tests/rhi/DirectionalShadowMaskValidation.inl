// Real production geometry/material resolver, depth pipelines and main shader.
// Test-only fences/readback; never used by Editor draw or asset import.
#include "rhi/vulkan/ModelMaterialFlags.h"
#include <fstream>
namespace {
void Fixture::directional_mask_tests() {
    using namespace sentwin::assets;
    const auto parent=std::filesystem::weakly_canonical(std::filesystem::temp_directory_path());
    const auto root=parent/("SenTwinDirectionalMask-"+generate_asset_uuid());
    struct Temp {std::filesystem::path root,parent;~Temp(){std::error_code ec;const auto p=std::filesystem::weakly_canonical(root,ec);
        if(!ec&&p.parent_path()==parent&&p.filename().string().starts_with("SenTwinDirectionalMask-"))std::filesystem::remove_all(p,ec);}} temp{root,parent};
    auto project=sentwin::core::ProjectContext::legacy_development(root,"Directional Mask",generate_asset_uuid());std::string error;
    check(project.ensure_writable_directories(&error));project.packaged_artifact_root=project.artifact_root();project.runtime_read_only=true;
    project.logs_root=parent/(root.filename().string()+"-logs");project.temp_root=parent/(root.filename().string()+"-temp");
    RuntimeAssetRegistrySnapshot snapshot;snapshot.project_uuid=project.project_uuid;AssetManager manager;
    const AssetHandle failed_alpha{"directional-mask-failed-alpha"};
    {
        const std::filesystem::path artifact="failed-alpha.texture";
        std::ofstream broken(project.artifact_root()/artifact,std::ios::binary);
        broken<<"Not a SenTwin texture Artifact";
        check(bool(broken));
        check(snapshot.artifacts.register_asset({failed_alpha,AssetType::Texture,artifact})==AssetRegistrationResult::Added);
    }
    check(manager.install_runtime_registry_snapshot(project,std::move(snapshot),&error));
    GpuUploadQueue uploads;check(uploads.init(physical_,device_,command_pool_,queue_,GpuUploadQueue::kDefaultFrameBudget,&error,false));
    VulkanTextureSystem textures;check(textures.init(physical_,device_,uploads,manager,&error));
    VulkanDirectionalShadowSystem sun;check(sun.initialize(physical_,device_,1024,2).success());
    struct SunDrain {VulkanDirectionalShadowSystem& system;~SunDrain(){system.shutdown(true);}} sun_drain{sun};
    check(sun.initialize_depth_pass(shader_root_,textures.descriptor_set_layout()).success());check(sun.depth_pass()->mask_supported());
    SceneRenderData data;data.extraction_scope=2026112101;data.generation=1;
    data.camera.game_object_id=GameObjectId("directional-mask-camera");data.camera.transform.position={0,0,3};data.camera.far_plane=6;
    data.directional_light.game_object_id=GameObjectId("directional-mask-sun");data.directional_light.shadow_resolution=1024;
    auto view=DirectionalShadowViewBuilder::build({data.directional_light,data.camera,{},Aabb::invalid(),64,64,6,1024});check(view.valid);
    uint64_t serial=1;
    auto render=[&](VulkanDirectionalShadowSystem& system)->ShadowDepthPassResult{
        textures.begin_frame(serial);
        VkCommandBufferAllocateInfo a{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};a.commandPool=command_pool_;a.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;a.commandBufferCount=1;
        VkCommandBuffer cmd;require(vkAllocateCommandBuffers(device_,&a,&cmd));VkCommandBufferBeginInfo b{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};require(vkBeginCommandBuffer(cmd,&b));
        auto result=record_directional_shadow_geometry(*system.depth_pass(),cmd,uint32_t(serial%2),data,view,system.resources(),textures);
        system.mark_used(uint32_t(serial%2),serial);run(cmd);check(result.success);++serial;return result;
    };
    auto depth=[&](glm::vec3 position,VulkanDirectionalShadowSystem& system){const auto p=view.world_to_shadow*glm::vec4(position,1);
        return point_depth_sample(system.resources().raw_descriptor,glm::vec2(p)/p.w);};
    const std::vector<Vertex> screen{{{-1,-1,.5f},{1,1,1},{0,0,1},{0,0},{1,0}},{{1,-1,.5f},{1,1,1},{0,0,1},{1,0},{0,0}},
        {{1,1,.5f},{1,1,1},{0,0,1},{1,1},{0,1}},{{-1,1,.5f},{1,1,1},{0,0,1},{0,1},{1,1}}};
    set_geometry(screen,{0,1,2,0,2,3});camera(CameraUniform{});
    auto cube=std::make_shared<::MeshAsset>("mesh:primitive:directional-mask","Owned cube",PrimitiveMeshType::Cube);cube->create_gpu_resources(physical_,device_);
    auto authored=std::make_shared<::MaterialAsset>();authored->handle.uuid="material:directional-mask";
    MeshRendererComponent component({cube->handle(),cube},{authored->handle,authored});
    SceneMeshRenderData c;c.game_object_id=GameObjectId("ordinary-mask-caster");c.component=&component;c.mesh_ref=cube->handle();c.mesh_ready=true;
    c.world_transform=glm::scale(glm::mat4(1),glm::vec3(.5f));c.world_bounds=cube->local_bounds().transformed(c.world_transform);data.mesh_renderers={c};
    authored->opacity=0;const auto descriptors=textures.statistics().descriptor_count;
    auto result=render(sun);check(result.statistics.shadow_draw_calls==1&&result.statistics.masked_draw_calls==0&&depth({0,0,0},sun)<.99f);
    check(textures.statistics().descriptor_count==descriptors); // genuine opaque fast path
    authored->alpha_mode=AlphaMode::Mask;result=render(sun);check(result.statistics.masked_draw_calls==1&&depth({0,0,0},sun)>.99f);
    MeshRendererComponent opaque_component({cube->handle(),cube});auto extra=c;extra.game_object_id=GameObjectId("mixed-opaque");extra.component=&opaque_component;
    extra.world_transform=glm::translate(glm::mat4(1),{1,0,0})*c.world_transform;extra.world_bounds=cube->local_bounds().transformed(extra.world_transform);
    data.mesh_renderers.push_back(extra);result=render(sun);check(result.statistics.masked_draw_calls==1&&result.statistics.shadow_draw_calls==2);
    check(depth({0,0,0},sun)>.99f&&depth({1,0,0},sun)<.99f);data.mesh_renderers.pop_back();
    authored->opacity=1;render(sun);check(depth({0,0,0},sun)<.99f);
    data.mesh_renderers[0].world_transform=glm::scale(glm::mat4(1),{- .5f,.5f,.5f});
    data.mesh_renderers[0].world_bounds=cube->local_bounds().transformed(data.mesh_renderers[0].world_transform);
    for(bool double_sided:{false,true}){authored->double_sided=double_sided;render(sun);check(depth({0,0,0},sun)<.99f);}
    authored->alpha_mode=AlphaMode::Blend;result=render(sun);check(result.statistics.shadow_draw_calls==0&&depth({0,0,0},sun)>.99f);
    // An optional Mask profile failure/null layout must preserve opaque depth.
    VulkanDirectionalShadowSystem fallback;check(fallback.initialize(physical_,device_,1024,2).success());check(fallback.initialize_depth_pass(shader_root_).success());
    SunDrain fallback_drain{fallback};
    check(!fallback.depth_pass()->mask_supported());authored->alpha_mode=AlphaMode::Mask;check(!render(fallback).diagnostic.empty()&&depth({0,0,0},fallback)>.99f);
    authored->alpha_mode=AlphaMode::Opaque;check(render(fallback).statistics.shadow_draw_calls==1&&depth({0,0,0},fallback)<.99f);fallback.shutdown(true);

    auto alpha=std::make_shared<TextureAsset>();alpha->handle.uuid="directional-mask-alpha";alpha->name="Owned mathematical alpha";
    alpha->width=2;alpha->height=1;alpha->format=PixelFormat::Rgba8Srgb;alpha->color_space=ColorSpace::Srgb;
    alpha->data={std::byte{255},std::byte{255},std::byte{255},std::byte{64},std::byte{255},std::byte{255},std::byte{255},std::byte{192}};
    alpha->mip_levels={{2,1,1,0,0,0,8}};check(textures.register_texture(alpha));
    authored->alpha_mode=AlphaMode::Mask;MaterialTextureBinding texture_binding;texture_binding.texture_ref=alpha->handle;authored->textures={texture_binding};
    check(!render(sun).diagnostic.empty()&&depth({0,0,0},sun)>.99f); // real upload not submitted yet
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
    auto settle=[&]{do{uploads.process_frame();result=render(sun);check(std::chrono::steady_clock::now()<deadline);}while(!result.diagnostic.empty());};settle();
    // Ordinary Mesh uses the same map alpha and its own UV transform too.
    authored->textures[0].uv_transform=glm::mat3(0);authored->textures[0].uv_transform[2]={.25f,.5f,1};
    render(sun);check(depth({0,0,0},sun)>.99f);
    authored->textures[0].uv_transform[2].x=.75f;render(sun);check(depth({0,0,0},sun)<.99f);
    authored->textures[0].uv_transform=glm::mat3(1);
    authored->textures[0].texture_ref.uuid="directional-missing-alpha";
    check(!render(sun).diagnostic.empty()&&depth({0,0,0},sun)>.99f);authored->textures[0].texture_ref=alpha->handle;

    AssimpMeshImporter importer;MeshImportSettings options;options.import_textures=false;options.generate_lods=false;options.max_triangles_per_chunk=1;
    auto imported=importer.import(POINT_MODEL_FIXTURE,options);check(imported.success&&imported.meshes.size()==1);
    auto& source=*imported.meshes.front();auto& vertex_data=source.geometry.vertices;vertex_data.texcoord1.resize(vertex_data.positions.size());
    for(size_t i=0;i<vertex_data.positions.size();++i){const auto p=vertex_data.positions[i];vertex_data.texcoord0[i]={(p.x+1)*.5f,(p.y+1)*.5f};vertex_data.texcoord1[i]={1-vertex_data.texcoord0[i].x,vertex_data.texcoord0[i].y};}
    for(auto& material:imported.materials){material->alpha_mode=AlphaMode::Mask;material->alpha_cutoff=.5f;material->textures={texture_binding};material->use_vertex_colors=false;}
    const auto metadata=make_mesh_render_metadata(source);ModelInstanceCreateInfo info;info.model=imported.model;info.materials=imported.materials;
    for(const auto& material:imported.materials)info.source_materials.emplace(material->handle.uuid,*material);
    info.meshes.emplace(source.handle.uuid,ModelInstanceMeshBinding{source.handle,metadata,"directional-mask-v1"});
    auto instance=ModelInstance::create(std::move(info),&error);check(bool(instance));
    for(uint32_t i=0;i<source.chunks.size();++i)instance->mark_initial_chunk_resident(source.handle.uuid,i,0);
    auto nonpaged=std::make_shared<GpuMesh>();check(nonpaged->upload(physical_,device_,command_pool_,queue_,source,&error));
    GameObject object("Imported directional caster");auto* model=object.add_component<ModelComponent>(imported.model->handle,instance.get());
    auto proxy=extract_model_render_proxy(object,*model);proxy.render_ready=true;
    for(auto& range:proxy.mesh_ranges){range.gpu_mesh=nonpaged;range.geometry_ready=true;}
    data.mesh_renderers.clear();data.models={proxy};result=render(sun);check(result.statistics.masked_draw_calls==2);
    auto pair_depth=[&]{return glm::vec2(depth({-.5f,0,.5f},sun),depth({.5f,0,.5f},sun));};
    auto d=pair_depth();check(d.x>.99f&&d.y<.99f);
    for(auto& range:data.models[0].mesh_ranges)range.chunk_world_bounds.clear();
    result=render(sun);check(result.statistics.masked_draw_calls==1);d=pair_depth();check(d.x>.99f&&d.y<.99f);
    data.models={proxy}; // restore normal Chunk path after whole-indexed fallback
    auto color_pair=[&](bool narrow=false){const auto* pixels=static_cast<const glm::vec4*>(readback_.mapped);
        const auto center=(extent_/2)*extent_+extent_/2,offset=narrow?extent_/16:extent_/4;
        return glm::vec2(pixels[center-offset].r,pixels[center+offset].r);};
    // Compare the SAME UV/material descriptor against the formal scene shader.
    auto formal_pair=[&](const ModelInstanceMaterial& resolved){VulkanMaterialTextureDemand demand;
        demand.texture_refs[0]=resolved.base_color_texture_ref;demand.texcoord_sets[0]=resolved.base_color_uv.texcoord_set;demand.uv_transforms[0]=resolved.base_color_uv.transform;
        const auto previous=material_set_;material_set_=textures.request_material(demand).bindable_descriptor();
        const PushConstantObject surface{glm::mat4(1),glm::mat4(1),resolved.base_color,{0,1,resolved.alpha_cutoff,model_material_flags(resolved,true)}};
        draw(0,0,false,false,&surface);material_set_=previous;return color_pair();};
    auto material=*imported.materials.front();auto publish=[&]{for(const auto& original:imported.materials)instance->publish_material(original->handle.uuid,material);};
    auto model_surface=[&]{
        const auto& range=data.models.front().mesh_ranges.front();
        return instance->material(range.node_index,range.mesh_ref.uuid,range.submesh_index,range.material_key);
    };
    auto main=formal_pair(model_surface());check(main.x<1.e-6&&main.y>.01f);
    std::cout<<"Directional Mask hole pixels: depth(left/right)="<<d.x<<'/'<<d.y<<" formal red(left/right)="<<main.x<<'/'<<main.y<<'\n';
    // SAME perforated image/material/geometry in all three real depth systems,
    // sharing one current candidate snapshot, not three manufactured draw lists.
    VulkanLocalShadowResources local_pool;check(local_pool.initialize(physical_,device_,2));
    struct LocalDrain {VulkanLocalShadowResources& p;~LocalDrain(){p.shutdown(true);}} local_drain{local_pool};
    VulkanSpotShadowSystem local_spots;check(local_spots.initialize(physical_,device_,3,2,textures.descriptor_set_layout(),local_pool.fallback(),shader_root_));
    VulkanPointShadowSystem local_points;
    if(point_supported_){
        check(local_points.initialize(physical_,device_,2,textures.descriptor_set_layout(),local_pool.fallback(),shader_root_,&error));
        local_points.initialize_receiver(physical_,device_,3,true);
    }
    LocalLightRenderData point;point.game_object_id=GameObjectId("same-mask-point");point.component_identity=1;
    point.world_transform[3]={0,0,3,1};point.light.range=6;point.light.shadow={true,1,0,0,256};
    point.light.intensity=20;
    auto spot=point;spot.game_object_id=GameObjectId("same-mask-spot");spot.component_identity=2;spot.kind=LocalLightKind::Spot;spot.spot_angles={60,90};
    std::vector<LocalLightRenderData> same_lights{point,spot};
    // Main mesh shader on a white receiver behind the z=.5 imported card.
    // Isolate each direct-light term and compare each pixel to its own lit
    // and ambient-only controls (Point/Spot have distance attenuation).
    uint64_t receiver_revision=0;
    const LocalLightView receiver_view{glm::mat4(1),{0,0,3},extent_,extent_,true};
    const VkDescriptorImageInfo compare_fallback{compare_sampler_,shadow_fallback_.imageView,shadow_fallback_.imageLayout};
    auto bind_sun=[&](const VkDescriptorImageInfo& compare,const VkDescriptorImageInfo& raw){
        for(const auto [binding,image]:{std::pair{1u,&compare},std::pair{2u,&raw}}){
            VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};w.dstSet=camera_sets_[0];w.dstBinding=binding;
            w.descriptorCount=1;w.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;w.pImageInfo=image;
            vkUpdateDescriptorSets(device_,1,&w,0,nullptr);
        }
    };
    auto isolated_receivers=[&](glm::bvec2 holes,bool narrow=false){
        PushConstantObject receiver{glm::translate(glm::mat4(1),{0,0,-.5f}),glm::mat4(1),{.7f,.7f,.7f,1},{0,.5f,.5f,2048}};
        auto shade=[&](CameraUniform config){camera(config);draw(0,0,false,false,&receiver);return color_pair(narrow);};
        lights.update(0,0,{},data.extraction_scope,++receiver_revision,receiver_view);
        const auto ambient=shade(CameraUniform{});
        const auto& maps=sun.resources();
        bind_sun(maps.hardware_compare?maps.descriptor:compare_fallback,maps.raw_descriptor);
        for(unsigned l=0;l<(point_supported_?3u:2u);++l){
            CameraUniform cam;
            if(l==0){cam.color={1,1,1,1};lights.update(0,0,{},data.extraction_scope,++receiver_revision,receiver_view);}
            else {
                const auto& light=same_lights[l==1?1:0];
                lights.update(0,0,std::span(&light,1),data.extraction_scope,++receiver_revision,receiver_view);
                check(lights.statistics(0).uploaded==1);
            }
            auto bind_locals=[&](const LocalLightStatistics& selected){
                write_local_shadow_receivers({RenderView::Scene,0,camera_sets_[0]},
                    selected,local_pool.fallback(),local_pool,local_spots,local_points,serial-1);
            };
            bind_locals({});
            const auto lit=shade(cam);
            if(l==0){
                cam.shadow=build_directional_shadow_uniform(view,data.directional_light,{0,0,-1},true,maps.hardware_compare);
                check(cam.shadow.enabled());
            }else bind_locals(lights.statistics(0));
            const auto actual=shade(cam);
            glm::vec2 transmission;
            for(unsigned p=0;p<2;++p){
                const auto direct=lit[p]-ambient[p];check(std::isfinite(direct)&&direct>.01f);
                transmission[p]=(actual[p]-ambient[p])/direct;
                check(std::isfinite(transmission[p])&&(holes[p]?transmission[p]>.98f&&transmission[p]<1.02f:std::abs(transmission[p])<.02f));
            }
            std::cout<<"Isolated receiver "<<std::array{"Directional","Spot","Point"}[l]
                <<" direct transmission(left/right)="<<transmission.x<<'/'<<transmission.y<<'\n';
        }
        if(!point_supported_)std::cout<<"Isolated receiver Point: N/A (sampler profile)\n";
        lights.update(0,0,{},data.extraction_scope,++receiver_revision,receiver_view);
        camera(CameraUniform{});
        bind_sun(compare_fallback,shadow_fallback_);
    };
    bool directional_fallback=false;
    auto three_lights=[&](glm::bvec2 holes,glm::vec3 left=glm::vec3(-.5f,0,.5f),glm::vec3 right=glm::vec3(.5f,0,.5f)){
        data.local_lights=same_lights;data.local_lighting_generation=serial;textures.begin_frame(serial);
        local_pool.update(data.local_lights,data.extraction_scope,1,serial,serial,serial-1,point_supported_);
        VkCommandBufferAllocateInfo a{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};a.commandPool=command_pool_;a.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;a.commandBufferCount=1;
        VkCommandBuffer cmd;require(vkAllocateCommandBuffers(device_,&a,&cmd));VkCommandBufferBeginInfo b{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};require(vkBeginCommandBuffer(cmd,&b));
        ShadowGeometrySnapshot candidates(data,textures);
        const auto depth_result=record_directional_shadow_geometry(*sun.depth_pass(),cmd,uint32_t(serial%2),data,view,sun.resources(),textures,&candidates);
        check(depth_result.success);
        directional_fallback=!depth_result.diagnostic.empty();
        local_spots.record(cmd,uint32_t(serial%2),data,1,serial,local_pool,textures,true,nullptr,&candidates);
        if(point_supported_)local_points.record(cmd,uint32_t(serial%2),data,1,serial,local_pool,textures,true,nullptr,&candidates);
        sun.mark_used(uint32_t(serial%2),serial);run(cmd);++serial;
        std::array<glm::vec2,3> values{};
        for(unsigned p=0;p<2;++p){const auto position=p?right:left;values[0][p]=depth(position,sun);
            const auto token=local_pool.token(spot.game_object_id,spot.kind);check(bool(token));
            const auto projected=build_spot_shadow_view(same_lights[1]).depth.world_to_shadow*glm::vec4(position,1);
            const auto* image=local_pool.descriptor(*token);check(image!=nullptr);
            values[1][p]=point_depth_sample({sampler_,image->imageView,image->imageLayout},glm::vec2(projected)/projected.w);
            if(point_supported_){const auto address=point_shadow_address(local_points.view(),position);check(address.valid);
                const auto token=local_pool.token(point.game_object_id,point.kind);check(bool(token));const auto* image=local_pool.descriptor(*token,address.face);check(image!=nullptr);
                values[2][p]=point_depth_sample({sampler_,image->imageView,image->imageLayout},glm::vec2(address.uv_depth));}}
        for(unsigned l=0;l<(point_supported_?3u:2u);++l)for(unsigned p=0;p<2;++p){check(std::isfinite(values[l][p]));
            check(holes[p]?values[l][p]>.9995f:values[l][p]<.9995f);}
        std::cout<<"Same Mask depth D="<<values[0].x<<'/'<<values[0].y<<" S="<<values[1].x<<'/'<<values[1].y
            <<" P="<<(point_supported_?std::to_string(values[2].x)+"/"+std::to_string(values[2].y):"N/A unsupported")<<'\n';
    };
    auto expect_unknown_alpha=[&]{
        check(directional_fallback);
        check(local_spots.status(same_lights[1],data.extraction_scope,1).state==SpotShadowState::AlphaUnavailable);
        if(point_supported_)check(local_points.statistics().state==PointShadowGenerationState::AlphaUnavailable&&!local_points.ready_token());
    };
    three_lights({true,false});isolated_receivers({true,false}); // actual imported Model
    const auto original_material=material;const auto original_models=data.models;
    material.alpha_mode=AlphaMode::Opaque;publish();three_lights({false,false});isolated_receivers({false,false});
    material.alpha_mode=AlphaMode::Blend;publish();three_lights({true,true});isolated_receivers({true,true});
    material=original_material;material.textures[0].texture_ref.uuid="same-mask-missing";publish();three_lights({true,true});
    expect_unknown_alpha();
    isolated_receivers({true,true});
    material=original_material;publish();three_lights({true,false});
    material.textures[0].texture_ref=failed_alpha;publish();
    for(int frame=0;frame<2;++frame){
        three_lights({true,true});
        expect_unknown_alpha();
        isolated_receivers({true,true});
    }
    material=original_material;publish();same_lights[0].world_transform[3].x=.15f;same_lights[1].world_transform[3].x=.15f;three_lights({true,false});
    const auto shift=glm::translate(glm::mat4(1),glm::vec3(0,0,-.2f));
    for(auto& node:data.models[0].nodes){node.transform=shift*node.transform;node.world_bounds=node.world_bounds.transformed(shift);}
    for(auto& range:data.models[0].mesh_ranges)for(auto& bounds:range.chunk_world_bounds)bounds=bounds.transformed(shift);
    three_lights({true,false});
    data.models.clear();three_lights({true,true});++data.extraction_scope;data.models=original_models;three_lights({true,false});
    // Ordinary Mesh uses exactly the same image, but constant UV makes the
    // expected coverage unambiguous on all sides of the Cube. Put it in front
    // of the same receiver and sample two pixels within its narrower footprint.
    auto card=c;card.world_transform=glm::translate(glm::mat4(1),{0,0,.6f})*c.world_transform;
    card.world_bounds=cube->local_bounds().transformed(card.world_transform);
    data.models.clear();data.mesh_renderers={card};authored->alpha_mode=AlphaMode::Mask;authored->opacity=1;authored->double_sided=true;
    authored->textures={texture_binding};authored->textures[0].uv_transform=glm::mat3(0);authored->textures[0].uv_transform[2]={.25f,.5f,1};
    three_lights({true,true},{-.1f,0,.6f},{.1f,0,.6f});isolated_receivers({true,true},true);
    authored->textures[0].uv_transform[2].x=.75f;
    three_lights({false,false},{-.1f,0,.6f},{.1f,0,.6f});isolated_receivers({false,false},true);
    data.mesh_renderers.clear();data.models=original_models;
    material.alpha_cutoff=.8f;publish();three_lights({true,true});isolated_receivers({true,true});
    material.alpha_cutoff=.2f;publish();three_lights({false,false});isolated_receivers({false,false});
    material.alpha_cutoff=.5f;material.textures[0].texcoord_set=1;publish();
    three_lights({false,true});isolated_receivers({false,true});
    main=formal_pair(model_surface());check(main.x>.01f&&main.y<1.e-6);
    material.textures[0].texcoord_set=0;material.textures[0].uv_transform[0][0]=-1;material.textures[0].uv_transform[2].x=1;
    publish();three_lights({false,true});isolated_receivers({false,true});
    main=formal_pair(model_surface());check(main.x>.01f&&main.y<1.e-6);
    material.textures[0].uv_transform=glm::mat3(1);material.base_color.a=.5f;publish();render(sun);check(pair_depth().y>.99f);
    material.base_color.a=1;publish();
    ModelMaterialOverrides overrides;for(const auto& slot:instance->material_slots())if(slot.bindable)overrides[slot.id]="directional-object-override";check(!overrides.empty());
    check(instance->set_material_overrides(overrides));auto override_material=material;override_material.base_color.a=0;
    check(instance->publish_material("directional-object-override",override_material));
    three_lights({true,true});isolated_receivers({true,true});
    main=formal_pair(model_surface());check(main.x<1.e-6&&main.y<1.e-6);
    override_material.base_color.a=1;override_material.alpha_cutoff=.2f;
    check(instance->publish_material("directional-object-override",override_material));
    three_lights({false,false});isolated_receivers({false,false});
    main=formal_pair(model_surface());check(main.x>.01f&&main.y>.01f);
    check(instance->set_material_overrides({}));publish();
    // Real paged Chunk buffers, not manufactured whole-mesh draw items.
    VulkanBufferPagePool pages;check(pages.init(physical_,device_,VulkanBufferPagePool::default_config(),&error));
    auto paged=std::make_shared<GpuMesh>();check(paged->enqueue_upload(physical_,device_,uploads,pages,source,&error));
    while(!paged->upload_complete()){uploads.process_frame();check(std::chrono::steady_clock::now()<deadline);}check(!paged->upload_failed());
    for(auto& range:data.models[0].mesh_ranges)range.gpu_mesh=paged;result=render(sun);check(result.statistics.masked_draw_calls==2);d=pair_depth();check(d.x>.99f&&d.y<.99f);
    three_lights({true,false});isolated_receivers({true,false}); // real paged buffers
    // A mirror preserves holes and uses current transforms/bounds.
    const auto mirror=glm::scale(glm::mat4(1),glm::vec3(-1,1,1));
    for(auto& node:data.models[0].nodes){node.transform=mirror*node.transform;node.world_bounds=node.world_bounds.transformed(mirror);}
    for(auto& range:data.models[0].mesh_ranges){for(auto& bounds:range.chunk_world_bounds)bounds=bounds.transformed(mirror);}
    render(sun);d=pair_depth();check(d.x<.99f&&d.y>.99f);
    for(bool double_sided:{false,true}){material.double_sided=double_sided;publish();
        three_lights({false,true});isolated_receivers({false,true});}
    data.models={proxy};
    // Same UUID reimport removes the old image immediately, retires it through
    // existing frame ownership, and publishes only the new complete upload.
    const auto old_generation=textures.shadow_texture_generation(alpha->handle);
    textures.begin_frame(serial);
    VkCommandBufferAllocateInfo pending_allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};pending_allocate.commandPool=command_pool_;
    pending_allocate.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;pending_allocate.commandBufferCount=1;VkCommandBuffer pending_command;
    require(vkAllocateCommandBuffers(device_,&pending_allocate,&pending_command));VkCommandBufferBeginInfo pending_begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    require(vkBeginCommandBuffer(pending_command,&pending_begin));
    check(record_directional_shadow_geometry(*sun.depth_pass(),pending_command,uint32_t(serial%2),data,view,sun.resources(),textures).statistics.masked_draw_calls==2);
    sun.mark_used(uint32_t(serial%2),serial);require(vkEndCommandBuffer(pending_command));
    VkFenceCreateInfo pending_fence_info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};VkFence pending_fence;require(vkCreateFence(device_,&pending_fence_info,nullptr,&pending_fence));
    VkSubmitInfo pending_submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};pending_submit.commandBufferCount=1;pending_submit.pCommandBuffers=&pending_command;
    require(vkQueueSubmit(queue_,1,&pending_submit,pending_fence));
    // Submitted old descriptor still has a live lease; do not poll/wait before
    // invalidation merely to make retirement easier. Only the test waits below.
    textures.invalidate(alpha->handle.uuid,"Directional Mask reimport test");check(textures.statistics().retired_textures>0);
    require(vkWaitForFences(device_,1,&pending_fence,VK_TRUE,10'000'000'000));vkDestroyFence(device_,pending_fence,nullptr);
    vkFreeCommandBuffers(device_,command_pool_,1,&pending_command);++serial;
    three_lights({true,true});expect_unknown_alpha();isolated_receivers({true,true});
    auto solid=std::make_shared<TextureAsset>(*alpha);solid->data[3]=solid->data[7]=std::byte{255};check(textures.register_texture(solid));
    check(textures.statistics().pending_uploads>0);
    three_lights({true,true});expect_unknown_alpha();isolated_receivers({true,true});
    settle();
    check(textures.shadow_texture_generation(alpha->handle)>old_generation);
    three_lights({false,false});isolated_receivers({false,false});
    main=formal_pair(model_surface());check(main.x>.01f&&main.y>.01f);
    // Remove the test receiver's references before retiring the real maps.
    const SpotShadowUniform empty_spot;std::memcpy(spot_buffers_[0].mapped,&empty_spot,sizeof(empty_spot));
    std::array<VkDescriptorImageInfo,4> spot_fallbacks;spot_fallbacks.fill(shadow_fallback_);
    write_spot_shadow_binding(device_,camera_sets_[0],{spot_buffers_[0].buffer,0,sizeof(empty_spot)},spot_fallbacks);
    if(point_supported_){const PointShadowUniform empty_point;std::memcpy(point_buffers_[0].mapped,&empty_point,sizeof(empty_point));
        std::array<VkDescriptorImageInfo,6> point_fallbacks;point_fallbacks.fill(shadow_fallback_);
        write_point_shadow_binding(device_,camera_sets_[0],{point_buffers_[0].buffer,0,sizeof(empty_point)},point_fallbacks);}
    local_points.cleanup();local_spots.cleanup();local_pool.shutdown(true);data.local_lights.clear();
    check(sun.request_resolution(2048).success()&&sun.commit_pending(serial).success());
    check(sun.retired_count()==1&&sun.collect_retired(serial-1)==0);
    view=DirectionalShadowViewBuilder::build({data.directional_light,data.camera,{},Aabb::invalid(),64,64,6,2048});check(view.valid);
    render(sun);d=pair_depth();check(d.x<.99f&&d.y<.99f&&sun.collect_retired(serial-1)==1);
    // The imported plane has a real front and back. Its back must pass sunlight
    // unless the material explicitly requests both sides, including mirrors.
    for (const auto alpha_mode : {AlphaMode::Opaque, AlphaMode::Mask}) {
        material.alpha_mode = alpha_mode;
        material.base_color.a = 1;
        material.textures.clear();
        for (const bool mirrored : {false, true}) {
            for (const bool reversed : {false, true}) {
                const auto reflection = glm::scale(glm::mat4(1), glm::vec3(mirrored ? -1.f : 1.f, 1, 1));
                const auto rotation = glm::rotate(glm::mat4(1), reversed ? glm::pi<float>() : 0.f, glm::vec3(0,1,0));
                const auto transform = reflection * rotation;
                data.models = {proxy};
                for (auto& node : data.models[0].nodes) {
                    node.transform = transform * node.transform;
                    node.world_bounds = node.world_bounds.transformed(transform);
                }
                for (auto& range : data.models[0].mesh_ranges)
                    for (auto& bounds : range.chunk_world_bounds) bounds = bounds.transformed(transform);
                for (const bool double_sided : {false, true}) {
                    material.double_sided = double_sided;
                    publish();
                    render(sun);
                    const auto sampled = depth({0,0,0}, sun);
                    check(reversed && !double_sided ? sampled > .99f : sampled < .99f);
                }
            }
        }
    }
    std::cout << "Directional sidedness pixels: imported front/back, explicit two-sided, mirrored Opaque and Mask passed\n";
    // Empty/invalid coverage clears old depth; both original frame slots were used.
    data.models.clear();render(sun);check(depth({0,0,.5f},sun)>.99f);
    paged->destroy();check(pages.shutdown());nonpaged->destroy();sun.shutdown(true);cube->destroy_gpu_resources();
    textures.begin_shutdown();check(uploads.drain().success);uploads.shutdown();textures.shutdown();manager.cleanup();
    std::cout<<"Production Mask pixels passed: isolated direct-light receivers, opaque fast path, holes/formal Alpha match, cutoff/opacity/UV0/UV1/transform, object slot override, imported indexed+2 paged Chunks, mirror/double-sided, Blend exclusion, loading/Missing/invalid Artifact/reimport, submitted descriptor retention, resolution replacement/serial retirement, optional profile fallback and two frame slots; point profile="<<point_supported_<<'\n';
}
}
