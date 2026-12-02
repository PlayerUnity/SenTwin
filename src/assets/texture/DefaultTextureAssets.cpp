#include "DefaultTextureAssets.h"

#include <array>

namespace sentwin::assets {
namespace {

struct DefaultTextureDescription {
    const char* uuid;
    const char* name;
    TextureUsage usage;
    ColorSpace color_space;
    std::array<uint8_t, 4> pixel;
};

DefaultTextureDescription description(DefaultTextureKind kind) {
    switch (kind) {
    case DefaultTextureKind::BaseColor:
        return {"texture:white", "Default Base Color",
            TextureUsage::Color, ColorSpace::Srgb,
            {255, 255, 255, 255}};
    case DefaultTextureKind::Normal:
        return {"texture:default-normal", "Default Flat Normal",
            TextureUsage::Normal, ColorSpace::Linear,
            {128, 128, 255, 255}};
    case DefaultTextureKind::Metallic:
        return {"texture:default-metallic", "Default Metallic",
            TextureUsage::Metallic, ColorSpace::Linear,
            {255, 255, 255, 255}};
    case DefaultTextureKind::Roughness:
        return {"texture:default-roughness", "Default Roughness",
            TextureUsage::Roughness, ColorSpace::Linear,
            {255, 255, 255, 255}};
    case DefaultTextureKind::Occlusion:
        return {"texture:default-occlusion", "Default Occlusion",
            TextureUsage::Occlusion, ColorSpace::Linear,
            {255, 255, 255, 255}};
    case DefaultTextureKind::Emissive:
        return {"texture:default-emissive", "Default Emissive",
            TextureUsage::Emissive, ColorSpace::Srgb,
            {0, 0, 0, 255}};
    case DefaultTextureKind::EnvironmentCube:
        return {"texture:default-environment-cube","Default Environment Cube",TextureUsage::Data,ColorSpace::Linear,{0,0,0,255}};
    }
    return {};
}

} // namespace

const char* default_texture_uuid(DefaultTextureKind kind) {
    return description(kind).uuid;
}

std::shared_ptr<TextureAsset> create_default_texture_asset(
    DefaultTextureKind kind) {
    const DefaultTextureDescription value = description(kind);
    auto texture = std::make_shared<TextureAsset>();
    texture->handle.uuid = value.uuid;
    texture->name = value.name;
    texture->usage = value.usage;
    texture->color_space = value.color_space;
    texture->format = value.color_space == ColorSpace::Srgb
        ? PixelFormat::Rgba8Srgb : PixelFormat::Rgba8Unorm;
    texture->width = 1;
    texture->height = 1;
    texture->mip_count = 1;
    for (uint8_t channel : value.pixel)
        texture->data.push_back(static_cast<std::byte>(channel));
    texture->mip_levels.push_back({1, 1, 1, 0, 0, 0, 4});
    if(kind==DefaultTextureKind::EnvironmentCube) {
        texture->dimension=TextureDimension::TextureCube;texture->array_layers=6;
        texture->data.clear();texture->mip_levels.clear();
        for(uint32_t face=0;face<6;++face){for(auto c:value.pixel)texture->data.push_back(static_cast<std::byte>(c));texture->mip_levels.push_back({1,1,1,face,0,face*4,4});}
    }
    return texture;
}

} // namespace sentwin::assets
