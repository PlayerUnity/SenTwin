#include "ProjectAssetPreviewProviders.h"
#include "MaterialPreviewProvider.h"
#include "ModelPreviewProvider.h"
#include "ModelPreviewSource.h"
#include "TexturePreviewProvider.h"
#include "../../assets/AssetManager.h"
#include "../../assets/MaterialAssetSerializer.h"
#include "../../assets/artifact/ModelArtifact.h"
#include <map>

namespace sentwin::editor::preview {
namespace {
using Paths = std::map<std::string, std::filesystem::path>;

class MaterialSource final : public IMaterialPreviewAssetSource {
public:
    MaterialSource(Paths paths, std::string project_uuid,
        std::map<std::string, TexturePreviewLocation> textures)
        : paths_(std::move(paths)), project_uuid_(std::move(project_uuid)), textures_(std::move(textures)) {}
    std::optional<assets::MaterialAsset> load_material(
        std::string_view uuid, std::string& error) override {
        const auto found = paths_.find(std::string(uuid));
        if (found == paths_.end()) {
            error = "Material UUID is missing from the project resolution snapshot.";
            return std::nullopt;
        }
        assets::MaterialAsset material;
        if (found->second.extension() == MaterialAssetSerializer::kFileExtension || found->second.extension()==".nmat" || found->second.extension()==".nmaterial") {
            ::MaterialAsset authored;
            if (!MaterialAssetSerializer::load(found->second, authored, &error))
                return std::nullopt;
            material = material_surface_data(authored);
        } else if (!assets::ModelArtifactReader::read(
                found->second, material, &error)) return std::nullopt;
        if (material.handle.uuid != uuid) {
            error = "Material artifact UUID no longer matches the request.";
            return std::nullopt;
        }
        return material;
    }
    std::optional<MaterialPreviewTexture> load_preview_texture(
        std::string_view uuid, std::uint32_t size, std::string& error) override {
        TexturePreviewProvider provider(project_uuid_, textures_, [](const auto& path, auto& texture, auto* diagnostic) {
            return assets::ModelArtifactReader::read(path, texture, diagnostic);
        });
        AssetPreviewRequest request;
        request.key={};request.key.project_uuid=project_uuid_;request.key.asset_uuid=std::string(uuid);
        request.key.preview_type=AssetPreviewType::Texture;request.key.width=request.key.height=size;
        request.key.preview_settings_generation=1;request.asset_type=assets::AssetType::Texture;
        request.request_generation=1;
        auto result=provider.prepare_cpu(request);
        if(!result.ready_for_gpu()) {error=result.error.trace_detail;return std::nullopt;}
        const auto metadata=std::dynamic_pointer_cast<const TexturePreviewMetadata>(result.render_payload);
        MaterialPreviewTexture texture;texture.width=result.width;texture.height=result.height;
        texture.color_space=metadata?metadata->color_space:assets::ColorSpace::Linear;
        texture.pixels.resize(size_t(result.width)*result.height);
        for(size_t i=0;i<texture.pixels.size();++i)
            for(size_t channel=0;channel<4;++channel)
                texture.pixels[i][channel]=float(std::to_integer<unsigned char>(result.rgba8_pixels[i*4+channel]))/255.f;
        return texture;
    }
    AssetPreviewErrorType material_failure_type(std::string_view uuid) const override {
        const auto found=paths_.find(std::string(uuid));
        if(found==paths_.end())return AssetPreviewErrorType::AssetMissing;
        std::error_code ec;
        return !std::filesystem::exists(found->second,ec)&&!ec ? AssetPreviewErrorType::AssetMissing : AssetPreviewErrorType::DecodeFailed;
    }
private:
    const Paths paths_;
    const std::string project_uuid_;
    const std::map<std::string, TexturePreviewLocation> textures_;
};

}

std::shared_ptr<AssetPreviewRegistry> create_project_preview_registry(
    const AssetManager& manager) {
    Paths materials, models;
    std::map<std::string, TexturePreviewLocation> textures;
    for (const auto& entry : manager.asset_registry().entries())
        if (!entry.missing && entry.type == assets::AssetType::Texture) {
            const auto path=manager.project_context().assets_root / entry.relative_path;
            if(path.extension()==".ntexture" || path.extension()==".texture")
                textures[entry.handle.uuid].artifact_path=path;
            else textures[entry.handle.uuid].source_path=path;
        }
    for (const auto& entry : manager.asset_registry().entries())
        if (!entry.missing && entry.type == assets::AssetType::Material)
            materials[entry.handle.uuid] =
                manager.project_context().assets_root / entry.relative_path;
    for (const auto& entry : manager.artifact_registry().entries()) {
        if (entry.missing) continue;
        const auto path = manager.project_context().artifact_root() / entry.relative_path;
        if (entry.type == assets::AssetType::Material)
            materials.try_emplace(entry.handle.uuid, path);
        if (entry.type == assets::AssetType::Model)
            models.emplace(entry.handle.uuid, path);
        if (entry.type == assets::AssetType::Texture)
            textures[entry.handle.uuid].artifact_path = path;
    }
    auto registry = std::make_shared<AssetPreviewRegistry>();
    registry->register_provider(assets::AssetType::Material,
        std::make_shared<MaterialPreviewProvider>(
            std::make_shared<MaterialSource>(materials,manager.project_context().project_uuid,textures),true));
    registry->register_provider(assets::AssetType::Model,
        std::make_shared<ModelPreviewProvider>(
            create_model_preview_source(std::move(models),materials)));
    registry->register_provider(assets::AssetType::Texture,
        std::make_shared<TexturePreviewProvider>(manager.project_context().project_uuid,
            std::move(textures), [](const auto& path, auto& texture, auto* error) {
                return assets::ModelArtifactReader::read(path, texture, error);
            }));
    return registry;
}
}
