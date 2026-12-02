#pragma once
#include "build/PlayerBuildService.h"
#include "assets/environment/EnvironmentAsset.h"
#include "assets/artifact/ModelArtifact.h"
#include "assets/registry/AssetRegistryScanner.h"
#include "assets/import/ModelSourceMeta.h"
#include <fstream>
#include <stdexcept>
namespace sentwin::test {
// Isolated sample preparation only; production cooking/serialization and the
// formal builder remain the authorities. No files in the source example change.
inline void prepare_scene_switch_environments(build::PlayerBuildRequest& request) {
    auto& dep=request.data.dependency_request;
    const auto root=dep.project.artifact_root();
    for(int i=0;i<2;++i) {
        const std::string id=i?"8f21d3a0-7000-4000-8000-00000000e002":"8f21d3a0-7000-4000-8000-00000000e001";
        assets::EnvironmentAsset env;env.handle.uuid=id;env.name=i?"Amber Sky":"Cyan Sky";
        env.source_uuid=i?"8f21d3a0-7000-4000-8000-00000000f002":"8f21d3a0-7000-4000-8000-00000000f001";
        env.source_path=std::filesystem::path("Environments")/(i?"Amber.hdr":"Cyan.hdr");
        const auto source=dep.project.assets_root/env.source_path;
        std::filesystem::create_directories(source.parent_path());
        {std::ofstream hdr(source,std::ios::binary);hdr<<"#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 2 +X 4\n";
            const unsigned char cyan[]{6,89,192,128},amber[]{128,30,3,129};
            for(int pixel=0;pixel<8;++pixel)hdr.write(reinterpret_cast<const char*>(i?amber:cyan),4);}
        std::string error;assets::AssetRegistryEntry source_entry;
        if(!assets::read_source_asset_entry(source,dep.project.assets_root,dep.project.project_uuid,source_entry,&error,true,env.source_uuid)||
            dep.asset_registry.register_asset(source_entry,&error)!=assets::AssetRegistrationResult::Added)throw std::runtime_error(error);
        env.source_hash=assets::calculate_model_file_hash(source,&error);
        env.settings={4,2,8,32};env.radiance.uuid=id+"-rad";env.diffuse.uuid=id+"-diff";
        env.specular.uuid=id+"-spec";env.brdf_lut.uuid=id+"-lut";
        assets::LinearPanorama panorama;
        if(!assets::decode_environment_hdr(source,panorama,&error))throw std::runtime_error(error);
        assets::EnvironmentPrepared cooked;
        if(!assets::precompute_environment(panorama,env,true,cooked,&error))throw std::runtime_error(error);
        const auto publish=[&](const auto& asset,assets::AssetType type,const char* extension,const std::vector<std::string>& dependencies) {
            const auto relative=std::filesystem::path("SceneSwitch")/(asset.handle.uuid+extension);
            std::filesystem::create_directories((root/relative).parent_path());
            if(!assets::ModelArtifactWriter::write(asset,root/relative,&error))throw std::runtime_error(error);
            assets::AssetRegistryEntry entry;entry.handle=asset.handle;entry.type=type;entry.relative_path=relative;
            if(dep.artifact_registry.register_asset(entry,&error)!=assets::AssetRegistrationResult::Added)throw std::runtime_error(error);
            dep.artifact_dependencies.push_back({asset.handle.uuid,type,relative,type==assets::AssetType::Environment?env.source_uuid:std::string{},
                type==assets::AssetType::Environment?env.source_path:std::filesystem::path{},dependencies,
                type==assets::AssetType::Texture?assets::kTextureArtifactFormatVersion:assets::kJsonArtifactFormatVersion});
        };
        std::vector<std::string> dependencies;for(const auto& ref:cooked.asset.dependencies())dependencies.push_back(ref.uuid);
        publish(cooked.asset,assets::AssetType::Environment,".environment",dependencies);
        for(const auto& texture:cooked.textures)publish(texture,assets::AssetType::Texture,".texture",{});
    }
}
}
