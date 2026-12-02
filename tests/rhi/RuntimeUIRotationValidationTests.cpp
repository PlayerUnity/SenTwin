#include "rhi/vulkan/ui/RuntimeUIRenderPass.h"
#include "VulkanBufferUtils.h"
#include "core/Log.h"
#include <iostream>
#include <cstring>
#include <algorithm>
#include <stdexcept>
using namespace sentwin::runtime::ui;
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
int main(int argc,char** argv) try {
    bool world_mode=false;
    std::filesystem::path shader_root=PREVIEW_SHADER_DIR,font_root=UI_TEST_FONT_ROOT;
    for(int i=1;i<argc;++i) {
        const std::string_view argument=argv[i];
        if(argument=="--world")world_mode=true;
        else if(argument=="--shader-root"&&i+1<argc)shader_root=argv[++i];
        else if(argument=="--font-root"&&i+1<argc)font_root=argv[++i];
        else throw std::runtime_error("Unknown or incomplete UI validation argument");
    }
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
    pool_info.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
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
    sentwin::rhi::vulkan::RuntimeUIRenderPass renderer; std::string error;
    check(renderer.initialize(physical,device,target.load_render_pass(),shader_root,&error,texture_layout,{world_mode}));
    check(renderer.options().world_space==world_mode && renderer.options().samples==target.sample_count());
    const auto font=RuntimeFontFace::load(font_root/"Inter-Regular.otf");check(bool(font));
    RuntimeGlyphAtlas atlas(font,nullptr); const auto glyph=atlas.request(U'A',32);
    VkBuffer readback{}; VkDeviceMemory pixels{};
    create_vulkan_buffer(physical,device,128*128*4,VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,readback,pixels);
    const auto canvas_id=GameObjectId::from_string("world-canvas");
    glm::mat4 world_clip(1);
    world_clip[0][0]=2.f/128;world_clip[1][1]=2.f/128;
    world_clip[3][0]=-1;world_clip[3][1]=-1;
    world_clip[0][3]=.003f;world_clip[3][3]=.808f;
    world_clip[0][2]=.5f*world_clip[0][3];world_clip[3][2]=.5f*world_clip[3][3];
    const glm::mat3 homography({world_clip[0][0],world_clip[0][1],world_clip[0][3]},
        {world_clip[1][0],world_clip[1][1],world_clip[1][3]},
        {world_clip[3][0],world_clip[3][1],world_clip[3][3]});
    const auto inverse_h=glm::inverse(homography);
    const auto far_canvas=GameObjectId::from_string("world-far-canvas");
    auto far_clip=world_clip;far_clip[0][2]=.75f*far_clip[0][3];far_clip[3][2]=.75f*far_clip[3][3];
    const std::array world_canvases{sentwin::rhi::vulkan::RuntimeUIWorldCanvasDraw{canvas_id,world_clip,1},
        sentwin::rhi::vulkan::RuntimeUIWorldCanvasDraw{far_canvas,far_clip,2}};
    const std::span<const sentwin::rhi::vulkan::RuntimeUIWorldCanvasDraw> canvas_draws=world_mode ?
        std::span<const sentwin::rhi::vulkan::RuntimeUIWorldCanvasDraw>(world_canvases) :
        std::span<const sentwin::rhi::vulkan::RuntimeUIWorldCanvasDraw>();
    std::uint32_t frame_sequence=0;
    for(int occlusion=0;occlusion<(world_mode?2:1);++occlusion)
    for(int mode=0;mode<5;++mode) for(float angle:{0.f,90.f,37.f}) {
        const auto frame_slot=world_mode ? frame_sequence++ % kMaxFramesInFlight : 0;
        require(vkResetCommandPool(device,pool,0));
        VkCommandBufferBeginInfo start{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};require(vkBeginCommandBuffer(command,&start));
        VkClearValue clear[2]{};clear[1].depthStencil.depth=1;
        VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        begin.renderPass=target.render_pass();begin.framebuffer=target.framebuffer();begin.renderArea.extent=target.extent();
        begin.clearValueCount=2;begin.pClearValues=clear;
        vkCmdBeginRenderPass(command,&begin,VK_SUBPASS_CONTENTS_INLINE);
        if(occlusion) {
            VkClearAttachment opaque_depth{};opaque_depth.aspectMask=VK_IMAGE_ASPECT_DEPTH_BIT;
            opaque_depth.clearValue.depthStencil.depth=.25f;
            VkClearRect opaque_rect{{{0,0},{64,128}},0,1};
            vkCmdClearAttachments(command,1,&opaque_depth,1,&opaque_rect);
        }
        vkCmdEndRenderPass(command);
        VkClearValue white_clear[2]{};white_clear[0].color={{1,1,1,1}};white_clear[1].depthStencil.depth=1;
        begin.renderPass=white.render_pass();begin.framebuffer=white.framebuffer();begin.renderArea.extent=white.extent();begin.pClearValues=white_clear;
        vkCmdBeginRenderPass(command,&begin,VK_SUBPASS_CONTENTS_INLINE);vkCmdEndRenderPass(command);
        UIDrawCommand image; image.game_object_id=GameObjectId::from_string("rotated");
        image.canvas_id=canvas_id;
        image.screen_rect={{24,44},{80,40}};image.color={1,0,0,1};image.transform=ui_rotation(angle,{64,64});
        const auto corners=ui_corners(image.screen_rect,image.transform);
        image.clip_polygon.assign(corners.begin(),corners.end());image.clip_rect=ui_polygon_bounds(corners);
        const std::array draws{sentwin::rhi::vulkan::RuntimeUIImageDraw{image,mode==1?texture:VK_NULL_HANDLE}};
        UiTextGlyphDraw text; text.glyph=glyph;text.screen_rect={{48,48},{static_cast<float>(glyph.metrics.width),static_cast<float>(glyph.metrics.height)}};
        text.canvas_id=canvas_id;
        text.color={1,0,0,1};text.transform=image.transform;text.clip_rect={{0,0},{128,128}};
        const auto viewport_polygon=ui_corners(text.clip_rect);text.clip_polygon.assign(viewport_polygon.begin(),viewport_polygon.end());
        if(mode>=3) { text.solid=true; text.glyph={}; text.screen_rect=image.screen_rect; }
        if(mode==4) text.color={1,0,0,0.5f};
        if(world_mode && mode==4) {
            // Explicit higher sorting layer draws a farther red decoration over
            // nearer blue. Purple proves UI did not write .5 into scene depth.
            text.canvas_id=far_canvas;text.canvas_sort_order=1;
        }
        const std::array texts{text};
        auto selection_background=draws;
        if(mode==4)selection_background[0].command.color={0,0,1,1};
        check(mode==4 ? renderer.record(command,target,selection_background,texts,&atlas,frame_slot,1,canvas_draws)>=4 :
            mode>=2 ? renderer.record(command,target,{},texts,&atlas,frame_slot,1,canvas_draws)>=2 :
            renderer.record(command,target,draws,{},nullptr,frame_slot,1,canvas_draws)>=2);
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
            UiVec2 point{x+.5f,y+.5f};
            if(world_mode) {
                const auto p=inverse_h*glm::vec3(point.x/128*2-1,point.y/128*2-1,1);
                point={p.x/p.z,p.y/p.z};
            }
            const auto local=image.transform.inverse(point);
            const bool boundary=std::abs(local.x-24)<1 || std::abs(local.x-104)<1 || std::abs(local.y-44)<1 || std::abs(local.y-84)<1;
            const bool expected=local.x>=24 && local.x<104 && local.y>=44 && local.y<84 && (!occlusion || x>=64);
            const bool actual=mode==4 ? data[(y*128+x)*4]>110 && data[(y*128+x)*4]<145 &&
                data[(y*128+x)*4+2]>110 && data[(y*128+x)*4+2]<145 : data[(y*128+x)*4]>200;
            red+=actual;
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
                if(occlusion&&x<64)coverage=0;
                if(std::abs(coverage-200)>5 && actual!=(coverage>200))++mismatches;
            }
        }
        vkUnmapMemory(device,pixels);vkDestroyFence(device,fence,nullptr);
        std::cout<<"Mode="<<mode<<" Angle="<<angle<<" GPU red pixels="<<red<<" interior mismatch="<<mismatches<<'\n';
        // A depth occluder may hide all but a couple of antialiased glyph pixels.
        // The CPU coverage comparison, not a fixed minimum area, is authoritative.
        check(world_mode ? (mode==2 ? (occlusion || red>5) && red<1200 : red>800 && red<5000) && mismatches==0 :
            mode==2 ? red>20 && red<1000 && mismatches==0 : red>3100 && red<3300 && mismatches==0);
    }
    if(world_mode) {
        // Two independent World views plus Overlay, actual submitted frames in
        // flight. Only wait the slot being reused, just like the owning renderer.
        // Test target/readback setup is outside the measured UI resource budget.
        using sentwin::rhi::vulkan::RuntimeUIRenderPass;
        RuntimeUIRenderPass second_view,overlay;
        check(second_view.initialize(physical,device,target.load_render_pass(),shader_root,&error,texture_layout,{true}));
        check(overlay.initialize(physical,device,target.load_render_pass(),shader_root,&error,texture_layout));
        std::array<VulkanOffscreenRenderTarget,kMaxFramesInFlight> scene_targets,game_targets;
        std::array<VkCommandBuffer,kMaxFramesInFlight> queued{};
        std::array<VkFence,kMaxFramesInFlight> fences{};
        auto queued_allocate=allocate;queued_allocate.commandBufferCount=kMaxFramesInFlight;
        require(vkAllocateCommandBuffers(device,&queued_allocate,queued.data()));
        for(std::size_t slot=0;slot<kMaxFramesInFlight;++slot) {
            scene_targets[slot].init(&context,128,128,true);game_targets[slot].init(&context,64,96,true);
            VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};fi.flags=VK_FENCE_CREATE_SIGNALED_BIT;
            require(vkCreateFence(device,&fi,nullptr,&fences[slot]));
        }
        UiTextGlyphDraw stable;stable.canvas_id=canvas_id;stable.game_object_id=GameObjectId("stable-label");
        stable.glyph=glyph;stable.screen_rect={{48,48},{float(glyph.metrics.width),float(glyph.metrics.height)}};
        stable.clip_rect={{0,0},{128,128}};stable.color={1,1,1,1};
        const std::array stable_text{stable};
        unsigned submitted=0;
        const auto run=[&](unsigned frames) {
            for(unsigned i=0;i<frames;++i,++submitted) {
                const auto slot=submitted%kMaxFramesInFlight;
                require(vkWaitForFences(device,1,&fences[slot],VK_TRUE,10000000000ull));
                require(vkResetFences(device,1,&fences[slot]));require(vkResetCommandBuffer(queued[slot],0));
                VkCommandBufferBeginInfo start{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};require(vkBeginCommandBuffer(queued[slot],&start));
                for(int view=0;view<2;++view) {
                    auto& output=view?game_targets[slot]:scene_targets[slot];
                    VkClearValue clear[2]{};clear[1].depthStencil.depth=1;
                    VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};begin.renderPass=output.render_pass();
                    begin.framebuffer=output.framebuffer();begin.renderArea.extent=output.extent();begin.clearValueCount=2;begin.pClearValues=clear;
                    vkCmdBeginRenderPass(queued[slot],&begin,VK_SUBPASS_CONTENTS_INLINE);vkCmdEndRenderPass(queued[slot]);
                    auto clip=world_clip;clip[3][0]+=(view?-.1f:.1f)+.001f*submitted;
                    const std::array canvases{sentwin::rhi::vulkan::RuntimeUIWorldCanvasDraw{canvas_id,clip,1}};
                    auto& pass=view?second_view:renderer;
                    check(pass.record(queued[slot],output,{},stable_text,&atlas,slot,1,canvases)>0);
                    if(view)check(overlay.record(queued[slot],output,{},stable_text,&atlas,slot,1)>0);
                }
                require(vkEndCommandBuffer(queued[slot]));VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
                submit.commandBufferCount=1;submit.pCommandBuffers=&queued[slot];require(vkQueueSubmit(queue,1,&submit,fences[slot]));
            }
            require(vkWaitForFences(device,kMaxFramesInFlight,fences.data(),VK_TRUE,10000000000ull));
        };
        run(kMaxFramesInFlight*2);
        const auto before_scene=renderer.resource_statistics(),before_game=second_view.resource_statistics(),before_overlay=overlay.resource_statistics();
        run(24);
        const auto stable_resources=[](const auto& before,const auto& after) {
            return before.atlas_page_creations==after.atlas_page_creations&&before.atlas_uploads==after.atlas_uploads&&
                before.staging_buffer_creations==after.staging_buffer_creations;
        };
        check(stable_resources(before_scene,renderer.resource_statistics())&&stable_resources(before_game,second_view.resource_statistics())&&
            stable_resources(before_overlay,overlay.resource_statistics()));
        std::cout<<"World/World/Overlay GPU warm frames=24 slots="<<kMaxFramesInFlight
            <<" new_UI_atlas_pages=0 new_UI_staging_buffers=0 UI_atlas_uploads=0\n";
        second_view.cleanup();overlay.cleanup();
        for(std::size_t slot=0;slot<kMaxFramesInFlight;++slot) {
            scene_targets[slot].cleanup();game_targets[slot].cleanup();vkDestroyFence(device,fences[slot],nullptr);
        }
    }
    renderer.cleanup();vkDestroyDescriptorPool(device,descriptors,nullptr);vkDestroyDescriptorSetLayout(device,texture_layout,nullptr);
    white.cleanup();target.cleanup();vkDestroyBuffer(device,readback,nullptr);vkFreeMemory(device,pixels,nullptr);
    vkDestroyCommandPool(device,pool,nullptr);vkDestroyDevice(device,nullptr);
    destroy(instance,messenger,nullptr);vkDestroyInstance(instance,nullptr);Log::shutdown();
    std::cout<<"Validation errors="<<errors<<" environment loader errors="<<loader_errors<<'\n';return errors?1:0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
