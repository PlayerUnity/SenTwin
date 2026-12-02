#pragma once
#include "assets/environment/EnvironmentImportJob.h"
#include "assets/registry/AssetRegistryScanner.h"
#include "assets/artifact/ModelArtifact.h"

// Explicit fixture adapter over production assets, Scene and publisher. Never
// receives a user project. All generated imagery is project-owned mathematics.
static void populate_pbr_fixture(Scene& scene,sentwin::build::PlayerDependencyRequest& dep) {
    using namespace sentwin;using namespace assets;
    std::string error;PersistentArtifactRegistry registry;
    if(fs::exists(dep.project.artifact_registry_path()))require(registry.load(dep.project.artifact_registry_path(),&error),error);
    auto register_texture=[&](const char* name,std::array<unsigned char,4> pixel,TextureUsage usage=TextureUsage::Normal,bool patterned=false) {
        TextureAsset texture;texture.handle.uuid=generate_asset_uuid();texture.name=name;texture.usage=usage;
        texture.format=PixelFormat::Rgba8Unorm;texture.color_space=ColorSpace::Linear;texture.width=texture.height=patterned?8:1;
        for(uint32_t y=0;y<texture.height;++y)for(uint32_t x=0;x<texture.width;++x){
            auto p=pixel;if(patterned&&((x+y)&1))p[1]=static_cast<unsigned char>(255-p[1]);
            for(auto c:p)texture.data.push_back(std::byte(c));
        }
        texture.mip_levels.push_back({texture.width,texture.height,1,0,0,0,texture.data.size()});
        const fs::path path=fs::path("Textures")/(std::string(name)+".texture");
        require(ModelArtifactWriter::write(texture,dep.project.artifact_root()/path,&error),error);
        // Procedural fixture textures own their cooked data and have no source file.
        registry.upsert({texture.handle.uuid, AssetType::Texture, path, texture.handle.uuid,
            {}, {}, kTextureArtifactFormatVersion});
        dep.artifact_registry.register_asset({texture.handle,AssetType::Texture,path});return texture.handle;
    };
    const auto flat=register_texture("FlatNormal",{128,128,255,255}),tilted=register_texture("TiltedNormal",{128,204,230,255},TextureUsage::Normal,true);
    const auto shadowed_ao=register_texture("DarkAO",{40,40,40,255},TextureUsage::Data);
    require(registry.save(dep.project.artifact_registry_path(),&error),error);
    const auto hdr=dep.project.assets_root/"Environments/Studio.hdr";fs::create_directories(hdr.parent_path());
    {std::ofstream out(hdr,std::ios::binary);out<<"#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 2 +X 4\n";
        const unsigned char pixels[8][4]={{128,96,64,130},{32,48,64,128},{64,96,128,129},{128,128,128,128},
            {64,48,32,128},{16,24,32,128},{32,48,64,128},{64,64,64,128}};
        out.write(reinterpret_cast<const char*>(pixels),sizeof(pixels));require(bool(out),"HDR fixture write");}
    EnvironmentImportRequest request;request.project=dep.project;request.operation_token=request.generation=1;request.settings={32,8,32,128};
    require(read_texture_source_entry(hdr,dep.project.assets_root,request.source,&error),error);
    dep.asset_registry.register_asset(request.source);
    EnvironmentImportJob job;require(job.start(request,&error),error);
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(60);
    while(!job.ready()){require(std::chrono::steady_clock::now()<deadline,"Fixture environment timeout");std::this_thread::sleep_for(std::chrono::milliseconds(2));}
    const auto result=job.take();require(result&&result->success,result?result->error:"Missing environment result");
    require(job.publish(*result,dep.project,1,1,registry,&error),error);
    for(const auto& [id,row]:registry.entries())dep.artifact_registry.register_asset({{id},row.type,row.relative_path});
    dep.artifact_dependencies.clear();for(const auto& [id,row]:registry.entries())dep.artifact_dependencies.push_back(row);
    require(scene.asset_manager().apply_environment_import_completed(registry,result->prepared.asset,&error),error);
    auto display=scene.display_settings();display.exposure_ev=0;display.environment={result->prepared.asset.handle.uuid,1,0,scene::EnvironmentBackground::Environment};
    require(scene.set_display_settings(display),"PBR display settings");
    auto sphere=[&](std::string name,glm::vec3 position,::MaterialAsset material,AssetHandle normal={},AssetHandle ao={}) {
        material.handle.uuid=generate_asset_uuid();material.name=name;material.use_vertex_colors=false;
        if(normal.valid()){MaterialTextureBinding binding;binding.semantic=MaterialTextureSemantic::Normal;binding.texture_ref=normal;material.textures.push_back(binding);}
        if(ao.valid()){MaterialTextureBinding binding;binding.semantic=MaterialTextureSemantic::Occlusion;binding.texture_ref=ao;material.textures.push_back(binding);}
        const fs::path path=fs::path("Materials")/(name+".mat");
        require(MaterialAssetSerializer::save(material,dep.project.assets_root/path,&error),error);
        dep.asset_registry.register_asset({material.handle,AssetType::Material,path});
        require(scene.asset_manager().apply_project_asset_created_or_modified(dep.project.assets_root/path,&error),error);
        auto object=scene.make_game_object_snapshot(GameObjectSnapshotKind::Primitive);object.name=name;object.primitive->type=PrimitiveMeshType::Sphere;
        object.primitive->material_ref=material.handle;object.primitive->material=material.material;
        object.transform.position=position;object.transform.scale=glm::vec3(1.1f);require(scene.restore_game_object_snapshot(object),"PBR sphere");return material.handle;
    };
    const float roughness[]{.1f,.5f,.9f};
    const char* roughness_label[]{"0.1","0.5","0.9"};
    for(int row=0;row<2;++row)for(int col=0;col<3;++col) {
        ::MaterialAsset m;m.material.base_color={.8f,.38f,.08f};m.material.metallic=float(row);m.material.roughness=roughness[col];
        sphere("Metal "+std::to_string(row)+" Rough "+roughness_label[col],{-3.7f+col*1.6f,1.8f+row*1.5f,0},m);
    }
    ::MaterialAsset gray;gray.material.base_color=glm::vec3(.18f);gray.material.roughness=.5f;
    const auto shared_gray=sphere("Neutral Gray",{-4.2f,.3f,2},gray);
    auto shared=scene.make_game_object_snapshot(GameObjectSnapshotKind::Primitive);shared.name="Shared Gray Instance";shared.primitive->type=PrimitiveMeshType::Cube;
    shared.primitive->material_ref=shared_gray;shared.primitive->material=gray.material;shared.transform.position={5,2.3f,0};require(scene.restore_game_object_snapshot(shared),"Shared material instance");
    sphere("Flat Normal",{-2.8f,.3f,2},gray,flat);sphere("Tilted Normal",{-1.4f,.3f,2},gray,tilted);
    auto disabled_normal=gray;disabled_normal.normal_scale=0;
    auto boosted_normal=gray;boosted_normal.normal_scale=2;
    sphere("Normal Strength 0",{1.1f,3.3f,0},disabled_normal,tilted);
    sphere("Normal Strength 2",{2.7f,3.3f,0},boosted_normal,tilted);
    auto disabled_ao=gray;disabled_ao.occlusion_strength=0;
    sphere("AO Strength 0",{1.1f,1.8f,0},disabled_ao,{},shadowed_ao);
    sphere("AO Strength 1",{2.7f,1.8f,0},gray,{},shadowed_ao);
    auto red=gray;red.material.base_color={.6f,.02f,.02f};sphere("Linear Red",{0,.3f,2},red);
    auto green=gray;green.material.base_color={.02f,.6f,.02f};sphere("Linear Green",{1.4f,.3f,2},green);
    auto blue=gray;blue.material.base_color={.02f,.02f,.6f};sphere("Linear Blue",{2.8f,.3f,2},blue);
    auto emission=gray;emission.material.base_color={0,0,0};emission.emissive_color={1,.18f,.02f};emission.emissive_intensity=8;
    sphere("HDR Emissive",{4.2f,.3f,2},emission);
    using namespace runtime::ui;
    for(bool world:{false,true}) {
        auto canvas=scene.make_game_object_snapshot(GameObjectSnapshotKind::UICanvas);canvas.name=world?"World UI (Unlit)":"Overlay UI (Unlit)";
        canvas.ui_canvas->reference_resolution={1280,720};canvas.ui_canvas->render_mode=world?UiCanvasRenderMode::WorldSpace:UiCanvasRenderMode::ScreenSpaceOverlay;
        canvas.ui_canvas->world_size={300,60};canvas.ui_canvas->world_units_per_ui_unit=.01f;canvas.transform.position={0,4.7f,1};
        require(scene.restore_game_object_snapshot(canvas),"Fixture Canvas");
        auto image=scene.make_game_object_snapshot(GameObjectSnapshotKind::UIImage);image.parent_id=canvas.id;image.ui_rect->size_delta={300,60};
        image.ui_rect->anchor_min=image.ui_rect->anchor_max=world?UiVec2{.5f,.5f}:UiVec2{0,0};image.ui_rect->anchored_position=world?UiVec2{0,0}:UiVec2{170,45};
        image.ui_image->color={.05f,.5f,.15f,.9f};image.name=world?"World Color Reference":"Overlay Color Reference";require(scene.restore_game_object_snapshot(image),"Fixture UI image");
        auto label=scene.make_game_object_snapshot(GameObjectSnapshotKind::UIText);label.parent_id=image.id;label.ui_rect->size_delta={290,55};
        label.ui_text->utf8_text=world?"World UI - not exposed":"PBR / IBL - Overlay not exposed";label.ui_text->font_size=18;require(scene.restore_game_object_snapshot(label),"Fixture UI text");
    }
    write(dep.project.project_root/"PBR-RESOURCE-LICENSE.txt","SenTwin generated acceptance resources: mathematical RGBE panorama, normal pixels and primitive geometry. No third-party HDR, Unity or Infernux content. Project-owned test data.\n");
}
