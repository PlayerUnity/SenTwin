#include "GpuTexture.h"

#include "../../VulkanBufferUtils.h"

#include <algorithm>
#include <memory>

namespace sentwin::rhi::vulkan {
namespace {

void set_error(std::string* error, const std::string& message) {
    if (error) *error = message;
}

} // namespace

VkFormat vulkan_texture_format(assets::PixelFormat format) {
    switch (format) {
    case assets::PixelFormat::Rgba8Unorm: return VK_FORMAT_R8G8B8A8_UNORM;
    case assets::PixelFormat::Rgba8Srgb: return VK_FORMAT_R8G8B8A8_SRGB;
    case assets::PixelFormat::Rgba16Float: return VK_FORMAT_R16G16B16A16_SFLOAT;
    default: return VK_FORMAT_UNDEFINED;
    }
}

std::optional<VkSamplerCreateInfo> default_material_texture_sampler(
    const VkSamplerCreateInfo& authored, assets::TextureDimension dimension,
    float enabled_anisotropy_limit) {
    if (dimension != assets::TextureDimension::Texture2D || enabled_anisotropy_limit <= 1.0f ||
        authored.anisotropyEnable || authored.maxLod <= authored.minLod ||
        authored.minFilter != VK_FILTER_LINEAR || authored.magFilter != VK_FILTER_LINEAR ||
        authored.mipmapMode != VK_SAMPLER_MIPMAP_MODE_LINEAR) return std::nullopt;

    auto sampler = authored;
    sampler.anisotropyEnable = VK_TRUE;
    sampler.maxAnisotropy = std::min(kDefaultMaterialTextureAnisotropy, enabled_anisotropy_limit);
    return sampler;
}

namespace {

VkSamplerAddressMode vk_address(assets::TextureAddressMode mode) {
    switch (mode) {
    case assets::TextureAddressMode::MirroredRepeat:
        return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    case assets::TextureAddressMode::ClampToEdge:
        return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    case assets::TextureAddressMode::ClampToBorder:
        return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    default: return VK_SAMPLER_ADDRESS_MODE_REPEAT;
    }
}

} // namespace

GpuTexture::~GpuTexture() { destroy(); }

std::shared_ptr<TextureUploadTicket> GpuTexture::enqueue_upload(
    VkPhysicalDevice physical_device,
    VkDevice device,
    GpuUploadQueue& upload_queue,
    const assets::TextureAsset& texture,
    std::string* error) {
    std::string validation_error;
    if (!texture.validate(&validation_error)) {
        set_error(error, "Cannot upload invalid TextureAsset: " + validation_error);
        return nullptr;
    }
    const VkFormat format = vulkan_texture_format(texture.format);
    const bool cube=texture.dimension==assets::TextureDimension::TextureCube;
    if (format == VK_FORMAT_UNDEFINED ||
        (texture.dimension != assets::TextureDimension::Texture2D && !cube) ||
        texture.array_layers != (cube?6u:1u)) {
        set_error(error, "GpuTexture supports RGBA8/RGBA16F 2D or six-face Cube assets");
        return nullptr;
    }
    uint32_t max_mips=1;for(auto n=std::max(texture.width,texture.height);n>1;n>>=1)++max_mips;
    if(texture.mip_count>max_mips){set_error(error,"Texture mip count exceeds extent");return nullptr;}
    for(const auto& mip:texture.mip_levels)if(mip.byte_size!=uint64_t(mip.width)*mip.height*(texture.format==assets::PixelFormat::Rgba16Float?8u:4u)){
        set_error(error,"Texture texel byte size mismatch");return nullptr;}
    VkFormatProperties fp{};vkGetPhysicalDeviceFormatProperties(physical_device,format,&fp);
    const auto features=VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT|VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT|VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
    if((fp.optimalTilingFeatures&features)!=features){set_error(error,"Texture format lacks sampled/linear/transfer support");return nullptr;}

    destroy();
    device_ = device;
    try {
        create_vulkan_image(
            physical_device, device, texture.width, texture.height, format,
            VK_IMAGE_TILING_OPTIMAL,
            VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
            image_, memory_, texture.mip_count, texture.array_layers,cube?VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT:0);

        std::vector<GpuImageUploadRegion> regions;
        regions.reserve(texture.mip_levels.size());
        for (const assets::TextureMipLevel& mip : texture.mip_levels) {
            regions.push_back({
                mip.byte_offset,
                mip.byte_size,
                mip.mip_level,
                mip.layer,
                {0, 0, 0},
                {mip.width, mip.height, 1}});
        }

        image_view_ = create_vulkan_image_view(
            device, image_, format, VK_IMAGE_ASPECT_COLOR_BIT,
            texture.mip_count,texture.array_layers,cube?VK_IMAGE_VIEW_TYPE_CUBE:VK_IMAGE_VIEW_TYPE_2D);
        VkSamplerCreateInfo sampler_info{};
        sampler_info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        sampler_info.magFilter = texture.sampler.mag_filter ==
            assets::TextureFilter::Nearest ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
        sampler_info.minFilter = texture.sampler.min_filter ==
            assets::TextureFilter::Nearest ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
        sampler_info.mipmapMode = texture.sampler.mip_filter ==
            assets::TextureFilter::Nearest
            ? VK_SAMPLER_MIPMAP_MODE_NEAREST : VK_SAMPLER_MIPMAP_MODE_LINEAR;
        sampler_info.addressModeU = vk_address(texture.sampler.address_u);
        sampler_info.addressModeV = vk_address(texture.sampler.address_v);
        sampler_info.addressModeW = vk_address(texture.sampler.address_w);
        VkPhysicalDeviceFeatures features{};
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceFeatures(physical_device, &features);
        vkGetPhysicalDeviceProperties(physical_device, &properties);
        if (features.samplerAnisotropy == VK_TRUE &&
            texture.sampler.max_anisotropy > 1.0f) {
            sampler_info.anisotropyEnable = VK_TRUE;
            sampler_info.maxAnisotropy = std::min(
                texture.sampler.max_anisotropy,
                properties.limits.maxSamplerAnisotropy);
        } else {
            sampler_info.anisotropyEnable = VK_FALSE;
            sampler_info.maxAnisotropy = 1.0f;
        }
        sampler_info.minLod = 0.0f;
        sampler_info.maxLod = static_cast<float>(texture.mip_count - 1);
        sampler_info.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
        check_vk(vkCreateSampler(device, &sampler_info, nullptr, &sampler_),
            "Failed to create texture sampler");
        sampler_info_ = sampler_info;
        source_handle_ = texture.handle;
        format_ = texture.format;
        dimension_ = texture.dimension;
        auto bytes = std::make_shared<std::vector<std::byte>>(
            texture.data);
        auto result = std::make_shared<TextureUploadTicket>();
        result->gpu_ticket = upload_queue.enqueue_image(
            image_,
            texture.mip_count,
            texture.array_layers,
            std::move(bytes),
            std::move(regions),
            texture.name);
        if (!result->gpu_ticket || result->gpu_ticket->failed) {
            set_error(
                error,
                result->gpu_ticket
                    ? result->gpu_ticket->error
                    : "Texture upload queue returned no Ticket");
            destroy();
            return nullptr;
        }
        return result;
    } catch (const std::exception& exception) {
        set_error(error, exception.what());
        destroy();
        return nullptr;
    }
}

void GpuTexture::destroy() {
    if (device_ != VK_NULL_HANDLE) {
        if (sampler_) vkDestroySampler(device_, sampler_, nullptr);
        if (image_view_) vkDestroyImageView(device_, image_view_, nullptr);
        if (image_) vkDestroyImage(device_, image_, nullptr);
        if (memory_) vkFreeMemory(device_, memory_, nullptr);
    }
    sampler_ = VK_NULL_HANDLE;
    sampler_info_ = {};
    image_view_ = VK_NULL_HANDLE;
    image_ = VK_NULL_HANDLE;
    memory_ = VK_NULL_HANDLE;
    device_ = VK_NULL_HANDLE;
    source_handle_ = {};
    format_ = assets::PixelFormat::Unknown;
}

} // namespace sentwin::rhi::vulkan
