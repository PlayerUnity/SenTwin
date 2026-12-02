#include "VulkanDirectionalShadowSystem.h"
#include "VulkanDirectionalShadowDepthPass.h"

#include "../../VulkanBufferUtils.h"

#include <algorithm>
#include <array>
#include <exception>

namespace sentwin::rhi::vulkan {
namespace {

constexpr bool valid_resolution(std::uint32_t value) {
    return value == 1024 || value == 2048 || value == 4096;
}

class VulkanShadowResourceBackend final
    : public IDirectionalShadowResourceBackend {
public:
    ShadowMapResourceResult create(
        VkPhysicalDevice physical_device,
        VkDevice device,
        std::uint32_t resolution,
        std::uint32_t frames_in_flight,
        ShadowMapResources& output) override {
        return create_bounded(physical_device,device,resolution,frames_in_flight,UINT64_MAX,output);
    }
    ShadowMapResourceResult create_bounded(VkPhysicalDevice physical_device,VkDevice device,
        std::uint32_t resolution,std::uint32_t frames_in_flight,std::uint64_t max_bytes,ShadowMapResources& output) override {
        ShadowMapResources candidate;
        candidate.resolution = resolution;
        candidate.frame_last_use_serial.assign(frames_in_flight, 0);
        try {
            constexpr VkFormatFeatureFlags required =
                VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT |
                VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
            constexpr std::array<VkFormat, 3> candidates{
                VK_FORMAT_D32_SFLOAT, VK_FORMAT_D24_UNORM_S8_UINT,
                VK_FORMAT_D32_SFLOAT_S8_UINT};
            for (VkFormat format : candidates) {
                VkFormatProperties properties{};
                vkGetPhysicalDeviceFormatProperties(
                    physical_device, format, &properties);
                if ((properties.optimalTilingFeatures & required) == required) {
                    candidate.depth_format = format;
                    break;
                }
            }
            if (candidate.depth_format == VK_FORMAT_UNDEFINED) {
                return {ShadowMapResourceStatus::UnsupportedFormat,
                        "Depth format lacks attachment or sampled-image support"};
            }

            VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
            image.imageType=VK_IMAGE_TYPE_2D;image.format=candidate.depth_format;image.extent={resolution,resolution,1};
            image.mipLevels=image.arrayLayers=1;image.samples=VK_SAMPLE_COUNT_1_BIT;image.tiling=VK_IMAGE_TILING_OPTIMAL;
            image.usage=VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
            check_vk(vkCreateImage(device,&image,nullptr,&candidate.depth_image),"Shadow image creation failed");
            VkMemoryRequirements memory{};vkGetImageMemoryRequirements(device,candidate.depth_image,&memory);
            if(memory.size>max_bytes) {
                destroy(device,candidate);return {ShadowMapResourceStatus::BudgetExceeded,"Shadow image allocation requirement exceeds remaining budget"};
            }
            VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};allocation.allocationSize=memory.size;
            allocation.memoryTypeIndex=find_vulkan_memory_type(physical_device,memory.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            check_vk(vkAllocateMemory(device,&allocation,nullptr,&candidate.depth_memory),"Shadow allocation failed");
            candidate.allocated_bytes=memory.size;
            check_vk(vkBindImageMemory(device,candidate.depth_image,candidate.depth_memory,0),"Shadow image binding failed");
            candidate.depth_view = create_vulkan_image_view(
                device, candidate.depth_image, candidate.depth_format,
                VK_IMAGE_ASPECT_DEPTH_BIT);

            VkSamplerCreateInfo sampler{};
            sampler.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
            sampler.magFilter = VK_FILTER_LINEAR;
            sampler.minFilter = VK_FILTER_LINEAR;
            sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
            sampler.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
            sampler.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
            sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
            // SenTwin uses conventional 0-near/1-far depth. Outside the shadow
            // map is therefore fully lit and LESS_OR_EQUAL is the comparison.
            sampler.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
            sampler.minLod = 0.0f;
            sampler.maxLod = 0.0f;
            sampler.compareEnable = VK_FALSE;
            check_vk(vkCreateSampler(
                device, &sampler, nullptr, &candidate.raw_sampler),
                "Failed to create raw shadow sampler");
            sampler.compareEnable = VK_TRUE;
            sampler.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
            VkResult sampler_result = vkCreateSampler(
                device, &sampler, nullptr, &candidate.sampler);
            candidate.hardware_compare = sampler_result == VK_SUCCESS;
            if (!candidate.hardware_compare) {
                sampler.compareEnable = VK_FALSE;
                sampler_result = vkCreateSampler(
                    device, &sampler, nullptr, &candidate.sampler);
            }
            if (sampler_result != VK_SUCCESS)
                throw std::runtime_error("Failed to create shadow sampler");

            VkAttachmentDescription attachment{};
            attachment.format = candidate.depth_format;
            attachment.samples = VK_SAMPLE_COUNT_1_BIT;
            attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            attachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            attachment.finalLayout =
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
            VkAttachmentReference reference{
                0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
            VkSubpassDescription subpass{};
            subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
            subpass.pDepthStencilAttachment = &reference;
            std::array<VkSubpassDependency, 2> dependencies{};
            dependencies[0] = {
                VK_SUBPASS_EXTERNAL, 0,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT};
            dependencies[1] = {
                0, VK_SUBPASS_EXTERNAL,
                VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                VK_ACCESS_SHADER_READ_BIT};
            VkRenderPassCreateInfo render_pass{};
            render_pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
            render_pass.attachmentCount = 1;
            render_pass.pAttachments = &attachment;
            render_pass.subpassCount = 1;
            render_pass.pSubpasses = &subpass;
            render_pass.dependencyCount =
                static_cast<std::uint32_t>(dependencies.size());
            render_pass.pDependencies = dependencies.data();
            check_vk(vkCreateRenderPass(
                device, &render_pass, nullptr, &candidate.render_pass),
                "Failed to create shadow render pass");

            VkFramebufferCreateInfo framebuffer{};
            framebuffer.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            framebuffer.renderPass = candidate.render_pass;
            framebuffer.attachmentCount = 1;
            framebuffer.pAttachments = &candidate.depth_view;
            framebuffer.width = resolution;
            framebuffer.height = resolution;
            framebuffer.layers = 1;
            check_vk(vkCreateFramebuffer(
                device, &framebuffer, nullptr, &candidate.framebuffer),
                "Failed to create shadow framebuffer");
            candidate.descriptor = {
                candidate.sampler, candidate.depth_view,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
            candidate.raw_descriptor = {
                candidate.raw_sampler, candidate.depth_view,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
            output = std::move(candidate);
            return {};
        } catch (const std::exception& error) {
            destroy(device, candidate);
            return {ShadowMapResourceStatus::CreationFailed, error.what()};
        }
    }

    void destroy(VkDevice device, ShadowMapResources& resources) override {
        if (device != VK_NULL_HANDLE) {
            if (resources.framebuffer)
                vkDestroyFramebuffer(device, resources.framebuffer, nullptr);
            if (resources.render_pass)
                vkDestroyRenderPass(device, resources.render_pass, nullptr);
            if (resources.sampler)
                vkDestroySampler(device, resources.sampler, nullptr);
            if (resources.raw_sampler)
                vkDestroySampler(device, resources.raw_sampler, nullptr);
            if (resources.depth_view)
                vkDestroyImageView(device, resources.depth_view, nullptr);
            if (resources.depth_image)
                vkDestroyImage(device, resources.depth_image, nullptr);
            if (resources.depth_memory)
                vkFreeMemory(device, resources.depth_memory, nullptr);
        }
        resources = {};
    }
};

} // namespace

std::unique_ptr<IDirectionalShadowResourceBackend> make_shadow_resource_backend() {
    return std::make_unique<VulkanShadowResourceBackend>();
}

std::uint64_t ShadowMapResources::last_use_serial() const {
    return frame_last_use_serial.empty() ? 0 :
        *std::max_element(frame_last_use_serial.begin(),
                          frame_last_use_serial.end());
}

VulkanDirectionalShadowSystem::VulkanDirectionalShadowSystem(
    std::unique_ptr<IDirectionalShadowResourceBackend> backend)
    : backend_(backend ? std::move(backend) :
          make_shadow_resource_backend()) {}

VulkanDirectionalShadowSystem::~VulkanDirectionalShadowSystem() {
    shutdown(false);
}

ShadowMapResourceResult VulkanDirectionalShadowSystem::initialize(
    VkPhysicalDevice physical_device, VkDevice device,
    std::uint32_t initial_resolution,
    std::uint32_t frames_in_flight) {
    if (device_ != VK_NULL_HANDLE || current_.valid())
        return {ShadowMapResourceStatus::NoChange, "Already initialized"};
    physical_device_ = physical_device;
    device_ = device;
    frames_in_flight_ = std::max(frames_in_flight, 1u);
    pending_resolution_ = initial_resolution;
    const ShadowMapResourceResult initial = commit_pending(0);
    if (initial.success() || initial_resolution == 1024) return initial;
    // A smaller descriptor-safe depth target is preferable to leaving a
    // statically used sampler binding unwritten. It is also the fully-lit
    // fallback whenever the requested high-resolution allocation fails.
    pending_resolution_ = 1024;
    ShadowMapResourceResult fallback = commit_pending(0);
    if (fallback.success()) {
        fallback.diagnostic =
            "Requested shadow map unavailable; using 1024 fallback: " +
            initial.diagnostic;
    }
    return fallback;
}

ShadowMapResourceResult VulkanDirectionalShadowSystem::request_resolution(
    std::uint32_t resolution) {
    if (!valid_resolution(resolution))
        return {ShadowMapResourceStatus::InvalidResolution,
                "Shadow resolution must be 1024, 2048 or 4096"};
    if ((current_.valid() && current_.resolution == resolution) ||
        pending_resolution_ == resolution)
        return {ShadowMapResourceStatus::NoChange, {}};
    pending_resolution_ = resolution;
    return {};
}

ShadowMapResourceResult VulkanDirectionalShadowSystem::initialize_depth_pass(
    const std::filesystem::path& shader_root, VkDescriptorSetLayout material_layout) {
    if (!current_.valid())
        return {ShadowMapResourceStatus::NotInitialized,
                "Shadow map resources are unavailable"};
    depth_pass_ = std::make_unique<VulkanDirectionalShadowDepthPass>();
    const auto result = depth_pass_->initialize(
        physical_device_, device_, frames_in_flight_,
        current_.render_pass, shader_root, material_layout);
    if (!result.success) {
        depth_pass_.reset();
        return {ShadowMapResourceStatus::CreationFailed,
                result.diagnostic};
    }
    return {};
}

ShadowMapResourceResult VulkanDirectionalShadowSystem::commit_pending(
    std::uint64_t submission_serial) {
    if (frames_in_flight_ == 0)
        return {ShadowMapResourceStatus::NotInitialized,
                "Shadow system has no frame state"};
    if (!valid_resolution(pending_resolution_))
        return {ShadowMapResourceStatus::InvalidResolution,
                "Shadow resolution must be 1024, 2048 or 4096"};
    if (current_.valid() && current_.resolution == pending_resolution_) {
        pending_resolution_ = 0;
        return {ShadowMapResourceStatus::NoChange, {}};
    }
    ShadowMapResources candidate;
    const auto created = backend_->create(
        physical_device_, device_, pending_resolution_,
        frames_in_flight_, candidate);
    pending_resolution_ = 0;
    if (!created.success()) {
        // Keep the last complete image alive. Descriptor sets from earlier
        // frames may still reference it and a failed replacement must not
        // turn those bindings into dangling descriptors.
        return created;
    }
    if (current_.valid())
        retire(std::move(current_), submission_serial);
    current_ = std::move(candidate);
    return created;
}

void VulkanDirectionalShadowSystem::mark_used(
    std::uint32_t frame_slot, std::uint64_t submission_serial) {
    if (!current_.valid() ||
        frame_slot >= current_.frame_last_use_serial.size()) return;
    current_.frame_last_use_serial[frame_slot] = std::max(
        current_.frame_last_use_serial[frame_slot], submission_serial);
}

void VulkanDirectionalShadowSystem::retire(
    ShadowMapResources resources, std::uint64_t serial) {
    if (!resources.valid()) return;
    retired_.push_back({std::move(resources), serial});
    retired_.back().retire_after_serial = std::max(
        retired_.back().retire_after_serial,
        retired_.back().resources.last_use_serial());
}

void VulkanDirectionalShadowSystem::retire_current(
    std::uint64_t submission_serial) {
    retire(std::move(current_), submission_serial);
    current_ = {};
}

std::size_t VulkanDirectionalShadowSystem::collect_retired(
    std::uint64_t completed_serial) {
    std::size_t destroyed = 0;
    for (auto iterator = retired_.begin(); iterator != retired_.end();) {
        if (iterator->retire_after_serial > completed_serial) {
            ++iterator;
            continue;
        }
        backend_->destroy(device_, iterator->resources);
        iterator = retired_.erase(iterator);
        ++destroyed;
    }
    return destroyed;
}

void VulkanDirectionalShadowSystem::shutdown(bool device_idle) {
    if (!backend_) return;
    if (depth_pass_) {
        depth_pass_->cleanup();
        depth_pass_.reset();
    }
    if (current_.valid()) {
        if (device_idle) backend_->destroy(device_, current_);
        else retire_current(current_.last_use_serial());
    }
    if (device_idle) {
        for (auto& retired : retired_)
            backend_->destroy(device_, retired.resources);
        retired_.clear();
    }
    pending_resolution_ = 0;
    physical_device_ = VK_NULL_HANDLE;
    if (device_idle) device_ = VK_NULL_HANDLE;
    frames_in_flight_ = 0;
}

} // namespace sentwin::rhi::vulkan
