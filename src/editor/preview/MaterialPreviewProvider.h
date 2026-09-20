#pragma once

#include "IAssetPreviewProvider.h"
#include "../../assets/material/CpuMaterialAsset.h"
#include "../../assets/texture/TextureAsset.h"

#include <glm/glm.hpp>

#include <memory>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace nexus::editor::preview {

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
    virtual std::optional<MaterialPreviewTexture> load_preview_texture(
        std::string_view texture_uuid,
        std::uint32_t maximum_dimension,
        std::string& error) = 0;
};

class MaterialPreviewProvider final : public IAssetPreviewProvider {
public:
    explicit MaterialPreviewProvider(
        std::shared_ptr<IMaterialPreviewAssetSource> source);

    AssetPreviewType preview_type() const noexcept override;
    std::string_view provider_name() const noexcept override;
    AssetPreviewCpuResult prepare_cpu(
        const AssetPreviewRequest& request) override;

private:
    std::shared_ptr<IMaterialPreviewAssetSource> source_;
};

} // namespace nexus::editor::preview
