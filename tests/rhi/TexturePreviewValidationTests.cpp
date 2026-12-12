#include "rhi/vulkan/GpuTexture.h"
#include "editor/preview/TexturePreviewGpuBridge.h"
#include "core/Log.h"
#include <chrono>
#include <iostream>
#include <thread>
#include <cstring>
#include <stdexcept>
#include <algorithm>
using namespace sentwin::rhi::vulkan;
namespace {
int validation_errors=0;
int loader_errors=0;
VKAPI_ATTR VkBool32 VKAPI_CALL debug_callback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
    VkDebugUtilsMessageTypeFlagsEXT type,const VkDebugUtilsMessengerCallbackDataEXT* data,void*) {
    if(severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        if(type & VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT) ++validation_errors;
        else ++loader_errors;
        std::cerr<<data->pMessage<<std::endl;
    }
    return VK_FALSE;
}
void require(VkResult result) {if(result!=VK_SUCCESS)throw std::runtime_error("Vulkan call failed: "+std::to_string(result));}
void check(bool value) {if(!value)throw std::runtime_error("Real preview lifecycle assertion failed");}
class PixelProvider final:public sentwin::editor::preview::IAssetPreviewProvider {
public:
    sentwin::editor::preview::AssetPreviewType preview_type()const noexcept override {
        return sentwin::editor::preview::AssetPreviewType::Texture;
    }
    std::string_view provider_name()const noexcept override{return "Real upload lifecycle fixture";}
    sentwin::editor::preview::AssetPreviewCpuResult prepare_cpu(
        const sentwin::editor::preview::AssetPreviewRequest& request)override {
        sentwin::editor::preview::AssetPreviewCpuResult result;
        result.key=request.key;result.request_generation=request.request_generation;
        result.width=result.height=8;result.rgba8_pixels.resize(8*8*4,std::byte{128});
        result.state=sentwin::editor::preview::AssetPreviewState::ReadyForGpu;return result;
    }
};
}
int main() try {
    Log::init(std::filesystem::absolute("texture-preview-validation-logs"),"SenTwinTexturePreviewValidation");
    uint32_t count=0;require(vkEnumerateInstanceLayerProperties(&count,nullptr));
    std::vector<VkLayerProperties> layers(count);require(vkEnumerateInstanceLayerProperties(&count,layers.data()));
    const char* layer="VK_LAYER_KHRONOS_validation";
    if(std::none_of(layers.begin(),layers.end(),[&](const auto& value){return std::strcmp(value.layerName,layer)==0;})) {
        std::cout<<"SKIP: Khronos Validation Layer is unavailable\n";return 77;
    }
    const char* extensions[]={VK_EXT_DEBUG_UTILS_EXTENSION_NAME,VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME};
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};app.apiVersion=VK_API_VERSION_1_1;
    VkDebugUtilsMessengerCreateInfoEXT debug{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    debug.messageSeverity=VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    debug.messageType=VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT|VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT;
    debug.pfnUserCallback=debug_callback;
    const VkValidationFeatureEnableEXT sync=VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
    VkValidationFeaturesEXT features{VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT};
    features.enabledValidationFeatureCount=1;features.pEnabledValidationFeatures=&sync;features.pNext=&debug;
    VkInstanceCreateInfo instance_info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    instance_info.pApplicationInfo=&app;instance_info.enabledLayerCount=1;instance_info.ppEnabledLayerNames=&layer;
    instance_info.enabledExtensionCount=2;instance_info.ppEnabledExtensionNames=extensions;instance_info.pNext=&features;
    VkInstance instance;require(vkCreateInstance(&instance_info,nullptr,&instance));
    const auto create_debug=reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance,"vkCreateDebugUtilsMessengerEXT"));
    const auto destroy_debug=reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance,"vkDestroyDebugUtilsMessengerEXT"));
    VkDebugUtilsMessengerEXT messenger;require(create_debug(instance,&debug,nullptr,&messenger));
    require(vkEnumeratePhysicalDevices(instance,&count,nullptr));
    if(!count) {destroy_debug(instance,messenger,nullptr);vkDestroyInstance(instance,nullptr);return 77;}
    std::vector<VkPhysicalDevice> physicals(count);require(vkEnumeratePhysicalDevices(instance,&count,physicals.data()));
    VkPhysicalDevice physical=physicals.front();vkGetPhysicalDeviceQueueFamilyProperties(physical,&count,nullptr);
    std::vector<VkQueueFamilyProperties> families(count);vkGetPhysicalDeviceQueueFamilyProperties(physical,&count,families.data());
    uint32_t family=0;while(family<count && !(families[family].queueFlags&VK_QUEUE_GRAPHICS_BIT))++family;
    if(family==count)throw std::runtime_error("No graphics upload queue");
    float priority=1;VkDeviceQueueCreateInfo queue_info{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queue_info.queueFamilyIndex=family;queue_info.queueCount=1;queue_info.pQueuePriorities=&priority;
    VkDeviceCreateInfo device_info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};device_info.queueCreateInfoCount=1;device_info.pQueueCreateInfos=&queue_info;
    VkPhysicalDeviceFeatures supported{}, enabled{};
    vkGetPhysicalDeviceFeatures(physical, &supported);
    enabled.samplerAnisotropy = supported.samplerAnisotropy;
    device_info.pEnabledFeatures = &enabled;
    VkDevice device;require(vkCreateDevice(physical,&device_info,nullptr,&device));
    VkQueue queue;vkGetDeviceQueue(device,family,0,&queue);
    VkCommandPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pool_info.queueFamilyIndex=family;pool_info.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VkCommandPool pool;require(vkCreateCommandPool(device,&pool_info,nullptr,&pool));
    {
        GpuUploadQueue uploads;std::string error;
        if(!uploads.init(physical,device,pool,queue,GpuUploadQueue::kDefaultFrameBudget,&error,false))throw std::runtime_error(error);
        std::vector<std::shared_ptr<GpuTexture>> textures;
        std::vector<std::shared_ptr<TextureUploadTicket>> tickets;
        for(int i=0;i<3;++i) {
            sentwin::assets::TextureAsset asset;asset.handle.uuid="preview:"+std::to_string(i);
            asset.name="Validation texture preview";asset.width=asset.height=8;
            asset.format=sentwin::assets::PixelFormat::Rgba8Srgb;asset.color_space=sentwin::assets::ColorSpace::Srgb;
            asset.data.resize(8*8*4,std::byte{128});asset.mip_levels={{8,8,1,0,0,0,asset.data.size()}};
            if (i == 0) {
                const auto offset = asset.data.size();
                asset.mip_count = 2;
                asset.data.resize(offset + 4*4*4, std::byte{128});
                asset.mip_levels.push_back({4,4,1,0,1,offset,4*4*4});
            }
            auto texture=std::make_shared<GpuTexture>();
            auto ticket=texture->enqueue_upload(physical,device,uploads,asset,&error);
            if(!ticket)throw std::runtime_error(error);
            textures.push_back(texture);tickets.push_back(ticket);
        }
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
        while(std::any_of(tickets.begin(),tickets.end(),[](const auto& ticket){return !ticket->complete();})) {
            uploads.process_frame();
            if(std::chrono::steady_clock::now()>deadline)throw std::runtime_error("Upload timeout");
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        for(const auto& ticket:tickets)if(ticket->failed())throw std::runtime_error(ticket->error());
        // Same sampled-image descriptor shape as ImGui. It is allocated only after upload completion.
        VkDescriptorSetLayoutBinding binding{0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
        VkDescriptorSetLayoutCreateInfo layout_info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        layout_info.bindingCount=1;layout_info.pBindings=&binding;
        VkDescriptorSetLayout layout;require(vkCreateDescriptorSetLayout(device,&layout_info,nullptr,&layout));
        VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,3};
        VkDescriptorPoolCreateInfo descriptor_pool_info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        descriptor_pool_info.flags=VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
        descriptor_pool_info.maxSets=3;descriptor_pool_info.poolSizeCount=1;descriptor_pool_info.pPoolSizes=&size;
        VkDescriptorPool descriptors;require(vkCreateDescriptorPool(device,&descriptor_pool_info,nullptr,&descriptors));
        VkPhysicalDeviceProperties physical_properties{};
        vkGetPhysicalDeviceProperties(physical, &physical_properties);
        const auto sampler_limit = enabled.samplerAnisotropy ? physical_properties.limits.maxSamplerAnisotropy : 1.0f;
        const auto material_info = textures.front()->material_sampler_info(sampler_limit);
        check(material_info.has_value() == (sampler_limit > 1.0f));
        VkSampler material_sampler = VK_NULL_HANDLE;
        if (material_info) require(vkCreateSampler(device, &*material_info, nullptr, &material_sampler));
        for(const auto& texture:textures) {
            VkDescriptorSetAllocateInfo allocation{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
            allocation.descriptorPool=descriptors;allocation.descriptorSetCount=1;allocation.pSetLayouts=&layout;
            VkDescriptorSet set;require(vkAllocateDescriptorSets(device,&allocation,&set));
            VkDescriptorImageInfo image{texture->sampler(),texture->image_view(),VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};write.dstSet=set;write.descriptorCount=1;
            write.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;write.pImageInfo=&image;
            vkUpdateDescriptorSets(device,1,&write,0,nullptr);
            if (texture == textures.front() && material_sampler != VK_NULL_HANDLE) {
                image.sampler = material_sampler;
                vkUpdateDescriptorSets(device,1,&write,0,nullptr);
            }
            require(vkFreeDescriptorSets(device,descriptors,1,&set));
        }
        vkDestroyDescriptorPool(device,descriptors,nullptr);vkDestroyDescriptorSetLayout(device,layout,nullptr);
        if (material_sampler != VK_NULL_HANDLE) {
            vkDestroySampler(device, material_sampler, nullptr);
            std::cout << "Material sampler " << material_info->maxAnisotropy << "x validated on a resident mip chain\n";
        }
        // Exercise the production bridge with REAL upload tickets, not simulated completion.
        // Invalidated uploads must retain their Images/Memory until the shared queue completes.
        {
            using namespace sentwin::editor::preview;
            auto registry=std::make_shared<AssetPreviewRegistry>();
            registry->register_provider(sentwin::assets::AssetType::Texture,std::make_shared<PixelProvider>());
            AssetPreviewService service(registry);service.activate_project("lifecycle",1);
            std::vector<std::weak_ptr<GpuTexture>> live_images;
            std::vector<std::weak_ptr<TextureUploadTicket>> live_tickets;
            int binds=0;
            TexturePreviewGpuBridge bridge({
                [&](AssetPreviewCpuResult result,std::string& upload_error)->PreviewGpuUpload {
                    sentwin::assets::TextureAsset asset;asset.handle.uuid=result.key.asset_uuid;
                    asset.name="Real preview lifecycle texture";
                    asset.width=result.width;asset.height=result.height;
                    asset.format=sentwin::assets::PixelFormat::Rgba8Srgb;
                    asset.color_space=sentwin::assets::ColorSpace::Srgb;
                    asset.data=std::move(result.rgba8_pixels);
                    asset.mip_levels={{asset.width,asset.height,1,0,0,0,asset.data.size()}};
                    auto image=std::make_shared<GpuTexture>();
                    auto ticket=image->enqueue_upload(physical,device,uploads,asset,&upload_error);
                    check(bool(ticket));live_images.push_back(image);live_tickets.push_back(ticket);
                    return {image,[ticket]{return ticket->complete();},[ticket]{return ticket->failed();},
                        ticket,[ticket]{return ticket->timeline_value();}};
                },
                [&](const auto&){++binds;return uint64_t{1};},[](uint64_t){}
            });
            auto enqueue=[&](const char* uuid) {
                AssetPreviewRequest request;request.key={"lifecycle",uuid,1,AssetPreviewType::Texture,8,8,1};
                request.asset_type=sentwin::assets::AssetType::Texture;request.request_generation=1;
                request.project_lifecycle_operation_token=1;
                service.query_or_schedule(request);check(service.wait_for_idle(std::chrono::seconds(2)));
                service.begin_frame();service.pump_cpu_completions();
                auto results=service.take_ready_for_gpu(1);check(results.size()==1);
                bridge.enqueue(std::move(results.front()),service.gpu_session_id());return request;
            };
            const auto deleted=enqueue("delete-during-upload");
            check(live_images.size()==1);
            // Submit before invalidation; do not poll the upload completion yet.
            uploads.process_frame();
            service.invalidate_asset("lifecycle",deleted.key.asset_uuid,AssetPreviewInvalidationReason::Deleted);
            bridge.pump(&service,service.gpu_session_id(),0);
            check(!live_images.back().expired() && binds==0);
            enqueue("close-during-upload");uploads.process_frame();
            service.begin_project_close("lifecycle");service.shutdown();
            bridge.pump(nullptr,0,0);check(binds==0);
            for(size_t i=0;i<live_images.size();++i)
                if(auto ticket=live_tickets[i].lock();ticket && !ticket->complete())check(!live_images[i].expired());
            uploads.begin_shutdown();check(uploads.drain().success);
            for(const auto& ticket:live_tickets)if(auto value=ticket.lock())check(value->complete() && !value->failed());
            bridge.pump(nullptr,0,0);
            for(const auto& image:live_images)check(image.expired());
            bridge.shutdown_after_gpu_idle();check(binds==0);
            std::cout<<"Real delete/close during submitted Texture uploads: no publication; resources retained through drain\n";
        }
        uploads.begin_shutdown();if(!uploads.drain().success)throw std::runtime_error("Upload drain failed");
        textures.clear();uploads.shutdown();
    }
    vkDestroyCommandPool(device,pool,nullptr);vkDestroyDevice(device,nullptr);
    destroy_debug(instance,messenger,nullptr);vkDestroyInstance(instance,nullptr);
    std::cout<<"Real Texture preview batch upload + sampled descriptor validation errors="<<validation_errors
        <<", loader/environment errors="<<loader_errors<<"\n";
    Log::shutdown();
    return validation_errors?1:0;
} catch(const std::exception& error) {std::cerr<<error.what()<<std::endl;return 1;}
