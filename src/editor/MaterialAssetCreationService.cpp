#include "MaterialAssetCreationService.h"
#include "../assets/AssetUuid.h"
#include "../core/Utf8Path.h"
#include <chrono>

namespace sentwin::editor {
MaterialCreationResult create_material_asset_file(const core::ProjectContext& project,
    const std::filesystem::path& directory, const std::atomic_bool* cancelled, const ::MaterialAsset* initial) {
    MaterialCreationResult result;
    const auto fail = [&](MaterialCreationStatus status, std::string diagnostic) {
        result.status = status; result.diagnostic = std::move(diagnostic); return result;
    };
    if (cancelled && cancelled->load()) return fail(MaterialCreationStatus::Cancelled, "Material creation cancelled");
    std::string validation;
    if (project.runtime_read_only || !project.valid(&validation))
        return fail(MaterialCreationStatus::InvalidProject, "Material creation requires an editable Project. " + validation);
    try {
        if (!directory.is_absolute() || !std::filesystem::is_directory(directory))
            return fail(MaterialCreationStatus::InvalidDirectory, "Material target must be an existing directory");
        const auto root = std::filesystem::weakly_canonical(project.assets_root);
        const auto target = std::filesystem::weakly_canonical(directory);
        bool inside = false;
        for (auto ancestor = target; !ancestor.empty(); ancestor = ancestor.parent_path()) {
            if (std::filesystem::equivalent(root, ancestor)) { inside = true; break; }
            if (ancestor == ancestor.parent_path()) break;
        }
        if (!inside)
            return fail(MaterialCreationStatus::InvalidDirectory, "Material target must be inside Project Assets");
        ::MaterialAsset asset=initial ? *initial : ::MaterialAsset{};
        asset.handle.uuid = generate_asset_uuid();
        for (unsigned suffix = 0; suffix < 100000; ++suffix) {
            const auto filename = suffix == 0 ? "Material" : "Material " + std::to_string(suffix);
            result.path = directory / core::path_from_utf8(filename + ".mat");
            auto sidecar = result.path; sidecar += ".meta";
            // .mat owns its UUID in JSON, not a mandatory sidecar. Never
            // overwrite an existing/legacy sidecar when choosing a new name.
            if (std::filesystem::exists(sidecar)) continue;
            asset.name = filename;
            const auto saved = MaterialAssetSerializer::save_atomic(asset, result.path,
                MaterialAssetSerializer::SaveMode::CreateNew);
            result.file_status = saved.status;
            if (saved.status == MaterialAssetSerializer::SaveStatus::AlreadyExists) continue;
            if (!saved.success()) return fail(MaterialCreationStatus::SaveFailed, saved.diagnostic);
            result.asset = std::move(asset);
            return result;
        }
        return fail(MaterialCreationStatus::SaveFailed, "Material filename conflict limit reached");
    } catch (const std::exception& exception) {
        return fail(MaterialCreationStatus::InvalidDirectory, exception.what());
    }
}
bool make_editable_material_copy(const assets::MaterialAsset& source,::MaterialAsset& result,std::string* error) {
    const auto fail=[&](const char* reason){if(error)*error=reason;return false;};
    if(!source.validate(error))return false;
    if(source.use_vertex_colors)
        return fail("Source vertex colors cannot be preserved by an authored Model override");
    ::MaterialAsset copy;
    copy.handle.uuid=source.handle.uuid;copy.name=source.name.empty()?"Material":source.name;
    copy.material.base_color=glm::vec3(source.base_color);copy.opacity=source.base_color.a;
    copy.material.metallic=source.metallic;copy.material.roughness=source.roughness;
    copy.alpha_mode=source.alpha_mode;copy.alpha_cutoff=source.alpha_cutoff;copy.double_sided=source.double_sided;
    copy.use_vertex_colors=false;copy.textures=source.textures;copy.source_version=MaterialAssetSerializer::kCurrentFormatVersion;
    copy.normal_scale=source.normal_scale;copy.occlusion_strength=source.occlusion_strength;
    // The importer writes these same factors into the corresponding bindings.
    // The authored format stores them once, as material-wide controls.
    for(auto& binding:copy.textures) {
        using Semantic=assets::MaterialTextureSemantic;
        if((binding.semantic==Semantic::Normal && binding.strength==source.normal_scale) ||
           (binding.semantic==Semantic::Occlusion && binding.strength==source.occlusion_strength))binding.strength=1;
    }
    copy.emissive_color=source.emissive;copy.emissive_intensity=1;
    if(!MaterialAssetSerializer::validate(copy,error))return false;
    result=std::move(copy);return true;
}
bool save_material_draft_recovery(const core::ProjectContext& project,const std::vector<::MaterialAsset>& values,
    std::filesystem::path& folder,std::string& error) {
    if(values.empty())return true;
    if(project.runtime_read_only){error="Material recovery is unavailable in a read-only Project";return false;}
    if(!project.valid(&error))return false;
    for(const auto& value:values)if(!MaterialAssetSerializer::validate(value,&error))return false;
    folder=project.library_root/"MaterialRecovery"/std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const auto relative=folder.lexically_normal().lexically_relative(project.assets_root.lexically_normal());
    if(!relative.empty()&&!relative.is_absolute()&&*relative.begin()!="..") {
        error="Material recovery must remain outside Project Assets";return false;
    }
    for(size_t index=0;index<values.size();++index) {
        const auto result=MaterialAssetSerializer::save_atomic(values[index],folder/("Material "+std::to_string(index)+".mat"),
            MaterialAssetSerializer::SaveMode::CreateNew);
        if(!result.success()){error=result.diagnostic;return false;}
    }
    return true;
}
}
