#include "rhi/vulkan/VulkanTextureSystem.h"
#include "assets/AssetManager.h"
#include "assets/AssetUuid.h"
#include "core/FrameDiagnostics.h"
#include "core/ResourceCommitBudget.h"
#include "core/Log.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <iostream>
#include <thread>

using namespace sentwin::rhi::vulkan;
namespace fd = sentwin::core::diagnostics;
namespace {
uint64_t errors = 0;
uint64_t loader_errors = 0;
VKAPI_ATTR VkBool32 VKAPI_CALL validation(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
    VkDebugUtilsMessageTypeFlagsEXT type, const VkDebugUtilsMessengerCallbackDataEXT* data, void*) {
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        if (type & VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT) ++errors; else ++loader_errors;
        std::cerr << data->pMessage << '\n';
    }
    return VK_FALSE;
}
void vkcheck(VkResult result) { if (result != VK_SUCCESS) throw std::runtime_error("Vulkan result " + std::to_string(result)); }
void check(bool value, const char* reason) { if (!value) throw std::runtime_error(reason); }
std::shared_ptr<sentwin::assets::TextureAsset> texture(int id, uint8_t color = 128) {
    auto t = std::make_shared<sentwin::assets::TextureAsset>(); t->handle.uuid = "texture:maintenance:" + std::to_string(id);
    t->name = "Maintenance validation"; t->width = t->height = t->mip_count = 1;
    t->format = sentwin::assets::PixelFormat::Rgba8Srgb; t->color_space = sentwin::assets::ColorSpace::Srgb;
    t->data.resize(4, std::byte{color}); t->mip_levels = {{1,1,1,0,0,0,4}}; return t;
}
uint64_t visits(fd::Counter counter) { return fd::state.counters[size_t(counter)]; }
}
int main() try {
    uint32_t count = 0; vkcheck(vkEnumerateInstanceLayerProperties(&count, nullptr));
    std::vector<VkLayerProperties> layers(count); vkcheck(vkEnumerateInstanceLayerProperties(&count, layers.data()));
    const char* layer = "VK_LAYER_KHRONOS_validation";
    if (std::none_of(layers.begin(), layers.end(), [&](const auto& l) { return std::strcmp(l.layerName, layer) == 0; })) {
        std::cout << "SKIP: Khronos Validation unavailable\n"; return 77;
    }
    Log::init(std::filesystem::temp_directory_path() / "SenTwinTextureMaintenanceValidation");
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO}; app.apiVersion = VK_API_VERSION_1_1;
    VkDebugUtilsMessengerCreateInfoEXT debug{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    debug.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    debug.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT;
    debug.pfnUserCallback = validation;
    const VkValidationFeatureEnableEXT feature = VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
    VkValidationFeaturesEXT features{VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT};
    features.enabledValidationFeatureCount = 1; features.pEnabledValidationFeatures = &feature; features.pNext = &debug;
    const char* extensions[] = {VK_EXT_DEBUG_UTILS_EXTENSION_NAME, VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME};
    VkInstanceCreateInfo create{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO}; create.pApplicationInfo = &app;
    create.enabledLayerCount = 1; create.ppEnabledLayerNames = &layer;
    create.enabledExtensionCount = 2; create.ppEnabledExtensionNames = extensions; create.pNext = &features;
    VkInstance instance; vkcheck(vkCreateInstance(&create, nullptr, &instance));
    const auto create_debug = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"));
    const auto destroy_debug = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"));
    VkDebugUtilsMessengerEXT messenger; vkcheck(create_debug(instance, &debug, nullptr, &messenger));
    vkcheck(vkEnumeratePhysicalDevices(instance, &count, nullptr));
    if (!count) { destroy_debug(instance, messenger, nullptr); vkDestroyInstance(instance, nullptr); Log::shutdown(); return 77; }
    std::vector<VkPhysicalDevice> devices(count); vkcheck(vkEnumeratePhysicalDevices(instance, &count, devices.data()));
    const auto physical = devices.front(); vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count); vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, families.data());
    uint32_t family = 0; while (family < count && !(families[family].queueFlags & VK_QUEUE_GRAPHICS_BIT)) ++family;
    check(family < count, "No graphics queue");
    float priority = 1; VkDeviceQueueCreateInfo queue_create{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queue_create.queueFamilyIndex = family; queue_create.queueCount = 1; queue_create.pQueuePriorities = &priority;
    VkDeviceCreateInfo device_create{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO}; device_create.queueCreateInfoCount = 1;
    device_create.pQueueCreateInfos = &queue_create;
    VkDevice device; vkcheck(vkCreateDevice(physical, &device_create, nullptr, &device));
    VkQueue queue; vkGetDeviceQueue(device, family, 0, &queue);
    VkCommandPoolCreateInfo pool_create{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; pool_create.queueFamilyIndex = family;
    pool_create.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VkCommandPool pool; vkcheck(vkCreateCommandPool(device, &pool_create, nullptr, &pool));
    {
        AssetManager assets; GpuUploadQueue uploads; VulkanTextureSystem system; std::string error; uint64_t frame = 1;
        const auto project=sentwin::core::ProjectContext::legacy_development(
            std::filesystem::temp_directory_path()/("SenTwin-TextureMaintenance-"+generate_asset_uuid()), "Texture maintenance fixture", "texture-maintenance-fixture");
        check(project.ensure_writable_directories(),"Texture disk fixture directories");
        sentwin::assets::RuntimeAssetRegistrySnapshot snapshot;snapshot.project_uuid=project.project_uuid;
        sentwin::assets::AssetRegistryEntry ui_entry;ui_entry.handle=texture(500)->handle;
        ui_entry.type=sentwin::assets::AssetType::Texture;ui_entry.relative_path="native.texture";
        check(snapshot.assets.register_asset(ui_entry)==sentwin::assets::AssetRegistrationResult::Added,"UI fixture registry entry");
        auto disk_normal=texture(501);
        disk_normal->format=sentwin::assets::PixelFormat::Rgba8Unorm;
        disk_normal->color_space=sentwin::assets::ColorSpace::Linear;
        disk_normal->usage=sentwin::assets::TextureUsage::Normal;
        const std::filesystem::path relative="normal.texture";
        check(sentwin::assets::ModelArtifactWriter::write(*disk_normal,project.artifact_root()/relative,&error),error.c_str());
        check(snapshot.artifacts.register_asset({disk_normal->handle,sentwin::assets::AssetType::Texture,relative})==
            sentwin::assets::AssetRegistrationResult::Added,"Normal fixture artifact registry entry");
        check(assets.install_runtime_registry_snapshot(project,std::move(snapshot),&error),error.c_str());
        check(uploads.init(physical, device, pool, queue, GpuUploadQueue::kDefaultFrameBudget, &error, false), error.c_str());
        {sentwin::core::ResourceCommitBudget exhausted;
            sentwin::core::CommitFrameBinding host(exhausted,1);
            exhausted.finish(sentwin::core::CommitLane::Model,sentwin::core::CommitReason::ModelPublish,0,20);
            check(system.init(physical, device, uploads, assets, &error), error.c_str());
            check(sentwin::core::active_resource_commit_budget==&exhausted,"Lifecycle budget suspension did not restore host context");}
        system.notify_scene_changed(1); system.begin_frame(frame++);
        for (int i = 0; i < 256; ++i) check(system.register_texture(texture(i)), "Texture registration");
        sentwin::core::ResourceCommitBudget commit_budget;
        auto settle = [&] {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
            bool inject_exhausted=true;
            do {
                sentwin::core::CommitFrameBinding commit_frame(commit_budget,frame);
                const bool gated=inject_exhausted;inject_exhausted=false;
                if(gated)commit_budget.finish(sentwin::core::CommitLane::Model,sentwin::core::CommitReason::ModelPublish,0,20);
                uploads.process_frame();
                if(gated)check(uploads.statistics().frame_copy_count==0,"Real Vulkan upload bypassed exhausted shared CPU budget");
                { fd::Frame diagnostics(true, nullptr); system.begin_frame(frame++);
                  check(visits(fd::Counter::TextureUploadVisit) <= 64, "Upload polling not bounded"); }
                check(std::chrono::steady_clock::now() < deadline, "GPU upload did not settle");
                std::this_thread::yield();
            } while (!uploads.idle() || system.statistics().pending_uploads);
        };
        settle(); check(system.statistics().gpu_cache_entries == 263, "Not all real uploads published");
        auto conflicting=texture(0);conflicting->format=sentwin::assets::PixelFormat::Rgba8Unorm;
        conflicting->color_space=sentwin::assets::ColorSpace::Linear;
        check(!system.register_texture(conflicting), "Same UUID reused an incompatible cached GPU format");
        VulkanMaterialTextureDemand wrong_sampling;wrong_sampling.texture_refs[1]=texture(0)->handle;
        const auto wrong=system.request_material(wrong_sampling);
        for(int i=0;i<2000;++i)check(system.request_material(wrong_sampling)==wrong,"Mismatch descriptor was rebuilt per query");
        check(wrong.valid() && system.statistics().sampling_mismatches==1 &&
            system.statistics().gpu_cache_entries==263, "Mismatch did not use a stable semantic fallback");
        auto native_data=texture(500);native_data->format=sentwin::assets::PixelFormat::Rgba8Unorm;
        native_data->color_space=sentwin::assets::ColorSpace::Linear;
        check(system.register_texture(native_data), "Linear UI texture registration");settle();
        const auto ui_native=system.request_ui_image(native_data->handle);
        VulkanMaterialTextureDemand wrong_color;wrong_color.texture_refs[0]=native_data->handle;
        check(ui_native.state==VulkanUiTextureState::Ready && ui_native.handle.valid() &&
            ui_native.handle!=system.request_material(wrong_color),
            "Native UI sampling and material color-slot fallback shared an incorrect descriptor");
        system.invalidate(native_data->handle.uuid,"Fixture native UI sampling finished");
        auto changed_format=texture(500);
        check(system.register_texture(changed_format),"New format was not admitted after explicit invalidation");
        auto conflicting_pending=*changed_format;conflicting_pending.format=sentwin::assets::PixelFormat::Rgba8Unorm;
        conflicting_pending.color_space=sentwin::assets::ColorSpace::Linear;
        check(!system.register_texture(std::make_shared<sentwin::assets::TextureAsset>(conflicting_pending)),
            "Pending same UUID reused an incompatible upload interpretation");
        settle();check(system.request_material(wrong_color).valid(),"Reimported color binding failed");
        system.invalidate(native_data->handle.uuid,"Fixture new-format texture finished");
        VulkanTextureHandle visible;
        for (int i = 0; i < 256; ++i) { VulkanMaterialTextureDemand demand; demand.texture_refs[0] = texture(i)->handle;
            const auto handle = system.request_material(demand); check(handle.valid(), "Descriptor creation"); if (!i) visible = handle; }
        const auto resident_generation = system.residency_generation();
        for (int i = 0; i < 420; ++i) {
            fd::Frame diagnostics(true, nullptr); system.begin_frame(frame++); system.touch_descriptor(visible.bindable_descriptor());
            check(system.statistics().residency.reference_count == 1, "Cached descriptor did not renew texture demand");
            check(visits(fd::Counter::TextureDescriptorVisit) <= 64 && visits(fd::Counter::TextureRetirementVisit) <= 64 &&
                visits(fd::Counter::TextureStatisticsVisit) == 0, "Descriptor/retirement/statistics walked unbounded history");
            if (i == 100) system.notify_scene_changed(2); // independent visible consumer survives an empty Scene
        }
        check(system.statistics().descriptor_count == 2 && system.residency_generation() == resident_generation,
            "Descriptor churn rebuilt warm texture membership or live descriptor was freed");

        // Old upload for the exact same UUID/key must not win or suppress a new admission.
        system.invalidate(texture(0)->handle.uuid, "Fixture replacement");
        check(system.register_texture(texture(0, 10)), "Old replacement enqueue"); uploads.process_frame();
        system.invalidate(texture(0)->handle.uuid, "Fixture rapid replacement");
        check(system.register_texture(texture(0, 240)), "Fresh same-key enqueue");
        system.notify_scene_changed(3); settle();
        check(system.statistics().residency.failed_count == 0 && system.statistics().gpu_cache_entries == 263,
            "Stale upload replaced/failed/suppressed the fresh shared upload");
        for (int i = 0; i < 256; ++i) system.invalidate(texture(i)->handle.uuid, "Fixture retirement");
        for (int i = 0; i < 40; ++i) {
            fd::Frame diagnostics(true, nullptr); system.begin_frame(frame++);
            check(visits(fd::Counter::TextureRetirementVisit) <= 64 && visits(fd::Counter::TextureDescriptorVisit) <= 64,
                "Retirement maintenance not bounded");
        }
        check(system.statistics().retired_textures == 0, "Retirement failed to progress fairly");
        // HDR editing changes immutable material UBO descriptors, not images
        // or pipelines. Repeated values hit the same key; obsolete gestures
        // must retire under the existing bounded cursor/cooldown policy.
        VulkanMaterialTextureDemand emission;
        for(int i=0;i<1000;++i) {
            fd::Frame diagnostics(true,nullptr);system.begin_frame(frame++);
            emission.emissive_factor={i*.01f,0,0,1};
            const auto handle=system.request_material(emission);
            check(handle.valid()&&system.request_material(emission)==handle,"Same emissive factor rebuilt a descriptor");
            check(system.statistics().descriptor_count<400,"Emissive descriptor history grew without retirement");
            check(visits(fd::Counter::TextureDescriptorVisit)<=64,"Emissive cleanup exceeded scan budget");
        }
        for(int i=0;i<400;++i)system.begin_frame(frame++);
        check(system.statistics().descriptor_count==1,"Emissive UBO descriptors leaked after cooldown");
        VulkanMaterialTextureDemand strengths;
        const auto original=system.request_material(strengths);
        strengths.normal_scale=2;
        const auto normal_strength=system.request_material(strengths);
        strengths.occlusion_strength=.5f;
        const auto both_strengths=system.request_material(strengths);
        check(original.valid()&&normal_strength.valid()&&both_strengths.valid()&&
            original!=normal_strength&&normal_strength!=both_strengths&&both_strengths!=original&&
            system.request_material(strengths)==both_strengths,"Material strength changes did not reach the immutable GPU descriptor key");
        check(system.register_texture(texture(1001)) && system.register_texture(texture(1002)), "Fallback demand setup");
        VulkanMaterialTextureDemand demand_a, demand_b;
        demand_a.texture_refs[0] = texture(1001)->handle; demand_b.texture_refs[0] = texture(1002)->handle;
        const auto fallback_a = system.request_material(demand_a), fallback_b = system.request_material(demand_b);
        check(fallback_a != fallback_b, "Different Loading textures aliased one descriptor demand owner");
        system.begin_frame(frame++); system.touch_descriptor(fallback_b.bindable_descriptor());
        check(system.statistics().residency.reference_count == 1, "Deleted fallback consumer retained another texture's demand");
        // A real on-disk texture unlike register_texture() above. Demand is
        // admitted before the GPU format is known. The exact same generation
        // must reach Resident and replace the material's fallback descriptor.
        VulkanMaterialTextureDemand normal_on_disk;
        normal_on_disk.texture_refs[1]=disk_normal->handle;normal_on_disk.normal_scale=2;
        const auto loading=system.request_material(normal_on_disk);
        auto loaded=loading;
        const auto disk_deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
        do {
            uploads.process_frame();system.begin_frame(frame++);
            loaded=system.request_material(normal_on_disk);
            check(system.statistics().residency.failed_count==0,"Disk-backed Normal texture was incorrectly rejected at GPU handoff");
            check(std::chrono::steady_clock::now()<disk_deadline,"Disk-backed Normal texture did not become resident");
            std::this_thread::yield();
        } while(loaded==loading);
        check(loaded.valid()&&system.request_material(normal_on_disk)==loaded,"Disk-backed Normal binding did not settle");
        check(system.register_texture(texture(1000)), "Shutdown pending enqueue"); uploads.process_frame();
        system.begin_shutdown(); uploads.begin_shutdown(); check(uploads.drain().success, "Drain failed");
        vkcheck(vkDeviceWaitIdle(device)); // test teardown barrier only, not per-frame production maintenance
        system.shutdown(); uploads.shutdown();
    }
    vkDestroyCommandPool(device, pool, nullptr); vkDestroyDevice(device, nullptr);
    destroy_debug(instance, messenger, nullptr); vkDestroyInstance(instance, nullptr);
    std::cout << "TEXTURE_VULKAN_MAINTENANCE Cache=256 Checks<=64 SharedCommitBudget=1 CachedDemand=1 RapidReplace/Scene/Shutdown ValidationErrors=" << errors
        << " LoaderEnvironmentErrors=" << loader_errors << '\n';
    Log::shutdown(); return errors ? 1 : 0;
} catch (const std::exception& error) { std::cerr << error.what() << '\n'; Log::shutdown(); return 1; }
