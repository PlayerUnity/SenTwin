// Reuse the existing headless production-mesh fixture, not another renderer.
#define SENTWIN_POINT_LIGHT_FIXTURE_ONLY
#include "PointLightValidationTests.cpp"
#include "rhi/vulkan/VulkanEnvironmentSystem.h"
#include "rhi/vulkan/VulkanTextureSystem.h"
#include "assets/AssetManager.h"
#include "assets/AssetUuid.h"
#include "scene/Scene.h"
#include "scene/MeshRendererComponent.h"
#include "scene/ModelComponent.h"
#include "scene/GameObject.h"
#include "rhi/vulkan/GpuMesh.h"
#include "rhi/vulkan/VulkanBufferPagePool.h"
#include "rhi/vulkan/VulkanSpotShadowSystem.h"
#include "rhi/vulkan/VulkanSelectionOutline.h"
#include <thread>
#include "ShadowGeometryEquivalence.inl"
#include "PointShadowGenerationValidation.inl"
#include "PointShadowLightingValidation.inl"
#include "LocalShadowAcceptance.inl"
#include "ShadowCpuAudit.inl"
#include "DirectionalShadowMaskValidation.inl"
#include "ShadowCandidateReuseValidation.inl"
#include "SelectionOutlineValidation.inl"

namespace {
void Fixture::environment_session_tests() {
    using namespace sentwin::assets;
    const auto root=std::filesystem::temp_directory_path()/("SenTwin-IBL-session-"+generate_asset_uuid());
    struct RemoveFixture{std::filesystem::path root;~RemoveFixture(){std::error_code ec;std::filesystem::remove_all(root,ec);}} remove{root};
    auto project=sentwin::core::ProjectContext::legacy_development(root,"IBL GPU","ibl-session");std::string error;
    check(project.ensure_writable_directories(&error));
    RuntimeAssetRegistrySnapshot snapshot;snapshot.project_uuid=project.project_uuid;
    auto create=[&](const std::string& id,glm::vec3 radiance) {
        EnvironmentAsset a;a.handle.uuid=id;a.name=id;a.source_uuid="source-"+id;a.source_path="source.hdr";a.source_hash="0123456789abcdef";a.settings={4,2,8,64};
        a.radiance.uuid=id+"-radiance";a.diffuse.uuid=id+"-diffuse";a.specular.uuid=id+"-specular";a.brdf_lut.uuid="session-shared-lut";
        LinearPanorama p;p.width=4;p.height=2;p.pixels.assign(8,radiance);EnvironmentPrepared prepared;
        check(precompute_environment(p,a,true,prepared,&error));
        for(const auto& texture:prepared.textures){const auto path=std::filesystem::path(texture.handle.uuid+".texture");
            check(ModelArtifactWriter::write(texture,project.artifact_root()/path,&error));
            auto result=snapshot.artifacts.register_asset({texture.handle,AssetType::Texture,path});
            check(result==AssetRegistrationResult::Added||result==AssetRegistrationResult::Unchanged||result==AssetRegistrationResult::Updated);
            snapshot.dependencies.upsert({texture.handle.uuid,AssetType::Texture,path,a.source_uuid,a.source_path,{},kTextureArtifactFormatVersion});}
        const auto path=std::filesystem::path(id+".environment");check(ModelArtifactWriter::write(a,project.artifact_root()/path,&error));
        check(snapshot.artifacts.register_asset({a.handle,AssetType::Environment,path})==AssetRegistrationResult::Added);
        std::vector<std::string> refs;for(const auto& ref:a.dependencies())refs.push_back(ref.uuid);
        snapshot.dependencies.upsert({id,AssetType::Environment,path,a.source_uuid,a.source_path,refs,1});return a;
    };
    const auto a=create("environment-session-a",{1,2,3}),b=create("environment-session-b",{3,1,.5});
    project.packaged_artifact_root=project.artifact_root();project.runtime_read_only=true;
    project.logs_root=root.parent_path()/(root.filename().string()+"-logs");project.temp_root=root.parent_path()/(root.filename().string()+"-temp");
    AssetManager manager;const bool installed=manager.install_runtime_registry_snapshot(project,std::move(snapshot),&error);
    if(!installed)std::cerr<<error<<"\n";check(installed);
    GpuUploadQueue uploads;check(uploads.init(physical_,device_,command_pool_,queue_,GpuUploadQueue::kDefaultFrameBudget,&error,false));
    VulkanTextureSystem textures;check(textures.init(physical_,device_,uploads,manager,&error));
    VulkanEnvironmentSystem environment;environment.initialize(physical_,device_,3);uint64_t frame=1;
    using EnvironmentState=VulkanEnvironmentSystem::State;
    sentwin::scene::EnvironmentLightingSettings settings;
    auto tick=[&](uint64_t scope,uint64_t lifetime=1){textures.notify_scene_changed(scope);textures.begin_frame(frame++);
        environment.update(manager,textures,scope,lifetime,settings);uploads.process_frame();};
    auto bind=[&](size_t view,size_t slot){environment.write_slot(view,slot,camera_sets_[view*3+slot],settings,textures);};
    auto settle=[&](uint64_t scope){const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
        do{tick(scope);check(std::chrono::steady_clock::now()<deadline);std::this_thread::yield();}while(!environment.active().complete()||!uploads.idle()||textures.statistics().pending_uploads);};
    const std::vector<Vertex> quad{{{-1,-1,0},{1,1,1},{0,0,1},{},{}},{{1,-1,0},{1,1,1},{0,0,1},{},{}},
        {{1,1,0},{1,1,1},{0,0,1},{},{}},{{-1,1,0},{1,1,1},{0,0,1},{},{}}};set_geometry(quad,{0,1,2,0,2,3});
    CameraUniform camera_value;camera_value.color={};camera(camera_value);PushConstantObject material{};
    material.model=material.normal_matrix=glm::mat4(1);material.base_color={.7f,.25f,.08f,1};material.material_factors={1,.5f,.5f,2048};
    tick(1);bind(0,0);check(environment.state()==EnvironmentState::NotConfigured&&glm::length(glm::vec3(draw(0,0,false,false,&material)))<1e-6);
    const auto unlit_metal = draw(0,0,false,false,&material);
    auto matte = material;
    matte.material_factors.x = 0;
    const auto legacy_fill = draw(0,0,false,false,&matte);
    Scene new_scene;
    new_scene.create_empty_scene();
    settings = new_scene.display_settings().environment;
    tick(1);bind(0,0);bind(1,0);
    const auto daylight_metal = draw(0,0,false,false,&material);
    const auto daylight_fill = draw(1,0,false,false,&matte);
    check(daylight_metal.r > unlit_metal.r + .12f && daylight_fill.r > legacy_fill.r * 1.45f);
    check(!environment.active().complete() && environment.preparations_started() == 0);
    const auto& sun = new_scene.extract_render_data().directional_light;
    camera_value.color = glm::vec4(sun.color * sun.intensity, 0.f);
    camera_value.direction = glm::vec4(sun.transform.rotation * glm::vec3(0,0,-1), 0.f);
    camera(camera_value);
    const auto sunlit = draw(0,0,false,false,&matte);
    check(sunlit.r > daylight_fill.r + .15f);
    std::cout << "New Scene HDR red channel: shade " << legacy_fill.r << " -> " << daylight_fill.r
        << ", metal " << unlit_metal.r << " -> " << daylight_metal.r << ", sunlit " << sunlit.r << "\n";
    camera_value.color = {};
    camera(camera_value);
    settings.environment_uuid=a.handle.uuid;tick(1);check(!environment.active().complete()&&environment.state()==EnvironmentState::Loading);settle(1);
    check(environment.state()==EnvironmentState::Ready&&!environment.using_previous());
    for(size_t v=0;v<2;++v)for(size_t s=0;s<3;++s)bind(v,s);
    const auto first=draw(0,0,false,false,&material);check(first.r>0&&first.g>0&&first.b>0);
    settings.procedural_sky_lighting = false;bind(0,0);
    check(glm::length(draw(0,0,false,false,&material)-first)<1e-6);
    check(glm::length(draw(1,0,false,false,&material)-first)<1e-6);
    std::weak_ptr<GpuTexture> retired=environment.active().textures[0];
    settings.environment_uuid=b.handle.uuid;tick(1);bind(0,0);
    check(environment.state()==EnvironmentState::Loading&&environment.using_previous());
    check(glm::length(draw(0,0,false,false,&material)-first)<1e-6); // previous COMPLETE bundle while switching
    // A different Scene must not inherit A while B's worker is in flight.
    tick(2);check(!environment.active().complete());bind(0,0);
    check(glm::length(glm::vec3(draw(0,0,false,false,&material)))<1e-6);
    settings.environment_uuid="environment-missing";
    const auto missing_deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
    do{tick(2);check(std::chrono::steady_clock::now()<missing_deadline);std::this_thread::yield();}while(environment.diagnostic().empty());
    bind(0,0); // cancelled previous worker must drain before the latest request is admitted
    check(environment.state()==EnvironmentState::Missing&&!environment.using_previous());
    check(glm::length(glm::vec3(draw(0,0,false,false,&material)))<1e-6);
    settings.environment_uuid=b.handle.uuid;settle(2);bind(0,0);
    const auto second=draw(0,0,false,false,&material);check(second.r>first.r*2.9f&&second.g<first.g*.51f);
    check(environment.active().textures[0]->source_handle()==b.diffuse); // stale A/B worker never publishes a new scope
    // A real missing root can recover via explicit retry without changing the
    // Registry generation. Thousands of polls do not perform automatic retries.
    const auto root_file=project.artifact_root()/(b.handle.uuid+".environment"),offline=std::filesystem::path(root_file.string()+".offline");
    std::filesystem::rename(root_file,offline);environment.retry();
    const auto retry_deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
    do{tick(2);check(std::chrono::steady_clock::now()<retry_deadline);std::this_thread::yield();}while(environment.diagnostic().empty());
    check(!environment.active().complete()&&environment.state()==EnvironmentState::Missing);
    {std::ofstream corrupt(root_file,std::ios::binary);corrupt<<"not an environment artifact";}
    environment.retry();
    do{tick(2);check(std::chrono::steady_clock::now()<retry_deadline);std::this_thread::yield();}while(environment.diagnostic().empty());
    check(environment.state()==EnvironmentState::Failed);const auto failed_attempts=environment.preparations_started();
    for(int i=0;i<2000;++i)tick(2);check(environment.preparations_started()==failed_attempts);
    check(std::filesystem::remove(root_file));std::filesystem::rename(offline,root_file);environment.retry();settle(2);bind(0,0);
    check(environment.preparations_started()==failed_attempts+1&&glm::length(draw(0,0,false,false,&material)-second)<1e-6);
    settings.environment_uuid="environment-terminal-missing";tick(2);bind(0,0);
    check(!environment.active().complete()&&glm::length(glm::vec3(draw(0,0,false,false,&material)))<1e-6);
    settings.environment_uuid=b.handle.uuid;settle(2);bind(0,0);
    const auto preparations=environment.preparations_started(),entries=textures.statistics().gpu_cache_entries;
    for(int i=0;i<1000;++i){settings.rotation_degrees=float(i%360);settings.intensity=1.f+float(i%10);tick(2);bind(0,0);}
    check(environment.preparations_started()==preparations&&textures.statistics().gpu_cache_entries==entries&&!textures.statistics().pending_uploads);
    settings.rotation_degrees=0;settings.intensity=1;
    {
        // Exercise the production coordinator + caster collector + texture
        // bindings, not only a manually authored receiver uniform.
        auto mesh=std::make_shared<MeshAsset>("mesh:primitive:spot-fixture","Spot fixture",PrimitiveMeshType::Cube);
        mesh->create_gpu_resources(physical_,device_);MeshRendererComponent component({mesh->handle(),mesh});
        SceneRenderData data;data.extraction_scope=700;data.local_lighting_generation=1;
        LocalLightRenderData light;light.game_object_id=GameObjectId("spot-system");light.component_identity=100;light.kind=LocalLightKind::Spot;
        light.light.range=10;light.light.intensity=10;light.spot_angles={60,90};light.world_transform[3]={0,0,3,1};light.light.shadow.cast_shadows=true;
        light.light.shadow.depth_bias=0;light.light.shadow.normal_bias=0;data.local_lights={light};
        SceneMeshRenderData caster;caster.game_object_id=GameObjectId("off-camera-cube");caster.component=&component;caster.mesh_ref=mesh->handle();caster.mesh_ready=true;
        caster.world_transform=glm::translate(glm::mat4(1),glm::vec3(0,0,1))*glm::scale(glm::mat4(1),glm::vec3(.5f));
        caster.world_bounds=Aabb({-.5f,-.5f,.5f},{.5f,.5f,1.5f});data.mesh_renderers={caster};
        VulkanLocalShadowResources pool;check(pool.initialize(physical_,device_,2));
        VulkanSpotShadowSystem spots;check(spots.initialize(physical_,device_,3,2,textures.descriptor_set_layout(),pool.fallback(),POINT_SHADER_DIR));
        uint64_t serial=1000;const LocalLightView light_view{glm::mat4(1),{0,0,3},64,64,true};
        auto render=[&](bool admit=true){++serial;textures.begin_frame(frame++);if(admit)pool.update(data.local_lights,data.extraction_scope,1,data.local_lighting_generation,serial,serial-1);
            VkCommandBufferAllocateInfo a{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};a.commandPool=command_pool_;a.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;a.commandBufferCount=1;
            VkCommandBuffer cmd;require(vkAllocateCommandBuffers(device_,&a,&cmd));VkCommandBufferBeginInfo b{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};require(vkBeginCommandBuffer(cmd,&b));
            using namespace sentwin::core::diagnostics;
            GpuFrameIdentity tag;tag.renderer=1;tag.render_frame=serial;tag.scene_scope=data.extraction_scope;tag.scene_lifetime=1;tag.queue_family=queue_family_;
            pass_timestamps_.begin_frame(cmd,0,tag,true);const auto root=pass_timestamps_.begin(cmd,GpuPass::Frame);
            spots.record(cmd,0,data,1,serial,pool,textures,true,&pass_timestamps_);
            pass_timestamps_.end(cmd,root);pass_timestamps_.seal();run(cmd,&pass_timestamps_,serial);
            const auto timing=pass_timestamps_.collect(0,true,serial,0,monotonic_nanoseconds());check(bool(timing));
            if(timing->state==GpuSampleState::Valid)for(uint32_t i=1;i<timing->count;++i){const auto& row=timing->passes[i];
                const auto owner=std::find_if(data.local_lights.begin(),data.local_lights.end(),[&](const auto& l){return std::hash<GameObjectId>{}(l.game_object_id)==row.identity.owner;});
                check(row.pass==GpuPass::SpotShadow&&owner!=data.local_lights.end()&&row.identity.face==0);
                const auto allocation=pool.token(owner->game_object_id,owner->kind);
                check(allocation&&row.identity.generation==allocation->generation);
                const auto status=spots.status(*owner,data.extraction_scope,1).state;
                // The capacity regression deliberately rejects before begin
                // render pass. That invocation is NotExecuted, not a 0ms pass.
                check(row.state==GpuSampleState::Valid || (row.state==GpuSampleState::NotExecuted&&status==SpotShadowState::Capacity));}
            for(unsigned v=0;v<2;++v){lights.update(v,0,data.local_lights,data.extraction_scope,data.local_lighting_generation,light_view);
                spots.write_view(v,0,camera_sets_[v*3],lights.statistics(v),pool.fallback(),pool,serial);}
        };
        reset_environment();camera(CameraUniform{});render();
        check(spots.status(light,700,1).state==SpotShadowState::Ready);check(spots.status(light,700,1).draw_calls==1);
        const auto shadowed=draw(0,0);near(draw(1,0),shadowed);
        // Caster absence clears validity and must restore lighting immediately.
        data.mesh_renderers.clear();render();check(spots.status(light,700,1).state==SpotShadowState::NoCasters);
        const auto unshadowed=draw(0,0);check(unshadowed.r>shadowed.r+.01f);
        data.mesh_renderers={caster};render();near(draw(0,0),shadowed);
        ++data.local_lighting_generation;render(false);check(spots.status(light,700,1).state==SpotShadowState::Waiting);near(draw(0,0),unshadowed);
        render();near(draw(0,0),shadowed);
        auto mask=std::make_shared<::MaterialAsset>();mask->alpha_mode=AlphaMode::Mask;
        MaterialTextureBinding alpha_binding;alpha_binding.semantic=MaterialTextureSemantic::BaseColor;alpha_binding.texture_ref.uuid="missing-spot-alpha";
        mask->textures.push_back(alpha_binding);component.material_ref().asset=mask;render();
        check(spots.status(light,700,1).state==SpotShadowState::AlphaUnavailable);near(draw(0,0),unshadowed);
        component.material_ref().asset.reset();render();near(draw(0,0),shadowed);
        data.local_lights[0].world_transform=glm::rotate(light.world_transform,glm::radians(90.f),glm::vec3(0,1,0));++data.local_lighting_generation;render();
        check(spots.status(data.local_lights[0],700,1).state==SpotShadowState::NoCasters);
        data.local_lights={light};++data.local_lighting_generation;render();near(draw(0,0),shadowed);
        {
            AssimpMeshImporter importer;MeshImportSettings options;options.import_textures=false;options.generate_lods=false;options.max_triangles_per_chunk=1;
            auto imported=importer.import(POINT_MODEL_FIXTURE,options);check(imported.success&&imported.meshes.size()==1);
            const auto& source=*imported.meshes.front();const auto metadata=make_mesh_render_metadata(source);
            ModelInstanceCreateInfo info;info.model=imported.model;info.materials=imported.materials;
            info.meshes.emplace(source.handle.uuid,ModelInstanceMeshBinding{source.handle,metadata,"spot-v1"});info.transform.position={0,0,1};info.transform.scale={.5f,.5f,.5f};
            auto instance=ModelInstance::create(std::move(info),&error);check(bool(instance));
            auto nonpaged=std::make_shared<GpuMesh>();check(nonpaged->upload(physical_,device_,command_pool_,queue_,source,&error));
            for(uint32_t i=0;i<source.chunks.size();++i)instance->mark_initial_chunk_resident(source.handle.uuid,i,0);
            GameObject object("Imported shadow caster");auto* model=object.add_component<ModelComponent>(imported.model->handle,instance.get());
            auto proxy=extract_model_render_proxy(object,*model);proxy.render_ready=true;
            for(auto& range:proxy.mesh_ranges){range.gpu_mesh=nonpaged;range.geometry_ready=true;}
            data.mesh_renderers.clear();data.models={proxy};render();check(spots.status(light,700,1).casters==2);const auto imported_shadow=draw(0,0);check(imported_shadow.r<unshadowed.r-.01f);
            auto shared=proxy;shared.game_object_id=GameObjectId("second-imported-caster");data.models.push_back(shared);render();
            check(spots.status(light,700,1).casters==4&&spots.status(light,700,1).draw_calls==2);near(draw(0,0),imported_shadow);
            // Real paged vertex/index buffers and offsets, not global buffer
            // substitutes. A nonresident Chunk must not be requested by shadows.
            VulkanBufferPagePool pages;check(pages.init(physical_,device_,VulkanBufferPagePool::default_config(),&error));
            auto paged=std::make_shared<GpuMesh>();check(paged->enqueue_upload(physical_,device_,uploads,pages,source,&error));
            const auto ready_deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
            while(!paged->upload_complete()){uploads.process_frame();check(std::chrono::steady_clock::now()<ready_deadline);}check(!paged->upload_failed());
            for(auto& p:data.models)for(auto& range:p.mesh_ranges)range.gpu_mesh=paged;
            render();check(spots.status(light,700,1).casters==4);near(draw(0,0),imported_shadow);
            check(paged->set_chunk_resident(0,false,physical_,device_,uploads,&error));render();check(spots.status(light,700,1).casters==2&&uploads.idle());
            data.models.clear();paged->destroy();check(pages.shutdown());nonpaged->destroy();
        }
        data.mesh_renderers={caster};render();
        const auto old=*spots.ready_token(light.game_object_id);
        data.extraction_scope=701;data.local_lights.clear();++data.local_lighting_generation;render();
        check(!pool.complete_faces(old,1));check(!spots.ready_token(light.game_object_id));near(draw(0,0),glm::vec4(glm::vec3(sentwin::math::pbr::simple_environment(glm::dvec3(.2),0)),1));
        // Restore the light and overfill the bounded stable shadow selection.
        data.local_lights.assign(5,light);for(unsigned i=0;i<5;++i)data.local_lights[i].game_object_id=GameObjectId("spot-budget-"+std::to_string(i));
        ++data.local_lighting_generation;render();check(pool.statistics().selected==4&&pool.statistics().budget_dropped==1);
        check(spots.status(data.local_lights.back(),701,1).state==SpotShadowState::NoBudget);check(lights.statistics(0).uploaded==5);
        // Remove all GPU references from the fixture's camera descriptors before
        // destroying the coordinator sampler; the test waited real completion.
        data.local_lights.clear();data.mesh_renderers.clear();++data.local_lighting_generation;render();
        const SpotShadowUniform empty;for(unsigned i=0;i<6;++i){std::memcpy(spot_buffers_[i].mapped,&empty,sizeof(empty));std::array<VkDescriptorImageInfo,4> defaults;defaults.fill(shadow_fallback_);
            write_spot_shadow_binding(device_,camera_sets_[i],{spot_buffers_[i].buffer,0,sizeof(empty)},defaults);}
        spots.cleanup();pool.shutdown(true);mesh->destroy_gpu_resources();
        std::cout<<"Spot production system: real primitive caster/texture descriptors, off-camera collection, dual-view slot mapping, empty clear, Scene isolation and 4/5 budget passed\n";
    }
    textures.invalidate(a.diffuse.uuid,"IBL retirement regression");
    for(int i=0;i<16;++i)tick(2);check(!retired.expired()); // old image/frame slots still own A
    for(size_t v=0;v<2;++v)for(size_t s=0;s<3;++s)bind(v,s);
    for(int i=0;i<16;++i)tick(2);check(retired.expired());
    // Stop/reopen lifetime also rejects old permission, even with the SAME UUID.
    tick(2,2);check(!environment.active().complete());bind(1,0);check(glm::length(glm::vec3(draw(1,0,false,false,&material)))<1e-6);
    Scene authored;authored.create_empty_scene();auto display=authored.display_settings();display.environment=settings;
    check(authored.set_display_settings(display));const auto scene_file=root/"environment.scene";check(authored.save_to_file(scene_file));
    Scene reopened;check(reopened.load_from_file(scene_file));settings=reopened.display_settings().environment;
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
    do{textures.begin_frame(frame++);environment.update(manager,textures,reopened.runtime_scene_scope(),reopened.lifetime_generation(),settings);uploads.process_frame();
        check(std::chrono::steady_clock::now()<deadline);std::this_thread::yield();}while(!environment.active().complete());
    bind(1,0);check(glm::length(draw(1,0,false,false,&material)-second)<1e-6);
    // A's diffuse image was retired above. Request it again and close while
    // the REAL upload ticket is pending; only original Queue drain may finish it.
    settings.environment_uuid=a.handle.uuid;
    do{tick(900);check(std::chrono::steady_clock::now()<deadline);std::this_thread::yield();}while(!textures.statistics().pending_uploads);
    environment.cancel_pending();textures.begin_shutdown();check(uploads.drain().success);uploads.shutdown();check(uploads.idle());
    environment.cleanup();check(textures.statistics().residency.accounting_valid);textures.shutdown();manager.cleanup();reset_environment();
    std::cout<<"Real Environment session: async complete bundle, Missing fallback, scope/lifetime rejection, multiview slots and retained-image retirement passed\n";
}
}
int main(int argc,char** argv) try {
    Log::init(std::filesystem::temp_directory_path()/"SenTwinIBLValidation","SenTwinEnvironmentSessionValidationTests");
    const std::string_view mode=argc>1?argv[1]:"";std::string root=POINT_SHADER_DIR;
    const bool industrial=mode=="--shadow-audit-industrial"||mode=="--shadow-audit-industrial-ab";
    const bool compare=mode=="--shadow-audit-ab"||mode=="--shadow-audit-industrial-ab";
    const int expected=industrial?3:2;
    const bool indexed_first=compare&&argc==expected+1&&std::string_view(argv[expected])=="--indexed-first";
    if(industrial||compare)check(argc==expected||indexed_first);
    else {
        check(argc==1||argc==2||(argc==4&&std::string_view(argv[2])=="--shader-root"));
        if(argc==4)root=argv[3];
    }
    const bool measure=mode=="--shadow-benchmark"||mode=="--shadow-audit"||industrial||compare;
    {Fixture fixture(measure,root,mode=="--point-fallback"||mode=="--directional-mask-fallback");if(!fixture.initialize()){Log::shutdown();return 77;}fixture.setup();
        if(mode=="--selection-outline")fixture.selection_outline_tests();
        else if(mode=="--shadow-reuse")fixture.shadow_candidate_reuse_tests();
        else if(mode=="--directional-mask"||mode=="--directional-mask-fallback")fixture.directional_mask_tests();
        else if(mode=="--shadow-audit"||mode=="--shadow-audit-validation")fixture.shadow_cpu_audit();
        else if(industrial||compare)fixture.shadow_cpu_audit(industrial?std::filesystem::path(argv[2]):std::filesystem::path{},compare,indexed_first);
        else if(mode=="--point-shadows")fixture.point_shadow_generation_tests();
        else if(mode=="--point-lighting")fixture.point_shadow_lighting_tests();
        else if(mode=="--local-shadows"||measure)fixture.local_shadow_acceptance();
        else if(mode=="--point-fallback"){check(!fixture.point_supported());fixture.pbr_tests();fixture.environment_session_tests();}
        else {check(argc==1);fixture.environment_session_tests();}}
    check(validation_errors==0);std::cout<<(argc>1?argv[1]:"IBL session")<<(measure?" validation disabled for timing; errors=":" Validation errors=")<<validation_errors<<"; loader messages="<<loader_messages<<"\n";Log::shutdown();return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";Log::shutdown();return 1;}
