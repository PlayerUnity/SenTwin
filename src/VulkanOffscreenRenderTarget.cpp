#include "VulkanOffscreenRenderTarget.h"

#include "VulkanBufferUtils.h"
#include "core/Log.h"

#include <algorithm>
#include <array>

void VulkanOffscreenRenderTarget::init(
    VulkanContext* context,
    uint32_t width,
    uint32_t height, bool enable_readback, VkFormat color_format,
    VulkanOffscreenRenderTarget* depth_owner) {
    context_ = context;
    color_format_ = color_format;
    depth_owner_ = depth_owner;
    VkFormatProperties properties{};
    vkGetPhysicalDeviceFormatProperties(context->physical_device(),color_format,&properties);
    constexpr auto required = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT
        | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    if ((properties.optimalTilingFeatures & required) != required)
        throw std::runtime_error("Unsupported render target format: requires attachment/blend/sampling/filter");
    enable_readback_ = enable_readback;
    extent_.width = std::max(width, 1u);
    extent_.height = std::max(height, 1u);
    if (depth_owner && (depth_owner->extent().width != extent_.width || depth_owner->extent().height != extent_.height))
        throw std::runtime_error("Display depth owner extent mismatch");
    depth_format_ = depth_owner ? depth_owner->depth_format() : find_depth_format();

    create_render_pass();
    create_color_resources();
    create_depth_resources();
    create_sampler();
    create_framebuffer();

    SENTWIN_INFO("Offscreen render target created: {} x {}",
        extent_.width,
        extent_.height);
}

void VulkanOffscreenRenderTarget::cleanup() {
    if (context_ == nullptr) {
        return;
    }

    VkDevice device = context_->device();

    if (framebuffer_ != VK_NULL_HANDLE) {
        vkDestroyFramebuffer(device, framebuffer_, nullptr);
        framebuffer_ = VK_NULL_HANDLE;
    }

    if (sampler_ != VK_NULL_HANDLE) {
        vkDestroySampler(device, sampler_, nullptr);
        sampler_ = VK_NULL_HANDLE;
    }

    if (!depth_owner_ && depth_image_view_ != VK_NULL_HANDLE) {
        vkDestroyImageView(device, depth_image_view_, nullptr);
        depth_image_view_ = VK_NULL_HANDLE;
    }

    if (!depth_owner_ && depth_image_ != VK_NULL_HANDLE) {
        vkDestroyImage(device, depth_image_, nullptr);
        depth_image_ = VK_NULL_HANDLE;
    }

    if (!depth_owner_ && depth_image_memory_ != VK_NULL_HANDLE) {
        vkFreeMemory(device, depth_image_memory_, nullptr);
        depth_image_memory_ = VK_NULL_HANDLE;
    }
    depth_image_view_ = VK_NULL_HANDLE;
    depth_image_ = VK_NULL_HANDLE;

    if (color_image_view_ != VK_NULL_HANDLE) {
        vkDestroyImageView(device, color_image_view_, nullptr);
        color_image_view_ = VK_NULL_HANDLE;
    }

    if (color_image_ != VK_NULL_HANDLE) {
        vkDestroyImage(device, color_image_, nullptr);
        color_image_ = VK_NULL_HANDLE;
    }

    if (color_image_memory_ != VK_NULL_HANDLE) {
        vkFreeMemory(device, color_image_memory_, nullptr);
        color_image_memory_ = VK_NULL_HANDLE;
    }

    if (render_pass_ != VK_NULL_HANDLE) {
        vkDestroyRenderPass(device, render_pass_, nullptr);
        render_pass_ = VK_NULL_HANDLE;
    }
    if (load_render_pass_ != VK_NULL_HANDLE) {
        vkDestroyRenderPass(device, load_render_pass_, nullptr);
        load_render_pass_ = VK_NULL_HANDLE;
    }
}

void VulkanOffscreenRenderTarget::recreate(uint32_t width, uint32_t height) {
    width = std::max(width, 1u);
    height = std::max(height, 1u);

    if (extent_.width == width && extent_.height == height) {
        return;
    }

    vkDeviceWaitIdle(context_->device());
    recreate_after_gpu_completion(width, height);
}

void VulkanOffscreenRenderTarget::recreate_after_gpu_completion(uint32_t width, uint32_t height) {
    width = std::max(width, 1u);
    height = std::max(height, 1u);
    if (extent_.width == width && extent_.height == height) return;
    cleanup();

    extent_.width = width;
    extent_.height = height;

    create_render_pass();
    create_color_resources();
    create_depth_resources();
    create_sampler();
    create_framebuffer();

    SENTWIN_TRACE("Offscreen render target recreated: {} x {}",
        extent_.width,
        extent_.height);
}

void VulkanOffscreenRenderTarget::create_render_pass() {
    VkAttachmentDescription color_attachment{};
    color_attachment.format = color_format_;
    color_attachment.samples = VK_SAMPLE_COUNT_1_BIT;
    color_attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    color_attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color_attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    color_attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    color_attachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    color_attachment.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkAttachmentDescription depth_attachment{};
    depth_attachment.format = depth_format_;
    depth_attachment.samples = VK_SAMPLE_COUNT_1_BIT;
    depth_attachment.loadOp = depth_owner_ ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
    depth_attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    depth_attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    depth_attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depth_attachment.initialLayout = depth_owner_ ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
    depth_attachment.finalLayout =
        VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;

    VkAttachmentReference color_attachment_ref{};
    color_attachment_ref.attachment = 0;
    color_attachment_ref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkAttachmentReference depth_attachment_ref{};
    depth_attachment_ref.attachment = 1;
    depth_attachment_ref.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &color_attachment_ref;
    subpass.pDepthStencilAttachment = &depth_attachment_ref;

    std::array<VkSubpassDependency, 2> dependencies{};
    dependencies[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    dependencies[0].dstSubpass = 0;
    dependencies[0].srcStageMask =
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
        VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT |
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    dependencies[0].dstStageMask =
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
        VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT |
        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    dependencies[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT |
        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dependencies[0].dstAccessMask =
        VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

    dependencies[1].srcSubpass = 0;
    dependencies[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    dependencies[1].srcStageMask =
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
        VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    dependencies[1].dstStageMask =
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
        VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT |
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    dependencies[1].srcAccessMask =
        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dependencies[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT |
        VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

    std::array<VkAttachmentDescription, 2> attachments = {
        color_attachment,
        depth_attachment
    };

    VkRenderPassCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    create_info.attachmentCount = static_cast<uint32_t>(attachments.size());
    create_info.pAttachments = attachments.data();
    create_info.subpassCount = 1;
    create_info.pSubpasses = &subpass;
    create_info.dependencyCount = static_cast<uint32_t>(dependencies.size());
    create_info.pDependencies = dependencies.data();

    check_vk(vkCreateRenderPass(
        context_->device(),
        &create_info,
        nullptr,
        &render_pass_),
        "Failed to create offscreen render pass");

    attachments[0].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    attachments[0].initialLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    attachments[1].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    attachments[1].initialLayout =
        VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    // LOAD needs attachment READ scopes; both compatible passes deliberately
    // use identical dependencies (including the framebuffer's CLEAR pass).
    check_vk(vkCreateRenderPass(
        context_->device(), &create_info, nullptr, &load_render_pass_),
        "Failed to create offscreen load render pass");
}

void VulkanOffscreenRenderTarget::create_color_resources() {
    create_vulkan_image(
        context_->physical_device(),
        context_->device(),
        extent_.width,
        extent_.height,
        color_format_,
        VK_IMAGE_TILING_OPTIMAL,
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
            (enable_readback_ ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0),
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
        color_image_,
        color_image_memory_);

    color_image_view_ = create_vulkan_image_view(
        context_->device(),
        color_image_,
        color_format_,
        VK_IMAGE_ASPECT_COLOR_BIT);
}

void VulkanOffscreenRenderTarget::create_depth_resources() {
    if (depth_owner_) {
        if (depth_owner_->extent().width != extent_.width || depth_owner_->extent().height != extent_.height)
            throw std::runtime_error("Display depth owner extent mismatch");
        depth_image_ = depth_owner_->depth_image();
        depth_image_view_ = depth_owner_->depth_image_view();
        return;
    }
    create_vulkan_image(
        context_->physical_device(),
        context_->device(),
        extent_.width,
        extent_.height,
        depth_format_,
        VK_IMAGE_TILING_OPTIMAL,
        VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
            VK_IMAGE_USAGE_SAMPLED_BIT,
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
        depth_image_,
        depth_image_memory_);

    depth_image_view_ = create_vulkan_image_view(
        context_->device(),
        depth_image_,
        depth_format_,
        VK_IMAGE_ASPECT_DEPTH_BIT);
}

void VulkanOffscreenRenderTarget::create_sampler() {
    VkSamplerCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    create_info.magFilter = VK_FILTER_LINEAR;
    create_info.minFilter = VK_FILTER_LINEAR;
    create_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    create_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    create_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    create_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    create_info.mipLodBias = 0.0f;
    create_info.anisotropyEnable = VK_FALSE;
    create_info.maxAnisotropy = 1.0f;
    create_info.compareEnable = VK_FALSE;
    create_info.minLod = 0.0f;
    create_info.maxLod = 1.0f;
    create_info.borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK;
    create_info.unnormalizedCoordinates = VK_FALSE;

    check_vk(vkCreateSampler(
        context_->device(),
        &create_info,
        nullptr,
        &sampler_),
        "Failed to create offscreen sampler");
}

void VulkanOffscreenRenderTarget::create_framebuffer() {
    VkImageView attachments[] = {
        color_image_view_,
        depth_image_view_
    };

    VkFramebufferCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    create_info.renderPass = render_pass_;
    create_info.attachmentCount = 2;
    create_info.pAttachments = attachments;
    create_info.width = extent_.width;
    create_info.height = extent_.height;
    create_info.layers = 1;

    check_vk(vkCreateFramebuffer(
        context_->device(),
        &create_info,
        nullptr,
        &framebuffer_),
        "Failed to create offscreen framebuffer");
}

VkFormat VulkanOffscreenRenderTarget::find_depth_format() const {
    return find_supported_vulkan_format(
        context_->physical_device(),
        {
            VK_FORMAT_D32_SFLOAT,
            VK_FORMAT_D32_SFLOAT_S8_UINT,
            VK_FORMAT_D24_UNORM_S8_UINT
        },
        VK_IMAGE_TILING_OPTIMAL,
        VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT |
            VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT);


}

VkFormat VulkanOffscreenRenderTarget::supported_hdr_format(VulkanContext* context) {
    return find_supported_vulkan_format(context->physical_device(),
        {VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT}, VK_IMAGE_TILING_OPTIMAL,
        VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT |
        VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT);
}
