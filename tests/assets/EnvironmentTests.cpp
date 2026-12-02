#include "assets/environment/EnvironmentImportJob.h"
#include "assets/artifact/ModelArtifact.h"
#include "assets/registry/AssetRegistryScanner.h"
#include "assets/registry/ArtifactRegistryScanner.h"
#include "assets/AssetUuid.h"
#include "build/PlayerDataBuilder.h"
#include "core/Utf8Path.h"
#include "math/PbrLighting.h"
#include "scene/ViewDisplaySettings.h"
#include <glm/gtc/packing.hpp>
#include <fstream>
#include <cstring>
#include <limits>
#include <iostream>
#include <source_location>
#include <thread>

using namespace sentwin;
using namespace sentwin::assets;
namespace {
void check(bool v,std::source_location l=std::source_location::current()) {if(!v)throw std::runtime_error("Environment check line "+std::to_string(l.line()));}
glm::vec3 pixel(const TextureAsset& t,size_t index) {
    uint16_t p[4];std::memcpy(p,t.data.data()+index*8,8);
    return {glm::unpackHalf1x16(p[0]),glm::unpackHalf1x16(p[1]),glm::unpackHalf1x16(p[2])};
}
void hdr(const std::filesystem::path& p,unsigned char exponent=131) {
    std::filesystem::create_directories(p.parent_path());std::ofstream f(p,std::ios::binary);
    f<<"#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 4 +X 8\n";
    for(int y=0;y<4;++y){const unsigned char start[]{2,2,0,8};f.write(reinterpret_cast<const char*>(start),4);
        for(unsigned char c:{static_cast<unsigned char>(128),static_cast<unsigned char>(64),static_cast<unsigned char>(32),exponent}) {
            const unsigned char run[]{136,c};f.write(reinterpret_cast<const char*>(run),2);}}
    check(bool(f));
}
std::shared_ptr<const EnvironmentImportResult> wait(EnvironmentImportJob& job) {
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(30);
    while(!job.ready()){check(std::chrono::steady_clock::now()<deadline);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
    return job.take();
}
std::string hash(const std::filesystem::path& p){std::string e;return calculate_model_file_hash(p,&e);}
void math_tests() {
    std::string e;check(!EnvironmentSettings{512,16,64,128}.validate(&e));check(!EnvironmentSettings{256,32,128,1024}.validate(&e));
    check(EnvironmentSettings{}.validate());
    LinearPanorama p;p.width=64;p.height=32;p.pixels.assign(2048,glm::vec3(4,2,1));
    EnvironmentAsset a;a.handle.uuid="environment-test";a.name="Test";a.source_uuid="source";a.source_path="test.hdr";a.source_hash="123456789abcdef0";
    a.settings={8,4,8,256};a.radiance.uuid="rad";a.diffuse.uuid="diff";a.specular.uuid="spec";a.brdf_lut.uuid="lut";
    auto unsupported=a;++unsupported.algorithm_version;check(!unsupported.validate(&e));
    unsupported=a;++unsupported.parameter_version;check(!unsupported.validate(&e));
    EnvironmentPrepared prepared;check(precompute_environment(p,a,true,prepared,&e));check(prepared.textures.size()==4);
    for(size_t i=0;i<3;++i){const auto& t=prepared.textures[i];check(t.validate(&e));
        for(size_t j=0;j<t.data.size()/8;++j)check(glm::length(pixel(t,j)-glm::vec3(4,2,1))<.005f);}
    check(prepared.textures[2].mip_count==4);
    check(environment_mip_roughness(0,4)==0 && environment_mip_roughness(3,4)==1);
    for(size_t j=0;j<prepared.textures[3].data.size()/8;++j){auto v=pixel(prepared.textures[3],j);check(std::isfinite(v.x)&&std::isfinite(v.y)&&v.x>=0&&v.y>=0&&v.x+v.y<1.1);}
    const auto normal=integrate_environment_brdf(1,1,65536);check(std::abs(normal.x-.30682f)<.001f&&std::abs(normal.y-.0000336f)<.00001f);
    const auto smooth=integrate_environment_brdf(1,.04f,4096);check(std::abs(smooth.x-1)<.0005&&smooth.y<1e-5);
    // Independent solid-angle quadrature of the already-shipped double CPU
    // BRDF, not the LUT's importance sampling code.
    for(double r:{.5,1.})for(double nv:{.1,.5,1.}) {
        const glm::dvec3 n(0,0,1),v(std::sqrt(1-nv*nv),0,nv);double integral=0;
        constexpr int nz=128,np=256;
        for(int i=0;i<nz;++i)for(int j=0;j<np;++j){const double z=(i+.5)/nz,phi=2*math::pbr::pi*(j+.5)/np,s=std::sqrt(1-z*z);
            const auto terms=math::pbr::evaluate(glm::dvec3(0),0,r,n,v,{s*std::cos(phi),s*std::sin(phi),z});
            integral+=terms.specular.x*z*(2*math::pbr::pi/(nz*np));}
        const auto ab=integrate_environment_brdf(float(nv),float(r),65536);check(std::abs(integral-(.04*ab.x+ab.y))<.0015);
    }
    const glm::vec3 centers[6]={{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
    for(uint32_t face=0;face<6;++face)check(glm::length(environment_cube_direction(face,0,0)-centers[face])<1e-6);
    // Analytic non-symmetric field exposes handedness, face order and PI errors.
    constexpr float pi=3.14159265358979323846f;
    for(uint32_t y=0;y<p.height;++y)for(uint32_t x=0;x<p.width;++x){float phi=((x+.5f)/p.width-.5f)*2*pi,theta=(y+.5f)/p.height*pi;
        p.pixels[size_t(y)*p.width+x]=glm::vec3(2)+glm::vec3(std::sin(theta)*std::cos(phi),std::cos(theta),std::sin(theta)*std::sin(phi));}
    check(precompute_environment(p,a,false,prepared,&e));
    for(int kind=0;kind<2;++kind){const auto& t=prepared.textures[kind];for(uint32_t face=0;face<6;++face)
        for(uint32_t y=0;y<t.height;++y)for(uint32_t x=0;x<t.width;++x){const auto n=environment_cube_direction(face,2*(x+.5f)/t.width-1,2*(y+.5f)/t.height-1);
            const auto expected=glm::vec3(2)+n*(kind==0?1.f:2.f/3.f);
            check(glm::length(pixel(t,(face*t.height+y)*t.width+x)-expected)<.035f);}}
    const auto& spec=prepared.textures[2];float previous_contrast=2;
    for(uint32_t mip=0;mip<spec.mip_count;++mip){double contrast=0;size_t count=0;
        for(const auto& level:spec.mip_levels)if(level.mip_level==mip)for(uint32_t y=0;y<level.height;++y)for(uint32_t x=0;x<level.width;++x){
            const auto n=environment_cube_direction(level.layer,2*(x+.5f)/level.width-1,2*(y+.5f)/level.height-1);
            contrast+=glm::dot(pixel(spec,level.byte_offset/8+y*level.width+x)-glm::vec3(2),n);++count;}
        const float c=float(contrast/count);check(c<previous_contrast+.03f);previous_contrast=c;}
    check(previous_contrast>.6f&&previous_contrast<.72f);
    // Adjacent faces share identical edge directions and panorama wraps at -X.
    check(glm::length(environment_cube_direction(0,-1,.3f)-environment_cube_direction(4,1,.3f))<1e-6);
    check(glm::length(sample_environment(p,{-1,0,1e-6f})-sample_environment(p,{-1,0,-1e-6f}))<.001f);
    int checkpoints=0;check(!precompute_environment(p,a,true,prepared,&e,[&]{return ++checkpoints>20;}));check(e.starts_with("Cancelled"));
    p.pixels[0].x=std::numeric_limits<float>::infinity();check(!precompute_environment(p,a,true,prepared,&e));
}
}
int main() try {
    math_tests();std::string e;
    const auto root=std::filesystem::temp_directory_path()/core::path_from_utf8("SenTwin 环境 测试 "+generate_asset_uuid());
    struct Cleanup {std::filesystem::path p;~Cleanup(){std::error_code ec;std::filesystem::remove_all(p,ec);}} cleanup{root};
    EnvironmentImportRequest request;request.project=core::ProjectContext::legacy_development(root,"Environment Test","env-project");
    check(request.project.ensure_writable_directories(&e));request.settings={8,4,8,64};request.operation_token=7;request.generation=9;
    const auto source=request.project.assets_root/core::path_from_utf8("环境 空格/test.hdr");hdr(source);
    check(read_texture_source_entry(source,request.project.assets_root,request.source,&e));const auto source_id=request.source.handle;
    LinearPanorama p;check(decode_environment_hdr(source,p,&e));check(p.pixels[0]==glm::vec3(4,2,1));
    hdr(source,255);check(decode_environment_hdr(source,p,&e));check(p.clamped_channels==96&&p.pixels[0].x==65504);
    hdr(source);EnvironmentImportJob job;check(job.start(request,&e));const auto result=wait(job);check(result&&result->success&&!result->cache_hit);
    PersistentArtifactRegistry registry;
    check(!job.publish(*result,request.project,7,10,registry,&e));check(!std::filesystem::exists(request.project.artifact_root()/environment_artifact_path(result->prepared.asset)));
    const bool published=job.publish(*result,request.project,7,9,registry,&e);if(!published)std::cerr<<e<<"\n";
    check(published);check(registry.entries().size()==5);
    const auto env_path=request.project.artifact_root()/environment_artifact_path(result->prepared.asset);const auto old_hash=hash(env_path);
    EnvironmentAsset loaded;check(ModelArtifactReader::read(env_path,loaded,&e));check(loaded.handle==result->prepared.asset.handle);
    check(registry.dependencies(loaded.handle.uuid).size()==4);
    PersistentArtifactRegistry reloaded;const bool registry_loaded=reloaded.load(request.project.artifact_registry_path(),&e);
    if(!registry_loaded)std::cerr<<e<<"\n";check(registry_loaded);check(reloaded.find(loaded.handle.uuid));
    EnvironmentImportJob again;check(again.start(request,&e));const auto cached=wait(again);check(cached->success&&cached->cache_hit&&cached->prepared.textures.empty());
    // A second environment shares the exact same algorithm/settings LUT.
    const auto source2=request.project.assets_root/"other.hdr";hdr(source2);auto r2=request;
    check(read_texture_source_entry(source2,request.project.assets_root,r2.source,&e));EnvironmentImportJob second;check(second.start(r2,&e));const auto shared=wait(second);
    check(shared->success&&shared->shared_lut_hit&&shared->prepared.textures.size()==3);check(shared->prepared.asset.brdf_lut==loaded.brdf_lut);
    // Source content change invalidates cache, preserving stable environment UUID.
    hdr(source,132);EnvironmentImportJob changed;check(changed.start(request,&e));const auto next=wait(changed);check(next->success&&!next->cache_hit);
    check(next->prepared.asset.handle==loaded.handle&&next->prepared.asset.radiance!=loaded.radiance);
    hdr(source,133);check(!changed.publish(*next,request.project,7,9,registry,&e));check(hash(env_path)==old_hash);
    // Actual Registry-save failure rolls back the valid root; old derived data retained.
    hdr(source,132);const auto reg_path=request.project.artifact_registry_path();const auto reg_backup=reg_path.parent_path()/"saved.registry";
    std::filesystem::rename(reg_path,reg_backup);std::filesystem::create_directory(reg_path);
    check(!changed.publish(*next,request.project,7,9,registry,&e));check(hash(env_path)==old_hash);check(registry.find(loaded.handle.uuid)->dependencies[0]==reloaded.find(loaded.handle.uuid)->dependencies[0]);
    std::filesystem::remove(reg_path);std::filesystem::rename(reg_backup,reg_path);
    // User cancellation and obsolete Project cannot publish, including completed CPU work.
    again.cancel();check(!again.publish(*cached,request.project,7,9,registry,&e));
    auto other=request.project;other.project_uuid="other";check(!second.publish(*shared,other,7,9,registry,&e));
    EnvironmentImportJob cancel;auto slow=request;slow.settings={64,16,32,256};check(cancel.start(slow,&e));cancel.cancel();const auto cancelled=wait(cancel);check(!cancelled->success&&cancel.ticket()->state()==AssetLoadState::Cancelled);
    // Corrupt and missing source never replace the last valid environment.
    {std::ofstream f(source,std::ios::binary);f<<"bad HDR";}EnvironmentImportJob broken;check(broken.start(request,&e));check(!wait(broken)->success);check(hash(env_path)==old_hash);
    std::filesystem::remove(source);EnvironmentImportJob missing;check(missing.start(request,&e));check(!wait(missing)->success);
    hdr(source);AssetRegistryEntry same;check(read_texture_source_entry(source,request.project.assets_root,same,&e));check(same.handle==source_id);
    // Full repair can rebuild environment dependencies/ownership without a
    // second metadata authority or a fake Assimp sidecar for HDR.
    PersistentArtifactRegistry repaired;check(repaired.repair_from_disk(request.project.assets_root,request.project.artifact_root(),&e));
    check(repaired.find(loaded.handle.uuid)->state==ArtifactLifecycleState::Valid);
    check(repaired.dependencies(loaded.handle.uuid).size()==4);
    for(const auto& id:loaded.dependencies())check(repaired.find(id.uuid)->state==ArtifactLifecycleState::Valid);
    // Disk discovery/repair and existing Player collector carry four real cooked dependencies.
    auto scanned=scan_artifact_registry(request.project.artifact_root());check(scanned.registry.find_by_uuid(loaded.handle.uuid));
    build::PlayerDependencyRequest dep;dep.project=request.project;dep.artifact_registry=scanned.registry;dep.asset_registry.register_asset(request.source);
    dep.settings.project_uuid=request.project.project_uuid;dep.settings.scenes={{"scene-a","A.scene",true},{"scene","empty.scene",true}};dep.settings.startup_scene_uuid="scene-a";
    for(const auto& [id,entry]:registry.entries())dep.artifact_dependencies.push_back(entry);
    {sentwin::scene::ViewDisplaySettings settings;settings.environment.environment_uuid=loaded.handle.uuid;
        std::ofstream f(request.project.assets_root/"empty.scene");f<<nlohmann::json{{"version",6},{"game_objects",nlohmann::json::array()},
            {"display_settings",sentwin::scene::display_settings_json(settings)}}.dump();}
    {std::ofstream f(request.project.assets_root/"A.scene");f<<nlohmann::json{{"version",6},{"game_objects",nlohmann::json::array()}}.dump();}
    dep.asset_registry.register_asset({{"scene-a"},AssetType::Scene,"A.scene"});
    dep.asset_registry.register_asset({{"scene"},AssetType::Scene,"empty.scene"});
    const auto report=build::PlayerDependencyCollector::collect(dep);
    if(!report.complete())for(const auto& d:report.diagnostics)std::cerr<<d.message<<"\n";
    check(report.complete());check(report.by_type.at(AssetType::Environment).size()==1&&report.by_type.at(AssetType::Texture).size()==4);
    auto disabled_environment=dep;disabled_environment.settings.scenes[1].enabled=false;
    const auto disabled_report=build::PlayerDependencyCollector::collect(disabled_environment);
    check(disabled_report.complete()&&!disabled_report.by_type.contains(AssetType::Environment)&&!disabled_report.by_type.contains(AssetType::Texture));
    build::PlayerDataBuildRequest package;package.dependency_request=dep;package.dependencies=report;package.project_generation=1;
    package.output_directory=root/"Package";package.editor_installation_root=root/"Editor";package.hub_installation_root=root/"Hub";
    for(const char* shader:{"mesh.vert.spv","mesh.frag.spv","mesh_point_shadow.frag.spv","procedural_sky.vert.spv","procedural_sky.frag.spv","grid.vert.spv","grid.frag.spv",
        "runtime_ui_rect.vert.spv","runtime_ui_rect.frag.spv","runtime_ui_world.vert.spv","runtime_ui_text.vert.spv","runtime_ui_text.frag.spv",
        "runtime_ui_texture.vert.spv","runtime_ui_texture.frag.spv","shadow_depth.vert.spv","spot_shadow_depth.vert.spv","spot_shadow_depth.frag.spv","hiz_build.comp.spv","occlusion_cull.comp.spv",
        "player_present.vert.spv","player_present.frag.spv","view_display.frag.spv"}) {
        const auto relative=std::filesystem::path("Shaders")/shader,target=package.editor_installation_root/relative;
        std::filesystem::create_directories(target.parent_path());std::filesystem::copy_file(std::filesystem::path(SENTWIN_ENV_SHADER_ROOT)/shader,target);
        package.runtime_files.push_back({target,relative});
    }
    const auto font=package.editor_installation_root/"Fonts/Inter-Regular.otf";std::filesystem::create_directories(font.parent_path());
    std::filesystem::copy_file(std::filesystem::path(SENTWIN_ENV_FONT),font);package.runtime_files.push_back({font,"Fonts/Inter-Regular.otf"});
    const auto built=build::PlayerDataBuilder::build(package);if(!built.success())std::cerr<<built.result.message<<"\n";check(built.success());
    check(built.manifest.resources.size()==7&&built.manifest.scenes.size()==2);for(const auto& file:built.manifest.files)check(file.relative_path.extension()!=".hdr"&&file.relative_path.extension()!=".meta");
    // Move source WITH metadata: resolve current source path through UUID.
    const auto moved=source.parent_path()/core::path_from_utf8("新 环境.hdr");std::filesystem::rename(source,moved);
    auto old_meta=source;old_meta+=".meta";auto new_meta=moved;new_meta+=".meta";std::filesystem::rename(old_meta,new_meta);
    AssetRegistryEntry moved_row;check(read_texture_source_entry(moved,request.project.assets_root,moved_row,&e));check(moved_row.handle==source_id);
    dep.asset_registry.apply_moved(moved_row);check(build::PlayerDependencyCollector::collect(dep).complete());
    auto control=std::make_shared<RegistryVerificationControl>();RegistryVerificationReport verification;
    check(registry.verify_index(request.project,true,false,control,verification));check(registry.find(loaded.handle.uuid)->source_path==moved);
    RegistryVerificationReport unchanged;check(registry.verify_index(request.project,false,false,control,unchanged));check(!unchanged.changed);
    // An interrupted/corrupt cooked dependency is not a cache hit.
    const auto damaged=request.project.artifact_root()/environment_texture_path(loaded.specular);
    {std::fstream file(damaged,std::ios::binary|std::ios::in|std::ios::out);file.seekp(-1,std::ios::end);file.put(char(0x7f));}
    invalidate_artifact_file_cache(damaged);auto moved_request=request;moved_request.source=moved_row;
    EnvironmentImportJob repair_job;check(repair_job.start(moved_request,&e));const auto repair=wait(repair_job);check(repair->success&&!repair->cache_hit);
    check(repair_job.publish(*repair,request.project,7,9,registry,&e));
    check(registry.startup_index_valid(request.project));check(registry.indexed_artifacts().contains_uuid(loaded.handle.uuid));
    // Packaged data is independently readable after removing all original
    // project input paths (isolated fixture only), with original UUIDs intact.
    std::filesystem::rename(request.project.assets_root,root/"OriginalAssets");
    std::filesystem::rename(request.project.library_root,root/"OriginalLibrary");
    check(player::verify_player_data(built.manifest,package.output_directory/"Data").success());
    for(const auto& resource:built.manifest.resources)if(resource.type==AssetType::Environment) {
        EnvironmentAsset packed;check(ModelArtifactReader::read(package.output_directory/"Data"/resource.relative_path,packed,&e));check(packed.handle==loaded.handle);
        for(const auto& id:packed.dependencies()){bool found=false;for(const auto& item:built.manifest.resources)if(item.asset_uuid==id.uuid){
            TextureAsset t;check(ModelArtifactReader::read(package.output_directory/"Data"/item.relative_path,t,&e));check(validate_environment_texture(packed,t,&e));found=true;}check(found);}
    }
    std::cout<<"Environment: HDR float, energy/directions/seams, GGX/LUT, cache/shared LUT, cancellation/generation, rollback, Registry and Player package passed\n";
    return 0;
} catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
