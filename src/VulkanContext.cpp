#include "VulkanContext.h"
#include "core/Log.h"
#include "rhi/vulkan/VulkanFeatureCapabilities.h"

#include <algorithm>
#include <cstdlib>
#include <string_view>

VKAPI_ATTR VkBool32 VKAPI_CALL VulkanContext::validation_callback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
    VkDebugUtilsMessageTypeFlagsEXT type, const VkDebugUtilsMessengerCallbackDataEXT* data, void* user) {
    const auto* category = (type & VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT) ? "Validation" :
        (type & VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT) ? "Performance" : "Loader";
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        if (type & VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT) ++static_cast<VulkanContext*>(user)->validation_errors_;
        SENTWIN_ERROR("Vulkan {}: {}", category, data->pMessage);
    } else SENTWIN_WARN("Vulkan {}: {}", category, data->pMessage);
    return VK_FALSE;
}

void VulkanContext::init(GLFWwindow* window, const char* application_name) {
    validation_errors_.store(0); validation_enabled_ = false;
    window_ = window;
    application_name_ = application_name;

    create_instance();
    create_surface();

    SENTWIN_INFO("Vulkan instance created successfully");
    print_available_gpus();
    pick_physical_device();
    create_logical_device();
}

void VulkanContext::cleanup() {
    if (device_ != VK_NULL_HANDLE) {
        vkDestroyDevice(device_, nullptr);
        device_ = VK_NULL_HANDLE;
        graphics_queue_ = VK_NULL_HANDLE;
        present_queue_ = VK_NULL_HANDLE;
    }

    if (surface_ != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(instance_, surface_, nullptr);
        surface_ = VK_NULL_HANDLE;
    }

    if (validation_messenger_ != VK_NULL_HANDLE && instance_ != VK_NULL_HANDLE) {
        const auto destroy = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance_, "vkDestroyDebugUtilsMessengerEXT"));
        if (destroy) destroy(instance_, validation_messenger_, nullptr);
        validation_messenger_ = VK_NULL_HANDLE;
    }
    if (instance_ != VK_NULL_HANDLE) {
        vkDestroyInstance(instance_, nullptr);
        instance_ = VK_NULL_HANDLE;
    }

    physical_device_ = VK_NULL_HANDLE;
    sampler_anisotropy_limit_ = 1.0f;
    timeline_semaphore_enabled_ = false;
    multi_draw_indirect_supported_ = false;
    multi_draw_indirect_enabled_ = false;
    draw_indirect_count_supported_ = false;
    draw_indirect_count_enabled_ = false;
    draw_indirect_count_uses_khr_ = false;
    window_ = nullptr;
}

void VulkanContext::create_instance() {
    uint32_t glfw_extension_count = 0;
    const char** glfw_extensions =
        glfwGetRequiredInstanceExtensions(&glfw_extension_count);

    if (glfw_extensions == nullptr || glfw_extension_count == 0) {
        throw std::runtime_error("GLFW did not provide Vulkan instance extensions");
    }

    SENTWIN_INFO("GLFW required Vulkan extensions:");
    for (uint32_t i = 0; i < glfw_extension_count; ++i) {
        SENTWIN_INFO("  {}", glfw_extensions[i]);
    }

    std::vector<const char*> enabled_layers;
    constexpr const char* kValidationLayer = "VK_LAYER_KHRONOS_validation";

#ifdef NDEBUG
    const auto* validation_option = std::getenv("SENTWIN_VULKAN_VALIDATION");
    const bool request_validation = validation_option && std::string_view(validation_option) == "1";
#else
    const bool request_validation = true;
#endif
    if (request_validation) {
        if (is_validation_layer_available(kValidationLayer)) {
            enabled_layers.push_back(kValidationLayer);
            validation_enabled_ = true;
            SENTWIN_INFO("Validation layer enabled: {}", kValidationLayer);
        } else {
            SENTWIN_WARN("Validation layer not found, continuing without it");
        }
    }

    std::vector<const char*> extensions(glfw_extensions, glfw_extensions + glfw_extension_count);
    if (validation_enabled_) extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    VkDebugUtilsMessengerCreateInfoEXT debug{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    debug.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT;
    debug.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    debug.pfnUserCallback = validation_callback; debug.pUserData = this;
    VkApplicationInfo app_info{};
    app_info.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app_info.pApplicationName = application_name_;
    app_info.applicationVersion = VK_MAKE_VERSION(0, 1, 0);
    app_info.pEngineName = "SenTwin";
    app_info.engineVersion = VK_MAKE_VERSION(0, 1, 0);
    app_info.apiVersion = VK_API_VERSION_1_2;

    VkInstanceCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    create_info.pApplicationInfo = &app_info;
    create_info.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
    create_info.ppEnabledExtensionNames = extensions.data();
    if (validation_enabled_) create_info.pNext = &debug;
    create_info.enabledLayerCount = static_cast<uint32_t>(enabled_layers.size());
    create_info.ppEnabledLayerNames = enabled_layers.data();

    check_vk(vkCreateInstance(&create_info, nullptr, &instance_),
        "Failed to create Vulkan instance");
    if (validation_enabled_) {
        const auto create = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance_, "vkCreateDebugUtilsMessengerEXT"));
        if (!create) throw std::runtime_error("Validation debug messenger unavailable");
        check_vk(create(instance_, &debug, nullptr, &validation_messenger_), "Cannot create validation debug messenger");
    }
}

void VulkanContext::create_surface() {
    check_vk(glfwCreateWindowSurface(instance_, window_, nullptr, &surface_),
        "Failed to create Vulkan surface");

    SENTWIN_INFO("Vulkan surface created successfully");
}
 
void VulkanContext::print_available_gpus() {
    uint32_t device_count = 0;
    check_vk(vkEnumeratePhysicalDevices(instance_, &device_count, nullptr),
        "Failed to enumerate Vulkan physical devices");

    if (device_count == 0) {
        SENTWIN_WARN("No Vulkan capable GPU found");
        return;
    }

    std::vector<VkPhysicalDevice> devices(device_count);
    check_vk(vkEnumeratePhysicalDevices(instance_, &device_count, devices.data()),
        "Failed to read Vulkan physical devices");

    SENTWIN_INFO("Available Vulkan devices: {}", device_count);

    for (uint32_t i = 0; i < device_count; ++i) {
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(devices[i], &properties);

        VkPhysicalDeviceFeatures features{};
        vkGetPhysicalDeviceFeatures(devices[i], &features);

        SENTWIN_INFO("[{}] {}", i, properties.deviceName);
        SENTWIN_INFO("  Type: {}", device_type_to_string(properties.deviceType));
        SENTWIN_INFO("  Vendor ID: 0x{:x}", properties.vendorID);
        SENTWIN_INFO("  Device ID: 0x{:x}", properties.deviceID);
        SENTWIN_INFO("  Vulkan API: {}", vk_version_to_string(properties.apiVersion));
        SENTWIN_INFO("  Driver Version: {}", properties.driverVersion);
        SENTWIN_INFO("  Max 2D Texture Size: {}", properties.limits.maxImageDimension2D);
        SENTWIN_INFO("  Geometry Shader: {}", features.geometryShader ? "yes" : "no");
        SENTWIN_INFO("  Tessellation Shader: {}", features.tessellationShader ? "yes" : "no");
        SENTWIN_INFO("  Sampler Anisotropy: {}", features.samplerAnisotropy ? "yes" : "no");

        QueueFamilyIndices indices = find_queue_families(devices[i]);
        SENTWIN_INFO("  Graphics Queue Family: {}",
            indices.graphics_family.has_value()
                ? std::to_string(indices.graphics_family.value())
                : "not found");
        SENTWIN_INFO("  Present Queue Family: {}",
            indices.present_family.has_value()
                ? std::to_string(indices.present_family.value())
                : "not found");
    }
}

QueueFamilyIndices VulkanContext::find_queue_families(VkPhysicalDevice device) const {
    QueueFamilyIndices indices;

    uint32_t queue_family_count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(device, &queue_family_count, nullptr);

    std::vector<VkQueueFamilyProperties> queue_families(queue_family_count);
    vkGetPhysicalDeviceQueueFamilyProperties(
        device,
        &queue_family_count,
        queue_families.data());

    for (uint32_t i = 0; i < queue_family_count; ++i) {
        if (queue_families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
            indices.graphics_family = i;
        }

        VkBool32 present_support = VK_FALSE;
        check_vk(vkGetPhysicalDeviceSurfaceSupportKHR(device, i, surface_, &present_support),
            "Failed to query Vulkan surface present support");

        if (present_support) {
            indices.present_family = i;
        }

        if (indices.is_complete()) {
            break;
        }
    }

    return indices;
}

bool VulkanContext::check_device_extension_support(VkPhysicalDevice device) const {
    uint32_t extension_count = 0;
    check_vk(vkEnumerateDeviceExtensionProperties(
        device, nullptr, &extension_count, nullptr),
        "Failed to enumerate Vulkan device extensions");

    std::vector<VkExtensionProperties> available_extensions(extension_count);
    check_vk(vkEnumerateDeviceExtensionProperties(
        device, nullptr, &extension_count, available_extensions.data()),
        "Failed to read Vulkan device extensions");

    for (const char* required_extension : kDeviceExtensions) {
        bool found = false;

        for (const VkExtensionProperties& extension : available_extensions) {
            if (std::string(extension.extensionName) == required_extension) {
                found = true;
                break;
            }
        }

        if (!found) {
            return false;
        }
    }

    return true;
}

SwapchainSupportDetails VulkanContext::query_swapchain_support(VkPhysicalDevice device) const {
    SwapchainSupportDetails details;

    check_vk(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(
        device, surface_, &details.capabilities),
        "Failed to query Vulkan surface capabilities");

    uint32_t format_count = 0;
    check_vk(vkGetPhysicalDeviceSurfaceFormatsKHR(
        device, surface_, &format_count, nullptr),
        "Failed to query Vulkan surface format count");

    if (format_count > 0) {
        details.formats.resize(format_count);
        check_vk(vkGetPhysicalDeviceSurfaceFormatsKHR(
            device, surface_, &format_count, details.formats.data()),
            "Failed to query Vulkan surface formats");
    }

    uint32_t present_mode_count = 0;
    check_vk(vkGetPhysicalDeviceSurfacePresentModesKHR(
        device, surface_, &present_mode_count, nullptr),
        "Failed to query Vulkan present mode count");

    if (present_mode_count > 0) {
        details.present_modes.resize(present_mode_count);
        check_vk(vkGetPhysicalDeviceSurfacePresentModesKHR(
            device, surface_, &present_mode_count, details.present_modes.data()),
            "Failed to query Vulkan present modes");
    }

    return details;
}

bool VulkanContext::is_device_suitable(VkPhysicalDevice device) const {
    QueueFamilyIndices indices = find_queue_families(device);
    bool extensions_supported = check_device_extension_support(device);

    bool swapchain_adequate = false;
    if (extensions_supported) {
        SwapchainSupportDetails swapchain_support = query_swapchain_support(device);
        swapchain_adequate =
            !swapchain_support.formats.empty() &&
            !swapchain_support.present_modes.empty();
    }

    return indices.is_complete() && extensions_supported && swapchain_adequate;
}

void VulkanContext::pick_physical_device() {
    uint32_t device_count = 0;
    check_vk(vkEnumeratePhysicalDevices(instance_, &device_count, nullptr),
        "Failed to enumerate Vulkan physical devices");

    if (device_count == 0) {
        throw std::runtime_error("No Vulkan capable GPU found");
    }

    std::vector<VkPhysicalDevice> devices(device_count);
    check_vk(vkEnumeratePhysicalDevices(instance_, &device_count, devices.data()),
        "Failed to read Vulkan physical devices");

    for (VkPhysicalDevice device : devices) {
        if (is_device_suitable(device)) {
            physical_device_ = device;
            break;
        }
    }

    if (physical_device_ == VK_NULL_HANDLE) {
        throw std::runtime_error("Failed to find a suitable Vulkan GPU");
    }

    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(physical_device_, &properties);

    QueueFamilyIndices indices = find_queue_families(physical_device_);

    SENTWIN_INFO("Selected GPU: {}", properties.deviceName);
    SENTWIN_INFO("Selected Graphics Queue Family: {}", indices.graphics_family.value());
    SENTWIN_INFO("Selected Present Queue Family: {}", indices.present_family.value());
}

void VulkanContext::create_logical_device() {
    QueueFamilyIndices indices = find_queue_families(physical_device_);

    std::vector<VkDeviceQueueCreateInfo> queue_create_infos;
    std::vector<uint32_t> unique_queue_families = {
        indices.graphics_family.value()
    };

    if (indices.present_family.value() != indices.graphics_family.value()) {
        unique_queue_families.push_back(indices.present_family.value());
    }

    float queue_priority = 1.0f;

    for (uint32_t queue_family : unique_queue_families) {
        VkDeviceQueueCreateInfo queue_create_info{};
        queue_create_info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        queue_create_info.queueFamilyIndex = queue_family;
        queue_create_info.queueCount = 1;
        queue_create_info.pQueuePriorities = &queue_priority;
        queue_create_infos.push_back(queue_create_info);
    }

    VkPhysicalDeviceFeatures available_device_features{};
    vkGetPhysicalDeviceFeatures(
        physical_device_, &available_device_features);
    const auto multi_draw_indirect =
        sentwin::rhi::vulkan::resolve_multi_draw_indirect_capability(
            available_device_features.multiDrawIndirect == VK_TRUE,
            true);
    multi_draw_indirect_supported_ = multi_draw_indirect.supported;
    multi_draw_indirect_enabled_ = multi_draw_indirect.enabled;

    VkPhysicalDeviceFeatures device_features{};
    // Software Vulkan and some integrated devices do not support anisotropy.
    // Texture samplers already fall back to ordinary filtering on these devices.
    device_features.samplerAnisotropy = available_device_features.samplerAnisotropy;
    device_features.multiDrawIndirect =
        multi_draw_indirect_enabled_ ? VK_TRUE : VK_FALSE;
    VkPhysicalDeviceProperties device_properties{};
    vkGetPhysicalDeviceProperties(
        physical_device_, &device_properties);
    sampler_anisotropy_limit_ = device_features.samplerAnisotropy == VK_TRUE
        ? device_properties.limits.maxSamplerAnisotropy : 1.0f;
    const bool vulkan_12 =
        VK_VERSION_MAJOR(device_properties.apiVersion) > 1 ||
        (VK_VERSION_MAJOR(device_properties.apiVersion) == 1 &&
         VK_VERSION_MINOR(device_properties.apiVersion) >= 2);
    bool draw_indirect_count_extension = false;
    if (!vulkan_12) {
        uint32_t extension_count = 0;
        vkEnumerateDeviceExtensionProperties(
            physical_device_, nullptr, &extension_count, nullptr);
        std::vector<VkExtensionProperties> extensions(extension_count);
        vkEnumerateDeviceExtensionProperties(
            physical_device_, nullptr, &extension_count,
            extensions.data());
        draw_indirect_count_extension = std::any_of(
            extensions.begin(), extensions.end(),
            [](const VkExtensionProperties& extension) {
                return std::string(extension.extensionName) ==
                    VK_KHR_DRAW_INDIRECT_COUNT_EXTENSION_NAME;
            });
    }
    VkPhysicalDeviceVulkan12Features vulkan12_features{};
    vulkan12_features.sType =
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    if (vulkan_12) {
        VkPhysicalDeviceFeatures2 available_features{};
        available_features.sType =
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        available_features.pNext = &vulkan12_features;
        vkGetPhysicalDeviceFeatures2(
            physical_device_, &available_features);
        timeline_semaphore_enabled_ =
            vulkan12_features.timelineSemaphore == VK_TRUE;
    }
    const auto draw_indirect_count =
        sentwin::rhi::vulkan::resolve_draw_indirect_count_capability(
            vulkan_12 &&
                vulkan12_features.drawIndirectCount == VK_TRUE,
            draw_indirect_count_extension,
            true);
    draw_indirect_count_supported_ =
        draw_indirect_count.supported;
    draw_indirect_count_enabled_ =
        draw_indirect_count.enabled;
    draw_indirect_count_uses_khr_ =
        draw_indirect_count_enabled_ && !vulkan_12;
    vulkan12_features.timelineSemaphore =
        timeline_semaphore_enabled_ ? VK_TRUE : VK_FALSE;
    vulkan12_features.drawIndirectCount =
        draw_indirect_count_enabled_ ? VK_TRUE : VK_FALSE;
    std::vector<const char*> enabled_extensions =
        kDeviceExtensions;
    if (!vulkan_12 && draw_indirect_count_enabled_)
        enabled_extensions.push_back(
            VK_KHR_DRAW_INDIRECT_COUNT_EXTENSION_NAME);

    VkDeviceCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    create_info.queueCreateInfoCount = static_cast<uint32_t>(queue_create_infos.size());
    create_info.pQueueCreateInfos = queue_create_infos.data();
    create_info.pEnabledFeatures = &device_features;
    create_info.pNext = vulkan_12
        ? &vulkan12_features
        : nullptr;
    create_info.enabledExtensionCount =
        static_cast<uint32_t>(enabled_extensions.size());
    create_info.ppEnabledExtensionNames =
        enabled_extensions.data();

    check_vk(vkCreateDevice(physical_device_, &create_info, nullptr, &device_),
        "Failed to create Vulkan logical device");

    vkGetDeviceQueue(device_, indices.graphics_family.value(), 0, &graphics_queue_);
    vkGetDeviceQueue(device_, indices.present_family.value(), 0, &present_queue_);

    SENTWIN_INFO("Logical device created successfully");
    SENTWIN_INFO("Graphics queue acquired");
    SENTWIN_INFO(
        "Timeline Semaphore: {}",
        timeline_semaphore_enabled_ ? "enabled" : "Fence fallback");
    SENTWIN_INFO(
        "MultiDrawIndirect: supported={}, enabled={}",
        multi_draw_indirect_supported_,
        multi_draw_indirect_enabled_);
    SENTWIN_INFO(
        "DrawIndirectCount: supported={}, enabled={}, source={}",
        draw_indirect_count_supported_,
        draw_indirect_count_enabled_,
        vulkan_12 ? "Vulkan 1.2" :
            (draw_indirect_count_extension
                ? "VK_KHR_draw_indirect_count" : "none"));
    SENTWIN_INFO("Present queue acquired");
}

bool VulkanContext::is_validation_layer_available(const char* layer_name) const {
    uint32_t layer_count = 0;
    check_vk(vkEnumerateInstanceLayerProperties(&layer_count, nullptr),
        "Failed to enumerate Vulkan instance layers");

    std::vector<VkLayerProperties> layers(layer_count);
    check_vk(vkEnumerateInstanceLayerProperties(&layer_count, layers.data()),
        "Failed to read Vulkan instance layers");

    for (const VkLayerProperties& layer : layers) {
        if (std::string(layer.layerName) == layer_name) {
            return true;
        }
    }

    return false;
}
