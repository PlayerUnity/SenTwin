#include "TexturePreviewProvider.h"
#include "../../math/ColorSpace.h"
#include <stb_image.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <memory>

namespace sentwin::editor::preview {
std::pair<float,float> fit_texture_preview_thumbnail(uint32_t width,uint32_t height,float box) noexcept {
    if(!width || !height || !std::isfinite(box) || box<=0)return {0.f,0.f};
    const float scale=std::min(box/width,box/height);
    return {width*scale,height*scale};
}
namespace {
AssetPreviewCpuResult failure(const AssetPreviewRequest& r, AssetPreviewErrorType type, std::string detail) {
    AssetPreviewCpuResult out; out.key=r.key; out.request_generation=r.request_generation;
    out.state=AssetPreviewState::Failed;
    out.error={type,"Texture preview could not be prepared.",r.key.asset_uuid,std::move(detail)};
    return out;
}
uint8_t byte(float v) { return static_cast<uint8_t>(std::round(std::clamp(v,0.0f,1.0f)*255)); }
float display_hdr(float v, bool srgb) {
    v=std::isfinite(v)?std::max(v,0.0f):0.0f;
    v=v/(1+v);
    if(!srgb) return v;
    return sentwin::math::linear_to_srgb(v);
}
}
TexturePreviewProvider::TexturePreviewProvider(std::string project,
    std::map<std::string,TexturePreviewLocation> locations, ArtifactReader reader)
    : project_uuid_(std::move(project)),locations_(std::move(locations)),reader_(std::move(reader)) {}

AssetPreviewCpuResult TexturePreviewProvider::prepare_artifact_pixels(
    const AssetPreviewRequest& r,const assets::TextureAsset& t) {
    using namespace assets;
    if(t.handle.uuid!=r.key.asset_uuid || !t.width || !t.height || t.dimension!=TextureDimension::Texture2D ||
       !r.key.width || !r.key.height || r.key.width>512 || r.key.height>512)
        return failure(r,AssetPreviewErrorType::DecodeFailed,"Invalid texture identity, dimension or preview size.");
    const TextureMipLevel* mip=nullptr;
    for(const auto& candidate:t.mip_levels) {
        if(candidate.layer || !candidate.width || !candidate.height) continue;
        const bool covers=candidate.width>=r.key.width && candidate.height>=r.key.height;
        const bool previous_covers=mip && mip->width>=r.key.width && mip->height>=r.key.height;
        if(!mip || (covers && (!previous_covers || uint64_t(candidate.width)*candidate.height<
            uint64_t(mip->width)*mip->height)) || (!covers && !previous_covers &&
            uint64_t(candidate.width)*candidate.height>uint64_t(mip->width)*mip->height)) mip=&candidate;
    }
    // Small textures are never upscaled. Choose the smallest mip still covering the requested size.
    if(!mip) return failure(r,AssetPreviewErrorType::DecodeFailed,"Texture has no valid mip.");
    size_t channels=t.format==PixelFormat::R8Unorm?1:t.format==PixelFormat::Rg8Unorm?2:
        (t.format==PixelFormat::Rgba8Unorm || t.format==PixelFormat::Rgba8Srgb)?4:0;
    if(!channels || mip->byte_offset>t.data.size() || mip->byte_size>t.data.size()-mip->byte_offset ||
       uint64_t(mip->width)*mip->height>mip->byte_size/channels)
        return failure(r,AssetPreviewErrorType::DecodeFailed,"Unsupported compressed/float artifact format or corrupt mip range.");
    AssetPreviewCpuResult out; out.key=r.key; out.request_generation=r.request_generation;
    float scale=std::min({1.0f,float(r.key.width)/mip->width,float(r.key.height)/mip->height});
    out.width=std::max(1u,uint32_t(mip->width*scale)); out.height=std::max(1u,uint32_t(mip->height*scale));
    out.rgba8_pixels.resize(size_t(out.width)*out.height*4);
    for(uint32_t y=0;y<out.height;++y) for(uint32_t x=0;x<out.width;++x) {
        size_t src=mip->byte_offset+(size_t(uint64_t(y)*mip->height/out.height)*mip->width+
            uint64_t(x)*mip->width/out.width)*channels;
        size_t dst=(size_t(y)*out.width+x)*4;
        for(size_t c=0;c<4;++c) out.rgba8_pixels[dst+c]=c==3?
            (channels==4?t.data[src+3]:std::byte{255}):t.data[src+(channels==1?0:std::min(c,channels-1))];
    }
    auto metadata=std::make_shared<TexturePreviewMetadata>();
    metadata->asset_name=t.name;
    metadata->source_width=t.width; metadata->source_height=t.height; metadata->mip_count=t.mip_count;
    metadata->selected_mip=mip->mip_level; metadata->usage=t.usage; metadata->source_format=t.format;
    metadata->color_space=texture_usage_requires_linear(t.usage)?ColorSpace::Linear:t.color_space;
    out.render_payload=metadata; out.state=AssetPreviewState::ReadyForGpu; return out;
}
AssetPreviewCpuResult TexturePreviewProvider::prepare_cpu(const AssetPreviewRequest& r) {
    if(!r.key.valid() || r.key.preview_type!=AssetPreviewType::Texture ||
       r.key.width>512 || r.key.height>512)
        return failure(r,AssetPreviewErrorType::InvalidRequest,"Texture preview dimensions must be 1..512.");
    if(r.key.project_uuid!=project_uuid_) return failure(r,AssetPreviewErrorType::GenerationExpired,"Project UUID mismatch.");
    auto found=locations_.find(r.key.asset_uuid);
    if(found==locations_.end()) return failure(r,AssetPreviewErrorType::AssetMissing,"Texture UUID is not registered.");
    const auto& loc=found->second;
    if(!loc.artifact_path.empty()&&loc.source_path.empty()) {
        std::error_code ec;
        if(!std::filesystem::exists(loc.artifact_path,ec)&&!ec)
            return failure(r,AssetPreviewErrorType::ArtifactMissing,"Texture Artifact is missing; semantic default remains active.");
    }
    assets::TextureAsset texture; std::string error;
    if(!loc.artifact_path.empty() && reader_ && reader_(loc.artifact_path,texture,&error)) {
        auto out=prepare_artifact_pixels(r,texture);
        if(out.ready_for_gpu()) return out;
        error=out.error.trace_detail;
    }
    if(loc.source_path.empty()) return failure(r,
        error.empty()?AssetPreviewErrorType::AssetMissing:AssetPreviewErrorType::DecodeFailed,
        error+" No registered source texture is available for fallback.");
    // Source decoding follows existing stb support and remains exclusively on the preview worker.
    std::ifstream file(loc.source_path,std::ios::binary|std::ios::ate);
    if(!file) return failure(r,AssetPreviewErrorType::AssetMissing,error+" Source texture is missing.");
    auto length=file.tellg();
    if(length<=0 || length>64*1024*1024) return failure(r,AssetPreviewErrorType::DecodeFailed,"Source encoded size exceeds 64 MiB budget or is empty.");
    std::vector<stbi_uc> encoded(static_cast<size_t>(length)); file.seekg(0);
    if(!file.read(reinterpret_cast<char*>(encoded.data()),length)) return failure(r,AssetPreviewErrorType::DecodeFailed,"Source read failed.");
    int w=0,h=0,c=0;
    if(!stbi_info_from_memory(encoded.data(),int(encoded.size()),&w,&h,&c) || w<=0 || h<=0 || uint64_t(w)*h>16*1024*1024)
        return failure(r,AssetPreviewErrorType::DecodeFailed,"Invalid source image or decoded size exceeds 16 megapixel budget.");
    bool hdr=stbi_is_hdr_from_memory(encoded.data(),int(encoded.size()))!=0;
    std::unique_ptr<void,decltype(&stbi_image_free)> decoded(hdr?
        static_cast<void*>(stbi_loadf_from_memory(encoded.data(),int(encoded.size()),&w,&h,&c,4)):
        static_cast<void*>(stbi_load_from_memory(encoded.data(),int(encoded.size()),&w,&h,&c,4)),&stbi_image_free);
    if(!decoded) return failure(r,AssetPreviewErrorType::DecodeFailed,"stb source decoding failed.");
    texture.handle.uuid=r.key.asset_uuid; texture.width=w; texture.height=h;
    texture.usage=loc.usage;
    const bool srgb=!assets::texture_usage_requires_linear(loc.usage) &&
        (hdr || loc.color_space==assets::ColorSpace::Srgb);
    texture.color_space=srgb?assets::ColorSpace::Srgb:assets::ColorSpace::Linear;
    texture.format=assets::PixelFormat::Rgba8Unorm;
    // Downsample before allocating output. HDR exposure=1, Reinhard + sRGB encoding.
    float scale=std::min({1.f,float(r.key.width)/w,float(r.key.height)/h});
    uint32_t dw=std::max(1u,uint32_t(w*scale)),dh=std::max(1u,uint32_t(h*scale));
    texture.data.resize(size_t(dw)*dh*4);
    for(uint32_t y=0;y<dh;++y) for(uint32_t x=0;x<dw;++x) for(size_t ch=0;ch<4;++ch) {
        size_t src=(size_t(uint64_t(y)*h/dh)*w+uint64_t(x)*w/dw)*4+ch;
        texture.data[(size_t(y)*dw+x)*4+ch]=hdr?std::byte{byte(ch==3?
            static_cast<float*>(decoded.get())[src]:display_hdr(static_cast<float*>(decoded.get())[src],srgb))}:
            std::byte{static_cast<stbi_uc*>(decoded.get())[src]};
    }
    texture.mip_levels.push_back({dw,dh,1,0,0,0,texture.data.size()});
    auto out=prepare_artifact_pixels(r,texture);
    if(out.ready_for_gpu()) {
        auto meta=std::make_shared<TexturePreviewMetadata>(*static_cast<const TexturePreviewMetadata*>(out.render_payload.get()));
        meta->source_fallback=true; meta->hdr_tone_mapped=hdr;
        meta->source_format=hdr?assets::PixelFormat::Unknown:assets::PixelFormat::Rgba8Unorm;
        out.render_payload=meta;
    }
    return out;
}
}
