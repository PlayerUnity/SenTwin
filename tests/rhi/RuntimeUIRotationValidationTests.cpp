#include "rhi/vulkan/ui/RuntimeUIRenderPass.h"
#include "VulkanBufferUtils.h"
#include "core/Log.h"
#include <iostream>
#include <cstring>
#include <algorithm>
#include <stdexcept>
using namespace nexus::runtime::ui;
struct RuntimeUIRenderPassTestFixture {
    static void bind(VulkanContext& c,VkPhysicalDevice p,VkDevice d) { c.physical_device_=p; c.device_=d; }
};
namespace {
int errors=0,loader_errors=0;
VKAPI_ATTR VkBool32 VKAPI_CALL message(VkDebugUtilsMessageSeverityFlagBitsEXT severity,VkDebugUtilsMessageTypeFlagsEXT type,
    const VkDebugUtilsMessengerCallbackDataEXT* data,void*) {
    if(severity&VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        if(type&VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT) ++errors; else ++loader_errors;
        std::cerr<<data->pMessage<<'\n';
    } return VK_FALSE;
}
void require(VkResult r) { if(r!=VK_SUCCESS)throw std::runtime_error("Vulkan failure "+std::to_string(r)); }
void check(bool value) { if(!value)throw std::runtime_error("UI GPU rotation assertion failed"); }
}
int main() try {
    uint32_t count=0;require(vkEnumerateInstanceLayerProperties(&count,nullptr));std::vector<VkLayerProperties> layers(count);
    require(vkEnumerateInstanceLayerProperties(&count,layers.data()));const char* layer="VK_LAYER_KHRONOS_validation";
    if(std::none_of(layers.begin(),layers.end(),[&](auto& l){return std::strcmp(l.layerName,layer)==0;}))return 77;
    VkApplicationInfo application{VK_STRUCTURE_TYPE_APPLICATION_INFO};application.apiVersion=VK_API_VERSION_1_1;
    VkDebugUtilsMessengerCreateInfoEXT debug{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    debug.messageSeverity=VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    debug.messageType=VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT|VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT;debug.pfnUserCallback=message;
    auto synchronization=VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
    VkValidationFeaturesEXT features{VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT};features.enabledValidationFeatureCount=1;
    features.pEnabledValidationFeatures=&synchronization;features.pNext=&debug;
    const char* extensions[]={VK_EXT_DEBUG_UTILS_EXTENSION_NAME,VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME};
    VkInstanceCreateInfo instance_info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};instance_info.pApplicationInfo=&application;
    instance_info.enabledLayerCount=1;instance_info.ppEnabledLayerNames=&layer;instance_info.enabledExtensionCount=2;
    instance_info.ppEnabledExtensionNames=extensions;instance_info.pNext=&features;
    VkInstance instance{};require(vkCreateInstance(&instance_info,nullptr,&instance));
    auto create=reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance,"vkCreateDebugUtilsMessengerEXT"));
    auto destroy=reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance,"vkDestroyDebugUtilsMessengerEXT"));
    VkDebugUtilsMessengerEXT messenger{};require(create(instance,&debug,nullptr,&messenger));
    require(vkEnumeratePhysicalDevices(instance,&count,nullptr));if(!count){destroy(instance,messenger,nullptr);vkDestroyInstance(instance,nullptr);return 77;}
    std::vector<VkPhysicalDevice> devices(count);require(vkEnumeratePhysicalDevices(instance,&count,devices.data()));auto physical=devices[0];
    vkGetPhysicalDeviceQueueFamilyProperties(physical,&count,nullptr);std::vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(physical,&count,families.data());uint32_t family=0;
    while(family<count && !(families[family].queueFlags&VK_QUEUE_GRAPHICS_BIT))++family;check(family<count);
    float priority=1;VkDeviceQueueCreateInfo queue_info{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};queue_info.queueFamilyIndex=family;
    queue_info.queueCount=1;queue_info.pQueuePriorities=&priority;VkDeviceCreateInfo device_info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    device_info.queueCreateInfoCount=1;device_info.pQueueCreateInfos=&queue_info;VkDevice device{};require(vkCreateDevice(physical,&device_info,nullptr,&device));
    VkQueue queue{};vkGetDeviceQueue(device,family,0,&queue);VkCommandPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};pool_info.queueFamilyIndex=family;
    VkCommandPool pool{};require(vkCreateCommandPool(device,&pool_info,nullptr,&pool));
    VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};allocate.commandPool=pool;
    allocate.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;allocate.commandBufferCount=1;VkCommandBuffer command{};require(vkAllocateCommandBuffers(device,&allocate,&command));

    Log::init(std::filesystem::absolute("ui-rotation-validation-logs"),"RuntimeUIRotationValidation");
    VulkanContext context; RuntimeUIRenderPassTestFixture::bind(context,physical,device);
    VulkanOffscreenRenderTarget target; target.init(&context,128,128,true);
    VulkanOffscreenRenderTarget white; white.init(&context,8,8);
    VkDescriptorSetLayoutBinding binding{}; binding.binding=0;binding.descriptorCount=1;
    binding.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;binding.stageFlags=VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};li.bindingCount=1;li.pBindings=&binding;
    VkDescriptorSetLayout texture_layout{};require(vkCreateDescriptorSetLayout(device,&li,nullptr,&texture_layout));
    VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1};
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};pi.maxSets=1;pi.poolSizeCount=1;pi.pPoolSizes=&ps;
    VkDescriptorPool descriptors{};require(vkCreateDescriptorPool(device,&pi,nullptr,&descriptors));
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};ai.descriptorPool=descriptors;ai.descriptorSetCount=1;ai.pSetLayouts=&texture_layout;
    VkDescriptorSet texture{};require(vkAllocateDescriptorSets(device,&ai,&texture));
    VkDescriptorImageInfo image_info{white.sampler(),white.color_image_view(),VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};write.dstSet=texture;write.descriptorCount=1;
    write.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;write.pImageInfo=&image_info;vkUpdateDescriptorSets(device,1,&write,0,nullptr);
    nexus::rhi::vulkan::RuntimeUIRenderPass renderer; std::string error;
    check(renderer.initialize(physical,device,target.load_render_pass(),PREVIEW_SHADER_DIR,&error,texture_layout));
    const auto font=RuntimeFontFace::load(std::filesystem::path(UI_TEST_FONT_ROOT)/"Inter-Regular.otf");check(bool(font));
    RuntimeGlyphAtlas atlas(font,nullptr); const auto glyph=atlas.request(U'A',32);
    VkBuffer readback{}; VkDeviceMemory pixels{};
    create_vulkan_buffer(physical,device,128*128*4,VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,readback,pixels);
    for(int mode=0;mode<3;++mode) for(float angle:{0.f,90.f,37.f}) {
        require(vkResetCommandPool(device,pool,0));
        VkCommandBufferBeginInfo start{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};require(vkBeginCommandBuffer(command,&start));
        VkClearValue clear[2]{};clear[1].depthStencil.depth=1;
        VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        begin.renderPass=target.render_pass();begin.framebuffer=target.framebuffer();begin.renderArea.extent=target.extent();
        begin.clearValueCount=2;begin.pClearValues=clear;
        vkCmdBeginRenderPass(command,&begin,VK_SUBPASS_CONTENTS_INLINE);vkCmdEndRenderPass(command);
        VkClearValue white_clear[2]{};white_clear[0].color={{1,1,1,1}};white_clear[1].depthStencil.depth=1;
        begin.renderPass=white.render_pass();begin.framebuffer=white.framebuffer();begin.renderArea.extent=white.extent();begin.pClearValues=white_clear;
        vkCmdBeginRenderPass(command,&begin,VK_SUBPASS_CONTENTS_INLINE);vkCmdEndRenderPass(command);
        UIDrawCommand image; image.game_object_id=GameObjectId::from_string("rotated");
        image.screen_rect={{24,44},{80,40}};image.color={1,0,0,1};image.transform=ui_rotation(angle,{64,64});
        const auto corners=ui_corners(image.screen_rect,image.transform);
        image.clip_polygon.assign(corners.begin(),corners.end());image.clip_rect=ui_polygon_bounds(corners);
        const std::array draws{nexus::rhi::vulkan::RuntimeUIImageDraw{image,mode==1?texture:VK_NULL_HANDLE}};
        UiTextGlyphDraw text; text.glyph=glyph;text.screen_rect={{48,48},{static_cast<float>(glyph.metrics.width),static_cast<float>(glyph.metrics.height)}};
        text.color={1,0,0,1};text.transform=image.transform;text.clip_rect={{0,0},{128,128}};
        const auto viewport_polygon=ui_corners(text.clip_rect);text.clip_polygon.assign(viewport_polygon.begin(),viewport_polygon.end());
        const std::array texts{text};
        check(mode==2 ? renderer.record(command,target,{},texts,&atlas,0,1)>=2 : renderer.record(command,target,draws)>=2);
        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        barrier.image=target.color_image();barrier.oldLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        barrier.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
        barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&barrier);
        VkBufferImageCopy copy{};copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.imageExtent={128,128,1};
        vkCmdCopyImageToBuffer(command,target.color_image(),VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readback,1,&copy);
        VkBufferMemoryBarrier host{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};host.buffer=readback;host.size=VK_WHOLE_SIZE;
        host.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        host.srcQueueFamilyIndex=host.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&host,0,nullptr);
        require(vkEndCommandBuffer(command));
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};VkFence fence{};require(vkCreateFence(device,&fi,nullptr,&fence));
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&command;
        require(vkQueueSubmit(queue,1,&submit,fence));require(vkWaitForFences(device,1,&fence,VK_TRUE,10000000000ull));
        void* mapped{};require(vkMapMemory(device,pixels,0,VK_WHOLE_SIZE,0,&mapped));
        auto data=static_cast<const unsigned char*>(mapped);unsigned red=0,mismatches=0;
        const auto page=atlas.snapshot_page(glyph.page);
        for(int y=0;y<128;++y)for(int x=0;x<128;++x){
            const auto local=image.transform.inverse({x+.5f,y+.5f});
            const bool boundary=std::abs(local.x-24)<1 || std::abs(local.x-104)<1 || std::abs(local.y-44)<1 || std::abs(local.y-84)<1;
            const bool expected=local.x>=24 && local.x<104 && local.y>=44 && local.y<84;
            const bool actual=data[(y*128+x)*4]>200;red+=actual;
            if(mode!=2) { if(!boundary && actual!=expected)++mismatches; }
            else {
                float coverage=0;
                if(local.x>=text.screen_rect.min.x && local.y>=text.screen_rect.min.y &&
                    local.x<text.screen_rect.min.x+text.screen_rect.size.x && local.y<text.screen_rect.min.y+text.screen_rect.size.y) {
                    const float tx=local.x-text.screen_rect.min.x+glyph.x-.5f,ty=local.y-text.screen_rect.min.y+glyph.y-.5f;
                    const int ix=static_cast<int>(std::floor(tx)),iy=static_cast<int>(std::floor(ty));
                    const float fx=tx-ix,fy=ty-iy;
                    const auto sample=[&](int sx,int sy){return page.pixels[std::clamp(sy,0,int(page.height)-1)*page.width+std::clamp(sx,0,int(page.width)-1)];};
                    coverage=(sample(ix,iy)*(1-fx)+sample(ix+1,iy)*fx)*(1-fy)+(sample(ix,iy+1)*(1-fx)+sample(ix+1,iy+1)*fx)*fy;
                }
                if(std::abs(coverage-200)>5 && actual!=(coverage>200))++mismatches;
            }
        }
        vkUnmapMemory(device,pixels);vkDestroyFence(device,fence,nullptr);
        std::cout<<"Mode="<<mode<<" Angle="<<angle<<" GPU red pixels="<<red<<" interior mismatch="<<mismatches<<'\n';
        check(mode==2 ? red>20 && red<1000 && mismatches==0 : red>3100 && red<3300 && mismatches==0);
    }
    renderer.cleanup();vkDestroyDescriptorPool(device,descriptors,nullptr);vkDestroyDescriptorSetLayout(device,texture_layout,nullptr);
    white.cleanup();target.cleanup();vkDestroyBuffer(device,readback,nullptr);vkFreeMemory(device,pixels,nullptr);
    vkDestroyCommandPool(device,pool,nullptr);vkDestroyDevice(device,nullptr);
    destroy(instance,messenger,nullptr);vkDestroyInstance(instance,nullptr);Log::shutdown();
    std::cout<<"Validation errors="<<errors<<" environment loader errors="<<loader_errors<<'\n';return errors?1:0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
