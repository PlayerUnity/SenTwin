#include "rhi/vulkan/VulkanViewDisplaySystem.h"
#include "rhi/vulkan/VulkanViewTargets.h"
#include "rhi/vulkan/ui/RuntimeUIRenderPass.h"
#include "VulkanBufferUtils.h"
#include "math/ColorSpace.h"
#include "core/Log.h"
#include <glm/gtc/packing.hpp>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <iostream>
#include <source_location>
#include <limits>

struct RuntimeUIRenderPassTestFixture {
    static void bind(VulkanContext& c,VkPhysicalDevice p,VkDevice d) {c.physical_device_=p;c.device_=d;}
};
using namespace sentwin::rhi::vulkan;
using namespace sentwin::scene;
using namespace sentwin::runtime::ui;
namespace {
int errors=0,loader_errors=0;
VKAPI_ATTR VkBool32 VKAPI_CALL message(VkDebugUtilsMessageSeverityFlagBitsEXT s,VkDebugUtilsMessageTypeFlagsEXT t,const VkDebugUtilsMessengerCallbackDataEXT* d,void*) {
    if(s&VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT){if(t&VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT)++errors;else ++loader_errors;std::cerr<<d->pMessage<<'\n';}return VK_FALSE;
}
void require(VkResult r){if(r!=VK_SUCCESS)throw std::runtime_error("Vulkan failure "+std::to_string(r));}
void check(bool v,std::source_location l=std::source_location::current()){if(!v)throw std::runtime_error("HDR GPU check line "+std::to_string(l.line()));}
void clear(VkCommandBuffer c,const VulkanOffscreenRenderTarget& target,std::array<float,4> rgb,bool occluder=false) {
    std::array<VkClearValue,2> values{};std::copy(rgb.begin(),rgb.end(),values[0].color.float32);values[1].depthStencil={1,0};
    VkRenderPassBeginInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};pass.renderPass=target.render_pass();pass.framebuffer=target.framebuffer();pass.renderArea.extent=target.extent();pass.clearValueCount=2;pass.pClearValues=values.data();
    vkCmdBeginRenderPass(c,&pass,VK_SUBPASS_CONTENTS_INLINE);
    if(occluder){VkClearAttachment a{};a.aspectMask=VK_IMAGE_ASPECT_DEPTH_BIT;a.clearValue.depthStencil.depth=.25f;
        VkClearRect rect{{{0,0},{target.extent().width/2,target.extent().height}},0,1};vkCmdClearAttachments(c,1,&a,1,&rect);}
    vkCmdEndRenderPass(c);
}
RuntimeUIImageDraw rect(UiCalculatedRect bounds,UiColor color) {
    RuntimeUIImageDraw r;r.command.game_object_id=GameObjectId::from_string("display-ui");
    r.command.screen_rect=bounds;r.command.clip_rect={{0,0},{128,128}};r.command.color=color;return r;
}
void copy(VkCommandBuffer c,const VulkanOffscreenRenderTarget& t,VkBuffer buffer,VkDeviceSize offset) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};b.image=t.color_image();
    b.oldLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;b.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    b.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_SHADER_READ_BIT;b.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
    b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    vkCmdPipelineBarrier(c,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&b);
    VkBufferImageCopy region{};region.bufferOffset=offset;region.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};region.imageExtent={t.extent().width,t.extent().height,1};
    vkCmdCopyImageToBuffer(c,t.color_image(),VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,buffer,1,&region);
    std::swap(b.oldLayout,b.newLayout);b.srcAccessMask=VK_ACCESS_TRANSFER_READ_BIT;b.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(c,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,0,0,nullptr,0,nullptr,1,&b);
}
std::vector<uint32_t> shader_words(const char* name) {
    std::ifstream input(std::filesystem::path(PREVIEW_SHADER_DIR)/name, std::ios::binary|std::ios::ate);
    check(bool(input));
    const auto bytes=input.tellg();
    check(bytes>0 && bytes%sizeof(uint32_t)==0);
    std::vector<uint32_t> words(size_t(bytes)/sizeof(uint32_t));
    input.seekg(0);
    input.read(reinterpret_cast<char*>(words.data()),bytes);
    check(bool(input));
    return words;
}

VkPipeline depth_probe_pipeline(VkDevice device, VkRenderPass pass, VkPipelineLayout layout,
    VkSampleCountFlagBits samples, bool write_depth,
    const std::vector<uint32_t>& vertex, const std::vector<uint32_t>& fragment) {
    std::array<VkPipelineShaderStageCreateInfo,2> stages{};
    for (size_t i = 0; i < stages.size(); ++i) {
        const auto& code = i == 0 ? vertex : fragment;
        VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        info.codeSize=code.size()*sizeof(uint32_t);info.pCode=code.data();
        stages[i].sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[i].stage=i == 0 ? VK_SHADER_STAGE_VERTEX_BIT : VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[i].pName="main";require(vkCreateShaderModule(device,&info,nullptr,&stages[i].module));
    }
    VkPipelineVertexInputStateCreateInfo inputs{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport.viewportCount=1;viewport.scissorCount=1;
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.lineWidth=1;
    VkPipelineMultisampleStateCreateInfo msaa{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    msaa.rasterizationSamples=samples;
    VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    depth.depthTestEnable=VK_TRUE;depth.depthWriteEnable=write_depth;depth.depthCompareOp=VK_COMPARE_OP_LESS;
    VkPipelineColorBlendAttachmentState color{};
    color.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT|VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.attachmentCount=1;blend.pAttachments=&color;
    const VkDynamicState states[]={VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount=2;dynamic.pDynamicStates=states;
    VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    info.stageCount=2;info.pStages=stages.data();info.pVertexInputState=&inputs;info.pInputAssemblyState=&assembly;
    info.pViewportState=&viewport;info.pRasterizationState=&raster;info.pMultisampleState=&msaa;
    info.pDepthStencilState=&depth;info.pColorBlendState=&blend;info.pDynamicState=&dynamic;
    info.layout=layout;info.renderPass=pass;
    VkPipeline pipeline{};
    const auto result=vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&info,nullptr,&pipeline);
    for (const auto& stage : stages) vkDestroyShaderModule(device,stage.module,nullptr);
    require(result);
    return pipeline;
}
}
int main() try {
    uint32_t count=0;require(vkEnumerateInstanceLayerProperties(&count,nullptr));std::vector<VkLayerProperties> layers(count);require(vkEnumerateInstanceLayerProperties(&count,layers.data()));
    const char* layer="VK_LAYER_KHRONOS_validation";if(std::none_of(layers.begin(),layers.end(),[&](auto& l){return std::strcmp(l.layerName,layer)==0;}))return 77;
    uint32_t loader_version=VK_API_VERSION_1_1;require(vkEnumerateInstanceVersion(&loader_version));
    VkApplicationInfo application{VK_STRUCTURE_TYPE_APPLICATION_INFO};application.apiVersion=std::min(loader_version,VK_API_VERSION_1_2);
    VkDebugUtilsMessengerCreateInfoEXT debug{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};debug.messageSeverity=VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    debug.messageType=VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT|VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT;debug.pfnUserCallback=message;
    auto synchronization=VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;VkValidationFeaturesEXT features{VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT};features.enabledValidationFeatureCount=1;features.pEnabledValidationFeatures=&synchronization;features.pNext=&debug;
    const char* extensions[]={VK_EXT_DEBUG_UTILS_EXTENSION_NAME,VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME};
    VkInstanceCreateInfo ii{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};ii.pApplicationInfo=&application;ii.enabledLayerCount=1;ii.ppEnabledLayerNames=&layer;ii.enabledExtensionCount=2;ii.ppEnabledExtensionNames=extensions;ii.pNext=&features;
    VkInstance instance{};require(vkCreateInstance(&ii,nullptr,&instance));
    auto create=reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance,"vkCreateDebugUtilsMessengerEXT"));
    auto destroy=reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance,"vkDestroyDebugUtilsMessengerEXT"));
    VkDebugUtilsMessengerEXT messenger{};require(create(instance,&debug,nullptr,&messenger));
    require(vkEnumeratePhysicalDevices(instance,&count,nullptr));if(!count)return 77;std::vector<VkPhysicalDevice> devices(count);require(vkEnumeratePhysicalDevices(instance,&count,devices.data()));const auto physical=devices[0];
    VkPhysicalDeviceProperties props{};vkGetPhysicalDeviceProperties(physical,&props);std::cout<<"GPU="<<props.deviceName<<'\n';
    vkGetPhysicalDeviceQueueFamilyProperties(physical,&count,nullptr);std::vector<VkQueueFamilyProperties> families(count);vkGetPhysicalDeviceQueueFamilyProperties(physical,&count,families.data());uint32_t family=0;while(family<count&&!(families[family].queueFlags&VK_QUEUE_GRAPHICS_BIT))++family;check(family<count);
    float priority=1;VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};qi.queueFamilyIndex=family;qi.queueCount=1;qi.pQueuePriorities=&priority;
    VkPhysicalDeviceTimelineSemaphoreFeatures timeline_features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES};
    if(application.apiVersion>=VK_API_VERSION_1_2 && props.apiVersion>=VK_API_VERSION_1_2){
        VkPhysicalDeviceFeatures2 features2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};features2.pNext=&timeline_features;
        vkGetPhysicalDeviceFeatures2(physical,&features2);
    }
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};di.queueCreateInfoCount=1;di.pQueueCreateInfos=&qi;
    if(timeline_features.timelineSemaphore)di.pNext=&timeline_features;
    VkDevice device{};require(vkCreateDevice(physical,&di,nullptr,&device));VkQueue queue{};vkGetDeviceQueue(device,family,0,&queue);
    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};pi.queueFamilyIndex=family;pi.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;VkCommandPool pool{};require(vkCreateCommandPool(device,&pi,nullptr,&pool));
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};ai.commandPool=pool;ai.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;ai.commandBufferCount=1;VkCommandBuffer command{};require(vkAllocateCommandBuffers(device,&ai,&command));
    Log::init(std::filesystem::absolute("hdr-display-validation-logs"));VulkanContext context;RuntimeUIRenderPassTestFixture::bind(context,physical,device);
    const auto format=VulkanOffscreenRenderTarget::supported_hdr_format(&context);check(format==VK_FORMAT_R16G16B16A16_SFLOAT||format==VK_FORMAT_R32G32B32A32_SFLOAT);
    std::cout<<"HDR VkFormat="<<int(format)<<" display=RGBA8_SRGB samples=1\n";
    VulkanOffscreenRenderTarget hdr,game,display,game_display,final_present;
    hdr.init(&context,32,32,true,format);game.init(&context,24,16,true,format);
    display.init(&context,32,32,true,VK_FORMAT_R8G8B8A8_SRGB,&hdr);game_display.init(&context,24,16,true,VK_FORMAT_R8G8B8A8_SRGB,&game);
    final_present.init(&context,32,32,true,VK_FORMAT_R8G8B8A8_SRGB);
    check(display.depth_image()==hdr.depth_image() && game_display.depth_image()==game.depth_image()&&display.depth_image()!=game_display.depth_image());
    VulkanViewDisplaySystem scene_pass,game_pass,present;scene_pass.initialize(&context,hdr,display,PREVIEW_SHADER_DIR);game_pass.initialize(&context,game,game_display,PREVIEW_SHADER_DIR);
    // Run the actual Player fragment shader on an sRGB destination. Supply
    // non-neutral push parameters to show this shader does not apply them.
    const auto vertex=shader_words("player_present.vert.spv"),fragment=shader_words("player_present.frag.spv");
    present.initialize_pipeline(device,final_present.render_pass(),vertex,fragment);
    VkDescriptorPool present_pool{};
    const VkDescriptorPoolSize present_size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,16};
    VkDescriptorPoolCreateInfo present_pool_info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    present_pool_info.maxSets=16;present_pool_info.poolSizeCount=1;present_pool_info.pPoolSizes=&present_size;
    require(vkCreateDescriptorPool(device,&present_pool_info,nullptr,&present_pool));
    const auto make_binding=[&](const ViewDisplaySource& source){
        ViewDisplayBinding binding{source};
        const auto layout=present.source_layout();
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool=present_pool;ai.descriptorSetCount=1;ai.pSetLayouts=&layout;
        require(vkAllocateDescriptorSets(device,&ai,&binding.set));
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet=binding.set;write.descriptorCount=1;write.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.pImageInfo=&source.image;
        vkUpdateDescriptorSets(device,1,&write,0,nullptr);
        return binding;
    };
    const auto record_present=[&](const ViewDisplayBinding& binding,const RecordedViewDisplay& output){
        if (!binding.samples(output)) {
            clear(command,final_present,{0,0,0,1});
            return;
        }
        present.record_source(command,final_present.render_pass(),final_present.framebuffer(),final_present.extent(),
            binding.set,{ToneMapping::FilmicFit,-16.0f});
    };
    const auto scene_source=[&](uint64_t generation){
        return ViewDisplaySource{RenderView::Scene,generation,display.extent(),
            {display.sampler(),display.color_image_view(),VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
    };
    auto present_binding=make_binding(scene_source(1));
    RuntimeUIRenderPass overlay,world,synthetic_blend;std::string error;
    check(overlay.initialize(physical,device,display.load_render_pass(),PREVIEW_SHADER_DIR,&error));
    check(world.initialize(physical,device,display.load_render_pass(),PREVIEW_SHADER_DIR,&error,VK_NULL_HANDLE,{true}));
    check(synthetic_blend.initialize(physical,device,hdr.load_render_pass(),PREVIEW_SHADER_DIR,&error));
    VkBuffer readback{};VkDeviceMemory memory{};create_vulkan_buffer(physical,device,65536,VK_BUFFER_USAGE_TRANSFER_DST_BIT,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,readback,memory);
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};VkFence fence{};require(vkCreateFence(device,&fi,nullptr,&fence));
    for(int frame=0;frame<8;++frame) {
        if(frame==4){ // existing fence-safe resize; borrowed framebuffer first
            display.cleanup();hdr.recreate_after_gpu_completion(48,24);display.init(&context,48,24,true,VK_FORMAT_R8G8B8A8_SRGB,&hdr);
            scene_pass.rebind_after_gpu_completion(hdr);
            present_binding=make_binding(scene_source(2));
        }
        const auto source_image=hdr.color_image(),display_image=display.color_image();
        require(vkResetCommandPool(device,pool,0));VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};require(vkBeginCommandBuffer(command,&begin));
        clear(command,hdr,{2,8,16,1},true);clear(command,game,{.18f,.5f,4,1});
        const std::array blend{rect({{0,0},{128,128}},{8,4,2,.5f})};check(synthetic_blend.record(command,hdr,blend)>=2);
        const float ev=frame%2?-4.f:0.f;
        scene_pass.record(command,display,{ToneMapping::FilmicFit,ev});game_pass.record(command,game_display,{ToneMapping::FilmicFit,1});
        const auto canvas=GameObjectId::from_string("world-display");auto draw=rect({{8,0},{16,8}},{.18f,.5f,.04f,1});draw.command.canvas_id=canvas;
        glm::mat4 clip(1);clip[0][0]=2.f/display.extent().width;clip[1][1]=2.f/display.extent().height;clip[3]={-1,-1,.5f,1};
        const std::array canvases{RuntimeUIWorldCanvasDraw{canvas,clip,1}};const std::array world_draws{draw};check(world.record(command,display,world_draws,{},nullptr,0,1,canvases)>=2);
        const std::array ui{rect({{0,0},{8,8}},{.18f,.5f,.04f,1})};check(overlay.record(command,display,ui)>=2);
        record_present(present_binding,scene_source(frame<4?1:2));
        copy(command,hdr,readback,0);copy(command,display,readback,16384);copy(command,game_display,readback,32768);copy(command,final_present,readback,49152);
        VkBufferMemoryBarrier host{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};host.buffer=readback;host.size=VK_WHOLE_SIZE;host.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;host.srcQueueFamilyIndex=host.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&host,0,nullptr);
        require(vkEndCommandBuffer(command));VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&command;require(vkQueueSubmit(queue,1,&submit,fence));require(vkWaitForFences(device,1,&fence,VK_TRUE,10000000000ull));require(vkResetFences(device,1,&fence));
        void* mapped{};require(vkMapMemory(device,memory,0,VK_WHOLE_SIZE,0,&mapped));const auto* raw=static_cast<const unsigned char*>(mapped);
        const std::array<float,3> radiance{5,6,9};for(int c=0;c<3;++c){float value=0;if(format==VK_FORMAT_R16G16B16A16_SFLOAT){uint16_t h;std::memcpy(&h,raw+2*c,2);value=glm::unpackHalf1x16(h);}else std::memcpy(&value,raw+4*c,4);check(std::abs(value-radiance[c])<.001f);}
        auto pixel=[&](size_t base,int width,int x,int y,int channel){return int(raw[base+4*(y*width+x)+channel]);};
        auto encoded=[](float x){return int(std::round(sentwin::math::linear_to_srgb(x)*255));};
        const std::array<float,3> ui_color{.18f,.5f,.04f};
        for(int c=0;c<3;++c) {
            const auto background=encoded(display_transform(radiance[c],{ToneMapping::FilmicFit,ev}));
            check(std::abs(pixel(16384,display.extent().width,2,2,c)-encoded(ui_color[c]))<=1); // Overlay unexposed
            check(std::abs(pixel(16384,display.extent().width,10,2,c)-background)<=1); // World UI occluded by scene
            // x=26 is outside World/Overlay rectangles for all extents.
            check(std::abs(pixel(16384,display.extent().width,26,12,c)-background)<=1);
            check(std::abs(pixel(32768,24,12,12,c)-encoded(display_transform(std::array<float,3>{.18f,.5f,4}[c],{ToneMapping::FilmicFit,1})))<=1);
            if(frame<4){check(std::abs(pixel(16384,32,20,2,c)-encoded(ui_color[c]))<=1);
                check(std::abs(pixel(49152,32,2,2,c)-encoded(ui_color[c]))<=1); // sample decode + attachment encode, no double gamma
                check(std::abs(pixel(49152,32,26,12,c)-background)<=1); // no extra tone mapping/exposure on present
            }
        }
        vkUnmapMemory(device,memory);check(source_image==hdr.color_image()&&display_image==display.color_image());
        std::cout<<"Frame="<<frame<<" EV="<<ev<<" HDR blend=(5,6,9), overlays/depth/dual-view/encoding passed\n";
    }
    // Distinct submitted frames, no CPU wait between submissions. Each view's
    // constants are command-local; shared target reuse needs real dependencies.
    std::array<VkCommandBuffer,3> queued{};ai.commandBufferCount=3;require(vkAllocateCommandBuffers(device,&ai,queued.data()));
    for(unsigned i=0;i<queued.size();++i) {
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};require(vkBeginCommandBuffer(queued[i],&begin));
        clear(queued[i],hdr,{2,8,16,1});clear(queued[i],game,{.18f,.5f,4,1});
        scene_pass.record(queued[i],display,{ToneMapping::FilmicFit,float(i)-1});game_pass.record(queued[i],game_display,{ToneMapping::FilmicFit,1-float(i)});
        require(vkEndCommandBuffer(queued[i]));VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&queued[i];
        require(vkQueueSubmit(queue,1,&submit,i==2?fence:VK_NULL_HANDLE));
    }
    require(vkWaitForFences(device,1,&fence,VK_TRUE,10000000000ull));require(vkResetFences(device,1,&fence));
    for(float ev:{-16.f,16.f,std::numeric_limits<float>::quiet_NaN()}) {
        require(vkResetCommandPool(device,pool,0));VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};require(vkBeginCommandBuffer(command,&begin));
        const bool invalid=std::isnan(ev);const std::array<float,4> input=invalid ? std::array<float,4>{std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity(),-3,1} : std::array<float,4>{16,2,.18f,1};
        clear(command,hdr,input);scene_pass.record(command,display,{ToneMapping::FilmicFit,ev});copy(command,display,readback,0);
        VkBufferMemoryBarrier host{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};host.buffer=readback;host.size=VK_WHOLE_SIZE;host.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;host.srcQueueFamilyIndex=host.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&host,0,nullptr);
        require(vkEndCommandBuffer(command));VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&command;require(vkQueueSubmit(queue,1,&submit,fence));require(vkWaitForFences(device,1,&fence,VK_TRUE,10000000000ull));require(vkResetFences(device,1,&fence));
        void* mapped{};require(vkMapMemory(device,memory,0,VK_WHOLE_SIZE,0,&mapped));const auto* raw=static_cast<const unsigned char*>(mapped);
        for(int c=0;c<3;++c){const auto expected=int(std::round(sentwin::math::linear_to_srgb(display_transform(input[c],{ToneMapping::FilmicFit,ev}))*255));check(std::abs(int(raw[c])-expected)<=1);}
        vkUnmapMemory(device,memory);
    }
    std::cout<<"Queued dual-view frames and GPU NaN/Infinity/negative/extreme EV checks passed\n";
    if (application.apiVersion>=VK_API_VERSION_1_2) {
        VulkanViewTargets scene{RenderView::Scene};
        VulkanViewTargets::Prepared previous;
        auto first=scene.prepare(&context,{32,32},format,PREVIEW_SHADER_DIR,true,true);
        check(scene.publish(first,previous,device,{}));
        const auto samples=scene.current().hdr.sample_count();
        check(scene.current().display.sample_count()==VK_SAMPLE_COUNT_1_BIT && game.sample_count()==VK_SAMPLE_COUNT_1_BIT);
        const auto layout_source=present.source_layout();
        VkPipelineLayoutCreateInfo pipeline_layout_info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pipeline_layout_info.setLayoutCount=1;pipeline_layout_info.pSetLayouts=&layout_source;
        VkPipelineLayout layout{};require(vkCreatePipelineLayout(device,&pipeline_layout_info,nullptr,&layout));
        const auto edge=depth_probe_pipeline(device,scene.current().hdr.render_pass(),layout,samples,true,vertex,fragment);
        const auto probe=depth_probe_pipeline(device,scene.current().display.render_pass(),layout,
            VK_SAMPLE_COUNT_1_BIT,false,vertex,fragment);
        const auto source=make_binding({RenderView::Game,1,game.extent(),
            {game.sampler(),game.color_image_view(),VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}});
        const auto begin_pass=[&](const VulkanOffscreenRenderTarget& target,bool load) {
            std::array<VkClearValue,2> values{};
            values[1].depthStencil={1.f,0};
            VkRenderPassBeginInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
            pass.renderPass=load?target.load_render_pass():target.render_pass();
            pass.framebuffer=target.framebuffer();pass.renderArea.extent=target.extent();
            if (!load) {pass.clearValueCount=2;pass.pClearValues=values.data();}
            vkCmdBeginRenderPass(command,&pass,VK_SUBPASS_CONTENTS_INLINE);
        };
        const auto draw=[&](VkExtent2D size,VkPipeline pipeline,float left,float depth,VkRect2D scissor) {
            const VkViewport viewport{left,0,float(size.width)-left,float(size.height),depth,depth};
            vkCmdSetViewport(command,0,1,&viewport);vkCmdSetScissor(command,0,1,&scissor);
            vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline);
            vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,0,1,&source.set,0,nullptr);
            vkCmdDraw(command,3,1,0,0);
        };
        for (const auto extent : {VkExtent2D{32,32}, VkExtent2D{48,24}}) {
            if (extent.width != scene.extent().width) {
                auto next=scene.prepare(&context,extent,format,PREVIEW_SHADER_DIR,true,true);
                check(scene.publish(next,previous,device,{}));previous.reset();
            }
            const auto& targets=scene.current();
            check(targets.hdr.sample_count()==samples);
            require(vkResetCommandPool(device,pool,0));
            VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};require(vkBeginCommandBuffer(command,&begin));
            clear(command,game,{1,0,0,1});
            begin_pass(targets.hdr,false);
            draw(extent,edge,16.5f,.25f,{{0,0},extent});
            vkCmdEndRenderPass(command);
            begin_pass(targets.hdr,true);
            draw(extent,edge,0,.25f,{{0,0},{12,extent.height}});
            vkCmdEndRenderPass(command);
            copy(command,targets.hdr,readback,0);
            targets.display_pass.record(command,targets.display,{ToneMapping::FilmicFit,0});
            clear(command,game,{0,1,0,1});
            begin_pass(targets.display,true);
            draw(extent,probe,0,.5f,{{0,0},extent});
            vkCmdEndRenderPass(command);
            copy(command,targets.display,readback,32768);
            VkBufferMemoryBarrier host{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
            host.buffer=readback;host.size=VK_WHOLE_SIZE;
            host.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
            host.srcQueueFamilyIndex=host.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
            vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&host,0,nullptr);
            require(vkEndCommandBuffer(command));
            VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&command;
            require(vkQueueSubmit(queue,1,&submit,fence));
            require(vkWaitForFences(device,1,&fence,VK_TRUE,10000000000ull));require(vkResetFences(device,1,&fence));
            void* mapped{};require(vkMapMemory(device,memory,0,VK_WHOLE_SIZE,0,&mapped));
            const auto* bytes=static_cast<const unsigned char*>(mapped);
            const auto red=[&](unsigned x) {
                if(format==VK_FORMAT_R16G16B16A16_SFLOAT) {
                    uint16_t value;std::memcpy(&value,bytes+8*x,sizeof(value));return glm::unpackHalf1x16(value);
                }
                float value;std::memcpy(&value,bytes+16*x,sizeof(value));return value;
            };
            const auto green=[&](unsigned x) {return bytes[32768+4*x+1];};
            check(red(2)==1 && red(14)==0 && red(24)==1);
            check(green(2)==0 && green(14)==255 && green(24)==0);
            if (samples==VK_SAMPLE_COUNT_4_BIT && props.limits.standardSampleLocations) {
                check(red(16)==.5f);
                check(green(16)==255); // MAX resolve leaves the partially covered pixel visible to farther draws.
            }
            vkUnmapMemory(device,memory);
        }
        vkDestroyPipeline(device,probe,nullptr);vkDestroyPipeline(device,edge,nullptr);
        vkDestroyPipelineLayout(device,layout,nullptr);
        std::cout<<"Scene samples="<<int(samples)<<" Game samples=1: clear/load, resolved color/depth and resize passed\n";
    }
    {
        VulkanViewTargets scene{RenderView::Scene}, game_view{RenderView::Game};
        VulkanViewTargets::Prepared previous;
        auto scene_first=scene.prepare(&context,{32,32},format,PREVIEW_SHADER_DIR,true);
        auto game_first=game_view.prepare(&context,{24,16},format,PREVIEW_SHADER_DIR,true);
        check(!game_view.publish(scene_first,previous,device,{}));
        check(scene.publish(scene_first,previous,device,{})&&game_view.publish(game_first,previous,device,{}));
        const auto original=scene.current().hdr.depth_image_view();
        const auto game_image=game_view.current().display.color_image_view();
        check(scene.view()!=game_view.view()&&scene.generation()==1&&game_view.generation()==1);
        check(!scene.prepare(&context,{32,32},format,PREVIEW_SHADER_DIR,true)); // no-op
        check(!scene.prepare(&context,{0,32},format,PREVIEW_SHADER_DIR,true)); // suspended extent
        bool failed=false;
        try {
            // Fail after allocating both images: source binding/pipeline was
            // not prepared, so even a complete pair is not published.
            (void)scene.prepare(&context,{48,24},format,
                std::filesystem::path(PREVIEW_SHADER_DIR)/"nonexistent-view-shaders",true);
        } catch (const std::runtime_error&) { failed=true; }
        check(failed&&scene.generation()==1&&scene.current().hdr.depth_image_view()==original);
        auto next=scene.prepare(&context,{48,24},format,PREVIEW_SHADER_DIR,true);
        auto stale=scene.prepare(&context,{36,18},format,PREVIEW_SHADER_DIR,true);
        check(next->display.depth_image_view()==next->hdr.depth_image_view());
        require(vkResetCommandPool(device,pool,0));VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        require(vkBeginCommandBuffer(command,&begin));
        clear(command,scene.current().hdr,{2,8,16,1});
        scene.current().display_pass.record(command,scene.current().display,{ToneMapping::FilmicFit,0});
        require(vkEndCommandBuffer(command));
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&command;
        VkSemaphore gate=VK_NULL_HANDLE;
        const uint64_t gate_value=1;
        VkTimelineSemaphoreSubmitInfo gate_submit{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
        VkPipelineStageFlags wait_stage=VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
        if (timeline_features.timelineSemaphore) {
            VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};type.semaphoreType=VK_SEMAPHORE_TYPE_TIMELINE;
            VkSemaphoreCreateInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};info.pNext=&type;
            require(vkCreateSemaphore(device,&info,nullptr,&gate));
            gate_submit.waitSemaphoreValueCount=1;gate_submit.pWaitSemaphoreValues=&gate_value;
            auto blocked=submit;blocked.pNext=&gate_submit;blocked.waitSemaphoreCount=1;
            blocked.pWaitSemaphores=&gate;blocked.pWaitDstStageMask=&wait_stage;
            require(vkQueueSubmit(queue,1,&blocked,fence));
        } // Legacy device: check unsignalled rejection before actual submit.
        const std::array users{fence};
        const bool early=scene.publish(next,previous,device,users);
        if (gate) {
            VkSemaphoreSignalInfo release{VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO};release.semaphore=gate;release.value=gate_value;
            require(vkSignalSemaphore(device,&release));
        } else require(vkQueueSubmit(queue,1,&submit,fence));
        require(vkWaitForFences(device,1,&fence,VK_TRUE,10000000000ull));
        if (gate) vkDestroySemaphore(device,gate,nullptr);
        check(!early&&scene.generation()==1&&scene.current().hdr.depth_image_view()==original);
        check(scene.publish(next,previous,device,users));
        check(previous&&previous->hdr.depth_image_view()==original);
        previous.reset();
        check(!scene.publish(stale,previous,device,users));stale.reset();
        check(scene.generation()==2&&scene.extent().width==48&&scene.current().display.depth_image_view()==scene.current().hdr.depth_image_view());
        check(game_view.generation()==1&&game_view.extent().width==24&&game_view.current().display.color_image_view()==game_image);
        require(vkResetFences(device,1,&fence));
        require(vkResetCommandPool(device,pool,0));require(vkBeginCommandBuffer(command,&begin));
        clear(command,scene.current().hdr,{2,8,16,1});
        scene.current().display_pass.record(command,scene.current().display,{ToneMapping::FilmicFit,0});
        clear(command,game_view.current().hdr,{.18f,.5f,4,1});
        game_view.current().display_pass.record(command,game_view.current().display,{ToneMapping::FilmicFit,1});
        copy(command,scene.current().display,readback,0);copy(command,game_view.current().display,readback,16384);
        VkBufferMemoryBarrier host{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};host.buffer=readback;host.size=VK_WHOLE_SIZE;
        host.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;host.srcQueueFamilyIndex=host.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&host,0,nullptr);
        require(vkEndCommandBuffer(command));
        require(vkQueueSubmit(queue,1,&submit,fence));
        require(vkWaitForFences(device,1,&fence,VK_TRUE,10000000000ull));
        void* mapped{};require(vkMapMemory(device,memory,0,VK_WHOLE_SIZE,0,&mapped));
        const auto* pixels=static_cast<const unsigned char*>(mapped);
        const auto encoded=[](float value, float ev){
            return int(std::round(sentwin::math::linear_to_srgb(display_transform(value,{ToneMapping::FilmicFit,ev}))*255));
        };
        for(unsigned c=0;c<3;++c){
            check(std::abs(int(pixels[c])-encoded(std::array{2.f,8.f,16.f}[c],0))<=1);
            check(std::abs(int(pixels[16384+c])-encoded(std::array{.18f,.5f,4.f}[c],1))<=1);
        }
        vkUnmapMemory(device,memory);
        // Resize alternating views, sometimes skipping the new generation
        // and sometimes offering a retired descriptor. The sibling still
        // records and the actual Player shader sees only the matched source.
        auto read_result = [&](const VulkanOffscreenRenderTarget& sibling) {
            copy(command,final_present,readback,0);
            copy(command,sibling,readback,16384);
            vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&host,0,nullptr);
            require(vkEndCommandBuffer(command));
            require(vkQueueSubmit(queue,1,&submit,fence));
            require(vkWaitForFences(device,1,&fence,VK_TRUE,10000000000ull));
            void* mapped{};require(vkMapMemory(device,memory,0,VK_WHOLE_SIZE,0,&mapped));
            const auto* rgba=static_cast<const unsigned char*>(mapped);
            std::array<unsigned,6> result{};
            for(unsigned c=0;c<3;++c){result[c]=rgba[c];result[3+c]=rgba[16384+c];}
            vkUnmapMemory(device,memory);
            return result;
        };
        for(unsigned n=0;n<6;++n) {
            auto& changing=n%2==0?game_view:scene;
            auto& sibling=n%2==0?scene:game_view;
            const auto untouched=sibling.current().display_source();
            auto old=make_binding(changing.current().display_source());
            auto replacement=changing.prepare(&context,{26+n*3,17+n*2},format,PREVIEW_SHADER_DIR,true);
            auto bound=make_binding(replacement->display_source());
            check(changing.publish(replacement,previous,device,users));
            previous.reset(); // old Vulkan image view is retired before recording
            check(bound.samples(changing.current().display_source())&&!old.samples(changing.current().display_source()));
            check(!bound.samples(untouched)&&untouched==sibling.current().display_source());
            require(vkResetFences(device,1,&fence));
            require(vkResetCommandPool(device,pool,0));require(vkBeginCommandBuffer(command,&begin));
            const auto& peer=sibling.current();
            const std::array<float,4> peer_color{.08f,.25f,.75f,1.f},chosen_color{4.f,1.f,.25f,1.f};
            clear(command,peer.hdr,peer_color);
            peer.display_pass.record(command,peer.display,{ToneMapping::FilmicFit,-1.f});
            RecordedViewDisplay result;
            const bool skipped=n%3==0, stale_binding=n%3==1;
            if(!skipped){
                const auto& current=changing.current();
                clear(command,current.hdr,chosen_color);
                current.display_pass.record(command,current.display,{ToneMapping::FilmicFit,1.f});
                result=current.display_source();
            }
            record_present(stale_binding?old:bound,result);
            const auto rgba=read_result(peer.display);
            for(unsigned c=0;c<3;++c){
                check(std::abs(int(rgba[c])-(skipped||stale_binding?0:encoded(chosen_color[c],1.f)))<=1);
                check(std::abs(int(rgba[3+c])-encoded(peer_color[c],-1.f))<=1);
            }
        }
        auto closing=game_view.prepare(&context,{40,24},format,PREVIEW_SHADER_DIR,true);
        scene.cleanup_after_gpu_completion();game_view.cleanup_after_gpu_completion();
        check(!scene.ready()&&!game_view.ready());
        check(!game_view.publish(closing,previous,device,users));
        std::cout<<"Retirement fence fixture: "<<(gate?"submitted timeline-blocked batch":"unsignalled fence before submission")<<'\n';
    }
    std::cout<<"View targets: distinct view/generation, no-op/suspended extent, failed prepare, alternating resize, no/stale output, in-flight fence and shutdown passed; real Player presentation SPIR-V\n";
    vkDestroyDescriptorPool(device,present_pool,nullptr);
    overlay.cleanup();world.cleanup();synthetic_blend.cleanup();present.cleanup();scene_pass.cleanup();game_pass.cleanup();
    final_present.cleanup();display.cleanup();game_display.cleanup();hdr.cleanup();game.cleanup();
    vkDestroyFence(device,fence,nullptr);vkDestroyBuffer(device,readback,nullptr);vkFreeMemory(device,memory,nullptr);vkDestroyCommandPool(device,pool,nullptr);vkDestroyDevice(device,nullptr);destroy(instance,messenger,nullptr);vkDestroyInstance(instance,nullptr);
    std::cout<<"Validation errors="<<errors<<" loader errors="<<loader_errors<<'\n';return errors?1:0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
