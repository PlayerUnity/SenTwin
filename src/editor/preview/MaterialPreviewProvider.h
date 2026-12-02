#pragma once

#include "IAssetPreviewProvider.h"
#include "ModelPreviewProvider.h"
#include "../../assets/material/CpuMaterialAsset.h"
#include "../../assets/texture/TextureAsset.h"

#include <glm/glm.hpp>

#include <memory>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace sentwin::editor::preview {
struct MaterialPreviewPayload final : IAssetPreviewCpuPayload {
    assets::MaterialAsset material;
    std::size_t estimated_bytes() const noexcept override {return sizeof(*this)+material.textures.size()*sizeof(assets::MaterialTextureBinding);}
};
// Fixed bounded sphere; UV0/UV1 intentionally identical in the preview only.
const ModelPreviewPayload& material_preview_sphere();

struct MaterialPreviewTexture {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    assets::ColorSpace color_space = assets::ColorSpace::Linear;
    std::vector<glm::vec4> pixels;

    bool valid() const noexcept {
        return width > 0 && height > 0 &&
            pixels.size() == static_cast<std::size_t>(width) * height;
    }
};

class IMaterialPreviewAssetSource {
public:
    virtual ~IMaterialPreviewAssetSource() = default;
    virtual std::optional<assets::MaterialAsset> load_material(
        std::string_view material_uuid,
        std::string& error) = 0;
    virtual AssetPreviewErrorType material_failure_type(std::string_view) const {
        return AssetPreviewErrorType::AssetMissing;
    }
    virtual std::optional<MaterialPreviewTexture> load_preview_texture(
        std::string_view texture_uuid,
        std::uint32_t maximum_dimension,
        std::string& error) = 0;
};

class MaterialPreviewProvider final : public IAssetPreviewProvider {
public:
    explicit MaterialPreviewProvider(
        std::shared_ptr<IMaterialPreviewAssetSource> source,bool gpu=false);

    AssetPreviewType preview_type() const noexcept override;
    std::string_view provider_name() const noexcept override;
    AssetPreviewCpuResult prepare_cpu(
        const AssetPreviewRequest& request) override;

private:
    std::shared_ptr<IMaterialPreviewAssetSource> source_;
    bool gpu_=false;
};

} // namespace sentwin::editor::preview
