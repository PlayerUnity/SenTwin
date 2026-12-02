#include "VulkanAssetPreviewRenderer.h"
#include "../../../editor/preview/MaterialPreviewProfile.h"

#include "../../../VulkanBufferUtils.h"
#include "../VulkanViewDisplaySystem.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <cstring>
#include <limits>

namespace sentwin::rhi::vulkan::preview {
namespace {

class VulkanPreviewTargetBackend final : public IPreviewRenderTargetBackend {
public:
    PreviewRenderResult create(VkPhysicalDevice physical, VkDevice device,
        std::uint32_t size, PreviewRenderTarget& output) override {
        return create_format(physical,device,size,VK_FORMAT_R8G8B8A8_UNORM,output);
    }
    PreviewRenderResult create_hdr(VkPhysicalDevice physical,VkDevice device,uint32_t size,PreviewRenderTarget& output) override {
        try {
            const auto format=find_supported_vulkan_format(physical,{VK_FORMAT_R16G16B16A16_SFLOAT,VK_FORMAT_R32G32B32A32_SFLOAT},
                VK_IMAGE_TILING_OPTIMAL,VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT|VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT|
                VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT|VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT);
            return create_format(physical,device,size,format,output);
        }catch(const std::exception& e){return {PreviewRenderStatus::UnsupportedDevice,e.what()};}
    }
    PreviewRenderResult create_format(VkPhysicalDevice physical,VkDevice device,uint32_t size,VkFormat format,PreviewRenderTarget& output) {
        PreviewRenderTarget target;
        target.size = size;
        target.color_format = format;
        try {
            VkFormatProperties color_properties{};
            vkGetPhysicalDeviceFormatProperties(physical,target.color_format,&color_properties);
            const auto required_color=VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT|VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT|
                VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT|VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
            if((color_properties.optimalTilingFeatures&required_color)!=required_color)
                return {PreviewRenderStatus::UnsupportedDevice,"Preview Color Format cannot be rendered and sampled."};
            constexpr std::array<VkFormat, 3> depth_candidates{
                VK_FORMAT_D32_SFLOAT, VK_FORMAT_D24_UNORM_S8_UINT,
                VK_FORMAT_D32_SFLOAT_S8_UINT};
            for (const auto format : depth_candidates) {
                VkFormatProperties properties{};
                vkGetPhysicalDeviceFormatProperties(physical, format, &properties);
                if (properties.optimalTilingFeatures &
                    VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) {
                    target.depth_format = format;
                    break;
                }
            }
            if (target.depth_format == VK_FORMAT_UNDEFINED)
                return {PreviewRenderStatus::UnsupportedDevice,
                    "No preview-compatible depth format"};
            create_vulkan_image(physical, device, size, size,
                target.color_format, VK_IMAGE_TILING_OPTIMAL,
                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                    VK_IMAGE_USAGE_SAMPLED_BIT |
                    VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                target.color_image, target.color_memory);
            create_vulkan_image(physical, device, size, size,
                target.depth_format, VK_IMAGE_TILING_OPTIMAL,
                VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                target.depth_image, target.depth_memory);
            target.color_view = create_vulkan_image_view(device,
                target.color_image, target.color_format,
                VK_IMAGE_ASPECT_COLOR_BIT);
            target.depth_view = create_vulkan_image_view(device,
                target.depth_image, target.depth_format,
                VK_IMAGE_ASPECT_DEPTH_BIT);

            VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
            sampler.magFilter = VK_FILTER_LINEAR;
            sampler.minFilter = VK_FILTER_LINEAR;
            sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
            sampler.addressModeU = sampler.addressModeV = sampler.addressModeW =
                VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            sampler.maxLod = 0.0f;
            check_vk(vkCreateSampler(device, &sampler, nullptr,
                &target.sampler), "Failed to create preview sampler");

            std::array<VkAttachmentDescription, 2> attachments{};
            attachments[0] = {0, target.color_format, VK_SAMPLE_COUNT_1_BIT,
                VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE,
                VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                VK_ATTACHMENT_STORE_OP_DONT_CARE,
                VK_IMAGE_LAYOUT_UNDEFINED,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            attachments[1] = {0, target.depth_format, VK_SAMPLE_COUNT_1_BIT,
                VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_DONT_CARE,
                VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                VK_ATTACHMENT_STORE_OP_DONT_CARE,
                VK_IMAGE_LAYOUT_UNDEFINED,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
            VkAttachmentReference color{0,
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
            VkAttachmentReference depth{1,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
            VkSubpassDescription subpass{};
            subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
            subpass.colorAttachmentCount = 1;
            subpass.pColorAttachments = &color;
            subpass.pDepthStencilAttachment = &depth;
            VkRenderPassCreateInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
            pass.attachmentCount = static_cast<std::uint32_t>(attachments.size());
            pass.pAttachments = attachments.data();
            pass.subpassCount = 1;
            pass.pSubpasses = &subpass;
            std::array<VkSubpassDependency,2> dependencies{};
            dependencies[0]={VK_SUBPASS_EXTERNAL,0,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT,
                VK_ACCESS_SHADER_READ_BIT,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,0};
            dependencies[1]={0,VK_SUBPASS_EXTERNAL,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT,0};
            pass.dependencyCount=2;pass.pDependencies=dependencies.data();
            check_vk(vkCreateRenderPass(device, &pass, nullptr,
                &target.render_pass), "Failed to create preview render pass");
            std::array<VkImageView, 2> views{target.color_view,
                target.depth_view};
            VkFramebufferCreateInfo framebuffer{
                VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
            framebuffer.renderPass = target.render_pass;
            framebuffer.attachmentCount = static_cast<std::uint32_t>(views.size());
            framebuffer.pAttachments = views.data();
            framebuffer.width = framebuffer.height = size;
            framebuffer.layers = 1;
            check_vk(vkCreateFramebuffer(device, &framebuffer, nullptr,
                &target.framebuffer), "Failed to create preview framebuffer");

            VkDescriptorSetLayoutBinding binding{};
            binding.binding = 0;
            binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            binding.descriptorCount = 1;
            binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
            VkDescriptorSetLayoutCreateInfo layout{
                VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
            layout.bindingCount = 1;
            layout.pBindings = &binding;
            check_vk(vkCreateDescriptorSetLayout(device, &layout, nullptr,
                &target.descriptor_layout),
                "Failed to create preview descriptor layout");
            VkDescriptorPoolSize pool_size{
                VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1};
            VkDescriptorPoolCreateInfo pool{
                VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
            pool.maxSets = 1;
            pool.poolSizeCount = 1;
            pool.pPoolSizes = &pool_size;
            check_vk(vkCreateDescriptorPool(device, &pool, nullptr,
                &target.descriptor_pool),
                "Failed to create preview descriptor pool");
            VkDescriptorSetAllocateInfo allocation{
                VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
            allocation.descriptorPool = target.descriptor_pool;
            allocation.descriptorSetCount = 1;
            allocation.pSetLayouts = &target.descriptor_layout;
            check_vk(vkAllocateDescriptorSets(device, &allocation,
                &target.descriptor_set),
                "Failed to allocate preview descriptor");
            target.descriptor = {target.sampler, target.color_view,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            write.dstSet = target.descriptor_set;
            write.dstBinding = 0;
            write.descriptorCount = 1;
            write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            write.pImageInfo = &target.descriptor;
            vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
            output = std::move(target);
            return {};
        } catch (const std::exception& error) {
            destroy(device, target);
            return {PreviewRenderStatus::CreationFailed, error.what()};
        }
    }

    void destroy(VkDevice device, PreviewRenderTarget& target) override {
        if (device) {
            if (target.framebuffer) vkDestroyFramebuffer(device, target.framebuffer, nullptr);
            if (target.render_pass) vkDestroyRenderPass(device, target.render_pass, nullptr);
            if (target.descriptor_pool) vkDestroyDescriptorPool(device, target.descriptor_pool, nullptr);
            if (target.descriptor_layout) vkDestroyDescriptorSetLayout(device, target.descriptor_layout, nullptr);
            if (target.sampler) vkDestroySampler(device, target.sampler, nullptr);
            if (target.depth_view) vkDestroyImageView(device, target.depth_view, nullptr);
            if (target.depth_image) vkDestroyImage(device, target.depth_image, nullptr);
            if (target.depth_memory) vkFreeMemory(device, target.depth_memory, nullptr);
            if (target.color_view) vkDestroyImageView(device, target.color_view, nullptr);
            if (target.color_image) vkDestroyImage(device, target.color_image, nullptr);
            if (target.color_memory) vkFreeMemory(device, target.color_memory, nullptr);
        }
        target = {};
    }
};

} // namespace

PreviewCamera fit_preview_camera(const Aabb& bounds,
    float vertical_fov_degrees) noexcept {
    PreviewCamera result;
    if (!bounds.valid() || !std::isfinite(vertical_fov_degrees) ||
        vertical_fov_degrees <= 1.0f || vertical_fov_degrees >= 170.0f)
        return result;
    const glm::vec3 extent = bounds.extent();
    const float radius = glm::length(extent);
    if (!std::isfinite(radius) || radius <= 1e-5f) return result;
    const float half_fov = glm::radians(vertical_fov_degrees * 0.5f);
    const float distance = radius / std::max(std::sin(half_fov), 0.01f) * 1.1f;
    result.target = bounds.center();
    result.position = result.target + glm::vec3(0.0f, radius * 0.18f, distance);
    result.near_plane = std::max(0.001f, distance - radius * 1.5f);
    result.far_plane = std::max(result.near_plane + 0.01f,
        distance + radius * 1.5f);
    result.view = glm::lookAt(result.position, result.target,
        glm::vec3(0.0f, 1.0f, 0.0f));
    result.projection = glm::perspectiveRH_ZO(glm::radians(vertical_fov_degrees),
        1.0f, result.near_plane, result.far_plane);
    result.projection[1][1] *= -1.0f;
    result.valid = true;
    return result;
}

PreviewCamera orbit_preview_camera(const Aabb& bounds,const editor::preview::ModelPreviewCameraSettings& settings) noexcept {
    auto camera=fit_preview_camera(bounds);
    if(!camera.valid || !settings.enabled)return camera;
    if(!std::isfinite(settings.yaw_degrees) || !std::isfinite(settings.pitch_degrees) ||
        !std::isfinite(settings.distance_scale) || settings.distance_scale<=0)return {};
    const float radius=glm::length(bounds.extent());
    const float distance=glm::length(camera.position-camera.target)*std::clamp(settings.distance_scale,.35f,4.f);
    const float yaw=glm::radians(settings.yaw_degrees),pitch=glm::radians(std::clamp(settings.pitch_degrees,-85.f,85.f));
    camera.position=camera.target+distance*glm::vec3(std::sin(yaw)*std::cos(pitch),std::sin(pitch),std::cos(yaw)*std::cos(pitch));
    camera.near_plane=std::max(.001f,distance-radius*1.5f);camera.far_plane=std::max(camera.near_plane+.01f,distance+radius*1.5f);
    camera.view=glm::lookAt(camera.position,camera.target,glm::vec3(0,1,0));
    camera.projection=glm::perspectiveRH_ZO(glm::radians(35.f),1.f,camera.near_plane,camera.far_plane);camera.projection[1][1]*=-1;
    return camera;
}
VulkanAssetPreviewRenderer::VulkanAssetPreviewRenderer(
    std::unique_ptr<IPreviewRenderTargetBackend> backend,
    VulkanAssetPreviewBudget budget)
    : backend_(backend ? std::move(backend) :
          std::make_unique<VulkanPreviewTargetBackend>()), budget_(budget) {
    budget_.maximum_offscreen_renders_per_frame = std::max<std::size_t>(
        1, budget_.maximum_offscreen_renders_per_frame);
}

VulkanAssetPreviewRenderer::~VulkanAssetPreviewRenderer() { shutdown(false); }

struct VulkanAssetPreviewRenderer::MaterialPipeline {
    VkDevice device{};VkPipelineLayout layout{};VkPipeline pipeline{};
    ~MaterialPipeline(){if(pipeline)vkDestroyPipeline(device,pipeline,nullptr);if(layout)vkDestroyPipelineLayout(device,layout,nullptr);}
};
struct VulkanAssetPreviewRenderer::ModelResources {
    size_t geometry_bytes=0;
    VkDevice device{};
    VkBuffer vertex{},index{},uniform{};
    VkDeviceMemory vertex_memory{},index_memory{},uniform_memory{};
    VkDescriptorSetLayout descriptors{};VkDescriptorPool pool{};VkDescriptorSet set{};
    VkPipelineLayout layout{};VkPipeline pipeline{};
    uint64_t submission{};
    bool allow_destroy=true; // Local allocation failures are safe to unwind.
    bool owns_pipeline=true;
    IPreviewRenderTargetBackend* backend=nullptr; // renderer's existing backend outlives resources
    PreviewRenderTarget hdr;
    EnvironmentImages environment_pins;
    size_t hdr_bytes=0;
    ~ModelResources() {
        // An owner violating the explicit GPU-finalization contract must not
        // synchronously destroy recorded resources still in use by the device.
        if(!device || !allow_destroy)return;
        if(backend && hdr.valid())backend->destroy(device,hdr);
        if(owns_pipeline && pipeline)vkDestroyPipeline(device,pipeline,nullptr);
        if(owns_pipeline && layout)vkDestroyPipelineLayout(device,layout,nullptr);
        if(pool)vkDestroyDescriptorPool(device,pool,nullptr);
        if(descriptors)vkDestroyDescriptorSetLayout(device,descriptors,nullptr);
        for(auto buffer:{vertex,index,uniform})if(buffer)vkDestroyBuffer(device,buffer,nullptr);
        for(auto memory:{vertex_memory,index_memory,uniform_memory})if(memory)vkFreeMemory(device,memory,nullptr);
    }
};

PreviewRenderResult VulkanAssetPreviewRenderer::admit_model_geometry(const editor::preview::ModelPreviewPayload& payload,
    size_t& bytes,const editor::preview::AssetPreviewKey* key,uint64_t generation) {
    const auto* prepared=dynamic_cast<const editor::preview::PreparedModelPreviewPayload*>(&payload);
    if(prepared && (!key || !prepared->validated_for(*key,generation)))
        return {PreviewRenderStatus::InvalidBounds,"Prepared geometry request identity/Generation expired."};
    if(prepared)bytes=prepared->gpu_upload_bytes();
    else {
        const auto sizes=editor::preview::model_preview_sizes(payload);
        if(!sizes.valid)return {PreviewRenderStatus::RequestTooLarge,"Preview geometry accounting overflow."};
        bytes=sizes.geometry_bytes;
    }
    if(bytes>budget_.maximum_upload_bytes_per_frame || bytes>budget_.maximum_gpu_geometry_bytes)
        return {PreviewRenderStatus::RequestTooLarge,"Complete preview geometry exceeds a hard single-request budget; split upload is unsupported."};
    if(upload_bytes_this_frame_>budget_.maximum_upload_bytes_per_frame || bytes>budget_.maximum_upload_bytes_per_frame-upload_bytes_this_frame_ ||
        renders_this_frame_>=budget_.maximum_offscreen_renders_per_frame || geometry_bytes_>budget_.maximum_gpu_geometry_bytes ||
        bytes>budget_.maximum_gpu_geometry_bytes-geometry_bytes_)
        return {PreviewRenderStatus::BudgetExceeded,"Preview frame/resident budget temporarily unavailable."};
    if(!prepared) {
        ++full_geometry_validations_;std::string diagnostic;
        if(!editor::preview::validate_model_preview_payload(payload,diagnostic))return {PreviewRenderStatus::InvalidBounds,diagnostic};
    }
    return {};
}

bool VulkanAssetPreviewRenderer::allow_deferred_attempt(uint32_t& attempts) noexcept {
    if(attempts>=120)return false;
    ++attempts;return true;
}

PreviewRenderResult VulkanAssetPreviewRenderer::record_model(VkCommandBuffer command,
    editor::preview::AssetPreviewHandle handle,const editor::preview::ModelPreviewPayload& payload,
    std::span<const uint32_t> vertex_spirv,std::span<const uint32_t> fragment_spirv,
    uint64_t serial,PreviewDrawReport& report,uint64_t gpu_session_id,const editor::preview::ModelPreviewCameraSettings& settings,const PreviewMaterialDraw* material,
    const editor::preview::AssetPreviewKey* request_key,uint64_t request_generation) {
    report={};
    auto found=targets_.find(handle.id);
    if(!initialized_ || !command || !serial || handle.generation!=1 || found==targets_.end())
        return {PreviewRenderStatus::NotInitialized,"Invalid command/target/submission identity."};
    if(model_resources_.contains(handle.id))return {PreviewRenderStatus::ResourceNotResident,"Target already has recorded work; acquire a replacement."};
    if(material && (!material->texture_layout || !material->texture_set))return {PreviewRenderStatus::ResourceNotResident,"Material texture binding is unavailable."};
    if(material && !material->environment.complete())return {PreviewRenderStatus::ResourceNotResident,"Fixed material preview environment not resident"};
    // Reserve a complete additional HDR color+depth before any allocation or
    // command recording. 24 B/px covers RGBA32F + widest supported depth.
    const size_t hdr_reservation=material?size_t(found->second.size)*found->second.size*24u:0;
    const size_t output_reservation=material?size_t(found->second.size)*found->second.size*8u:0;
    if(hdr_reservation>budget_.maximum_gpu_image_bytes || output_reservation>budget_.maximum_gpu_image_bytes-hdr_reservation)
        return {PreviewRenderStatus::RequestTooLarge,"One complete material HDR/display preview exceeds the hard image budget."};
    if(statistics().gpu_image_bytes>budget_.maximum_gpu_image_bytes-hdr_reservation)
        return {PreviewRenderStatus::BudgetExceeded,"Material HDR target exceeds the preview image budget."};
    if(material && (material->display_vertex.empty() || material->display_fragment.empty()))
        return {PreviewRenderStatus::PipelineUnavailable,"Material preview display shaders unavailable."};
    size_t admitted_bytes=0;
    const auto admission=admit_model_geometry(payload,admitted_bytes,request_key,request_generation);
    if(!admission.success())return admission;
    if(vertex_spirv.empty() || fragment_spirv.empty() || vertex_spirv.front()!=0x07230203 || fragment_spirv.front()!=0x07230203)
        return {PreviewRenderStatus::PipelineUnavailable,"Missing/invalid preview shader SPIR-V."};
    const auto camera=orbit_preview_camera(payload.bounds,settings);
    if(!camera.valid)return {PreviewRenderStatus::InvalidBounds,"Cannot Fit Camera."};
    size_t vertex_bytes=0,index_bytes=0;
    for(const auto& draw:payload.draws){vertex_bytes+=draw.vertices.size()*sizeof(editor::preview::ModelPreviewVertex);index_bytes+=draw.indices.size()*4;}
    if(vertex_bytes>budget_.maximum_upload_bytes_per_frame || index_bytes>budget_.maximum_upload_bytes_per_frame-vertex_bytes ||
        !reserve_gpu_work(vertex_bytes+index_bytes))return {PreviewRenderStatus::BudgetExceeded,"Preview geometry exceeds this frame's upload budget."};
    auto resources=std::make_unique<ModelResources>();resources->device=device_;resources->submission=serial;resources->geometry_bytes=admitted_bytes;
    VkShaderModule vs{},fs{};
    try {
        if(material) {
            resources->backend=backend_.get();
            const auto created=backend_->create_hdr(physical_device_,device_,found->second.size,resources->hdr);
            if(!created.success())return created;
            const size_t color_bytes=resources->hdr.color_format==VK_FORMAT_R16G16B16A16_SFLOAT?8u:16u;
            const size_t depth_bytes=resources->hdr.depth_format==VK_FORMAT_D32_SFLOAT_S8_UINT?8u:4u;
            resources->hdr_bytes=size_t(found->second.size)*found->second.size*(color_bytes+depth_bytes);
            if(!material_display_) {
                auto display=std::make_unique<VulkanViewDisplaySystem>();
                display->initialize_pipeline(device_,found->second.render_pass,material->display_vertex,material->display_fragment);
                material_display_=std::move(display);
            }
        }
        auto buffer=[&](size_t bytes,VkBufferUsageFlags usage,VkBuffer& buffer,VkDeviceMemory& memory) {
            create_vulkan_buffer(physical_device_,device_,bytes,usage,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,buffer,memory);
        };
        buffer(vertex_bytes,VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,resources->vertex,resources->vertex_memory);
        buffer(index_bytes,VK_BUFFER_USAGE_INDEX_BUFFER_BIT,resources->index,resources->index_memory);
        void *vertices{},*indices{};
        check_vk(vkMapMemory(device_,resources->vertex_memory,0,vertex_bytes,0,&vertices),"Map preview vertices");
        check_vk(vkMapMemory(device_,resources->index_memory,0,index_bytes,0,&indices),"Map preview indices");
        size_t vo=0,io=0;
        for(const auto& draw:payload.draws){
            const auto vb=draw.vertices.size()*sizeof(editor::preview::ModelPreviewVertex),ib=draw.indices.size()*4;
            std::memcpy(static_cast<char*>(vertices)+vo,draw.vertices.data(),vb);
            std::memcpy(static_cast<char*>(indices)+io,draw.indices.data(),ib);vo+=vb;io+=ib;
        }
        vkUnmapMemory(device_,resources->vertex_memory);vkUnmapMemory(device_,resources->index_memory);
        struct CameraUniform {glm::mat4 vp;glm::vec4 light,ambient,position;} view{
            camera.projection*camera.view,glm::vec4(lighting_.direction,lighting_.intensity),glm::vec4(lighting_.ambient,1.f),glm::vec4(camera.position,0)};
        static_assert(sizeof(CameraUniform)==112 && offsetof(CameraUniform,position)==96);
        if(material)view.light.w=1.0f;
        if(material && !material->environment.complete())return {PreviewRenderStatus::ResourceNotResident,"Fixed material preview environment not resident"};
        VkPhysicalDeviceProperties uniform_properties{};vkGetPhysicalDeviceProperties(physical_device_,&uniform_properties);
        const auto alignment=uniform_properties.limits.minUniformBufferOffsetAlignment;
        const auto environment_offset=(sizeof(view)+alignment-1)/alignment*alignment;
        const auto uniform_bytes=material?environment_offset+sizeof(EnvironmentUniform):sizeof(view);
        buffer(uniform_bytes,VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,resources->uniform,resources->uniform_memory);
        void* uniform{};check_vk(vkMapMemory(device_,resources->uniform_memory,0,uniform_bytes,0,&uniform),"Map preview camera");
        std::memcpy(uniform,&view,sizeof(view));
        if(material){std::memcpy(static_cast<char*>(uniform)+environment_offset,&material->environment_parameters,sizeof(EnvironmentUniform));resources->environment_pins=material->environment;}
        vkUnmapMemory(device_,resources->uniform_memory);
        VkDescriptorSetLayoutBinding binding{0,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
        std::vector<VkDescriptorSetLayoutBinding> camera_bindings{binding};
        if(material){const auto bindings=environment_bindings();camera_bindings.insert(camera_bindings.end(),bindings.begin(),bindings.end());}
        VkDescriptorSetLayoutCreateInfo descriptor{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};descriptor.bindingCount=static_cast<uint32_t>(camera_bindings.size());descriptor.pBindings=camera_bindings.data();
        check_vk(vkCreateDescriptorSetLayout(device_,&descriptor,nullptr,&resources->descriptors),"Preview camera layout");
        VkDescriptorPoolSize pool_sizes[]{{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,2},{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,4}};
        VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};pool.maxSets=1;pool.poolSizeCount=2;pool.pPoolSizes=pool_sizes;
        check_vk(vkCreateDescriptorPool(device_,&pool,nullptr,&resources->pool),"Preview camera pool");
        VkDescriptorSetAllocateInfo allocation{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};allocation.descriptorPool=resources->pool;
        allocation.descriptorSetCount=1;allocation.pSetLayouts=&resources->descriptors;
        check_vk(vkAllocateDescriptorSets(device_,&allocation,&resources->set),"Preview camera descriptor");
        VkDescriptorBufferInfo buffer_info{resources->uniform,0,sizeof(view)};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};write.dstSet=resources->set;write.descriptorCount=1;
        write.descriptorType=VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;write.pBufferInfo=&buffer_info;vkUpdateDescriptorSets(device_,1,&write,0,nullptr);
        if(material)write_environment_binding(device_,resources->set,{resources->uniform,environment_offset,sizeof(EnvironmentUniform)},material->environment.descriptors());
        struct Push {glm::mat4 model;glm::vec4 base,material;};
        using Vertex=editor::preview::ModelPreviewVertex;
        VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(Push)};
        const auto size=found->second.size;VkViewport viewport{0,0,float(size),float(size),0,1};VkRect2D scissor{{0,0},{size,size}};
        const unsigned variant=material?unsigned(material->blend)+2u*unsigned(material->double_sided):0u;
        if(material && material_pipelines_.contains(variant)) {
            resources->layout=material_pipelines_.at(variant)->layout;resources->pipeline=material_pipelines_.at(variant)->pipeline;resources->owns_pipeline=false;
        } else {
        std::array<VkDescriptorSetLayout,2> sets{resources->descriptors,material?material->texture_layout:VK_NULL_HANDLE};
        VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};layout.setLayoutCount=material?2:1;layout.pSetLayouts=sets.data();
        layout.pushConstantRangeCount=1;layout.pPushConstantRanges=&push;
        check_vk(vkCreatePipelineLayout(device_,&layout,nullptr,&resources->layout),"Preview pipeline layout");
        auto shader=[&](auto words,VkShaderModule& output){VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
            info.codeSize=words.size_bytes();info.pCode=words.data();check_vk(vkCreateShaderModule(device_,&info,nullptr,&output),"Preview shader");};
        shader(vertex_spirv,vs);shader(fragment_spirv,fs);
        std::array<VkPipelineShaderStageCreateInfo,2> stages{};
        stages[0]={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_VERTEX_BIT,vs,"main",nullptr};
        stages[1]={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_FRAGMENT_BIT,fs,"main",nullptr};
        VkVertexInputBindingDescription vertex_binding{0,sizeof(Vertex),VK_VERTEX_INPUT_RATE_VERTEX};
        std::array<VkVertexInputAttributeDescription,3> attributes{{{0,0,VK_FORMAT_R32G32B32_SFLOAT,offsetof(Vertex,position)},
            {1,0,VK_FORMAT_R32G32B32_SFLOAT,offsetof(Vertex,normal)},{2,0,VK_FORMAT_R32G32_SFLOAT,offsetof(Vertex,uv)}}};
        VkPipelineVertexInputStateCreateInfo vertex_input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        vertex_input.vertexBindingDescriptionCount=1;vertex_input.pVertexBindingDescriptions=&vertex_binding;
        vertex_input.vertexAttributeDescriptionCount=material?3:2;vertex_input.pVertexAttributeDescriptions=attributes.data();
        VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};assembly.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport_info{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};viewport_info.viewportCount=1;viewport_info.pViewports=&viewport;
        viewport_info.scissorCount=1;viewport_info.pScissors=&scissor;
        VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};raster.polygonMode=VK_POLYGON_MODE_FILL;
        raster.cullMode=VK_CULL_MODE_NONE;raster.frontFace=VK_FRONT_FACE_COUNTER_CLOCKWISE;raster.lineWidth=1;
        if(material && !material->double_sided)raster.cullMode=VK_CULL_MODE_BACK_BIT;
        VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};samples.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};depth.depthTestEnable=depth.depthWriteEnable=VK_TRUE;depth.depthCompareOp=VK_COMPARE_OP_LESS_OR_EQUAL;
        VkPipelineColorBlendAttachmentState blend{};blend.colorWriteMask=15;
        if(material && material->blend){
            depth.depthWriteEnable=VK_FALSE;blend.blendEnable=VK_TRUE;
            blend.srcColorBlendFactor=VK_BLEND_FACTOR_SRC_ALPHA;blend.dstColorBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;blend.colorBlendOp=VK_BLEND_OP_ADD;
            blend.srcAlphaBlendFactor=VK_BLEND_FACTOR_ONE;blend.dstAlphaBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;blend.alphaBlendOp=VK_BLEND_OP_ADD;
        }
        VkPipelineColorBlendStateCreateInfo blending{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};blending.attachmentCount=1;blending.pAttachments=&blend;
        VkGraphicsPipelineCreateInfo pipeline{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};pipeline.stageCount=2;pipeline.pStages=stages.data();
        pipeline.pVertexInputState=&vertex_input;pipeline.pInputAssemblyState=&assembly;pipeline.pViewportState=&viewport_info;
        pipeline.pRasterizationState=&raster;pipeline.pMultisampleState=&samples;pipeline.pDepthStencilState=&depth;pipeline.pColorBlendState=&blending;
        pipeline.layout=resources->layout;pipeline.renderPass=material?resources->hdr.render_pass:found->second.render_pass;
        const VkDynamicState dynamic_states[]{VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};dynamic.dynamicStateCount=2;dynamic.pDynamicStates=dynamic_states;
        if(material)pipeline.pDynamicState=&dynamic;
        check_vk(vkCreateGraphicsPipelines(device_,VK_NULL_HANDLE,1,&pipeline,nullptr,&resources->pipeline),"Preview graphics pipeline");
        vkDestroyShaderModule(device_,vs,nullptr);vs={};vkDestroyShaderModule(device_,fs,nullptr);fs={};
        if(material){auto cached=std::make_unique<MaterialPipeline>();cached->device=device_;cached->layout=resources->layout;cached->pipeline=resources->pipeline;
            material_pipelines_.emplace(variant,std::move(cached));resources->owns_pipeline=false;}
        }
        // All validation/allocation has succeeded before recording any render commands.
        std::array<VkClearValue,2> clear{};clear[0].color={{0.06f,0.07f,0.09f,1.f}};clear[1].depthStencil={1.f,0};
        VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};begin.renderPass=material?resources->hdr.render_pass:found->second.render_pass;
        begin.framebuffer=material?resources->hdr.framebuffer:found->second.framebuffer;begin.renderArea=scissor;begin.clearValueCount=2;begin.pClearValues=clear.data();
        submission_sessions_.emplace(handle.id,gpu_session_id);
        auto* gpu=resources.get();model_resources_.emplace(handle.id,std::move(resources));geometry_bytes_+=admitted_bytes;
        material_hdr_bytes_+=gpu->hdr_bytes;
        vkCmdBeginRenderPass(command,&begin,VK_SUBPASS_CONTENTS_INLINE);
        vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_GRAPHICS,gpu->pipeline);
        vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_GRAPHICS,gpu->layout,0,1,&gpu->set,0,nullptr);
        if(material){vkCmdSetViewport(command,0,1,&viewport);vkCmdSetScissor(command,0,1,&scissor);
            vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_GRAPHICS,gpu->layout,1,1,&material->texture_set,0,nullptr);}
        VkDeviceSize vertex_offset=0,index_offset=0;
        for(const auto& draw:payload.draws){
            vkCmdBindVertexBuffers(command,0,1,&gpu->vertex,&vertex_offset);
            vkCmdBindIndexBuffer(command,gpu->index,index_offset,VK_INDEX_TYPE_UINT32);
            Push constants{draw.transform,draw.material_missing?glm::vec4(0.7f,0.7f,0.7f,1.f):draw.base_color,
                glm::vec4(draw.material_missing?0.f:draw.metallic,draw.material_missing?0.5f:draw.roughness,0.f,0.f)};
            if(material)constants.material=material->factors;
            vkCmdPushConstants(command,gpu->layout,push.stageFlags,0,sizeof(constants),&constants);
            vkCmdDrawIndexed(command,uint32_t(draw.indices.size()),1,0,0,0);
            vertex_offset+=draw.vertices.size()*sizeof(Vertex);index_offset+=draw.indices.size()*4;
            ++report.indexed_draw_count;report.triangle_count+=draw.indices.size()/3;
        }
        vkCmdEndRenderPass(command);gpu->allow_destroy=false;
        if(material)material_display_->record_source(command,found->second.render_pass,found->second.framebuffer,
            {size,size},gpu->hdr.descriptor_set,{sentwin::editor::preview::material_preview_tone_mapping,sentwin::editor::preview::material_preview_exposure_ev});
        report.recorded=true;report.submission_serial=serial;mark_used(handle,serial);
        return {};
    } catch(const std::exception& error){
        if(vs)vkDestroyShaderModule(device_,vs,nullptr);if(fs)vkDestroyShaderModule(device_,fs,nullptr);
        return {PreviewRenderStatus::CreationFailed,error.what()};
    }
}

PreviewRenderResult VulkanAssetPreviewRenderer::completed_output(editor::preview::AssetPreviewHandle handle,
    uint64_t completed,PreviewGpuOutput& output) {
    output={};const auto found=targets_.find(handle.id);const auto model=model_resources_.find(handle.id);
    if(handle.generation!=1 || found==targets_.end() || model==model_resources_.end())
        return {PreviewRenderStatus::ResourceNotResident,"No recorded output for this handle."};
    if(completed<model->second->submission)return {PreviewRenderStatus::ResourceNotResident,"Preview GPU submission is not complete."};
    model->second->allow_destroy=true; // These buffers/pipeline are used only by the completed render.
    if(model->second->hdr.valid()) {
        material_hdr_bytes_-=model->second->hdr_bytes;model->second->hdr_bytes=0;
        backend_->destroy(device_,model->second->hdr);
    }
    const auto& target=found->second;
    output={handle,target.descriptor_set,target.descriptor,target.size,false,true,target.color_image};return {};
}

PreviewRenderResult VulkanAssetPreviewRenderer::initialize(
    VkPhysicalDevice physical_device, VkDevice device) {
    if (initialized_) return {PreviewRenderStatus::NoChange, {}};
    if (!physical_device || !device)
        return {PreviewRenderStatus::NotInitialized,
            "Preview renderer requires a valid Vulkan device"};
    physical_device_ = physical_device;
    device_ = device;
    initialized_ = true;
    return {};
}

PreviewRenderResult VulkanAssetPreviewRenderer::acquire(
    std::uint32_t requested_size, bool realtime, PreviewGpuOutput& output) {
    if (!initialized_)
        return {PreviewRenderStatus::NotInitialized, "Not initialized"};
    const std::uint32_t size = normalize_preview_size(requested_size);
    if (!size)
        return {PreviewRenderStatus::InvalidSize,
            "Preview size must be in the range 1..512"};
    const std::size_t target_bytes = static_cast<std::size_t>(size) * size * 8u;
    if(target_bytes>budget_.maximum_gpu_image_bytes)return {PreviewRenderStatus::BudgetExceeded,"Preview target exceeds the image budget."};
    // Only completed, pooled targets are eligible. A change of requested size
    // must not get stuck behind unused targets of another size at the ceiling.
    for(unsigned evictions=0;evictions<32 && available_[size].empty() &&
        statistics().gpu_image_bytes+target_bytes>budget_.maximum_gpu_image_bytes;++evictions) {
        auto victim=std::find_if(available_.begin(),available_.end(),[](const auto& bucket){return !bucket.second.empty();});
        if(victim==available_.end())break;
        backend_->destroy(device_,victim->second.back());victim->second.pop_back();++evicted_;
    }
    if (statistics().gpu_image_bytes + target_bytes >
            budget_.maximum_gpu_image_bytes && available_[size].empty())
        return {PreviewRenderStatus::BudgetExceeded,
            "Preview GPU image budget is exhausted"};
    PreviewRenderTarget target;
    PreviewRenderResult created;
    auto& available = available_[size];
    if (!available.empty()) {
        target = std::move(available.back());
        available.pop_back();
        created.status = PreviewRenderStatus::NoChange;
    } else {
        created = backend_->create(physical_device_, device_, size, target);
        if (!created.success()) return created;
    }
    target.handle_id = next_handle_id_++;
    const auto id = target.handle_id;
    targets_.emplace(id, std::move(target));
    const auto& stored = targets_.at(id);
    output = {{id, 1}, stored.descriptor_set, stored.descriptor, size, realtime,false,stored.color_image};
    return created;
}

void VulkanAssetPreviewRenderer::begin_frame() noexcept {
    upload_bytes_this_frame_ = 0;
    renders_this_frame_ = 0;
    upload_ms_ = 0.0;
    render_ms_ = 0.0;
}

bool VulkanAssetPreviewRenderer::reserve_gpu_work(
    std::size_t upload_bytes,
    std::size_t offscreen_render_count) noexcept {
    if (upload_bytes_this_frame_ > budget_.maximum_upload_bytes_per_frame ||
        upload_bytes > budget_.maximum_upload_bytes_per_frame-upload_bytes_this_frame_ ||
        renders_this_frame_ > budget_.maximum_offscreen_renders_per_frame ||
        offscreen_render_count > budget_.maximum_offscreen_renders_per_frame-renders_this_frame_)
        return false;
    upload_bytes_this_frame_ += upload_bytes;
    renders_this_frame_ += offscreen_render_count;
    return true;
}

void VulkanAssetPreviewRenderer::record_gpu_work(
    double upload_ms, double render_ms) noexcept {
    upload_ms_ += std::max(0.0, upload_ms);
    render_ms_ += std::max(0.0, render_ms);
}

VulkanAssetPreviewStatistics
VulkanAssetPreviewRenderer::statistics() const noexcept {
    VulkanAssetPreviewStatistics result;
    const auto add = [&](const PreviewRenderTarget& target) {
        result.gpu_image_bytes +=
            static_cast<std::size_t>(target.size) * target.size * 8u;
    };
    for (const auto& [id, target] : targets_) add(target);
    for (const auto& retired : retired_) add(retired.target);
    for (const auto& [size, targets] : available_)
        for (const auto& target : targets) add(target);
    result.in_flight = targets_.size() + retired_.size();
    result.evicted = evicted_;
    result.upload_ms = upload_ms_;
    result.render_ms = render_ms_;
    result.gpu_geometry_bytes=geometry_bytes_;
    result.gpu_image_bytes+=material_hdr_bytes_;
    result.full_geometry_validations=full_geometry_validations_;
    return result;
}

void VulkanAssetPreviewRenderer::mark_used(
    editor::preview::AssetPreviewHandle handle, std::uint64_t serial) {
    const auto found = targets_.find(handle.id);
    if (found != targets_.end())
        found->second.last_use_serial = std::max(
            found->second.last_use_serial, serial);
}

bool VulkanAssetPreviewRenderer::retire(
    editor::preview::AssetPreviewHandle handle, std::uint64_t serial) {
    const auto found = targets_.find(handle.id);
    if (found == targets_.end()) return false;
    serial = std::max(serial, found->second.last_use_serial);
    retired_.push_back({std::move(found->second), serial});
    targets_.erase(found);
    return true;
}

std::size_t VulkanAssetPreviewRenderer::collect_retired(
    std::uint64_t completed_serial) {
    std::size_t count = 0;
    for (auto it = retired_.begin(); it != retired_.end() && count < 32;) {
        if (it->retire_after_serial > completed_serial) { ++it; continue; }
        it->target.last_use_serial = 0;
        const auto model=model_resources_.find(it->target.handle_id);
        if(model!=model_resources_.end()) {model->second->allow_destroy=true;geometry_bytes_-=model->second->geometry_bytes;material_hdr_bytes_-=model->second->hdr_bytes;}
        model_resources_.erase(it->target.handle_id);
        submission_sessions_.erase(it->target.handle_id);
        available_[it->target.size].push_back(std::move(it->target));
        it = retired_.erase(it);
        ++count;
    }
    size_t destroyed_targets=0;
    while (destroyed_targets<32 && statistics().gpu_image_bytes > budget_.maximum_gpu_image_bytes) {
        auto bucket = std::find_if(available_.begin(), available_.end(),
            [](const auto& entry) { return !entry.second.empty(); });
        if (bucket == available_.end()) break;
        backend_->destroy(device_, bucket->second.back());
        bucket->second.pop_back();
        ++evicted_;
        ++destroyed_targets;
        if (bucket->second.empty()) available_.erase(bucket);
    }
    return count;
}

void VulkanAssetPreviewRenderer::shutdown(bool device_idle) {
    if (!backend_) return;
    for (auto& [id, target] : targets_) {
        if (device_idle) backend_->destroy(device_, target);
        else retired_.push_back({std::move(target), target.last_use_serial});
    }
    targets_.clear();
    if (device_idle) {
        for(auto& [id,model]:model_resources_)model->allow_destroy=true;
        model_resources_.clear();
        geometry_bytes_=0;
        material_hdr_bytes_=0;
        if(material_display_)material_display_->cleanup();
        material_display_.reset();
        material_pipelines_.clear();
        submission_sessions_.clear();
        for (auto& retired : retired_) backend_->destroy(device_, retired.target);
        retired_.clear();
        for (auto& [size, targets] : available_)
            for (auto& target : targets) backend_->destroy(device_, target);
        available_.clear();
    }
    initialized_ = false;
    physical_device_ = VK_NULL_HANDLE;
    if (device_idle) device_ = VK_NULL_HANDLE;
}

} // namespace sentwin::rhi::vulkan::preview
