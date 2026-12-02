#pragma once
#include "IAssetPreviewProvider.h"
#include "../../assets/texture/TextureAsset.h"
#include <map>
#include <functional>

namespace sentwin::editor::preview {
std::pair<float,float> fit_texture_preview_thumbnail(uint32_t width,uint32_t height,float box) noexcept;
struct TexturePreviewLocation {
    std::filesystem::path artifact_path, source_path;
    assets::TextureUsage usage = assets::TextureUsage::Unknown;
    assets::ColorSpace color_space = assets::ColorSpace::Srgb;
};
struct TexturePreviewMetadata final : IAssetPreviewCpuPayload {
    std::string asset_name;
    uint32_t source_width = 0, source_height = 0, mip_count = 1, selected_mip = 0;
    assets::ColorSpace color_space = assets::ColorSpace::Linear;
    assets::TextureUsage usage = assets::TextureUsage::Unknown;
    assets::PixelFormat source_format = assets::PixelFormat::Unknown;
    bool source_fallback = false, hdr_tone_mapped = false;
    float exposure = 1.0f; // HDR: Reinhard(exposure * radiance), then sRGB encoding.
    size_t estimated_bytes() const noexcept override { return sizeof(*this)+asset_name.capacity(); }
};
class TexturePreviewProvider final : public IAssetPreviewProvider {
public:
    using ArtifactReader = std::function<bool(const std::filesystem::path&, assets::TextureAsset&, std::string*)>;
    TexturePreviewProvider(std::string project_uuid,
        std::map<std::string, TexturePreviewLocation> locations, ArtifactReader reader);
    AssetPreviewType preview_type() const noexcept override { return AssetPreviewType::Texture; }
    std::string_view provider_name() const noexcept override { return "TexturePreviewProvider"; }
    AssetPreviewCpuResult prepare_cpu(const AssetPreviewRequest&) override;
    static AssetPreviewCpuResult prepare_artifact_pixels(const AssetPreviewRequest&, const assets::TextureAsset&);
private:
    std::string project_uuid_;
    std::map<std::string, TexturePreviewLocation> locations_;
    ArtifactReader reader_;
};
}
