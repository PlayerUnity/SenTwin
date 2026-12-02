#include "rhi/vulkan/preview/VulkanAssetPreviewRenderer.h"
#include "math/PbrLighting.h"
#include "scene/ViewDisplaySettings.h"
#include "assets/artifact/ModelArtifact.h"
#include "rhi/vulkan/GpuTexture.h"
#include "core/Log.h"
#include <glm/gtc/packing.hpp>
#include "VulkanBufferUtils.h"
#include "editor/preview/AssetPreviewService.h"
#include "editor/preview/MaterialPreviewProvider.h"
#include <fstream>
#include <iostream>
#include <thread>
#include <chrono>
#include <cstring>
#include <algorithm>
#include <stdexcept>
#include <source_location>
#include <array>
using namespace sentwin::rhi::vulkan::preview;
using namespace sentwin::rhi::vulkan;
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
class PreparedModelProvider final:public sentwin::editor::preview::IAssetPreviewProvider {
public:
    sentwin::editor::preview::AssetPreviewType preview_type()const noexcept override{return sentwin::editor::preview::AssetPreviewType::Model;}
    std::string_view provider_name()const noexcept override{return "Prepared validation model";}
    sentwin::editor::preview::AssetPreviewCpuResult prepare_cpu(const sentwin::editor::preview::AssetPreviewRequest& request)override{
        sentwin::editor::preview::AssetPreviewCpuResult result;result.key=request.key;result.request_generation=request.request_generation;
        result.state=sentwin::editor::preview::AssetPreviewState::ReadyForGpu;result.render_payload=payload;return result;
    }
    std::shared_ptr<sentwin::editor::preview::ModelPreviewPayload> payload;
};
}
int main() try {
    Log::init(std::filesystem::temp_directory_path()/"SenTwinMaterialIBLPreview","SenTwinModelPreviewValidationTests");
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
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};require(vkBeginCommandBuffer(command,&begin));
    VulkanAssetPreviewRenderer renderer({},VulkanAssetPreviewBudget{128u*1024u*1024u,8u*1024u*1024u,8});
    check(renderer.initialize(physical,device).success());PreviewGpuOutput allocated;
    check(renderer.acquire(128,false,allocated).success());
    sentwin::editor::preview::ModelPreviewPayload payload;payload.bounds=Aabb(glm::vec3(-1),glm::vec3(1));
    payload.complete_outline=true;payload.chunk_count=2;payload.mesh_count=2;
    for(int i=0;i<2;++i){sentwin::editor::preview::ModelPreviewDrawItem draw;draw.mesh_uuid=i?"right":"left";draw.chunk_index=i;
        draw.vertices={{{-0.8f,-0.7f,0.f},{0,0,1},{}},{{0.8f,-0.7f,0.f},{0,0,1},{}},{{0,0.7f,0.f},{0,0,1},{}}};
        draw.indices={0,1,2};draw.transform[0][0]=i?-0.45f:0.45f;draw.transform[3][0]=i?0.5f:-0.5f;
        draw.base_color=i?glm::vec4(0.1f,0.9f,0.1f,1):glm::vec4(0.9f,0.1f,0.1f,1);payload.draws.push_back(draw);}
    auto vertex=shader("asset_preview_model.vert.spv"),fragment=shader("asset_preview_model.frag.spv");PreviewDrawReport report;
    auto provider=std::make_shared<PreparedModelProvider>();provider->payload=std::make_shared<sentwin::editor::preview::ModelPreviewPayload>(payload);
    auto registry=std::make_shared<sentwin::editor::preview::AssetPreviewRegistry>();
    registry->register_provider(sentwin::assets::AssetType::Model,provider);
    auto demand_clock=std::chrono::steady_clock::now();sentwin::editor::preview::AssetPreviewServiceConfig demand_config;
    demand_config.admission_clock=[&]{return demand_clock;};
    sentwin::editor::preview::AssetPreviewService service(registry,demand_config);service.activate_project("validation",1);
    sentwin::editor::preview::AssetPreviewRequest request;request.key.project_uuid="validation";request.key.asset_uuid="complete-low-lod-model";
    request.key.preview_type=sentwin::editor::preview::AssetPreviewType::Model;request.key.width=request.key.height=128;
    request.asset_type=sentwin::assets::AssetType::Model;request.request_generation=7;request.project_lifecycle_operation_token=1;
    service.query_or_schedule(request);check(service.wait_for_idle(std::chrono::seconds(2)));service.pump_cpu_completions();
    for(int i=0;i<10;++i)service.query_or_schedule(request);
    check(service.take_ready_for_gpu(1,sentwin::editor::preview::AssetPreviewType::Model).size()==1);
    auto invalid=payload;invalid.draws[0].indices[0]=999;
    check(!renderer.record_model(command,allocated.handle,invalid,vertex,fragment,1,report).success());check(!report.recorded);
    check(renderer.record_model(command,allocated.handle,payload,vertex,fragment,1,report,service.gpu_session_id()).success());check(report.indexed_draw_count==2);
    // Material preview reuses the formal Shader and a cached pipeline across
    // content edits and thumbnail/Inspector sizes. Test-only descriptors use
    // the just-rendered Model image, never a separate runtime texture loader.
    VkDescriptorSetLayout texture_layout{};VkDescriptorPool texture_pool{};VkDescriptorSet texture_set{};
    std::array<VkDescriptorSetLayoutBinding,7> texture_bindings{};
    for(unsigned i=0;i<7;++i)texture_bindings[i]={i,i==6?VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
    VkDescriptorSetLayoutCreateInfo texture_info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};texture_info.bindingCount=7;texture_info.pBindings=texture_bindings.data();
    require(vkCreateDescriptorSetLayout(device,&texture_info,nullptr,&texture_layout));
    VkDescriptorPoolSize texture_sizes[]{{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,6},{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1}};
    VkDescriptorPoolCreateInfo texture_pool_info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};texture_pool_info.maxSets=1;texture_pool_info.poolSizeCount=2;texture_pool_info.pPoolSizes=texture_sizes;
    require(vkCreateDescriptorPool(device,&texture_pool_info,nullptr,&texture_pool));
    VkDescriptorSetAllocateInfo texture_alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};texture_alloc.descriptorPool=texture_pool;texture_alloc.descriptorSetCount=1;texture_alloc.pSetLayouts=&texture_layout;
    require(vkAllocateDescriptorSets(device,&texture_alloc,&texture_set));
    struct Uv {glm::mat4 transforms[6]{glm::mat4(1),glm::mat4(1),glm::mat4(1),glm::mat4(1),glm::mat4(1),glm::mat4(1)};glm::uvec4 sets[2]{};glm::vec4 emission{1,1,1,0};glm::vec4 strengths{1,1,0,0};} uv;
    VkBuffer uv_buffer{};VkDeviceMemory uv_memory{};create_vulkan_buffer(physical,device,sizeof(uv),VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,uv_buffer,uv_memory);
    void* uv_pointer{};require(vkMapMemory(device,uv_memory,0,sizeof(uv),0,&uv_pointer));std::memcpy(uv_pointer,&uv,sizeof(uv));vkUnmapMemory(device,uv_memory);
    VkDescriptorBufferInfo uv_info{uv_buffer,0,sizeof(uv)};
    std::array<VkWriteDescriptorSet,7> texture_writes{};
    for(unsigned i=0;i<7;++i){auto& w=texture_writes[i];w.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;w.dstSet=texture_set;w.dstBinding=i;w.descriptorCount=1;
        w.descriptorType=texture_bindings[i].descriptorType;if(i==6)w.pBufferInfo=&uv_info;else w.pImageInfo=&allocated.descriptor;}
    vkUpdateDescriptorSets(device,7,texture_writes.data(),0,nullptr);
    auto material_vertex=shader("asset_preview_material.vert.spv"),material_fragment=shader("asset_preview_material.frag.spv");
    PreviewMaterialDraw material_draw{texture_layout,texture_set,{0,.5f,.5f,0},false,true};
    std::array<sentwin::assets::TextureAsset,4> environment_assets;
    GpuUploadQueue environment_uploads;std::string environment_error;
    check(environment_uploads.init(physical,device,pool,queue,GpuUploadQueue::kDefaultFrameBudget,&environment_error,false));
    const char* environment_files[]{"radiance.texture","diffuse.texture","specular.texture","brdf.texture"};
    std::array<std::shared_ptr<GpuTexture>,4> environment_gpu;
    for(size_t i=0;i<4;++i){check(sentwin::assets::ModelArtifactReader::read(std::filesystem::path(PREVIEW_ENV_DIR)/environment_files[i],environment_assets[i],&environment_error));
        auto image=std::make_shared<GpuTexture>();auto ticket=image->enqueue_upload(physical,device,environment_uploads,environment_assets[i],&environment_error);check(bool(ticket));
        const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(5);
        while(!ticket->complete()){environment_uploads.process_frame();check(std::chrono::steady_clock::now()<until);}check(!ticket->failed());environment_gpu[i]=std::move(image);}
    material_draw.environment={{environment_gpu[1],environment_gpu[2],environment_gpu[3],environment_gpu[0]},environment_assets[2].mip_count};
    material_draw.environment_parameters=environment_uniform({},true,material_draw.environment.specular_mips);
    auto display_vertex=shader("player_present.vert.spv"),display_fragment=shader("view_display.frag.spv");
    material_draw.display_vertex=display_vertex;material_draw.display_fragment=display_fragment;
    {
        VulkanAssetPreviewBudget tight;tight.maximum_gpu_image_bytes=128u*128u*8u;
        VulkanAssetPreviewRenderer budgeted({},tight);check(budgeted.initialize(physical,device).success());
        PreviewGpuOutput target;PreviewDrawReport rejected;
        check(budgeted.acquire(128,false,target).success());
        check(budgeted.record_model(command,target.handle,payload,material_vertex,material_fragment,1,rejected,0,{},&material_draw).status==PreviewRenderStatus::RequestTooLarge);
        check(!rejected.recorded && budgeted.material_pipeline_count()==0 && budgeted.statistics().gpu_image_bytes==128u*128u*8u);
        budgeted.shutdown(true);
    }
    PreviewGpuOutput material_target,small_target;PreviewDrawReport material_report;
    check(renderer.acquire(128,false,material_target).success()&&renderer.acquire(64,false,small_target).success());
    check(renderer.record_model(command,material_target.handle,payload,material_vertex,material_fragment,1,material_report,service.gpu_session_id(),{},&material_draw).success());
    material_draw.factors.y=.8f;
    check(renderer.record_model(command,small_target.handle,payload,material_vertex,material_fragment,1,material_report,service.gpu_session_id(),{},&material_draw).success());
    check(renderer.material_pipeline_count()==1);
    auto sphere=sentwin::editor::preview::material_preview_sphere();sphere.draws[0].base_color={.2f,.6f,.9f,1};
    material_draw.double_sided=false;PreviewGpuOutput sphere_target;
    check(renderer.acquire(128,false,sphere_target).success());
    check(renderer.record_model(command,sphere_target.handle,sphere,material_vertex,material_fragment,1,material_report,service.gpu_session_id(),{},&material_draw).success());
    check(renderer.material_pipeline_count()==2);
    check(renderer.material_display_pipeline_count()==1);
    // Formal preview camera + BRDF + HDR blend + display reference, not only
    // a colored-pixel count. No Scene camera can enter this API.
    sentwin::editor::preview::ModelPreviewPayload pbr_payload;
    pbr_payload.bounds=Aabb(glm::vec3(-1,-1,0),glm::vec3(1,1,0));pbr_payload.complete_outline=true;
    pbr_payload.mesh_count=pbr_payload.chunk_count=1;
    sentwin::editor::preview::ModelPreviewDrawItem pbr_plane;pbr_plane.mesh_uuid="pbr-preview-quad";
    pbr_plane.vertices={{{-1,-1,0},{0,0,1},{}},{{1,-1,0},{0,0,1},{}},{{1,1,0},{0,0,1},{}},{{-1,1,0},{0,0,1},{}}};
    pbr_plane.indices={0,1,2,0,2,3};pbr_plane.base_color={.65f,.2f,.1f,1};pbr_payload.draws.push_back(pbr_plane);
    std::array<PreviewGpuOutput,2> pbr_targets;
    std::array<sentwin::editor::preview::ModelPreviewCameraSettings,2> pbr_cameras{};
    pbr_cameras[1].enabled=true;pbr_cameras[1].yaw_degrees=35;pbr_cameras[1].pitch_degrees=20;
    material_draw.factors={.4f,.6f,.5f,0};
    for(unsigned i=0;i<2;++i){
        if(i){pbr_payload.draws[0].base_color.a=.5f;material_draw.factors.w=2;material_draw.blend=true;}
        check(renderer.acquire(128,false,pbr_targets[i]).success());
        check(renderer.record_model(command,pbr_targets[i].handle,pbr_payload,material_vertex,material_fragment,1,material_report,service.gpu_session_id(),pbr_cameras[i],&material_draw).success());
    }
    check(renderer.material_pipeline_count()==3 && renderer.material_display_pipeline_count()==1);
    auto deleted=request;deleted.key.asset_uuid="deleted-during-render";
    service.query_or_schedule(deleted);check(service.wait_for_idle(std::chrono::seconds(2)));service.pump_cpu_completions();
    service.begin_frame();check(service.take_ready_for_gpu(1,sentwin::editor::preview::AssetPreviewType::Model).size()==1);
    PreviewGpuOutput deleted_target;check(renderer.acquire(128,false,deleted_target).success());
    PreviewDrawReport deleted_report;
    // Material-backed geometry exercises the NEW temporary HDR ownership under
    // the existing generic preview consumer/Generation cancellation gate.
    check(renderer.record_model(command,deleted_target.handle,payload,material_vertex,material_fragment,1,deleted_report,service.gpu_session_id(),{},&material_draw).success());
    auto expired=request;expired.key.asset_uuid="no-consumer-during-render";expired.consumer_id=sentwin::editor::preview::project_preview_consumer;
    service.query_or_schedule(expired);check(service.wait_for_idle(std::chrono::seconds(2)));service.pump_cpu_completions();
    auto expired_work=service.take_ready_for_gpu(1,sentwin::editor::preview::AssetPreviewType::Model);check(expired_work.size()==1);
    const auto expired_generation=expired_work[0].request_generation;expired_work.clear();
    PreviewGpuOutput expired_target;check(renderer.acquire(128,false,expired_target).success());
    check(renderer.record_model(command,expired_target.handle,payload,vertex,fragment,1,deleted_report,service.gpu_session_id()).success());
    PreviewGpuOutput output;check(!renderer.completed_output(allocated.handle,0,output).success() && !output.ready);
    check(!renderer.publish_completed_output(service,request.key,7,allocated.handle,0).success());
    // Test-only async readback verifies geometry, not just the clear or command count.
    VkBuffer readback{};VkDeviceMemory pixels{};
    create_vulkan_buffer(physical,device,128*128*20,VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,readback,pixels);
    VkImageMemoryBarrier image{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};image.image=allocated.image;
    image.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    image.srcQueueFamilyIndex=image.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    image.oldLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;image.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    image.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_SHADER_READ_BIT;image.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
    vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&image);
    VkBufferImageCopy copy{};copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.imageExtent={128,128,1};
    vkCmdCopyImageToBuffer(command,allocated.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readback,1,&copy);
    image.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;image.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    image.srcAccessMask=VK_ACCESS_TRANSFER_READ_BIT;image.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,0,0,nullptr,0,nullptr,1,&image);
    image.image=material_target.image;image.oldLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;image.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    image.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;image.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
    vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&image);
    copy.bufferOffset=128*128*4;vkCmdCopyImageToBuffer(command,material_target.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readback,1,&copy);
    image.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;image.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    image.srcAccessMask=VK_ACCESS_TRANSFER_READ_BIT;image.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,0,0,nullptr,0,nullptr,1,&image);
    image.image=sphere_target.image;image.oldLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;image.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    image.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;image.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
    vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&image);
    copy.bufferOffset=128*128*8;vkCmdCopyImageToBuffer(command,sphere_target.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readback,1,&copy);
    image.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;image.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    image.srcAccessMask=VK_ACCESS_TRANSFER_READ_BIT;image.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,0,0,nullptr,0,nullptr,1,&image);
    for(unsigned i=0;i<2;++i){
        image.image=pbr_targets[i].image;image.oldLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;image.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        image.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;image.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&image);
        copy.bufferOffset=128*128*(12+4*i);vkCmdCopyImageToBuffer(command,pbr_targets[i].image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readback,1,&copy);
        image.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;image.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        image.srcAccessMask=VK_ACCESS_TRANSFER_READ_BIT;image.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,0,0,nullptr,0,nullptr,1,&image);
    }
    VkBufferMemoryBarrier host{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};host.buffer=readback;host.size=VK_WHOLE_SIZE;
    host.srcQueueFamilyIndex=host.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    host.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&host,0,nullptr);
    require(vkEndCommandBuffer(command));VkFenceCreateInfo fence_info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};VkFence fence{};
    require(vkCreateFence(device,&fence_info,nullptr,&fence));VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&command;
    require(vkQueueSubmit(queue,1,&submit,fence));
    // Invalidate only AFTER real GPU submission. The target must remain alive
    // through its submission Fence even though this generation cannot publish.
    service.invalidate_asset("validation",deleted.key.asset_uuid,sentwin::editor::preview::AssetPreviewInvalidationReason::Deleted);
    demand_clock+=demand_config.demand_grace;service.begin_frame();
    check(!service.gpu_request_current(expired.key,expired_generation));
    auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
    while(vkGetFenceStatus(device,fence)==VK_NOT_READY){check(std::chrono::steady_clock::now()<deadline);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
    require(vkGetFenceStatus(device,fence));check(renderer.completed_output(allocated.handle,1,output).success() && output.ready && output.descriptor_set);
    const auto before_stale_material=renderer.statistics().gpu_image_bytes;
    check(!renderer.publish_completed_output(service,deleted.key,7,deleted_target.handle,1).success());
    check(renderer.statistics().gpu_image_bytes<before_stale_material); // completed HDR freed, stale display never Ready
    check(!renderer.publish_completed_output(service,expired.key,expired_generation,expired_target.handle,1).success());
    service.finish_gpu_request(expired.key,expired_generation);
    check(renderer.collect_retired(1)==2);
    std::cout<<"Real demand expiry after Model submission: publication rejected; target retained through Fence\n";
    check(renderer.publish_completed_output(service,request.key,7,allocated.handle,1).success());
    check(renderer.publish_completed_output(service,request.key,7,allocated.handle,1).status==PreviewRenderStatus::NoChange);
    const auto published=service.query_or_schedule(request);check(published.state==sentwin::editor::preview::AssetPreviewState::Ready && published.handle==output.handle);
    void* mapped{};require(vkMapMemory(device,pixels,0,VK_WHOLE_SIZE,0,&mapped));
    size_t red=0,green=0;auto data=static_cast<const unsigned char*>(mapped);
    for(size_t i=0;i<128*128;++i){red+=data[i*4]>data[i*4+1]+20;green+=data[i*4+1]>data[i*4]+20;}
    size_t material_red=0,material_green=0;
    for(size_t i=128*128;i<128*128*2;++i){material_red+=data[i*4]>data[i*4+1]+20;material_green+=data[i*4+1]>data[i*4]+20;}
    const auto sphere_center_blue=data[(128*128*2+64*128+64)*4+2];check(sphere_center_blue>80);
    for(unsigned i=0;i<2;++i){
        const auto preview_camera=orbit_preview_camera(pbr_payload.bounds,pbr_cameras[i]);
        const auto inverse=glm::inverse(glm::dmat4(preview_camera.projection*preview_camera.view));
        auto a=inverse*glm::dvec4(1./128,1./128,0,1),b=inverse*glm::dvec4(1./128,1./128,1,1);a/=a.w;b/=b.w;
        const auto P=glm::dvec3(a)+(glm::dvec3(b)-glm::dvec3(a))*(-a.z/(b.z-a.z));
        const glm::dvec3 B{.65,.2,.1},N{0,0,1};
        const auto V=sentwin::math::pbr::unit(glm::dvec3(preview_camera.position)-P);const double nv=std::max(0.,glm::dot(N,V));
        const auto f0=glm::mix(glm::dvec3(.04),B,.4),F=f0+(glm::dvec3(1)-f0)*std::pow(1-nv,5);
        const auto& lut=environment_assets[3];
        const double lx=nv*lut.width-.5,ly=.6*lut.height-.5;const int ix=int(std::floor(lx)),iy=int(std::floor(ly));
        auto texel=[&](int x,int y){x=std::clamp(x,0,int(lut.width)-1);y=std::clamp(y,0,int(lut.height)-1);uint16_t p[4];std::memcpy(p,lut.data.data()+(size_t(y)*lut.width+x)*8,8);
            return glm::dvec2(glm::unpackHalf1x16(p[0]),glm::unpackHalf1x16(p[1]));};
        const auto ab=glm::mix(glm::mix(texel(ix,iy),texel(ix+1,iy),lx-ix),glm::mix(texel(ix,iy+1),texel(ix+1,iy+1),lx-ix),ly-iy);
        const double C=glm::unpackHalf1x16(glm::packHalf1x16(.18f));
        auto radiance=C*((glm::dvec3(1)-F)*.6*B+f0*ab.x+ab.y)+sentwin::math::pbr::direct(B,.4,.6,N,V,glm::dvec3(.45,.75,.5));
        if(i)radiance=(radiance+glm::dvec3(.06,.07,.09))*.5; // HDR straight-alpha composition BEFORE display
        const auto* pixel=data+128*128*(12+4*i)+4*(64*128+64);
        for(int c=0;c<3;++c){const auto expected=int(std::round(sentwin::scene::display_transform(float(radiance[c]),{sentwin::scene::ToneMapping::FilmicFit,0})*255));
            if(std::abs(int(pixel[c])-expected)>1)std::cerr<<"Preview PBR pixel "<<i<<" channel "<<c<<" actual="<<int(pixel[c])<<" expected="<<expected<<'\n';
            check(std::abs(int(pixel[c])-expected)<=1);}
    }
    vkUnmapMemory(device,pixels);std::cout<<"Observed red pixels="<<red<<" green pixels="<<green<<" Material red="<<material_red<<" green="<<material_green<<'\n';check(red>100 && green>100 && material_red>100 && material_green>100);
    vkDestroyBuffer(device,readback,nullptr);vkFreeMemory(device,pixels,nullptr);
    const auto hdr_before=renderer.statistics().gpu_image_bytes;PreviewGpuOutput sphere_output;
    check(renderer.completed_output(sphere_target.handle,1,sphere_output).success());
    check(renderer.statistics().gpu_image_bytes<hdr_before);const auto released_hdr=renderer.statistics().gpu_image_bytes;
    check(renderer.completed_output(sphere_target.handle,1,sphere_output).success() && renderer.statistics().gpu_image_bytes==released_hdr);
    std::cout<<"Preview PBR camera/BRDF/FilmicFit/transparent HDR blend pixels, shared pipeline and HDR budget retirement passed\n";
    renderer.mark_used(output.handle,3);
    const auto retained_geometry=renderer.statistics().gpu_geometry_bytes;check(retained_geometry>0);
    service.activate_project("validation",2); // Same Project reopen must not rebind an old GPU result.
    check(!renderer.publish_completed_output(service,request.key,7,output.handle,1).success());
    check(renderer.retired_count()==1 && renderer.collect_retired(2)==0);
    check(renderer.statistics().gpu_geometry_bytes==retained_geometry);
    check(!renderer.completed_output(output.handle,3,allocated).success());check(renderer.collect_retired(3)==1);
    check(renderer.statistics().gpu_geometry_bytes+payload.gpu_upload_bytes()==retained_geometry);
    service.shutdown();renderer.shutdown(true);
    material_draw.environment={};environment_gpu={};environment_uploads.shutdown();
    check(renderer.statistics().gpu_geometry_bytes==0);
    vkDestroyDescriptorPool(device,texture_pool,nullptr);vkDestroyDescriptorSetLayout(device,texture_layout,nullptr);vkDestroyBuffer(device,uv_buffer,nullptr);vkFreeMemory(device,uv_memory,nullptr);
    vkDestroyFence(device,fence,nullptr);vkDestroyCommandPool(device,pool,nullptr);vkDestroyDevice(device,nullptr);
    destroy(instance,messenger,nullptr);vkDestroyInstance(instance,nullptr);
    std::cout<<"Actual indexed draws="<<report.indexed_draw_count<<" triangles="<<report.triangle_count
        <<" GPU output=Ready shader-read descriptor valid; red pixels="<<red<<" green pixels="<<green
        <<" Validation errors="<<errors<<" loader errors="<<loader_errors<<'\n';
    Log::shutdown();return errors?1:0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';Log::shutdown();return 1;}
