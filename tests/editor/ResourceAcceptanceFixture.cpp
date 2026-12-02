#include "assets/AssetManager.h"
#include "assets/AssetUuid.h"
#include "assets/import/ModelImportService.h"
#include "assets/import/ModelImportTransaction.h"
#include "assets/import/AssimpMeshImporter.h"
#include "BuildVersion.h"
#include "core/Utf8Path.h"
#include "core/Log.h"
#include "scene/Scene.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>
using namespace sentwin;
namespace fs=std::filesystem;
void require(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
int main(int argc,char** argv) try {
    require(argc==6,"Usage: SenTwinResourceAcceptanceFixture <new build/resource-acceptance-name> <four existing model sources with .meta>");
    const auto root=fs::absolute(core::path_from_utf8(argv[1])).lexically_normal();
    const auto workspace_build=fs::path(__FILE__).parent_path().parent_path().parent_path()/"build";
    const auto relative=root.lexically_relative(fs::absolute(workspace_build).lexically_normal());
    require(!relative.empty() && *relative.begin()!=".." && root.filename().string().starts_with("resource-acceptance-") && !fs::exists(root),"Fixture must be a NEW explicitly named directory under workspace build");
    auto project=core::ProjectContext::legacy_development(root,"Resource Maintenance Acceptance",generate_asset_uuid());
    require(project.ensure_writable_directories(),"Fixture directories");
    fs::create_directories(project.assets_root/"models");fs::create_directories(project.assets_root/"empty");
    Log::init(project.logs_root,"SenTwinResourceAcceptanceFixture",false);
    nlohmann::json models=nlohmann::json::array();
    for(int i=0;i<4;++i) {
        const auto original=fs::absolute(core::path_from_utf8(argv[i+2]));std::string error;
        assets::ModelSourceMeta before;require(assets::load_model_source_meta(assets::model_meta_path(original),before,&error),error);
        const auto copy=project.assets_root/"models"/original.filename();
        fs::copy_file(original,copy);
        // Copy the original identity; only the isolated copy's location changes.
        auto copied=before;copied.source_path=copy;
        require(assets::save_model_source_meta(copied,assets::model_meta_path(copy),&error),error);
        const auto settings=before.import_settings.value_or(assets::MeshImportSettings{});
        // Generate from the original READ-ONLY source location, retaining its
        // deterministic artifact identities, then publish only into our copy.
        // This avoids the pre-existing relocated-reimport material/Chunk UUID
        // remap defect; this acceptance does not modify the importer or materials.
        assets::AssimpMeshImporter importer;auto imported=importer.import(original,settings);
        require(imported.success,"Fixture import failed: "+core::path_to_utf8(original));
        imported.model->source_path=copy;
        assets::ModelImportCommitResult commit;assets::ModelImportTransaction transaction;
        require(transaction.commit(copy,settings,imported,commit,&error,project.artifact_root(),project.artifact_registry_path()),error);
        require(commit.source_meta.source_uuid==before.source_uuid,"Source UUID changed");
        const auto bounds=imported.model->bounds;const auto size=bounds.size();
        const float scale=3.f/std::max({size.x,size.y,size.z,0.001f});const auto position=-bounds.center()*scale;
        models.push_back({{"source",core::path_to_utf8(original)},{"relative_source",core::path_to_utf8(copy.lexically_relative(project.assets_root))},
            {"source_uuid",before.source_uuid},{"model_uuid",commit.source_meta.model_artifact_uuid},{"scale",scale},
            {"position",{position.x,position.y,position.z}},{"meshes",commit.source_meta.mesh_artifact_uuids.size()}});
    }
    Scene scene;scene.set_project_context(project);scene.create_empty_scene();
    require(scene.save_to_file(project.assets_root/"EmptyA.scene") && scene.save_to_file(project.assets_root/"EmptyB.scene"),"Save fixture empty Scenes");
    auto write=[](const fs::path& p,const nlohmann::json& j){std::ofstream out(p,std::ios::binary);out<<j.dump(2);require(bool(out),"Write fixture metadata");};
    write(root/"Acceptance.project",{{"format_version",1},{"engine_version",build::EngineVersion},{"project_name",project.project_name},{"project_uuid",project.project_uuid},
        {"assets_directory","assets"},{"library_directory","Library"},{"logs_directory","logs"},{"temp_directory","Temp"},{"project_settings_directory","ProjectSettings"}});
    write(root/"ResourceAcceptance.json",{{"format_version",1},{"allow_scene_mutation",true},{"project_uuid",project.project_uuid},{"models",models}});
    AssetManager index;index.init(project); // create the normal v2 fast-start index once, outside measurements
    std::cout<<"RESOURCE_FIXTURE "<<core::path_to_utf8(root)<<"\n"<<models.dump(2)<<'\n';Log::shutdown();return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
