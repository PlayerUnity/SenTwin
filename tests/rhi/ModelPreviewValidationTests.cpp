#include "rhi/vulkan/preview/VulkanAssetPreviewRenderer.h"
#include "VulkanBufferUtils.h"
#include "editor/preview/AssetPreviewService.h"
#include <fstream>
#include <iostream>
#include <thread>
#include <chrono>
#include <cstring>
#include <algorithm>
#include <stdexcept>
#include <source_location>
using namespace nexus::rhi::vulkan::preview;
namespace {
int errors=0,loader_errors=0;
VKAPI_ATTR VkBool32 VKAPI_CALL message(VkDebugUtilsMessageSeverityFlagBitsEXT severity,VkDebugUtilsMessageTypeFlagsEXT type,
    const VkDebugUtilsMessengerCallbackDataEXT* data,void*) {
    if(severity&VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT){
        if(type&VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT)++errors;else ++loader_errors;
        std::cerr<<data->pMessage<<'\n';
    }return VK_FALSE;
}
void require(VkResult result){if(result!=VK_SUCCESS)throw std::runtime_error("Vulkan failed "+std::to_string(result));}
void check(bool value,std::source_location location=std::source_location::current()){
    if(!value)throw std::runtime_error("Preview validation check failed at line "+std::to_string(location.line()));
}
std::vector<uint32_t> shader(const char* file) {
    std::ifstream input(std::string(PREVIEW_SHADER_DIR)+"/"+file,std::ios::binary|std::ios::ate);
    check(bool(input));auto bytes=input.tellg();check(bytes>0 && size_t(bytes)%4==0);
    std::vector<uint32_t> result(size_t(bytes)/4);input.seekg(0);input.read(reinterpret_cast<char*>(result.data()),bytes);return result;
}
class PreparedModelProvider final:public nexus::editor::preview::IAssetPreviewProvider {
public:
    nexus::editor::preview::AssetPreviewType preview_type()const noexcept override{return nexus::editor::preview::AssetPreviewType::Model;}
    std::string_view provider_name()const noexcept override{return "Prepared validation model";}
    nexus::editor::preview::AssetPreviewCpuResult prepare_cpu(const nexus::editor::preview::AssetPreviewRequest& request)override{
        nexus::editor::preview::AssetPreviewCpuResult result;result.key=request.key;result.request_generation=request.request_generation;
        result.state=nexus::editor::preview::AssetPreviewState::ReadyForGpu;result.render_payload=payload;return result;
    }
    std::shared_ptr<nexus::editor::preview::ModelPreviewPayload> payload;
};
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
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};require(vkBeginCommandBuffer(command,&begin));
    VulkanAssetPreviewRenderer renderer;check(renderer.initialize(physical,device).success());PreviewGpuOutput allocated;
    check(renderer.acquire(128,false,allocated).success());
    nexus::editor::preview::ModelPreviewPayload payload;payload.bounds=Aabb(glm::vec3(-1),glm::vec3(1));
    payload.complete_outline=true;payload.chunk_count=2;payload.mesh_count=2;
    for(int i=0;i<2;++i){nexus::editor::preview::ModelPreviewDrawItem draw;draw.mesh_uuid=i?"right":"left";draw.chunk_index=i;
        draw.vertices={{{-0.8f,-0.7f,0.f},{0,0,1},{}},{{0.8f,-0.7f,0.f},{0,0,1},{}},{{0,0.7f,0.f},{0,0,1},{}}};
        draw.indices={0,1,2};draw.transform[0][0]=i?-0.45f:0.45f;draw.transform[3][0]=i?0.5f:-0.5f;
        draw.base_color=i?glm::vec4(0.1f,0.9f,0.1f,1):glm::vec4(0.9f,0.1f,0.1f,1);payload.draws.push_back(draw);}
    auto vertex=shader("asset_preview_model.vert.spv"),fragment=shader("asset_preview_model.frag.spv");PreviewDrawReport report;
    auto provider=std::make_shared<PreparedModelProvider>();provider->payload=std::make_shared<nexus::editor::preview::ModelPreviewPayload>(payload);
    auto registry=std::make_shared<nexus::editor::preview::AssetPreviewRegistry>();
    registry->register_provider(nexus::assets::AssetType::Model,provider);
    nexus::editor::preview::AssetPreviewService service(registry);service.activate_project("validation",1);
    nexus::editor::preview::AssetPreviewRequest request;request.key.project_uuid="validation";request.key.asset_uuid="complete-low-lod-model";
    request.key.preview_type=nexus::editor::preview::AssetPreviewType::Model;request.key.width=request.key.height=128;
    request.asset_type=nexus::assets::AssetType::Model;request.request_generation=7;request.project_lifecycle_operation_token=1;
    service.query_or_schedule(request);check(service.wait_for_idle(std::chrono::seconds(2)));service.pump_cpu_completions();
    for(int i=0;i<10;++i)service.query_or_schedule(request);
    check(service.take_ready_for_gpu(1,nexus::editor::preview::AssetPreviewType::Model).size()==1);
    auto invalid=payload;invalid.draws[0].indices[0]=999;
    check(!renderer.record_model(command,allocated.handle,invalid,vertex,fragment,1,report).success());check(!report.recorded);
    check(renderer.record_model(command,allocated.handle,payload,vertex,fragment,1,report,service.gpu_session_id()).success());check(report.indexed_draw_count==2);
    auto deleted=request;deleted.key.asset_uuid="deleted-during-render";
    service.query_or_schedule(deleted);check(service.wait_for_idle(std::chrono::seconds(2)));service.pump_cpu_completions();
    service.begin_frame();check(service.take_ready_for_gpu(1,nexus::editor::preview::AssetPreviewType::Model).size()==1);
    PreviewGpuOutput deleted_target;check(renderer.acquire(128,false,deleted_target).success());
    PreviewDrawReport deleted_report;check(renderer.record_model(command,deleted_target.handle,payload,vertex,fragment,1,deleted_report,service.gpu_session_id()).success());
    PreviewGpuOutput output;check(!renderer.completed_output(allocated.handle,0,output).success() && !output.ready);
    check(!renderer.publish_completed_output(service,request.key,7,allocated.handle,0).success());
    // Test-only async readback verifies geometry, not just the clear or command count.
    VkBuffer readback{};VkDeviceMemory pixels{};
    create_vulkan_buffer(physical,device,128*128*4,VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,readback,pixels);
    VkImageMemoryBarrier image{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};image.image=allocated.image;
    image.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    image.srcQueueFamilyIndex=image.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    image.oldLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;image.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    image.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;image.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
    vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&image);
    VkBufferImageCopy copy{};copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.imageExtent={128,128,1};
    vkCmdCopyImageToBuffer(command,allocated.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readback,1,&copy);
    image.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;image.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    image.srcAccessMask=VK_ACCESS_TRANSFER_READ_BIT;image.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,0,0,nullptr,0,nullptr,1,&image);
    VkBufferMemoryBarrier host{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};host.buffer=readback;host.size=VK_WHOLE_SIZE;
    host.srcQueueFamilyIndex=host.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    host.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&host,0,nullptr);
    require(vkEndCommandBuffer(command));VkFenceCreateInfo fence_info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};VkFence fence{};
    require(vkCreateFence(device,&fence_info,nullptr,&fence));VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&command;
    require(vkQueueSubmit(queue,1,&submit,fence));
    // Invalidate only AFTER real GPU submission. The target must remain alive
    // through its submission Fence even though this generation cannot publish.
    service.invalidate_asset("validation",deleted.key.asset_uuid,nexus::editor::preview::AssetPreviewInvalidationReason::Deleted);
    auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
    while(vkGetFenceStatus(device,fence)==VK_NOT_READY){check(std::chrono::steady_clock::now()<deadline);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
    require(vkGetFenceStatus(device,fence));check(renderer.completed_output(allocated.handle,1,output).success() && output.ready && output.descriptor_set);
    check(!renderer.publish_completed_output(service,deleted.key,7,deleted_target.handle,1).success());
    check(renderer.collect_retired(1)==1);
    check(renderer.publish_completed_output(service,request.key,7,allocated.handle,1).success());
    check(renderer.publish_completed_output(service,request.key,7,allocated.handle,1).status==PreviewRenderStatus::NoChange);
    const auto published=service.query_or_schedule(request);check(published.state==nexus::editor::preview::AssetPreviewState::Ready && published.handle==output.handle);
    void* mapped{};require(vkMapMemory(device,pixels,0,VK_WHOLE_SIZE,0,&mapped));
    size_t red=0,green=0;auto data=static_cast<const unsigned char*>(mapped);
    for(size_t i=0;i<128*128;++i){red+=data[i*4]>data[i*4+1]+20;green+=data[i*4+1]>data[i*4]+20;}
    vkUnmapMemory(device,pixels);std::cout<<"Observed red pixels="<<red<<" green pixels="<<green<<'\n';check(red>100 && green>100);
    vkDestroyBuffer(device,readback,nullptr);vkFreeMemory(device,pixels,nullptr);
    renderer.mark_used(output.handle,3);
    service.activate_project("validation",2); // Same Project reopen must not rebind an old GPU result.
    check(!renderer.publish_completed_output(service,request.key,7,output.handle,1).success());
    check(renderer.retired_count()==1 && renderer.collect_retired(2)==0);
    check(!renderer.completed_output(output.handle,3,allocated).success());check(renderer.collect_retired(3)==1);
    service.shutdown();renderer.shutdown(true);vkDestroyFence(device,fence,nullptr);vkDestroyCommandPool(device,pool,nullptr);vkDestroyDevice(device,nullptr);
    destroy(instance,messenger,nullptr);vkDestroyInstance(instance,nullptr);
    std::cout<<"Actual indexed draws="<<report.indexed_draw_count<<" triangles="<<report.triangle_count
        <<" GPU output=Ready shader-read descriptor valid; red pixels="<<red<<" green pixels="<<green
        <<" Validation errors="<<errors<<" loader errors="<<loader_errors<<'\n';
    return errors?1:0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
