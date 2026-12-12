// Headless production mesh.vert/mesh.frag pixel test. Readback and waits belong
// ONLY to this test, never to the frame's local-light upload path.
#include "rhi/vulkan/VulkanLocalLightSystem.h"
#include "rhi/vulkan/GpuTimestampRecorder.h"
#include "core/FrameDiagnostics.h"
#include "rhi/vulkan/EnvironmentBinding.h"
#include "rhi/vulkan/VulkanLocalShadowResources.h"
#include "rhi/vulkan/SpotShadowBinding.h"
#include "rhi/vulkan/PointShadowBinding.h"
#include "rhi/vulkan/VulkanSpotShadowDepthPass.h"
#include "scene/SpotShadowView.h"
#include "assets/environment/EnvironmentAsset.h"
#include <glm/gtc/packing.hpp>
#include "rhi/vulkan/VulkanModelDrawPass.h"
#include "scene/DirectionalShadowMaterial.h"
#include "VulkanMesh.h"
#include "VulkanBufferUtils.h"
#include "assets/import/AssimpMeshImporter.h"
#include "assets/texture/DefaultTextureAssets.h"
#include "rhi/vulkan/GpuTexture.h"
#include "math/ColorSpace.h"
#include "math/PbrLighting.h"
#include "scene/ViewDisplaySettings.h"
#include "rhi/vulkan/VulkanViewDisplaySystem.h"
#include "core/Log.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <source_location>
#include <stdexcept>
#include <chrono>
#include <iomanip>
#include <limits>
struct RuntimeUIRenderPassTestFixture {
    static void bind(VulkanContext& context,VkPhysicalDevice physical,VkDevice device) {context.physical_device_=physical;context.device_=device;}
};
#ifdef near
#undef near
#endif

using namespace sentwin::scene;
using namespace sentwin::rhi::vulkan;
namespace {
int validation_errors = 0, loader_messages = 0;
void check(bool value, std::source_location where = std::source_location::current()) {
    if (!value) throw std::runtime_error("Point light GPU check failed, line " + std::to_string(where.line()));
}
void require(VkResult result, std::source_location where=std::source_location::current()) {
    if(result!=VK_SUCCESS)throw std::runtime_error("Vulkan result "+std::to_string(result)+
        ", line "+std::to_string(where.line()));
}
VKAPI_ATTR VkBool32 VKAPI_CALL message(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
    VkDebugUtilsMessageTypeFlagsEXT type, const VkDebugUtilsMessengerCallbackDataEXT* data, void*) {
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        if (type & VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT) ++validation_errors;
        else ++loader_messages;
        std::cerr << data->pMessage << '\n';
    }
    return VK_FALSE;
}
struct CameraUniform {
    glm::mat4 view{1}, projection{1};
    glm::vec4 direction{0,0,-1,0}, color{};
    DirectionalShadowUniform shadow;
    glm::vec4 position{0,0,3,0};
};
static_assert(sizeof(CameraUniform) == 288 && offsetof(CameraUniform,position)==272);
struct MaterialUniform {
    glm::mat4 transforms[6]{glm::mat4(1),glm::mat4(1),glm::mat4(1),glm::mat4(1),glm::mat4(1),glm::mat4(1)};
    glm::uvec4 sets0{}, sets1{};
    glm::vec4 emissive_factor{1,1,1,0};
    glm::vec4 surface_strengths{1,1,0,0};
};
struct Buffer { VkBuffer buffer{}; VkDeviceMemory memory{}; void* mapped{}; };
struct Image { VkImage image{}; VkDeviceMemory memory{}; VkImageView view{}; };

class Fixture {
public:
    explicit Fixture(bool benchmark = false, std::string shader_root = POINT_SHADER_DIR,bool point_fallback=false)
        : benchmark_(benchmark),force_point_fallback_(point_fallback),shader_root_(std::move(shader_root)), extent_(benchmark ? 512u : 64u) {}
    ~Fixture();
    bool initialize();
    bool point_supported() const {return point_supported_;}
    Buffer make_buffer(VkDeviceSize size, VkBufferUsageFlags usage, const void* bytes = nullptr);
    Image make_image(VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect, unsigned size);
    VkShaderModule shader(const char* file);
    void setup();
    glm::vec4 draw(std::size_t view, std::size_t slot, bool instanced = false, bool indirect = false,
        const PushConstantObject* surface = nullptr,bool sky=false,bool blend=false,bool depth_probe=false);
    void color_sampling_tests();
    void normal_space_tests();
    void pbr_tests();
    void environment_tests();
    void environment_session_tests();
    void selection_outline_tests();
    void acceptance_measurements();
    void local_shadow_resource_tests();
    void spot_shadow_tests();
    void point_shadow_generation_tests();
    void point_shadow_lighting_tests();
    void local_shadow_acceptance();
    void shadow_cpu_audit(const std::filesystem::path& industrial_source = {}, bool compare=false, bool indexed_first=false);
    void directional_mask_tests();
    void shadow_candidate_reuse_tests();
    float point_depth_sample(VkDescriptorImageInfo,glm::vec2);
    void display_highlight(const glm::vec3& hdr);
    void set_geometry(const std::vector<Vertex>& vertices, const std::vector<std::uint32_t>& indices,
        std::vector<sentwin::assets::MeshChunk> chunks = {});
    void camera(const CameraUniform& value) {for(auto& buffer:cameras_)std::memcpy(buffer.mapped,&value,sizeof(value));}
    void camera_for(size_t view,size_t slot,const CameraUniform& value) {std::memcpy(cameras_.at(view*3+slot).mapped,&value,sizeof(value));}
    void run(VkCommandBuffer command,sentwin::rhi::vulkan::GpuTimestampRecorder* capture=nullptr,uint64_t serial=0);
    VulkanLocalLightSystem lights;
    double last_gpu_ms = 0;
private:
    bool benchmark_ = false;
    bool point_supported_=false,force_point_fallback_=false;
    std::string shader_root_;
    unsigned extent_ = 64;
    VkQueryPool timestamps_{};
    sentwin::rhi::vulkan::GpuTimestampRecorder pass_timestamps_;
    uint32_t queue_family_=UINT32_MAX;
    float timestamp_period_ = 0;
    std::uint32_t timestamp_bits_ = 0;
    VkInstance instance_{};
    VkDebugUtilsMessengerEXT messenger_{};
    VkPhysicalDevice physical_{};
    VkDevice device_{};
    VkQueue queue_{};
    VkCommandPool command_pool_{};
    VkRenderPass pass_{};
    VkFramebuffer framebuffer_{};
    VkPipelineLayout pipeline_layout_{};
    VkPipeline pipeline_{};
    VkPipeline blend_pipeline_{};
    VkPipeline depth_probe_pipeline_{};
    VkDescriptorSetLayout camera_layout_{}, material_layout_{};
    VkDescriptorPool descriptor_pool_{};
    VkSampler sampler_{}, compare_sampler_{};
    std::array<VkDescriptorSet, 6> camera_sets_{};
    VkDescriptorSet material_set_{};
    std::vector<Buffer> buffers_;
    std::vector<Image> images_;
    std::vector<VkShaderModule> shaders_;
    std::array<Buffer,6> cameras_;
    Buffer material_uv_, vertices_, indices_, instance_buffer_, indirect_, readback_;
    Image output_;
    VkDescriptorImageInfo default_color_{};
    std::shared_ptr<GpuTexture> fallback_cube_;
    std::array<Buffer,6> environment_buffers_;
    std::array<Buffer,6> spot_buffers_;
    std::array<Buffer,6> point_buffers_;
    VkDescriptorImageInfo shadow_fallback_{};
    void reset_environment();
    std::uint32_t index_count_ = 0;
    std::vector<sentwin::assets::MeshChunk> chunks_;
};

bool Fixture::initialize() {
    std::uint32_t count = 0;
    require(vkEnumerateInstanceLayerProperties(&count, nullptr));
    std::vector<VkLayerProperties> layers(count);
    require(vkEnumerateInstanceLayerProperties(&count, layers.data()));
    const char* layer = "VK_LAYER_KHRONOS_validation";
    if (!benchmark_ && std::none_of(layers.begin(), layers.end(), [&](auto& l) { return std::strcmp(l.layerName,layer)==0; }))
        return false;
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = VK_API_VERSION_1_1;
    VkDebugUtilsMessengerCreateInfoEXT debug{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    debug.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    debug.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT;
    debug.pfnUserCallback = message;
    auto sync = VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
    VkValidationFeaturesEXT validation{VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT};
    validation.pNext = &debug;
    validation.enabledValidationFeatureCount = 1;
    validation.pEnabledValidationFeatures = &sync;
    const char* extensions[]{VK_EXT_DEBUG_UTILS_EXTENSION_NAME,VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME};
    VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    info.pApplicationInfo = &app;
    info.enabledLayerCount = benchmark_ ? 0 : 1; info.ppEnabledLayerNames = &layer;
    // VK_EXT_validation_features is supplied by the enabled validation layer;
    // do not request it when timing with that layer explicitly disabled.
    info.enabledExtensionCount = benchmark_ ? 1 : 2; info.ppEnabledExtensionNames = extensions; info.pNext = benchmark_ ? nullptr : &validation;
    require(vkCreateInstance(&info,nullptr,&instance_));
    auto create = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance_,"vkCreateDebugUtilsMessengerEXT"));
    require(create(instance_,&debug,nullptr,&messenger_));
    require(vkEnumeratePhysicalDevices(instance_,&count,nullptr));
    if (!count) return false;
    std::vector<VkPhysicalDevice> devices(count);
    require(vkEnumeratePhysicalDevices(instance_,&count,devices.data()));
    physical_ = devices.front();
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(physical_,&properties);
    std::cout << "GPU: " << properties.deviceName << '\n';
    if (properties.limits.maxPushConstantsSize < sizeof(PushConstantObject)) return false;
    vkGetPhysicalDeviceQueueFamilyProperties(physical_,&count,nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(physical_,&count,families.data());
    std::uint32_t family = 0;
    while (family < count && !(families[family].queueFlags & VK_QUEUE_GRAPHICS_BIT)) ++family;
    if (family == count) return false;
    queue_family_=family;
    timestamp_period_ = properties.limits.timestampPeriod;
    timestamp_bits_ = families[family].timestampValidBits;
    if (benchmark_ && !timestamp_bits_) return false;
    float priority = 1;
    VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queue.queueFamilyIndex=family; queue.queueCount=1; queue.pQueuePriorities=&priority;
    VkDeviceCreateInfo device{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    device.queueCreateInfoCount=1; device.pQueueCreateInfos=&queue;
    require(vkCreateDevice(physical_,&device,nullptr,&device_));
    vkGetDeviceQueue(device_,family,0,&queue_);
    VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pool.queueFamilyIndex=family;
    pool.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    require(vkCreateCommandPool(device_,&pool,nullptr,&command_pool_));
    if (sentwin::rhi::vulkan::timestamp_support(physical_,family).state==sentwin::core::diagnostics::GpuSampleState::Valid) {
        VkQueryPoolCreateInfo queries{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        queries.queryType=VK_QUERY_TYPE_TIMESTAMP; queries.queryCount=sentwin::core::diagnostics::gpu_query_stride;
        require(vkCreateQueryPool(device_,&queries,nullptr,&timestamps_));
    }
    pass_timestamps_.configure(device_,timestamps_,1,sentwin::rhi::vulkan::timestamp_support(physical_,family));
    if (benchmark_) {
        std::cout << "Benchmark: validation OFF, target 512x512 RGBA32F, MSAA1, GPU render-pass timestamps; config "
            << SENTWIN_TEST_CONFIGURATION << '\n';
        std::cout<<"Device driver_version_raw="<<properties.driverVersion<<" timestamp_period_ns="<<timestamp_period_<<" timestamp_bits="<<timestamp_bits_<<'\n';
    }
    lights.initialize(physical_,device_,3);
    return true;
}

Buffer Fixture::make_buffer(VkDeviceSize size, VkBufferUsageFlags usage, const void* bytes) {
    Buffer result;
    create_vulkan_buffer(physical_,device_,size,usage,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,result.buffer,result.memory);
    require(vkMapMemory(device_,result.memory,0,size,0,&result.mapped));
    if (bytes) std::memcpy(result.mapped,bytes,static_cast<std::size_t>(size));
    buffers_.push_back(result);
    return result;
}
Image Fixture::make_image(VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect, unsigned size) {
    Image result;
    create_vulkan_image(physical_,device_,size,size,format,VK_IMAGE_TILING_OPTIMAL,usage,
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,result.image,result.memory);
    result.view=create_vulkan_image_view(device_,result.image,format,aspect);
    images_.push_back(result);
    return result;
}
VkShaderModule Fixture::shader(const char* file) {
    std::ifstream input(std::filesystem::path(shader_root_)/file,std::ios::binary|std::ios::ate);
    check(bool(input));
    const auto bytes=input.tellg();
    check(bytes > 0 && std::size_t(bytes)%4==0);
    std::vector<std::uint32_t> code(std::size_t(bytes)/4);
    input.seekg(0); input.read(reinterpret_cast<char*>(code.data()),bytes);
    VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize=std::size_t(bytes); info.pCode=code.data();
    VkShaderModule result{};
    require(vkCreateShaderModule(device_,&info,nullptr,&result));
    shaders_.push_back(result);
    return result;
}
void Fixture::run(VkCommandBuffer command,sentwin::rhi::vulkan::GpuTimestampRecorder* capture,uint64_t serial) {
    require(vkEndCommandBuffer(command));
    VkFenceCreateInfo fence_info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkFence fence{};
    require(vkCreateFence(device_,&fence_info,nullptr,&fence));
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount=1; submit.pCommandBuffers=&command;
    const auto submitted_ns=capture?sentwin::core::diagnostics::monotonic_nanoseconds():0;
    require(vkQueueSubmit(queue_,1,&submit,fence));
    if(capture)capture->submitted(0,serial,submitted_ns);
    require(vkWaitForFences(device_,1,&fence,VK_TRUE,10'000'000'000));
    vkDestroyFence(device_,fence,nullptr);
    vkFreeCommandBuffers(device_,command_pool_,1,&command);
}

void Fixture::setup() {
    const CameraUniform camera_data;
    for(auto& buffer:cameras_)buffer=make_buffer(sizeof(camera_data),VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,&camera_data);
    const MaterialUniform material_data;
    material_uv_=make_buffer(sizeof(material_data),VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,&material_data);
    const GpuInstanceData instance_data{glm::mat4(1),glm::mat4(1),glm::vec4(.2f,.2f,.2f,1),glm::vec4(0,1,.5f,2048)};
    instance_buffer_=make_buffer(sizeof(instance_data),VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,&instance_data);
    readback_=make_buffer(extent_*extent_*sizeof(glm::vec4),VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    output_=make_image(VK_FORMAT_R32G32B32A32_SFLOAT,
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_SAMPLED_BIT,VK_IMAGE_ASPECT_COLOR_BIT,extent_);
    const auto texture=make_image(VK_FORMAT_R8G8B8A8_UNORM,
        VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT,VK_IMAGE_ASPECT_COLOR_BIT,1);
    const auto depth=make_image(VK_FORMAT_D32_SFLOAT,
        VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
        VK_IMAGE_ASPECT_DEPTH_BIT,1);
    VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    alloc.commandPool=command_pool_; alloc.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY; alloc.commandBufferCount=1;
    VkCommandBuffer command{};
    require(vkAllocateCommandBuffers(device_,&alloc,&command));
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    require(vkBeginCommandBuffer(command,&begin));
    const std::array<Image,2> sampled{texture,depth};
    for (unsigned i=0;i<2;++i) {
        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        barrier.image=sampled[i].image;
        barrier.subresourceRange={static_cast<VkImageAspectFlags>(i?VK_IMAGE_ASPECT_DEPTH_BIT:VK_IMAGE_ASPECT_COLOR_BIT),0,1,0,1};
        barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        barrier.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED; barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,
            0,0,nullptr,0,nullptr,1,&barrier);
        if (i) {
            const VkClearDepthStencilValue clear{0,0}; // Fully shadows receiver when enabled.
            vkCmdClearDepthStencilImage(command,depth.image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&clear,1,&barrier.subresourceRange);
        } else {
            const VkClearColorValue clear{{1,1,1,1}};
            vkCmdClearColorImage(command,texture.image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&clear,1,&barrier.subresourceRange);
        }
        barrier.oldLayout=barrier.newLayout;
        barrier.newLayout=i?VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL:VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT; barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            0,0,nullptr,0,nullptr,1,&barrier);
    }
    run(command);
    VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sampler.magFilter=sampler.minFilter=VK_FILTER_NEAREST;
    sampler.mipmapMode=VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampler.addressModeU=sampler.addressModeV=sampler.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    require(vkCreateSampler(device_,&sampler,nullptr,&sampler_));
    sampler.compareEnable=VK_TRUE; sampler.compareOp=VK_COMPARE_OP_LESS_OR_EQUAL;
    require(vkCreateSampler(device_,&sampler,nullptr,&compare_sampler_));

    VkPhysicalDeviceProperties properties{};vkGetPhysicalDeviceProperties(physical_,&properties);
    point_supported_=!force_point_fallback_&&supports_point_shadow_sampling(properties.limits);
    std::vector<VkDescriptorSetLayoutBinding> cb(point_supported_?21:14);
    for (unsigned i=0;i<4;++i) {
        cb[i].binding=i; cb[i].descriptorCount=1;
        cb[i].descriptorType=(i==0||i==3)?VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        cb[i].stageFlags=i?VK_SHADER_STAGE_FRAGMENT_BIT:VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    VkDescriptorSetLayoutCreateInfo layout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    const auto eb=environment_bindings();std::copy(eb.begin(),eb.end(),cb.begin()+4);
    const auto sb=spot_shadow_bindings();std::copy(sb.begin(),sb.end(),cb.begin()+9);
    if(point_supported_){const auto pb=point_shadow_bindings();std::copy(pb.begin(),pb.end(),cb.begin()+14);}
    layout.bindingCount=cb.size(); layout.pBindings=cb.data();
    require(vkCreateDescriptorSetLayout(device_,&layout,nullptr,&camera_layout_));
    std::array<VkDescriptorSetLayoutBinding,7> mb{};
    for (unsigned i=0;i<7;++i) {
        mb[i]={i,i==6?VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
    }
    layout.bindingCount=7; layout.pBindings=mb.data();
    require(vkCreateDescriptorSetLayout(device_,&layout,nullptr,&material_layout_));
    const std::array<VkDescriptorPoolSize,2> sizes{{{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,point_supported_?31u:25u},{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,point_supported_?102u:66u}}};
    VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool.maxSets=7; pool.poolSizeCount=2; pool.pPoolSizes=sizes.data();
    require(vkCreateDescriptorPool(device_,&pool,nullptr,&descriptor_pool_));
    const std::array<VkDescriptorSetLayout,7> layouts{camera_layout_,camera_layout_,camera_layout_,camera_layout_,camera_layout_,camera_layout_,material_layout_};
    std::array<VkDescriptorSet,7> sets{};
    VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    allocate.descriptorPool=descriptor_pool_; allocate.descriptorSetCount=7; allocate.pSetLayouts=layouts.data();
    require(vkAllocateDescriptorSets(device_,&allocate,sets.data()));
    std::copy_n(sets.begin(),6,camera_sets_.begin()); material_set_=sets[6];
    const VkDescriptorBufferInfo material_buffer{material_uv_.buffer,0,sizeof(MaterialUniform)};
    const VkDescriptorImageInfo color_image{sampler_,texture.view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    default_color_=color_image;
    const VkDescriptorImageInfo raw_image{sampler_,depth.view,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    shadow_fallback_=raw_image;
    if(point_supported_){const PointShadowUniform empty;
        for(unsigned i=0;i<6;++i){point_buffers_[i]=make_buffer(sizeof(empty),VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,&empty);
            std::array<VkDescriptorImageInfo,6> defaults;defaults.fill(raw_image);write_point_shadow_binding(device_,camera_sets_[i],{point_buffers_[i].buffer,0,sizeof(empty)},defaults);}}
    const SpotShadowUniform empty_spot;
    for(size_t i=0;i<6;++i){spot_buffers_[i]=make_buffer(sizeof(empty_spot),VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,&empty_spot);
        std::array<VkDescriptorImageInfo,4> defaults;defaults.fill(raw_image);
        write_spot_shadow_binding(device_,camera_sets_[i],{spot_buffers_[i].buffer,0,sizeof(empty_spot)},defaults);}
    const VkDescriptorImageInfo compare_image{compare_sampler_,depth.view,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    for (unsigned i=0;i<7;++i) {
        const VkDescriptorBufferInfo camera_buffer{i<6?cameras_[i].buffer:VK_NULL_HANDLE,0,sizeof(CameraUniform)};
        for (unsigned b=0;b<(i==6?7u:4u);++b) {
            const auto light_buffer=i<6?lights.descriptor(i/3,i%3):VkDescriptorBufferInfo{};
            VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            write.dstSet=sets[i]; write.dstBinding=b; write.descriptorCount=1;
            write.descriptorType=i==6?mb[b].descriptorType:cb[b].descriptorType;
            write.pBufferInfo=i==6?&material_buffer:(b==0?&camera_buffer:&light_buffer);
            write.pImageInfo=i==6?&color_image:(b==1?&compare_image:&raw_image);
            vkUpdateDescriptorSets(device_,1,&write,0,nullptr);
        }
    }

    VkAttachmentDescription attachment{};
    {
        GpuUploadQueue uploads;std::string error;check(uploads.init(physical_,device_,command_pool_,queue_,GpuUploadQueue::kDefaultFrameBudget,&error,false));
        fallback_cube_=std::make_shared<GpuTexture>();auto cube=sentwin::assets::create_default_texture_asset(sentwin::assets::DefaultTextureKind::EnvironmentCube);
        auto ticket=fallback_cube_->enqueue_upload(physical_,device_,uploads,*cube,&error);check(bool(ticket));
        while(!ticket->complete())uploads.process_frame();check(!ticket->failed());uploads.shutdown();
        const EnvironmentUniform value;
        for(auto& buffer:environment_buffers_)buffer=make_buffer(sizeof(value),VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,&value);
        reset_environment();
    }
    attachment.format=VK_FORMAT_R32G32B32A32_SFLOAT; attachment.samples=VK_SAMPLE_COUNT_1_BIT;
    attachment.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR; attachment.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
    attachment.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED; attachment.finalLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    VkAttachmentReference reference{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS; subpass.colorAttachmentCount=1; subpass.pColorAttachments=&reference;
    VkSubpassDependency dependency{};
    dependency.srcSubpass=0; dependency.dstSubpass=VK_SUBPASS_EXTERNAL;
    dependency.srcStageMask=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT; dependency.dstStageMask=VK_PIPELINE_STAGE_TRANSFER_BIT;
    dependency.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT; dependency.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
    VkRenderPassCreateInfo render_pass{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    render_pass.attachmentCount=1; render_pass.pAttachments=&attachment;
    render_pass.subpassCount=1; render_pass.pSubpasses=&subpass;
    render_pass.dependencyCount=1; render_pass.pDependencies=&dependency;
    require(vkCreateRenderPass(device_,&render_pass,nullptr,&pass_));
    VkFramebufferCreateInfo framebuffer{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    framebuffer.renderPass=pass_; framebuffer.attachmentCount=1; framebuffer.pAttachments=&output_.view;
    framebuffer.width=framebuffer.height=extent_; framebuffer.layers=1;
    require(vkCreateFramebuffer(device_,&framebuffer,nullptr,&framebuffer_));
    const std::array<VkDescriptorSetLayout,2> pipeline_layouts{camera_layout_,material_layout_};
    VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(PushConstantObject)};
    VkPipelineLayoutCreateInfo pipeline_layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pipeline_layout.setLayoutCount=2; pipeline_layout.pSetLayouts=pipeline_layouts.data();
    pipeline_layout.pushConstantRangeCount=1; pipeline_layout.pPushConstantRanges=&push;
    require(vkCreatePipelineLayout(device_,&pipeline_layout,nullptr,&pipeline_layout_));
    std::array<VkPipelineShaderStageCreateInfo,2> stages{};
    for (unsigned i=0;i<2;++i) {
        stages[i].sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[i].stage=i?VK_SHADER_STAGE_FRAGMENT_BIT:VK_SHADER_STAGE_VERTEX_BIT;
        stages[i].module=shader(i?(point_supported_?"mesh_point_shadow.frag.spv":"mesh.frag.spv"):"mesh.vert.spv"); stages[i].pName="main";
    }
    const std::array<VkVertexInputBindingDescription,2> bindings{{{0,sizeof(Vertex),VK_VERTEX_INPUT_RATE_VERTEX},{1,sizeof(GpuInstanceData),VK_VERTEX_INPUT_RATE_INSTANCE}}};
    std::array<VkVertexInputAttributeDescription,15> attributes{};
    attributes[0]={0,0,VK_FORMAT_R32G32B32_SFLOAT,offsetof(Vertex,position)};
    attributes[1]={1,0,VK_FORMAT_R32G32B32_SFLOAT,offsetof(Vertex,color)};
    attributes[2]={2,0,VK_FORMAT_R32G32B32_SFLOAT,offsetof(Vertex,normal)};
    attributes[3]={3,0,VK_FORMAT_R32G32_SFLOAT,offsetof(Vertex,texcoord0)};
    attributes[4]={4,0,VK_FORMAT_R32G32_SFLOAT,offsetof(Vertex,texcoord1)};
    for (unsigned i=0;i<10;++i) attributes[5+i]={5+i,1,VK_FORMAT_R32G32B32A32_SFLOAT,i*16};
    VkPipelineVertexInputStateCreateInfo vertex{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vertex.vertexBindingDescriptionCount=2; vertex.pVertexBindingDescriptions=bindings.data();
    vertex.vertexAttributeDescriptionCount=15; vertex.pVertexAttributeDescriptions=attributes.data();
    VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkViewport viewport{0,0,float(extent_),float(extent_),0,1}; VkRect2D scissor{{0,0},{extent_,extent_}};
    VkPipelineViewportStateCreateInfo viewport_info{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport_info.viewportCount=viewport_info.scissorCount=1; viewport_info.pViewports=&viewport; viewport_info.pScissors=&scissor;
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.polygonMode=VK_POLYGON_MODE_FILL; raster.cullMode=VK_CULL_MODE_NONE; raster.lineWidth=1;
    VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    samples.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState blend{};
    blend.colorWriteMask=15;
    VkPipelineColorBlendStateCreateInfo blending{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blending.attachmentCount=1; blending.pAttachments=&blend;
    VkGraphicsPipelineCreateInfo pipeline{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pipeline.stageCount=2; pipeline.pStages=stages.data(); pipeline.pVertexInputState=&vertex;
    pipeline.pInputAssemblyState=&assembly; pipeline.pViewportState=&viewport_info;
    pipeline.pRasterizationState=&raster; pipeline.pMultisampleState=&samples;
    pipeline.pColorBlendState=&blending; pipeline.layout=pipeline_layout_; pipeline.renderPass=pass_;
    require(vkCreateGraphicsPipelines(device_,VK_NULL_HANDLE,1,&pipeline,nullptr,&pipeline_));
#ifdef SENTWIN_POINT_DEPTH_PROBE_SHADER
    const auto formal_fragment=stages[1].module;stages[1].module=shader(SENTWIN_POINT_DEPTH_PROBE_SHADER);
    require(vkCreateGraphicsPipelines(device_,VK_NULL_HANDLE,1,&pipeline,nullptr,&depth_probe_pipeline_));stages[1].module=formal_fragment;
#endif
    blend.blendEnable=VK_TRUE;blend.srcColorBlendFactor=VK_BLEND_FACTOR_SRC_ALPHA;blend.dstColorBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.colorBlendOp=VK_BLEND_OP_ADD;blend.srcAlphaBlendFactor=VK_BLEND_FACTOR_ONE;blend.dstAlphaBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.alphaBlendOp=VK_BLEND_OP_ADD;
    require(vkCreateGraphicsPipelines(device_,VK_NULL_HANDLE,1,&pipeline,nullptr,&blend_pipeline_));
}

void Fixture::set_geometry(const std::vector<Vertex>& vertices, const std::vector<std::uint32_t>& indices,
    std::vector<sentwin::assets::MeshChunk> chunks) {
    vertices_=make_buffer(vertices.size()*sizeof(Vertex),VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,vertices.data());
    indices_=make_buffer(indices.size()*sizeof(std::uint32_t),VK_BUFFER_USAGE_INDEX_BUFFER_BIT,indices.data());
    index_count_=static_cast<std::uint32_t>(indices.size());
    chunks_=std::move(chunks);
    const VkDrawIndexedIndirectCommand indirect{index_count_,1,0,0,0};
    indirect_=make_buffer(sizeof(indirect),VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,&indirect);
}
glm::vec4 Fixture::draw(std::size_t view, std::size_t slot, bool instanced, bool indirect, const PushConstantObject* surface,bool sky,bool blend,bool depth_probe) {
    VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocate.commandPool=command_pool_; allocate.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY; allocate.commandBufferCount=1;
    VkCommandBuffer command{};
    require(vkAllocateCommandBuffers(device_,&allocate,&command));
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    require(vkBeginCommandBuffer(command,&begin));
    if (timestamps_) {
        vkCmdResetQueryPool(command,timestamps_,0,2);
        vkCmdWriteTimestamp(command,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,timestamps_,0);
    }
    VkClearValue clear{};
    VkRenderPassBeginInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    pass.renderPass=pass_; pass.framebuffer=framebuffer_; pass.renderArea={{0,0},{extent_,extent_}};
    pass.clearValueCount=1; pass.pClearValues=&clear;
    vkCmdBeginRenderPass(command,&pass,VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_GRAPHICS,depth_probe?depth_probe_pipeline_:blend?blend_pipeline_:pipeline_);
    const std::array<VkDescriptorSet,2> sets{camera_sets_.at(view*3+slot),material_set_};
    vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline_layout_,0,2,sets.data(),0,nullptr);
    const std::array<VkBuffer,2> buffers{vertices_.buffer,instance_buffer_.buffer};
    const VkDeviceSize offsets[]{0,0};
    vkCmdBindVertexBuffers(command,0,2,buffers.data(),offsets);
    vkCmdBindIndexBuffer(command,indices_.buffer,0,VK_INDEX_TYPE_UINT32);
    PushConstantObject object{glm::mat4(1),glm::mat4(1),glm::vec4(.2f,.2f,.2f,1),glm::vec4(0,1,.5f,instanced?2056:2048)};
    if(surface) {
        object=*surface;
        if(instanced) {
            const GpuInstanceData instance{object.model,object.normal_matrix,object.base_color,object.material_factors};
            std::memcpy(instance_buffer_.mapped,&instance,sizeof(instance));
            object.material_factors.w=8;
        }
    }
    vkCmdPushConstants(command,pipeline_layout_,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(object),&object);
    if(sky)vkCmdDraw(command,3,1,0,0);
    else if (indirect) vkCmdDrawIndexedIndirect(command,indirect_.buffer,0,1,sizeof(VkDrawIndexedIndirectCommand));
    else if (chunks_.empty()) vkCmdDrawIndexed(command,index_count_,1,0,0,0);
    else for (const auto& chunk : chunks_) vkCmdDrawIndexed(command,chunk.index_count,1,chunk.first_index,0,0);
    vkCmdEndRenderPass(command);
    if (timestamps_) vkCmdWriteTimestamp(command,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,timestamps_,1);
    VkBufferImageCopy copy{};
    copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}; copy.imageExtent={extent_,extent_,1};
    vkCmdCopyImageToBuffer(command,output_.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readback_.buffer,1,&copy);
    VkBufferMemoryBarrier host{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
    host.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT; host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
    host.srcQueueFamilyIndex=host.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    host.buffer=readback_.buffer; host.size=VK_WHOLE_SIZE;
    vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&host,0,nullptr);
    run(command);
    if (timestamps_) {
        std::uint64_t values[2]{};
        require(vkGetQueryPoolResults(device_,timestamps_,0,2,sizeof(values),values,sizeof(values[0]),VK_QUERY_RESULT_64_BIT));
        const auto mask=timestamp_bits_==64?~std::uint64_t(0):((std::uint64_t(1)<<timestamp_bits_)-1);
        last_gpu_ms=double((values[1]-values[0])&mask)*timestamp_period_/1.e6;
    }
    return static_cast<glm::vec4*>(readback_.mapped)[(extent_/2)*extent_+extent_/2];
}

Fixture::~Fixture() {
    if (device_) {
        // Tests submit synchronously; no pending users remain here.
        lights.cleanup();
        if (timestamps_) vkDestroyQueryPool(device_,timestamps_,nullptr);
        if (pipeline_) vkDestroyPipeline(device_,pipeline_,nullptr);
        if (blend_pipeline_) vkDestroyPipeline(device_,blend_pipeline_,nullptr);
        if (depth_probe_pipeline_) vkDestroyPipeline(device_,depth_probe_pipeline_,nullptr);
        if (pipeline_layout_) vkDestroyPipelineLayout(device_,pipeline_layout_,nullptr);
        if (framebuffer_) vkDestroyFramebuffer(device_,framebuffer_,nullptr);
        if (pass_) vkDestroyRenderPass(device_,pass_,nullptr);
        if (descriptor_pool_) vkDestroyDescriptorPool(device_,descriptor_pool_,nullptr);
        fallback_cube_.reset();
        if (camera_layout_) vkDestroyDescriptorSetLayout(device_,camera_layout_,nullptr);
        if (material_layout_) vkDestroyDescriptorSetLayout(device_,material_layout_,nullptr);
        if (sampler_) vkDestroySampler(device_,sampler_,nullptr);
        if (compare_sampler_) vkDestroySampler(device_,compare_sampler_,nullptr);
        for (const auto& buffer:buffers_) {
            vkUnmapMemory(device_,buffer.memory);
            vkDestroyBuffer(device_,buffer.buffer,nullptr);
            vkFreeMemory(device_,buffer.memory,nullptr);
        }
        for (const auto& image:images_) {
            vkDestroyImageView(device_,image.view,nullptr);
            vkDestroyImage(device_,image.image,nullptr);
            vkFreeMemory(device_,image.memory,nullptr);
        }
        for (const auto shader:shaders_) vkDestroyShaderModule(device_,shader,nullptr);
        if (command_pool_) vkDestroyCommandPool(device_,command_pool_,nullptr);
        vkDestroyDevice(device_,nullptr);
    }
    if (messenger_) {
        auto destroy=reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance_,"vkDestroyDebugUtilsMessengerEXT"));
        destroy(instance_,messenger_,nullptr);
    }
    if (instance_) vkDestroyInstance(instance_,nullptr);
}
void Fixture::reset_environment() {
    const EnvironmentUniform disabled;
    const VkDescriptorImageInfo cube{fallback_cube_->sampler(),fallback_cube_->image_view(),VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const std::array<VkDescriptorImageInfo,4> images{cube,cube,default_color_,cube};
    for(size_t i=0;i<6;++i){std::memcpy(environment_buffers_[i].mapped,&disabled,sizeof(disabled));
        write_environment_binding(device_,camera_sets_[i],{environment_buffers_[i].buffer,0,sizeof(disabled)},images);}
}

void near(glm::vec4 a, glm::vec4 b, std::source_location where=std::source_location::current()) {
    if(!(glm::length(a-b)<.0002f)) {
        std::cerr << "Pixel actual=" << a.r << ',' << a.g << ',' << a.b << ',' << a.a
            << " expected=" << b.r << ',' << b.g << ',' << b.b << ',' << b.a << '\n';
        check(false,where);
    }
}
void Fixture::environment_tests() {
    using namespace sentwin::assets;
    GpuUploadQueue uploads;std::string error;check(uploads.init(physical_,device_,command_pool_,queue_,GpuUploadQueue::kDefaultFrameBudget,&error,false));
    std::vector<std::shared_ptr<GpuTexture>> images;
    auto upload=[&](TextureAsset t){auto gpu=std::make_shared<GpuTexture>();auto ticket=gpu->enqueue_upload(physical_,device_,uploads,t,&error);check(bool(ticket));
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
        while(!ticket->complete()){uploads.process_frame();check(std::chrono::steady_clock::now()<deadline);}check(!ticket->failed());images.push_back(gpu);return gpu;};
    auto cube=[&](bool diffuse,bool white=false) {
        TextureAsset t;t.handle.uuid=white?"ibl-test-white":diffuse?"ibl-test-diffuse":"ibl-test-specular";t.name=t.handle.uuid;t.usage=TextureUsage::Data;t.format=PixelFormat::Rgba16Float;
        t.dimension=TextureDimension::TextureCube;t.array_layers=6;t.width=t.height=4;t.mip_count=diffuse?1:3;
        t.sampler.address_u=t.sampler.address_v=t.sampler.address_w=TextureAddressMode::ClampToEdge;
        const glm::vec3 face_colors[]={{4,0,0},{0,4,0},{0,0,4},{4,4,0},{4,2,1},{1,2,4}};
        for(uint32_t f=0;f<6;++f)for(uint32_t m=0;m<t.mip_count;++m){uint32_t size=4>>m;const auto offset=t.data.size();
            glm::vec3 c=white?glm::vec3(1):diffuse?glm::vec3(2,3,4):(m?glm::vec3(m==1?2:1):face_colors[f]);
            const uint16_t p[]{glm::packHalf1x16(c.r),glm::packHalf1x16(c.g),glm::packHalf1x16(c.b),glm::packHalf1x16(1)};
            for(uint32_t i=0;i<size*size;++i){const auto* b=reinterpret_cast<const std::byte*>(p);t.data.insert(t.data.end(),b,b+8);}
            t.mip_levels.push_back({size,size,1,f,m,offset,t.data.size()-offset});}return upload(std::move(t));};
    const auto diffuse=cube(true),specular=cube(false);
    TextureAsset lut;lut.handle.uuid="ibl-test-lut";lut.name="Known AB";lut.format=PixelFormat::Rgba16Float;lut.usage=TextureUsage::Data;lut.width=lut.height=1;
    const uint16_t ab[]{glm::packHalf1x16(.75f),glm::packHalf1x16(.03125f),0,glm::packHalf1x16(1)};
    lut.data.resize(8);std::memcpy(lut.data.data(),ab,8);lut.mip_levels={{1,1,1,0,0,0,8}};
    const auto brdf=upload(lut);EnvironmentImages environment{{diffuse,specular,brdf,specular},3};
    sentwin::scene::EnvironmentLightingSettings settings;
    auto set=[&](size_t view,size_t image,float gain=1,float rotation=0,bool enabled=true){settings.intensity=gain;settings.rotation_degrees=rotation;
        const auto u=environment_uniform(settings,enabled,environment.specular_mips);const auto i=view*3+image;
        std::memcpy(environment_buffers_[i].mapped,&u,sizeof(u));write_environment_binding(device_,camera_sets_[i],{environment_buffers_[i].buffer,0,sizeof(u)},environment.descriptors());};
    const std::vector<Vertex> quad{{{-1,-1,0},{1,1,1},{0,0,1},{},{}},{{1,-1,0},{1,1,1},{0,0,1},{},{}},
        {{1,1,0},{1,1,1},{0,0,1},{},{}},{{-1,1,0},{1,1,1},{0,0,1},{},{}}};set_geometry(quad,{0,1,2,0,2,3});
    CameraUniform cam;cam.color={};camera(cam);LocalLightUniform zero;
    for(size_t v=0;v<2;++v)for(size_t s=0;s<3;++s)lights.upload(v,s,zero);
    PushConstantObject material{};material.model=material.normal_matrix=glm::mat4(1);material.base_color={.7f,.25f,.08f,1};material.material_factors={1,.04f,.5f,2048};
    const glm::vec3 B(material.base_color);const auto factor=B*.75f+glm::vec3(.03125f);
    auto near=[&](glm::vec4 actual,glm::vec3 expected){if(glm::length(glm::vec3(actual)-expected)>.0005f)std::cerr<<"IBL actual "<<actual.x<<","<<actual.y<<","<<actual.z<<" expected "<<expected.x<<","<<expected.y<<","<<expected.z<<"\n";
        check(glm::length(glm::vec3(actual)-expected)<.0005f);};
    set(0,0);near(draw(0,0,false,false,&material),glm::vec3(4,2,1)*factor);
    near(draw(0,0,true,false,&material),glm::vec3(4,2,1)*factor);
    near(draw(0,0,true,true,&material),glm::vec3(4,2,1)*factor);
    {
        AssimpMeshImporter importer;MeshImportSettings imported_settings;imported_settings.import_textures=false;imported_settings.generate_lods=false;imported_settings.max_triangles_per_chunk=1;
        const auto imported=importer.import(POINT_MODEL_FIXTURE,imported_settings);check(imported.success&&imported.meshes.size()==1);
        const auto& mesh=*imported.meshes.front();check(mesh.chunks.size()==2);std::vector<Vertex> imported_vertices;
        for(size_t i=0;i<mesh.geometry.vertices.positions.size();++i){const auto p=mesh.geometry.vertices.positions[i],n=mesh.geometry.vertices.normals[i];
            imported_vertices.push_back({{p.x,p.y,p.z},{1,1,1},{n.x,n.y,n.z},{},{}});}
        set_geometry(imported_vertices,mesh.geometry.indices,mesh.chunks);
        near(draw(0,0,false,false,&material),glm::vec3(4,2,1)*factor);
        near(draw(0,0,true,false,&material),glm::vec3(4,2,1)*factor);
        near(draw(0,0,true,true,&material),glm::vec3(4,2,1)*factor);
        set_geometry(quad,{0,1,2,0,2,3});
    }
    material.material_factors.y=.5;near(draw(0,0,false,false,&material),glm::vec3(2)*factor);
    material.material_factors.y=1;near(draw(0,0,false,false,&material),factor);
    material.material_factors.y=.04;set(0,1,3,90);near(draw(0,1,false,false,&material),glm::vec3(0,4,0)*factor*3.f);
    // Each Scene/Game image has its OWN uniform and descriptor binding.
    near(draw(0,0,false,false,&material),glm::vec3(4,2,1)*factor);near(draw(1,0,false,false,&material),{});
    {
        set(1,0);
        const auto game_before = draw(1,0,false,false,&material);
        const auto preview = environment_uniform(settings, true, environment.specular_mips, true);
        std::memcpy(environment_buffers_[0].mapped, &preview, sizeof(preview));
        const auto scene_preview = draw(0,0,false,false,&material);
        check(scene_preview.r > .28f && scene_preview.r < .61f);
        near(scene_preview, B * (scene_preview.r / B.r));
        near(draw(1,0,false,false,&material), glm::vec3(game_before));
        set(0,0);
        near(draw(0,0,false,false,&material), glm::vec3(game_before));
        set(1,0,1,0,false);
        std::cout << "Scene Lighting: neutral preview and restored scene lighting, Game view unchanged\n";
    }
    material.material_factors={0,.5f,.5f,2048};
    constexpr float dielectric_specular_weight=.04f*.75f+.03125f;
    const auto spec=glm::vec3(2)*dielectric_specular_weight;
    const auto indirect_diffuse=(1.0f-dielectric_specular_weight)*B*glm::vec3(2,3,4);
    // Nonmetal diffuse must not collapse at grazing when the bound specular
    // LUT reports the same reflected energy at both test angles.
    cam.position={1,0,.005f,1};camera(cam);
    near(draw(0,0,false,false,&material),indirect_diffuse+spec);
    cam.position={0,0,3,0};camera(cam);
    near(draw(0,0,false,false,&material),indirect_diffuse+spec);
    auto ao=sentwin::assets::create_default_texture_asset(DefaultTextureKind::Occlusion);ao->data[0]=ao->data[1]=ao->data[2]=std::byte{0};const auto black=upload(*ao);
    VkDescriptorImageInfo ai{black->sampler(),black->image_view(),VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet=material_set_;w.dstBinding=4;w.descriptorCount=1;w.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;w.pImageInfo=&ai;vkUpdateDescriptorSets(device_,1,&w,0,nullptr);
    material.material_factors.w=2048+256;near(draw(0,0,false,false,&material),spec);
    MaterialUniform strength_data;strength_data.surface_strengths.y=.25f;
    std::memcpy(material_uv_.mapped,&strength_data,sizeof(strength_data));
    const auto quarter_ao=draw(0,0,false,false,&material);
    near(quarter_ao,.75f*indirect_diffuse+spec);
    strength_data.surface_strengths.y=0;
    std::memcpy(material_uv_.mapped,&strength_data,sizeof(strength_data));
    near(draw(0,0,true,true,&material),indirect_diffuse+spec);
    // AO strength must not change the direct contribution, even at black AO.
    cam.color=glm::vec4(.5f);camera(cam);set(0,0,0);
    const auto direct_unoccluded=draw(0,0,false,false,&material);
    check(glm::length(glm::vec3(direct_unoccluded))>.01f);
    strength_data.surface_strengths.y=1;
    std::memcpy(material_uv_.mapped,&strength_data,sizeof(strength_data));
    near(draw(0,0,false,false,&material),glm::vec3(direct_unoccluded));
    cam.color={};camera(cam);
    material.material_factors.w+=512;set(0,0,0);near(draw(0,0,false,false,&material),glm::vec3(1));
    MaterialUniform emission_data;emission_data.emissive_factor={4,2,1,1};
    std::memcpy(material_uv_.mapped,&emission_data,sizeof(emission_data));
    near(draw(0,0,false,false,&material),{4,2,1}); // texture multiplied by HDR factor, AO=0
    material.material_factors.w=2048+256;near(draw(0,0,false,false,&material),{4,2,1}); // no map, same linear emission
    emission_data.emissive_factor={0,0,0,1};std::memcpy(material_uv_.mapped,&emission_data,sizeof(emission_data));near(draw(0,0,false,false,&material),{});
    emission_data.emissive_factor={1,1,1,0};std::memcpy(material_uv_.mapped,&emission_data,sizeof(emission_data));
    w.pImageInfo=&default_color_;vkUpdateDescriptorSets(device_,1,&w,0,nullptr);
    // A real front-facing triangle can carry an interpolated shading normal
    // on either side of the view tangent. At mirror roughness these two cases
    // must reflect the same -Z face, not draw a black strip on one side.
    material.material_factors={1,.04f,.5f,2048};set(0,0);
    cam.projection[1][1]=-1;cam.position={0,0,1,1};camera(cam);
    auto grazing_quad=quad;
    for(auto& vertex:grazing_quad) {
        vertex.position[2]=.5f-.4f*vertex.position[0]; // visible face points partly toward +X
        vertex.normal[0]=1;vertex.normal[2]=.0001f;
    }
    set_geometry(grazing_quad,{0,1,2,0,2,3});
    const auto grazing_reference=draw(0,0,false,false,&material);
    near(grazing_reference,glm::vec3(1,2,4)*factor);
    for(float cosine:{0.f,-.06f}) {
        for(auto& vertex:grazing_quad) vertex.normal[2]=cosine;
        set_geometry(grazing_quad,{0,1,2,0,2,3});
        near(draw(0,0,false,false,&material),glm::vec3(grazing_reference));
        near(draw(0,0,true,true,&material),glm::vec3(grazing_reference));
    }
    material.model[0][0]=material.normal_matrix[0][0]=-1;
    near(draw(0,0,false,false,&material),glm::vec3(grazing_reference));
    material.model=material.normal_matrix=glm::mat4(1);
    // With the same authored normal, a genuine single-sided back face in
    // the no-cull path is not promoted to a front-facing shaded fragment.
    set_geometry(grazing_quad,{0,2,1,0,3,2});
    near(draw(0,0,false,false,&material),{});
    set_geometry(quad,{0,1,2,0,2,3});cam.projection=glm::mat4(1);
    material.material_factors={1,.04f,.5f,2048};set(0,0);cam.position={0,0,-3,0};camera(cam);
    near(draw(0,0,false,false,&material),{});
    // Identity test projection (no production Y flip) makes this the raster
    // back winding; the double-sided Shader must orient Ns toward the viewer.
    set_geometry(quad,{0,1,2,0,2,3});material.material_factors.w=2048+4;
    near(draw(0,0,false,false,&material),glm::vec3(1,2,4)*factor);
    cam.position={0,0,3,0};camera(cam);set_geometry(quad,{0,1,2,0,2,3});
    {
        VkPipelineShaderStageCreateInfo stages[2]{{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
        stages[0].stage=VK_SHADER_STAGE_VERTEX_BIT;stages[0].module=shader("procedural_sky.vert.spv");stages[0].pName="main";
        stages[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT;stages[1].module=shader("procedural_sky.frag.spv");stages[1].pName="main";
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};ia.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkViewport vp{0,0,float(extent_),float(extent_),0,1};VkRect2D scissor{{0,0},{extent_,extent_}};
        VkPipelineViewportStateCreateInfo vs{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};vs.viewportCount=vs.scissorCount=1;vs.pViewports=&vp;vs.pScissors=&scissor;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};rs.polygonMode=VK_POLYGON_MODE_FILL;rs.lineWidth=1;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState ba{};ba.colorWriteMask=15;
        VkPipelineColorBlendStateCreateInfo bs{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};bs.attachmentCount=1;bs.pAttachments=&ba;
        VkGraphicsPipelineCreateInfo pi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};pi.stageCount=2;pi.pStages=stages;pi.pVertexInputState=&vi;pi.pInputAssemblyState=&ia;
        pi.pViewportState=&vs;pi.pRasterizationState=&rs;pi.pMultisampleState=&ms;pi.pColorBlendState=&bs;pi.layout=pipeline_layout_;pi.renderPass=pass_;
        VkPipeline sky_pipeline{};require(vkCreateGraphicsPipelines(device_,VK_NULL_HANDLE,1,&pi,nullptr,&sky_pipeline));
        const auto formal=pipeline_;pipeline_=sky_pipeline;
        settings.intensity=1;settings.rotation_degrees=0;settings.background=sentwin::scene::EnvironmentBackground::Environment;
        auto u=environment_uniform(settings,true,3);std::memcpy(environment_buffers_[0].mapped,&u,sizeof(u));
        near(draw(0,0,false,false,&material,true),{4,2,1});
        settings.intensity=3;settings.rotation_degrees=90;u=environment_uniform(settings,true,3);std::memcpy(environment_buffers_[0].mapped,&u,sizeof(u));
        near(draw(0,0,false,false,&material,true),{0,12,0});
        settings.background=sentwin::scene::EnvironmentBackground::Black;u=environment_uniform(settings,true,3);std::memcpy(environment_buffers_[0].mapped,&u,sizeof(u));
        near(draw(0,0,false,false,&material,true),{});
        const auto saved_camera = cam;
        const auto saved_material = material;
        settings.intensity = 1.f;
        settings.rotation_degrees = 0.f;
        settings.background = sentwin::scene::EnvironmentBackground::Procedural;
        const auto sun_direction = glm::normalize(glm::vec3(.5f,.6f,-1.f));
        cam.view = glm::lookAtRH(glm::vec3(0), sun_direction, glm::vec3(0,1,0));
        cam.projection = glm::perspectiveRH_ZO(glm::radians(55.f), 1.f, .1f, 100.f);
        cam.direction = glm::vec4(-sun_direction, 0.f);
        for (const bool editor_sky : {false, true}) {
            material.base_color.x = editor_sky ? 1.f : 0.f;
            for (const bool daylight : {false, true}) {
                settings.procedural_sky_lighting = daylight;
                u = environment_uniform(settings, !daylight, 3);
                std::memcpy(environment_buffers_[0].mapped, &u, sizeof(u));
                cam.color = {};
                camera(cam);
                const auto disabled = draw(0,0,false,false,&material,true);
                const sentwin::scene::ViewDisplaySettings sky_display{ToneMapping::FilmicFit, .6f};
                const float sky_red = sentwin::math::linear_to_srgb(display_transform(disabled.r, sky_display));
                const float sky_blue = sentwin::math::linear_to_srgb(display_transform(disabled.b, sky_display));
                check(sky_blue - sky_red > .18f && sky_red < .75f);
                cam.color = glm::vec4(1,1,1,1);
                camera(cam);
                const auto on_axis = draw(0,0,false,false,&material,true);
                check(on_axis.r - disabled.r > 3.6f);
                const auto moved_sun = glm::normalize(glm::vec3(-1.f, .35f, .4f));
                cam.direction = glm::vec4(-moved_sun, 0.f);
                camera(cam);
                near(draw(0,0,false,false,&material,true), disabled);
                cam.direction = glm::vec4(-sun_direction, 0.f);
            }
        }
        std::cout << "Procedural sun: visible disk in Scene and Game sky, tracks Directional Light and its active state\n";
        std::cout << "Procedural sky: blue remains separated from red after Filmic display at +0.6 EV in both views\n";
        settings.procedural_sky_lighting = false;
        cam = saved_camera;
        material = saved_material;
        camera(cam);
        pipeline_=formal;vkDestroyPipeline(device_,sky_pipeline,nullptr);settings.background=sentwin::scene::EnvironmentBackground::Procedural;
    }
    // Real offline prefilter + real GPU sampling: a compact bright environment
    // lobe spreads under roughness, not merely hand-authored constant mip colors.
    EnvironmentAsset field;field.handle.uuid="environment-gpu-blur";field.name="GPU blur";field.source_uuid="field";field.source_path="field.hdr";field.source_hash="0123456789abcdef";
    field.settings={16,4,16,256};field.radiance.uuid="field-radiance";field.diffuse.uuid="field-diffuse";field.specular.uuid="field-specular";field.brdf_lut.uuid="field-lut";
    LinearPanorama panorama;panorama.width=64;panorama.height=32;
    constexpr float pi=3.14159265358979323846f;
    for(uint32_t y=0;y<32;++y)for(uint32_t x=0;x<64;++x){const float phi=((x+.5f)/64-.5f)*2*pi,theta=(y+.5f)/32*pi;
        const float z=std::sin(theta)*std::sin(phi);panorama.pixels.push_back(glm::vec3(.01f+40*std::pow(std::max(z,0.f),64.f)));}
    EnvironmentPrepared prepared;check(precompute_environment(panorama,field,true,prepared,&error));
    const auto radiance_gpu=upload(prepared.textures[0]),diffuse_gpu=upload(prepared.textures[1]),specular_gpu=upload(prepared.textures[2]),lut_gpu=upload(prepared.textures[3]);
    environment={{diffuse_gpu,specular_gpu,lut_gpu,radiance_gpu},prepared.textures[2].mip_count};
    material.base_color=glm::vec4(.8,.8,.8,1);material.material_factors={1,.04f,.5f,2048};set(0,0);
    const auto sharp=draw(0,0,false,false,&material).r;
    const float sharp_side=static_cast<const glm::vec4*>(readback_.mapped)[extent_/2*extent_+extent_-6].r;
    material.material_factors.y=1;const auto rough=draw(0,0,false,false,&material).r;
    const float rough_side=static_cast<const glm::vec4*>(readback_.mapped)[extent_/2*extent_+extent_-6].r;
    check(sharp>rough*4 && rough_side/rough>sharp_side/sharp+.3f);
    std::cout<<"GPU real prefilter blur: center sharp="<<sharp<<" rough="<<rough<<"; normalized side sharp="<<sharp_side/sharp<<" rough="<<rough_side/rough<<"\n";
    // In a unit white environment, a unit-albedo dielectric must not lose a
    // band of energy at the silhouette. Use the actual offline-baked LUT,
    // not the constant AB fixture above, with directional lighting disabled.
    const auto white=cube(true,true);
    environment={{white,white,lut_gpu,white},1};set(0,0);
    material.base_color=glm::vec4(1);material.material_factors={0,.5f,.5f,2048};
    cam.projection[1][1]=-1;
    for(float roughness:{.25f,.5f,.9f}) {
        material.material_factors.y=roughness;
        for(float cosine:{1.f,.1f,.005f}) {
            cam.position={std::sqrt(1.f-cosine*cosine),0,cosine,1};camera(cam);
            near(draw(0,0,false,false,&material),glm::vec3(1));
        }
    }
    std::cout<<"GPU IBL white environment: dielectric energy retained across roughness and grazing views\n";
    reset_environment();uploads.shutdown();
    std::cout<<"Formal RGBA16F Cube/LUT IBL pixels: dielectric/metal, roughness Mips, rotation/gain, multiview/image isolation, AO and emission passed\n";
}
void Fixture::color_sampling_tests() {
    using namespace sentwin::assets;
    GpuUploadQueue uploads;std::string error;
    check(uploads.init(physical_,device_,command_pool_,queue_,GpuUploadQueue::kDefaultFrameBudget,&error,false));
    std::vector<std::shared_ptr<GpuTexture>> textures;
    const auto upload=[&](TextureAsset asset) {
        auto texture=std::make_shared<GpuTexture>();
        auto ticket=texture->enqueue_upload(physical_,device_,uploads,asset,&error);check(bool(ticket));
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
        while(!ticket->complete()){uploads.process_frame();check(std::chrono::steady_clock::now()<deadline);}
        check(!ticket->failed() && texture->format()==asset.format);
        textures.push_back(texture);return texture;
    };
    const auto bind=[&](unsigned binding,const std::shared_ptr<GpuTexture>& texture) {
        const VkDescriptorImageInfo image{texture->sampler(),texture->image_view(),VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};write.dstSet=material_set_;
        write.dstBinding=binding;write.descriptorCount=1;write.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.pImageInfo=&image;vkUpdateDescriptorSets(device_,1,&write,0,nullptr);
    };
    // Same encoded texels, two intentional import interpretations/identities.
    TextureAsset encoded;encoded.handle.uuid="color:srgb";encoded.name="Color sampling fixture";
    encoded.width=encoded.height=1;encoded.format=PixelFormat::Rgba8Srgb;encoded.color_space=ColorSpace::Srgb;
    encoded.usage=TextureUsage::Color;encoded.data={std::byte{128},std::byte{64},std::byte{192},std::byte{96}};
    encoded.mip_levels={{1,1,1,0,0,0,4}};
    auto data=encoded;data.handle.uuid="color:linear";data.format=PixelFormat::Rgba8Unorm;
    data.color_space=ColorSpace::Linear;data.usage=TextureUsage::MetallicRoughness;
    const auto color=upload(encoded), linear=upload(data);
    const std::vector<Vertex> quad{
        {{-1,-1,.5f},{1,1,1},{0,0,1},{0,0},{}},{{1,-1,.5f},{1,1,1},{0,0,1},{1,0},{}},
        {{1,1,.5f},{1,1,1},{0,0,1},{1,1},{}},{{-1,1,.5f},{1,1,1},{0,0,1},{0,1},{}}};
    set_geometry(quad,{0,1,2,0,2,3});camera(CameraUniform{});
    const LocalLightView view{glm::mat4(1),{},64,64,true};lights.update(0,0,{},99,1,view);
    const glm::vec3 decoded{sentwin::math::srgb_to_linear(128/255.f),
        sentwin::math::srgb_to_linear(64/255.f),sentwin::math::srgb_to_linear(192/255.f)};
    const auto color_sample=[&](glm::vec4 actual,glm::vec4 expected) {
        // sRGB texture-unit conversion is not CPU FP32 bit-exact: on this GPU
        // 192/255 decodes to .52734375 versus the CPU's .527115. Keep the
        // original BRDF/linear test tolerance, and give only sRGB RGB samples
        // 5e-4 absolute error; Alpha must still match within 2e-6.
        check(glm::all(glm::lessThanEqual(glm::abs(glm::vec3(actual-expected)),glm::vec3(.0005f))));
        check(std::abs(actual.a-expected.a)<.000002f);
    };
    PushConstantObject object{glm::mat4(1),glm::mat4(1),glm::vec4(1,1,1,.8f),glm::vec4(0,1,.5f,2048+16+2)};
    bind(0,color);
    const glm::vec4 expected{decoded*(.18f*.96f),.8f*96/255.f};
    color_sample(draw(0,0,false,false,&object),expected);
    color_sample(draw(0,0,true,false,&object),expected);
    color_sample(draw(0,0,true,true,&object),expected);
    object.material_factors.w=2048+16+1; // formal Mask: rejected coverage leaves the clear untouched
    for(int path=0;path<3;++path)near(draw(0,0,path!=0,path==2,&object),glm::vec4(0));
    object.material_factors.z=.25f;
    for(int path=0;path<3;++path)color_sample(draw(0,0,path!=0,path==2,&object),glm::vec4(glm::vec3(expected),1));
    object.material_factors.z=.5f;
    object.base_color=glm::vec4(0,0,0,1);object.material_factors.w=2048+512;bind(5,color);
    color_sample(draw(0,0,false,false,&object),glm::vec4(decoded,1));
    object.base_color=glm::vec4(1);object.material_factors.w=2048+256;bind(4,linear);
    near(draw(0,0,false,false,&object),glm::vec4(glm::vec3(.18f*.96f*128/255.f),1));
    CameraUniform lit;lit.color={.5f,.4f,.3f,1};lit.position={1.f/extent_,1.f/extent_,3,0};camera(lit);
    object.base_color={.2f,.3f,.4f,1};object.material_factors={.8f,.9f,.5f,2048+64+128+1024};
    bind(2,linear);bind(3,linear);
    const auto base=glm::vec3(object.base_color);const float m=.8f*192/255.f,r=.9f*64/255.f;
    const glm::dvec3 P{1./extent_,1./extent_,.5};
    const auto value=sentwin::math::pbr::simple_environment(base,m)+glm::dvec3(lit.color)*
        sentwin::math::pbr::direct(base,m,r,{0,0,1},glm::dvec3(lit.position)-P,{0,0,1});
    near(draw(0,0,false,false,&object),glm::vec4(glm::vec3(value),1));
    // Bind the exact production defaults also used for Missing references.
    const auto flat=upload(*create_default_texture_asset(DefaultTextureKind::Normal));bind(1,flat);
    object.material_factors={0,1,.5f,2048+32};
    const auto normal_pixel=draw(0,0,false,false,&object);
    object.material_factors.w=2048;
    near(normal_pixel,draw(0,0,false,false,&object));
    // Real formal-mesh Blend pipeline, not the UI stand-in: HDR emission
    // (4,2,1) over a zero clear at alpha .5 must remain (2,1,.5).
    MaterialUniform emission;emission.emissive_factor={4,2,1,1};std::memcpy(material_uv_.mapped,&emission,sizeof(emission));
    camera(CameraUniform{});object.base_color={0,0,0,.5f};object.material_factors={0,.5f,.5f,2048+2};
    for(int path=0;path<3;++path)near(draw(0,0,path!=0,path==2,&object,false,true),{2,1,.5f,.5f});
    object.material_factors.w=2048+1; // exact cutoff equality is retained, not discarded
    near(draw(0,0,false,false,&object),{4,2,1,1});
    emission=MaterialUniform{};std::memcpy(material_uv_.mapped,&emission,sizeof(emission));
    for(unsigned b=0;b<6;++b){VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet=material_set_;write.dstBinding=b;write.descriptorCount=1;
        write.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;write.pImageInfo=&default_color_;
        vkUpdateDescriptorSets(device_,1,&write,0,nullptr);}
    uploads.shutdown();
    std::cout << "Color GPU/CPU: production GpuTexture upload and mesh Shader RGB sRGB decode, linear AO/MR B/G, unchanged Alpha, flat Missing normal; indexed/instanced/indirect passed.\n";
    std::cout<<"Formal mesh Alpha Mask reject/retain/exact-cutoff and HDR Blend (4,2,1)*.5=(2,1,.5); indexed/instanced/indirect passed\n";
}
void Fixture::normal_space_tests() {
    using namespace sentwin::assets;
    GpuUploadQueue uploads;std::string error;
    check(uploads.init(physical_,device_,command_pool_,queue_,GpuUploadQueue::kDefaultFrameBudget,&error,false));
    std::vector<std::shared_ptr<GpuTexture>> textures;
    const auto upload=[&](std::array<unsigned char,3> rgb,bool zero_sample=false) {
        auto asset=create_default_texture_asset(DefaultTextureKind::Normal);
        for(unsigned i=0;i<3;++i)asset->data[i]=std::byte{rgb[i]};
        if(zero_sample){asset->width=2;
            asset->data={std::byte{127},std::byte{127},std::byte{127},std::byte{255},
                std::byte{128},std::byte{128},std::byte{128},std::byte{255}};
            asset->mip_levels={{2,1,1,0,0,0,8}};}
        auto texture=std::make_shared<GpuTexture>();
        auto ticket=texture->enqueue_upload(physical_,device_,uploads,*asset,&error);check(bool(ticket));
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
        while(!ticket->complete()){uploads.process_frame();check(std::chrono::steady_clock::now()<deadline);}
        check(!ticket->failed());textures.push_back(texture);return texture;
    };
    const auto tilted=upload({192,96,255}),flat=upload({128,128,255});
    const auto bind=[&](const auto& texture) {
        const VkDescriptorImageInfo image{texture->sampler(),texture->image_view(),VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};write.dstSet=material_set_;write.dstBinding=1;
        write.descriptorCount=1;write.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;write.pImageInfo=&image;
        vkUpdateDescriptorSets(device_,1,&write,0,nullptr);
    };
    auto quad=[](glm::vec3 normal) {return std::vector<Vertex>{
        {{-1,-1,.5f},{1,1,1},{normal.x,normal.y,normal.z},{.5f,.5f},{0,0}},
        {{1,-1,.5f},{1,1,1},{normal.x,normal.y,normal.z},{.5f,.5f},{1,0}},
        {{1,1,.5f},{1,1,1},{normal.x,normal.y,normal.z},{.5f,.5f},{1,1}},
        {{-1,1,.5f},{1,1,1},{normal.x,normal.y,normal.z},{.5f,.5f},{0,1}}};};
    const std::vector<uint32_t> front{0,1,2,0,2,3},back{0,2,1,0,3,2};
    set_geometry(quad({0,0,1}),front);
    CameraUniform camera_data;const glm::vec3 light=glm::normalize(glm::vec3(1,.5f,1));
    camera_data.direction=glm::vec4(-light,0);camera_data.color=glm::vec4(1);camera(camera_data);
    // Use the actual Scene/Game front-face convention, unlike the older
    // falloff fixture's identity projection (which never tested culling).
    camera_data.projection[1][1]=-1;camera(camera_data);
    const LocalLightView view{glm::mat4(1),{},64,64,true};lights.update(0,0,{},100,1,view);
    PushConstantObject object{glm::mat4(1),glm::mat4(1),glm::vec4(.4f,.4f,.4f,1),glm::vec4(0,1,.5f,2048+32)};
    MaterialUniform uv;uv.sets0[1]=1; // UV0 is intentionally degenerate, only UV1 can produce the normal frame.
    const auto update_uv=[&]{std::memcpy(material_uv_.mapped,&uv,sizeof(uv));};update_uv();bind(tilted);
    const auto expected=[&](glm::vec3 normal) {
        const glm::dvec3 P{1./extent_,-1./extent_,double(object.model[3].z+object.model[2].z*.5f)};
        const auto value=sentwin::math::pbr::simple_environment(glm::dvec3(.4),0)+
            sentwin::math::pbr::direct(glm::dvec3(.4),0,1,normal,glm::dvec3(camera_data.position)-P,light);
        return glm::vec4(glm::vec3(value),1);};
    const glm::vec3 nt=glm::normalize(glm::vec3(192/127.5f-1,96/127.5f-1,1));
    const auto reference=[&] {
        const auto n=glm::normalize(glm::vec3(object.normal_matrix*glm::vec4(0,0,1,0)));
        const auto px=glm::vec3(object.model[0]),py=glm::vec3(object.model[1]);
        const auto& m=uv.transforms[1];const float d=m[0][0]*m[1][1]-m[1][0]*m[0][1];
        const auto raw=(px*m[1][1]-py*m[0][1])/d;
        const auto br=(py*m[0][0]-px*m[1][0])/d;
        const auto t=glm::normalize(raw-n*glm::dot(n,raw));
        const auto axis=glm::cross(n,t);const auto b=axis*(glm::dot(axis,br)<0?-1.f:1.f);
        return glm::normalize(t*nt.x+b*nt.y+n*nt.z);
    };
    near(draw(0,0,false,false,&object),expected(nt));
    near(draw(0,0,true,false,&object),expected(nt));
    near(draw(0,0,true,true,&object),expected(nt));
    for(const float strength:{0.f,.4f,2.f}) {
        uv.surface_strengths.x=strength;update_uv();
        const auto n=glm::normalize(glm::vec3(nt.x*strength,nt.y*strength,nt.z));
        near(draw(0,0,false,false,&object),expected(n));
        near(draw(0,0,true,true,&object),expected(n));
    }
    uv.surface_strengths.x=1;update_uv();
    // The BaseColor transform must not leak into the Normal slot.
    uv.transforms[0][0][0]=-13;uv.transforms[0][1][1]=7;update_uv();
    near(draw(0,0,false,false,&object),expected(nt));
    for(int variant=0;variant<6;++variant) {
        uv.transforms[1]=glm::mat4(1);
        if(variant==0)uv.transforms[1][0][0]=-1;
        if(variant==1)uv.transforms[1][1][1]=-1;
        if(variant==2){uv.transforms[1][0][0]=0;uv.transforms[1][0][1]=1;uv.transforms[1][1][0]=-1;uv.transforms[1][1][1]=0;}
        if(variant==3){uv.transforms[1][0][1]=.3f;uv.transforms[1][1][0]=.2f;}
        if(variant==4){uv.transforms[1][0][0]=1e6f;uv.transforms[1][1][1]=1e-6f;}
        if(variant==5){uv.transforms[1][0][0]=1e-8f;uv.transforms[1][1][1]=1e-8f;}
        update_uv();near(draw(0,0,false,false,&object),expected(reference()));
    }
    uv.transforms[1]=glm::mat4(1);uv.sets0[1]=0;update_uv();
    near(draw(0,0,false,false,&object),expected({0,0,1})); // missing/constant UV
    uv.sets0[1]=1;uv.transforms[1][1]=uv.transforms[1][0];update_uv();
    near(draw(0,0,false,false,&object),expected({0,0,1})); // rank-one UV transform
    uv.transforms[1]=glm::mat4(1);update_uv();
    bind(flat);const auto flat_pixel=draw(0,0,false,false,&object);
    object.material_factors.w=2048;const auto unbound=draw(0,0,false,false,&object);
    check(glm::length(flat_pixel-unbound)<.004f); // RGBA8 neutral XY is 128/255, not exactly .5.
    const auto zero_texel=upload({0,0,0},true);bind(zero_texel);object.material_factors.w=2048+32;
    // Bilinear center of 127/128 encodes exactly .5 RGB -> decoded zero; UV
    // derivatives remain nondegenerate, so this tests the sampled-vector guard.
    uv.transforms[1][2][0]=-.5f/extent_;update_uv();
    near(draw(0,0,false,false,&object),expected({0,0,1}));
    uv.transforms[1]=glm::mat4(1);update_uv();object.material_factors.w=2048;
    const auto tilted_n=glm::normalize(glm::vec3(1,1,1));set_geometry(quad(tilted_n),front);
    object.model=glm::scale(glm::mat4(1),glm::vec3(.5f,.75f,1.25f));object.normal_matrix=glm::transpose(glm::inverse(object.model));
    const auto world_n=glm::normalize(glm::vec3(object.normal_matrix*glm::vec4(tilted_n,0)));
    near(draw(0,0,false,false,&object),expected(world_n));
    near(draw(0,0,true,true,&object),expected(world_n));
    // Mirror retains the renderer's no-cull fallback but must NOT flip the
    // outward inverse-transpose normal as if it were a real back surface.
    set_geometry(quad({0,0,1}),front);object.model=glm::scale(glm::mat4(1),glm::vec3(-.75f,.75f,1));
    object.normal_matrix=glm::transpose(glm::inverse(object.model));object.material_factors.w=2048+32+4;bind(tilted);
    const auto mirrored=reference();near(draw(0,0,false,false,&object),expected(mirrored));
    near(draw(0,0,true,true,&object),expected(mirrored));
    set_geometry(quad({0,0,1}),back);near(draw(0,0,false,false,&object),expected(-mirrored));
    object.model=object.normal_matrix=glm::mat4(1);set_geometry(quad({0,0,1}),back);
    near(draw(0,0,false,false,&object),expected(-nt)); // true double-sided back flips final mapped normal
    set_geometry(quad({0,0,0}),front);object.material_factors.w=2048;near(draw(0,0,false,false,&object),expected({0,0,1}));
    set_geometry(quad({1,0,0}),front);object.material_factors.w=2048+32;bind(tilted);
    near(draw(0,0,false,false,&object),expected({1,0,0})); // tangent parallel to normal: safe geometric-normal fallback
    set_geometry(quad({0,0,1}),front);object.material_factors.w=2048;
    object.normal_matrix=glm::mat4(std::numeric_limits<float>::quiet_NaN());
    near(draw(0,0,false,false,&object),expected({0,0,1})); // invalid normal-matrix input remains finite
    AssimpMeshImporter importer;MeshImportSettings settings;
    settings.generate_missing_tangents=false;settings.generate_lods=false;settings.import_textures=false;settings.max_triangles_per_chunk=1;
    const auto imported=importer.import(POINT_MODEL_FIXTURE,settings);
    check(imported.success && imported.meshes.size()==1);
    const auto& mesh=*imported.meshes.front();const auto& stream=mesh.geometry.vertices;
    check(stream.tangents.empty() && !stream.texcoord0.empty() && mesh.chunks.size()==2);
    std::vector<Vertex> vertices;
    for(size_t i=0;i<stream.positions.size();++i){const auto p=stream.positions[i],n=stream.normals[i];const auto tc=stream.texcoord0[i];
        vertices.push_back({{p.x,p.y,p.z},{1,1,1},{n.x,n.y,n.z},{tc.x,tc.y},{}});}
    const auto a=mesh.geometry.indices[0],b=mesh.geometry.indices[1],c=mesh.geometry.indices[2];
    const auto e1=stream.positions[b]-stream.positions[a],e2=stream.positions[c]-stream.positions[a];
    const auto d1=stream.texcoord0[b]-stream.texcoord0[a],d2=stream.texcoord0[c]-stream.texcoord0[a];
    const float det=d1.x*d2.y-d1.y*d2.x;
    const auto t=glm::normalize((e1*d2.y-e2*d1.y)/det),br=(e2*d1.x-e1*d2.x)/det;
    const glm::vec3 ng{0,0,1};const auto axis=glm::cross(ng,t);const auto bitangent=axis*(glm::dot(axis,br)<0?-1.f:1.f);
    const auto imported_n=glm::normalize(t*nt.x+bitangent*nt.y+ng*nt.z);
    object.model=object.normal_matrix=glm::mat4(1);object.material_factors.w=2048+32;
    uv=MaterialUniform{};update_uv();bind(tilted);set_geometry(vertices,mesh.geometry.indices,mesh.chunks);
    near(draw(0,0,false,false,&object),expected(imported_n));
    near(draw(0,0,true,false,&object),expected(imported_n));
    near(draw(0,0,true,true,&object),expected(imported_n));
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};write.dstSet=material_set_;write.dstBinding=1;
    write.descriptorCount=1;write.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;write.pImageInfo=&default_color_;
    vkUpdateDescriptorSets(device_,1,&write,0,nullptr);uv=MaterialUniform{};update_uv();uploads.shutdown();
    std::cout<<"Normal GPU pixels: normal matrix/nonuniform, UV1/independent transform/green-up/mirror/rotation/shear/tiny/anisotropic, flat/degenerate/zero, mirrored no-cull and true double-sided; imported 2 Chunks without Tangent, indexed/instanced/indirect passed.\n";
}
void Fixture::pbr_tests() {
    using namespace sentwin::math::pbr;
    const std::vector<Vertex> quad{
        {{-1,-1,.5f},{1,1,1},{0,0,1},{},{}},{{1,-1,.5f},{1,1,1},{0,0,1},{},{}},
        {{1,1,.5f},{1,1,1},{0,0,1},{},{}},{{-1,1,.5f},{1,1,1},{0,0,1},{},{}}};
    set_geometry(quad,{0,1,2,0,2,3});
    CameraUniform cam;cam.projection[1][1]=-1;cam.color=glm::vec4(1);
    const glm::dvec3 P{1./extent_,-1./extent_,.5},N{0,0,1},B{.8,.3,.1};
    LocalLightView view{glm::mat4(1),{},extent_,extent_,true};lights.update(0,0,{},500,1,view);
    PushConstantObject surface{glm::mat4(1),glm::mat4(1),glm::vec4(glm::vec3(B),1),glm::vec4(0,.5f,.5f,2048)};
    const auto compare=[&](glm::vec4 actual,glm::dvec3 expected){
        const auto delta=glm::abs(glm::dvec3(actual)-expected);
        // Only these HDR GGX peaks use relative tolerance (5e-5). Existing
        // normal/linear/light-window assertions retain their original 2e-4.
        const bool matches=glm::all(glm::lessThanEqual(delta,glm::dvec3(2e-4)+glm::abs(expected)*5e-5)) && actual.a==1;
        if(!matches)std::cerr<<"PBR actual="<<actual.r<<','<<actual.g<<','<<actual.b<<" expected="<<expected.r<<','<<expected.g<<','<<expected.b<<'\n';
        check(matches);
    };
    for(float m:{0.f,.5f,1.f})for(float r:{0.f,.04f,.2f,.5f,1.f}) {
        surface.material_factors.x=m;surface.material_factors.y=r;
        for(auto V:{glm::dvec3(0,0,1),unit({1,0,1}),unit({1,0,1e-5})}) {
            cam.position=glm::vec4(glm::vec3(P+V*2.),0);camera(cam);
            const auto actualV=glm::dvec3(cam.position)-P;
            const auto expected=simple_environment(B,m)+direct(B,m,r,N,actualV,N);
            compare(draw(0,0,false,false,&surface),expected);
            compare(draw(0,0,true,false,&surface),expected);
            compare(draw(0,0,true,true,&surface),expected);
        }
    }
    surface.material_factors={0,.2f,.5f,2048};
    cam.position=glm::vec4(glm::vec3(P+N*2.),0);camera(cam);const auto frontal=draw(0,0,false,false,&surface);
    cam.position=glm::vec4(glm::vec3(P+glm::dvec3(2,0,1)),0);camera(cam);const auto oblique=draw(0,0,false,false,&surface);
    check(frontal.r>oblique.r+.2f); // real view-dependent highlight
    auto front_camera=cam;front_camera.position=glm::vec4(glm::vec3(P+N*2.),0);
    camera_for(0,0,front_camera);camera_for(1,2,cam);lights.update(1,2,{},500,1,view);
    near(draw(0,0,false,false,&surface),frontal);near(draw(1,2,false,false,&surface),oblique);
    near(draw(0,0,true,true,&surface),frontal); // Game view cannot replace Scene V
    cam.position={0,0,1,1};camera(cam);compare(draw(0,0,false,false,&surface),simple_environment(B,0)+direct(B,0,.2,N,N,N));
    cam.position=glm::vec4(glm::vec3(P),0);camera(cam);compare(draw(0,0,false,false,&surface),simple_environment(B,0));
    surface.material_factors={0,.5f,.5f,2048};cam.position={0,0,1,1};cam.direction={-1,0,0,0};camera(cam);
    auto grazing_quad=quad;
    for(auto& vertex:grazing_quad) {
        vertex.position[2]=.5f-.4f*vertex.position[0];
        vertex.normal[0]=1;vertex.normal[2]=.0001f;
    }
    set_geometry(grazing_quad,{0,1,2,0,2,3});const auto grazing_reference=draw(0,0,false,false,&surface);
    check(grazing_reference.r>simple_environment(B,0).r+.1);
    for(auto& vertex:grazing_quad) vertex.normal[2]=-.06f;
    set_geometry(grazing_quad,{0,1,2,0,2,3});near(draw(0,0,false,false,&surface),grazing_reference);
    cam.direction={1,0,0,0};camera(cam); // NoL still rejects light on the other side.
    compare(draw(0,0,false,false,&surface),simple_environment(B,0));
    set_geometry(quad,{0,1,2,0,2,3});cam.direction={0,0,-1,0};
    cam.position=glm::vec4(glm::vec3(P+N*2.),0);camera(cam);
    surface.material_factors.y=.15f;const auto highlight=draw(0,0,false,false,&surface);check(highlight.r>1);
    display_highlight(glm::vec3(highlight));
    GpuUploadQueue uploads;std::string error;check(uploads.init(physical_,device_,command_pool_,queue_,GpuUploadQueue::kDefaultFrameBudget,&error,false));
    auto black=sentwin::assets::create_default_texture_asset(sentwin::assets::DefaultTextureKind::Occlusion);
    black->data[0]=black->data[1]=black->data[2]=std::byte{0};GpuTexture texture;
    auto ticket=texture.enqueue_upload(physical_,device_,uploads,*black,&error);check(bool(ticket));
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
    while(!ticket->complete()){uploads.process_frame();check(std::chrono::steady_clock::now()<deadline);}check(!ticket->failed());
    const VkDescriptorImageInfo black_image{texture.sampler(),texture.image_view(),VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};write.dstSet=material_set_;write.dstBinding=4;write.descriptorCount=1;write.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;write.pImageInfo=&black_image;
    vkUpdateDescriptorSets(device_,1,&write,0,nullptr);
    surface.material_factors={0,.5f,.5f,2048+256};
    const auto sun=direct(B,0,.5,N,N,N);compare(draw(0,0,false,false,&surface),sun); // AO=0 must not remove direct lighting
    cam.shadow.world_to_shadow=glm::mat4(1);cam.shadow.world_to_shadow[3]={.5f,.5f,0,1};
    cam.shadow.parameters={1,0,0,0};cam.shadow.state={100,1,0,1};camera(cam);
    surface.material_factors.w=2048+256+512;compare(draw(0,0,false,false,&surface),glm::dvec3(1)); // emission survives shadow AND AO
    LocalLightRenderData point{GameObjectId("pbr-local"),true,{{0,1,0},.5f,10},glm::mat4(1)};
    point.world_transform[3]=glm::vec4(glm::vec3(P+N),1);lights.update(0,0,{&point,1},500,2,view);
    const auto local=sun*glm::dvec3(0,.5*point_light_attenuation(1,10),0);
    compare(draw(0,0,false,false,&surface),glm::dvec3(1)+local);
    cam.shadow.state.y=0;camera(cam);compare(draw(0,0,false,false,&surface),glm::dvec3(1)+local+sun);
    lights.update(0,0,{},500,3,view);write.pImageInfo=&default_color_;vkUpdateDescriptorSets(device_,1,&write,0,nullptr);uploads.shutdown();
    set_geometry(quad,{0,2,1,0,3,2});surface.material_factors={0,.5f,.5f,2048+4};
    cam.position=glm::vec4(glm::vec3(P-N*2.),0);cam.direction={0,0,1,0};camera(cam);
    compare(draw(0,0,false,false,&surface),simple_environment(B,0)+direct(B,0,.5,-N,-N,-N));
    std::cout<<"PBR production pixels: dielectric/metal/roughness/view/grazing/orthographic/zero/double-sided, indexed/instanced/indirect, AO/direct/shadow/emission isolation passed\n";
}

void Fixture::display_highlight(const glm::vec3& hdr) {
    const auto target=make_image(VK_FORMAT_R8G8B8A8_SRGB,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT,VK_IMAGE_ASPECT_COLOR_BIT,extent_);
    VkAttachmentDescription attachment{};attachment.format=VK_FORMAT_R8G8B8A8_SRGB;attachment.samples=VK_SAMPLE_COUNT_1_BIT;
    attachment.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR;attachment.storeOp=VK_ATTACHMENT_STORE_OP_STORE;attachment.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;attachment.finalLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    VkAttachmentReference reference{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};VkSubpassDescription subpass{};subpass.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;subpass.colorAttachmentCount=1;subpass.pColorAttachments=&reference;
    VkSubpassDependency dependency{0,VK_SUBPASS_EXTERNAL,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT,0};
    VkRenderPassCreateInfo pass_info{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};pass_info.attachmentCount=1;pass_info.pAttachments=&attachment;pass_info.subpassCount=1;pass_info.pSubpasses=&subpass;pass_info.dependencyCount=1;pass_info.pDependencies=&dependency;
    VkRenderPass pass{};require(vkCreateRenderPass(device_,&pass_info,nullptr,&pass));
    VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};fb.renderPass=pass;fb.attachmentCount=1;fb.pAttachments=&target.view;fb.width=fb.height=extent_;fb.layers=1;VkFramebuffer framebuffer{};require(vkCreateFramebuffer(device_,&fb,nullptr,&framebuffer));
    const auto words=[&](const char* name){std::ifstream f(shader_root_+"/"+name,std::ios::binary|std::ios::ate);check(bool(f));const auto n=f.tellg();check(n>0&&size_t(n)%4==0);std::vector<uint32_t> code(size_t(n)/4);f.seekg(0);f.read(reinterpret_cast<char*>(code.data()),n);return code;};
    VulkanViewDisplaySystem display;const auto vertex=words("player_present.vert.spv"),fragment=words("view_display.frag.spv");display.initialize_pipeline(device_,pass,vertex,fragment);
    VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1};VkDescriptorPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};pool_info.maxSets=1;pool_info.poolSizeCount=1;pool_info.pPoolSizes=&size;VkDescriptorPool pool{};require(vkCreateDescriptorPool(device_,&pool_info,nullptr,&pool));
    const auto layout=display.source_layout();VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};alloc.descriptorPool=pool;alloc.descriptorSetCount=1;alloc.pSetLayouts=&layout;VkDescriptorSet source{};require(vkAllocateDescriptorSets(device_,&alloc,&source));
    VkDescriptorImageInfo image{sampler_,output_.view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};write.dstSet=source;write.descriptorCount=1;write.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;write.pImageInfo=&image;vkUpdateDescriptorSets(device_,1,&write,0,nullptr);
    for(float ev:{-4.f,0.f,4.f}) {
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};ai.commandPool=command_pool_;ai.commandBufferCount=1;ai.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;VkCommandBuffer cmd{};require(vkAllocateCommandBuffers(device_,&ai,&cmd));
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};require(vkBeginCommandBuffer(cmd,&begin));
        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};barrier.image=output_.image;barrier.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;barrier.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        barrier.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_TRANSFER_READ_BIT;barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,0,0,nullptr,0,nullptr,1,&barrier);
        display.record_source(cmd,pass,framebuffer,{extent_,extent_},source,{ToneMapping::FilmicFit,ev});
        VkBufferImageCopy copy{};copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.imageExtent={extent_,extent_,1};vkCmdCopyImageToBuffer(cmd,target.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readback_.buffer,1,&copy);
        VkBufferMemoryBarrier host{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};host.buffer=readback_.buffer;host.size=VK_WHOLE_SIZE;host.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;host.srcQueueFamilyIndex=host.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&host,0,nullptr);
        std::swap(barrier.oldLayout,barrier.newLayout);barrier.srcAccessMask=VK_ACCESS_SHADER_READ_BIT;barrier.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&barrier);run(cmd);
        const auto* pixels=static_cast<const unsigned char*>(readback_.mapped)+4*((extent_/2)*extent_+extent_/2);
        for(int c=0;c<3;++c){const auto expected=int(std::round(sentwin::math::linear_to_srgb(display_transform(hdr[c],{ToneMapping::FilmicFit,ev}))*255));check(std::abs(int(pixels[c])-expected)<=1);}
    }
    display.cleanup();vkDestroyDescriptorPool(device_,pool,nullptr);vkDestroyFramebuffer(device_,framebuffer,nullptr);vkDestroyRenderPass(device_,pass,nullptr);
    std::cout<<"Formal PBR HDR highlight -> production display pass EV -4/0/+4 -> sRGB pixels passed\n";
}

void run_tests(Fixture& gpu) {
    gpu.setup();
    const std::vector<Vertex> vertices{
        {{-1,-1,.5f},{1,1,1},{0,0,1},{},{}}, {{1,-1,.5f},{1,1,1},{0,0,1},{},{}},
        {{1,1,.5f},{1,1,1},{0,0,1},{},{}}, {{-1,1,.5f},{1,1,1},{0,0,1},{},{}}};
    gpu.set_geometry(vertices,{0,1,2,0,2,3});
    const auto baseline=gpu.draw(0,0);
    near(baseline,{.03456f,.03456f,.03456f,1});
    const float unit=float(sentwin::math::pbr::direct(glm::dvec3(.2),0,1,{0,0,1},glm::dvec3(0,0,3)-glm::dvec3(1./64,1./64,.5),{0,0,1}).r);
    LocalLightView camera{glm::mat4(1),{},64,64,true};
    LocalLightRenderData point{GameObjectId("point"),true,{{1,0,0},1,10},glm::mat4(1)};
    point.world_transform[3]={1.f/64,1.f/64,1.5f,1};
    std::vector<LocalLightRenderData> lights{point};
    gpu.lights.update(0,0,lights,1,1,camera);
    const auto lit=gpu.draw(0,0);
    near(lit,baseline+glm::vec4(unit*point_light_attenuation(1,10),0,0,0));
    near(gpu.draw(0,0,true),lit);
    near(gpu.draw(0,0,true,true),lit);
    const auto uploaded=gpu.lights.bytes_uploaded();
    gpu.lights.update(0,0,lights,1,1,camera);
    check(gpu.lights.bytes_uploaded()==uploaded && gpu.lights.statistics(0).cache_hits==1);
    // Every view/image has a distinct VkBuffer and retains its own count/data.
    for (unsigned view=0;view<2;++view) for (unsigned slot=0;slot<3;++slot) {
        for (unsigned other=0;other<view*3+slot;++other)
            check(gpu.lights.descriptor(view,slot).buffer!=gpu.lights.descriptor(other/3,other%3).buffer);
        if (view||slot) near(gpu.draw(view,slot),baseline);
    }
    lights[0].light.color={0,1,0};
    gpu.lights.update(1,2,lights,1,2,camera);
    const auto green=gpu.draw(1,2);
    check(green.g>baseline.g+.01f && green.r==baseline.r);
    near(gpu.draw(0,0),lit);
    gpu.lights.update(0,0,{},2,1,camera);
    near(gpu.draw(0,0),baseline); // Scope swap / deleted lights clears old count.
    lights[0]=point; lights[0].world_transform[3].z=3.5f;
    gpu.lights.update(0,0,lights,2,2,camera);
    const auto distant=gpu.draw(0,0);
    check(distant.r>baseline.r && distant.r<lit.r);
    lights[0].light.range=3;
    gpu.lights.update(0,0,lights,2,3,camera);
    near(gpu.draw(0,0),baseline);
    lights[0].world_transform[3].z=3.49f;
    gpu.lights.update(0,0,lights,2,31,camera);
    near(gpu.draw(0,0),baseline+glm::vec4(unit*point_light_attenuation(2.99f,3),0,0,0));
    lights[0].world_transform[3].z=.5f;
    gpu.lights.update(0,0,lights,2,4,camera);
    near(gpu.draw(0,0),baseline); // Zero distance cannot produce NaN/Inf.
    lights={point,point};
    lights[1].game_object_id=GameObjectId("second"); lights[1].light.color={0,0,1};
    gpu.lights.update(0,0,lights,2,5,camera);
    near(gpu.draw(0,0),baseline+glm::vec4(unit*point_light_attenuation(1,10),0,unit*point_light_attenuation(1,10),0));
    CameraUniform directional;
    directional.color={.1f,.1f,.1f,1};
    gpu.camera(directional);
    gpu.lights.update(0,0,{},2,6,camera);
    const auto with_sun=gpu.draw(0,0);
    near(with_sun,baseline+glm::vec4(unit*.1f,unit*.1f,unit*.1f,0));
    directional.shadow.world_to_shadow=glm::mat4(1);
    directional.shadow.parameters={1,0,0,0}; directional.shadow.state={100,1,0,1};
    gpu.camera(directional);
    near(gpu.draw(0,0),baseline);
    gpu.lights.update(0,0,{&point,1},2,7,camera);
    near(gpu.draw(0,0),lit); // Directional shadow must not multiply local term.
    gpu.camera(CameraUniform{});
    lights.assign(32,point);
    for (unsigned i=0;i<32;++i) {
        lights[i].game_object_id=GameObjectId("budget-"+std::to_string(i));
        lights[i].light.intensity=.01f;
    }
    gpu.lights.update(0,0,lights,2,8,camera);
    near(gpu.draw(0,0),baseline+glm::vec4(.32f*unit*point_light_attenuation(1,10),0,0,0));
    lights.push_back(lights.back()); lights.back().game_object_id=GameObjectId("zz-over-budget");
    gpu.lights.update(0,0,lights,2,81,camera);
    const auto selected=gpu.lights.statistics(0).selected_ids;
    const auto over_budget_pixel=gpu.draw(0,0);
    near(over_budget_pixel,baseline+glm::vec4(.32f*unit*point_light_attenuation(1,10),0,0,0));
    check(gpu.lights.statistics(0).uploaded==32 && gpu.lights.statistics(0).upload_dropped==1);
    std::reverse(lights.begin(),lights.end());
    gpu.lights.update(0,0,lights,2,82,camera);
    near(gpu.draw(0,0,true,true),over_budget_pixel);
    check(gpu.lights.statistics(0).selected_ids==selected);
    gpu.lights.update(0,0,{&point,1},2,9,camera);

    // Real production importer and real generated Chunk ranges, not fabricated
    // mesh payloads. The harness intentionally does not run streaming/Hi-Z/LOD
    // scheduling; those production consumers share this mesh pipeline/set 0.
    sentwin::assets::AssimpMeshImporter importer;
    sentwin::assets::MeshImportSettings settings;
    settings.import_textures=false; settings.generate_lods=false;
    settings.max_triangles_per_chunk=1;
    auto imported=importer.import(POINT_MODEL_FIXTURE,settings);
    check(imported.success && imported.meshes.size()==1 && !imported.meshes[0]->chunks.empty());
    const auto& mesh=*imported.meshes[0];
    std::vector<Vertex> imported_vertices;
    const auto& streams=mesh.geometry.vertices;
    for (std::size_t i=0;i<streams.positions.size();++i) {
        const auto p=streams.positions[i]; const auto n=streams.normals[i];
        imported_vertices.push_back({{p.x,p.y,p.z},{1,1,1},{n.x,n.y,n.z},{},{}});
    }
    gpu.set_geometry(imported_vertices,mesh.geometry.indices,mesh.chunks);
    near(gpu.draw(0,0),lit);
    near(gpu.draw(0,0,true),lit);
    near(gpu.draw(0,0,true,true),lit);
    std::cout << "Production mesh shader pixels: falloff/range/zero/count/scope/views/images/cache/BRDF/shadow isolation, "
        << "Assimp imported Chunk indexed/instanced/indirect passed (" << mesh.chunks.size() << " chunks).\n";

    auto spot=point;
    spot.kind=LocalLightKind::Spot;
    spot.light.color={0,0,1}; spot.spot_angles={20,60};
    std::uint64_t generation=100;
    const auto rotate_spot=[&](float degrees) {
        const auto position=spot.world_transform[3];
        spot.world_transform=glm::rotate(glm::mat4(1),glm::radians(degrees),glm::vec3(0,1,0));
        spot.world_transform[3]=position;
    };
    const auto check_spot=[&](float expected_angular) {
        gpu.lights.update(0,0,{&spot,1},3,generation++,camera);
        near(gpu.draw(0,0),baseline+glm::vec4(0,0,unit*point_light_attenuation(1,10)*expected_angular,0));
    };
    check_spot(1);
    gpu.camera(directional); // Existing directional shadow stays independent.
    check_spot(1);
    gpu.camera(CameraUniform{});
    for (float angle:{5.f,20.f,31.f,180.f}) {
        rotate_spot(angle);
        check_spot(spot_light_angular_attenuation(std::cos(glm::radians(angle)),20,60));
    }
    rotate_spot(0); spot.spot_angles={20,20}; check_spot(1);
    rotate_spot(11); check_spot(0);
    rotate_spot(0); spot.spot_angles={0,175}; check_spot(1);
    rotate_spot(80); check_spot(spot_light_angular_attenuation(std::cos(glm::radians(80.f)),0,175));
    rotate_spot(88); check_spot(0);
    spot.spot_angles={70,20};
    check_spot(0);
    check(gpu.lights.statistics(0).invalid==1);
    rotate_spot(0); spot.spot_angles={20,60};
    lights={point,spot};
    gpu.lights.update(0,0,lights,3,generation++,camera);
    near(gpu.draw(0,0),baseline+glm::vec4(unit*point_light_attenuation(1,10),0,unit*point_light_attenuation(1,10),0));
    check(gpu.lights.statistics(0).uploaded==2 &&
        gpu.lights.statistics(0).selected_ids[0]==gpu.lights.statistics(0).selected_ids[1] &&
        gpu.lights.statistics(0).selected_kinds[0]!=gpu.lights.statistics(0).selected_kinds[1]);
    near(gpu.draw(0,0,true),gpu.draw(0,0,true,true));
    spot.world_transform[3].z=.5f;
    gpu.lights.update(0,0,{&spot,1},3,generation++,camera);
    near(gpu.draw(0,0),baseline);
    gpu.lights.update(0,0,{},4,1,camera);
    near(gpu.draw(0,0),baseline);
    std::cout << "Spot production pixels: normalized rotation, inner/penumbra/outside/back/equal/wide/invalid/zero, "
        << "same-owner mixed Point+Spot and imported Chunk indexed/instanced/indirect passed.\n";
    gpu.color_sampling_tests();
    gpu.normal_space_tests();
    gpu.pbr_tests();
    gpu.environment_tests();
#ifndef SENTWIN_POINT_LIGHT_FIXTURE_ONLY
    gpu.local_shadow_resource_tests();
    gpu.spot_shadow_tests();
#endif
}

#ifndef SENTWIN_POINT_LIGHT_FIXTURE_ONLY
void Fixture::spot_shadow_tests() {
    LocalLightRenderData light;light.kind=LocalLightKind::Spot;light.game_object_id=GameObjectId("spot-shadow-pixel");
    light.world_transform[3]={0,0,2,1};light.spot_angles={60,90};light.light.range=10;light.light.intensity=2;
    light.component_identity=1;light.light.shadow.cast_shadows=true;light.light.shadow.normal_bias=0;light.light.shadow.depth_bias=0;
    const auto view=build_spot_shadow_view(light);check(view.depth.valid);
    VulkanLocalShadowResources pool;check(pool.initialize(physical_,device_,2));pool.update({&light,1},77,1,1,1,0);
    const auto token=pool.token(light.game_object_id,light.kind);check(bool(token));const auto* target=pool.target(*token);check(target&&target->valid());
    VulkanSpotShadowDepthPass depth;std::string error;check(depth.initialize(physical_,device_,2,target->render_pass,material_layout_,shader_root_,&error));
    std::vector<Vertex> cube;
    for(unsigned i=0;i<8;++i)cube.push_back({{i&1?.3f:-.3f,i&2?.3f:-.3f,1.f+(i&4?.2f:-.2f)},{1,1,1},{0,0,1},{.25f,.5f},{.75f,.5f}});
    const std::vector<std::uint32_t> ci{0,2,1,1,2,3,4,5,6,5,7,6,0,1,4,1,5,4,2,6,3,3,6,7,0,4,2,2,4,6,1,3,5,3,7,5};
    const auto vb=make_buffer(cube.size()*sizeof(Vertex),VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,cube.data());
    const auto ib=make_buffer(ci.size()*4,VK_BUFFER_USAGE_INDEX_BUFFER_BIT,ci.data());
    SpotShadowDrawItem caster;caster.geometry.vertex_buffer=vb.buffer;caster.geometry.index_buffer=ib.buffer;caster.geometry.index_type=VK_INDEX_TYPE_UINT32;
    caster.geometry.index_count=ci.size();caster.descriptor=material_set_;caster.material.base_color={1,1,1,1};
    const auto record=[&](std::span<const SpotShadowDrawItem> items){VkCommandBufferAllocateInfo a{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};a.commandPool=command_pool_;a.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;a.commandBufferCount=1;
        VkCommandBuffer cmd;require(vkAllocateCommandBuffers(device_,&a,&cmd));VkCommandBufferBeginInfo b{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};require(vkBeginCommandBuffer(cmd,&b));
        pool.record_initialization(cmd,1);depth.begin_frame(0);auto result=depth.execute(cmd,view.depth.light_view_projection,*target,items);run(cmd);return result;};
    check(record({&caster,1}).statistics.shadow_draw_calls==1);
    set_geometry({{{-1,-1,.5f},{1,1,1},{0,0,1},{},{}},{{1,-1,.5f},{1,1,1},{0,0,1},{},{}},{{1,1,.5f},{1,1,1},{0,0,1},{},{}},{{-1,1,.5f},{1,1,1},{0,0,1},{},{}}},{0,1,2,0,2,3});
    camera(CameraUniform{});LocalLightView camera_view;camera_view.camera_position={0,0,3};camera_view.view_projection=glm::mat4(1);camera_view.width=camera_view.height=64;camera_view.valid=true;
    lights.update(0,0,{&light,1},77,1,camera_view);lights.update(1,0,{&light,1},77,1,camera_view);
    const auto lit=draw(0,0);SpotShadowUniform value;value.records[0].world_to_shadow=view.depth.world_to_shadow;
    value.records[0].parameters={1,0,0,1.f/target->resolution};value.records[0].state={1,view.near_plane,view.far_plane,0};value.light_slots[0].x=1;
    const auto bind=[&](unsigned image,const SpotShadowUniform& v){std::memcpy(spot_buffers_[image].mapped,&v,sizeof(v));std::array<VkDescriptorImageInfo,4> images;images.fill(shadow_fallback_);
        images[0]={sampler_,target->depth_view,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};write_spot_shadow_binding(device_,camera_sets_[image],{spot_buffers_[image].buffer,0,sizeof(v)},images);};
    bind(0,value);bind(3,value);const auto dark=draw(0,0);check(lit.x>dark.x+.01f);near(draw(1,0),dark);
    value.records[0].parameters.x=.5f;bind(0,value);near(draw(0,0),(lit+dark)*.5f);
    value.records[0].parameters={1,.05f,0,1.f/target->resolution};bind(0,value);check(draw(0,0).x>=dark.x);
    value.records[0].parameters.y=0;bind(0,value);
    value.records[0].parameters.z=.9f;bind(0,value);near(draw(0,0),lit);value.records[0].parameters.z=0;bind(0,value);
    value.records[0].world_to_shadow[3].x+=2;bind(0,value);near(draw(0,0),lit);
    value.records[0].world_to_shadow=glm::mat4(0);bind(0,value);near(draw(0,0),lit);
    value.records[0].world_to_shadow=view.depth.world_to_shadow;bind(0,value);
    caster.geometry.first_index=6;caster.geometry.index_count=6;record({&caster,1});near(draw(0,0),dark);
    caster.geometry.model=glm::translate(glm::mat4(1),glm::vec3(0,0,2))*glm::rotate(glm::mat4(1),glm::pi<float>(),glm::vec3(0,1,0));
    record({&caster,1});near(draw(0,0),lit);caster.material.double_sided=true;record({&caster,1});near(draw(0,0),dark);
    caster.material.double_sided=false;caster.geometry.model=glm::mat4(1);caster.geometry.first_index=0;caster.geometry.index_count=ci.size();
    // Mirroring selects the opposite front-face pipeline, not global no-cull.
    caster.geometry.model=glm::scale(glm::mat4(1),glm::vec3(-1,1,1));check(record({&caster,1}).statistics.shadow_draw_calls==1);near(draw(0,0),dark);
    caster.geometry.model=glm::translate(glm::mat4(1),glm::vec3(2,0,0));record({&caster,1});near(draw(0,0),lit);
    caster.geometry.model=glm::mat4(1);caster.material.alpha_mode=sentwin::assets::AlphaMode::Mask;caster.material.base_color.a=0;caster.material.alpha_cutoff=.5f;
    record({&caster,1});near(draw(0,0),lit);caster.material.base_color.a=1;record({&caster,1});near(draw(0,0),dark);
    // Real sRGB alpha map: UV0 samples the hole, UV1 samples the solid half.
    GpuUploadQueue uploads;check(uploads.init(physical_,device_,command_pool_,queue_,GpuUploadQueue::kDefaultFrameBudget,&error,false));
    sentwin::assets::TextureAsset alpha;alpha.handle.uuid="spot-alpha";alpha.name="Owned spot alpha fixture";alpha.width=2;alpha.height=1;
    alpha.format=sentwin::assets::PixelFormat::Rgba8Srgb;alpha.color_space=sentwin::assets::ColorSpace::Srgb;
    alpha.data={std::byte{255},std::byte{255},std::byte{255},std::byte{0},std::byte{255},std::byte{255},std::byte{255},std::byte{255}};
    alpha.mip_levels={{2,1,1,0,0,0,8}};GpuTexture alpha_gpu;auto upload=alpha_gpu.enqueue_upload(physical_,device_,uploads,alpha,&error);check(bool(upload));
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);while(!upload->complete()){uploads.process_frame();check(std::chrono::steady_clock::now()<deadline);}check(!upload->failed());
    const VkDescriptorImageInfo alpha_image{alpha_gpu.sampler(),alpha_gpu.image_view(),VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};w.dstSet=material_set_;w.dstBinding=0;w.descriptorCount=1;w.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;w.pImageInfo=&alpha_image;
    vkUpdateDescriptorSets(device_,1,&w,0,nullptr);caster.material.base_color_texture_ref=alpha.handle;MaterialUniform uv;std::memcpy(material_uv_.mapped,&uv,sizeof(uv));
    record({&caster,1});near(draw(0,0),lit);uv.sets0.x=1;std::memcpy(material_uv_.mapped,&uv,sizeof(uv));record({&caster,1});near(draw(0,0),dark);
    uv.sets0.x=0;uv.transforms[0][2].x=.5f;std::memcpy(material_uv_.mapped,&uv,sizeof(uv));record({&caster,1});near(draw(0,0),dark);
    uv=MaterialUniform{};std::memcpy(material_uv_.mapped,&uv,sizeof(uv));w.pImageInfo=&default_color_;vkUpdateDescriptorSets(device_,1,&w,0,nullptr);
    caster.material.base_color_texture_ref={};uploads.shutdown();
    caster.material.alpha_mode=sentwin::assets::AlphaMode::Blend;check(record({&caster,1}).statistics.shadow_draw_calls==0);near(draw(0,0),lit);
    record({});near(draw(0,0),lit);
    // A separate Spot still illuminates; only the mapped red contribution is
    // attenuated. The original directional term is likewise independent.
    caster.material.alpha_mode=sentwin::assets::AlphaMode::Opaque;record({&caster,1});
    auto red=light,blue=light;red.game_object_id=GameObjectId("a-spot");red.light.color={1,0,0};blue.game_object_id=GameObjectId("b-spot");blue.light.color={0,0,1};
    const std::array<LocalLightRenderData,2> pair{red,blue};lights.update(0,0,pair,77,3,camera_view);
    const auto mixed=draw(0,0);check(mixed.b>mixed.r+.01f);
    CameraUniform sun;sun.color={.3f,.3f,.3f,1};camera(sun);const auto mixed_sun=draw(0,0);check(mixed_sun.r>mixed.r+.01f);camera(CameraUniform{});
    // A shadow cannot attenuate unrelated point light, IBL fallback or emission.
    caster.material.alpha_mode=sentwin::assets::AlphaMode::Opaque;record({&caster,1});light.kind=LocalLightKind::Point;
    lights.update(0,0,{&light,1},77,2,camera_view);const auto point=draw(0,0);value.light_slots={};bind(0,value);near(draw(0,0),point);
    const SpotShadowUniform disabled;for(unsigned i=0;i<6;++i){std::memcpy(spot_buffers_[i].mapped,&disabled,sizeof(disabled));std::array<VkDescriptorImageInfo,4> images;images.fill(shadow_fallback_);write_spot_shadow_binding(device_,camera_sets_[i],{spot_buffers_[i].buffer,0,sizeof(disabled)},images);}
    depth.cleanup();pool.shutdown(true);
    std::cout<<"Spot shadow production depth/receiver pixels: cube/plane, mirror, movement, Mask cutoff, Blend exclusion, bias/strength, dual view and empty clear passed.\n";
}
void Fixture::local_shadow_resource_tests() {
    VulkanLocalShadowResources pool;check(pool.initialize(physical_,device_,2));
    std::array<LocalLightRenderData,2> lights{};
    for(int i=0;i<2;++i){lights[i].game_object_id=GameObjectId("local-resource:"+std::to_string(i));lights[i].component_identity=1;lights[i].light.shadow.cast_shadows=true;}
    lights[1].kind=LocalLightKind::Spot;
    lights[1].light.shadow.resolution=1024;
    pool.update(lights,7,1,1,1,0);auto point=*pool.token(lights[0].game_object_id,LocalLightKind::Point);
    check(pool.statistics().images==8 && !pool.descriptor(point));
    const auto initial_bytes=pool.statistics().allocated_bytes;
    const auto initialize=[&](std::uint64_t serial){VkCommandBufferAllocateInfo info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        info.commandPool=command_pool_;info.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;info.commandBufferCount=1;VkCommandBuffer command{};
        require(vkAllocateCommandBuffers(device_,&info,&command));VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        require(vkBeginCommandBuffer(command,&begin));pool.record_initialization(command,serial);run(command);};
    initialize(1);const auto fallback=*pool.descriptor(point);
    check(!pool.complete_faces(point,31) && pool.descriptor(point)->imageView==fallback.imageView);
    check(pool.complete_faces(point,63) && pool.descriptor(point,5)->imageView!=fallback.imageView);
    pool.mark_used(point,5);
    lights[0].light.shadow.resolution=1024;pool.update(lights,7,1,2,2,1);
    check(pool.statistics().retired_images==6 && !pool.complete_faces(point,63));
    std::cout<<"Local shadow allocations (VkImage requirements): Point512 six faces + Spot1024 + fallback256="<<initial_bytes
        <<" bytes; Point1024 replacement including retired="<<pool.statistics().allocated_bytes<<" bytes; images="<<pool.statistics().images<<'\n';
    auto replacement=*pool.token(lights[0].game_object_id,LocalLightKind::Point);
    check(pool.descriptor(replacement)->imageView==fallback.imageView);initialize(2);check(pool.complete_faces(replacement,63));
    pool.collect(4);check(pool.statistics().retired_images==6);pool.collect(5);check(pool.statistics().retired_images==0);
    pool.update({},8,2,1,6,5);check(!pool.complete_faces(replacement,63) && pool.descriptor(replacement)->imageView==fallback.imageView);
    pool.collect(6);check(pool.statistics().images==1);pool.shutdown(true);check(pool.statistics().images==0);
    std::cout<<"Local shadow GPU resources: complete six-face bundle, initialized fallback, actual-byte bounds, old token rejection and serial retirement passed (no caster shading)\n";
}
#include "PbrAcceptanceMeasurements.h"
#endif
void benchmark(Fixture& gpu) {
    gpu.setup();
    sentwin::assets::AssimpMeshImporter importer;
    sentwin::assets::MeshImportSettings settings;
    settings.import_textures=false; settings.generate_lods=false; settings.max_triangles_per_chunk=1;
    const auto imported=importer.import(POINT_MODEL_FIXTURE,settings);
    check(imported.success && imported.meshes.size()==1);
    const auto& mesh=*imported.meshes[0];
    std::vector<Vertex> vertices;
    for (std::size_t i=0;i<mesh.geometry.vertices.positions.size();++i) {
        const auto p=mesh.geometry.vertices.positions[i], n=mesh.geometry.vertices.normals[i];
        vertices.push_back({{p.x,p.y,p.z},{1,1,1},{n.x,n.y,n.z},{},{}});
    }
    gpu.set_geometry(vertices,mesh.geometry.indices,mesh.chunks);
    const LocalLightView camera{glm::mat4(1),{},512,512,true};
    const auto report=[](const char* stage, unsigned count, auto& samples) {
        std::sort(samples.begin(),samples.end());
        std::cout << "PERF," << count << ',' << stage << ',' << std::fixed << std::setprecision(6)
            << samples[samples.size()/2] << ',' << samples[samples.size()*95/100] << "\n";
    };
    std::cout << "PERF,lights,stage,p50_ms,p95_ms\n";
    for (const unsigned count:{0u,1u,8u,32u}) {
        std::vector<LocalLightRenderData> source;
        for (unsigned i=0;i<count;++i) {
            LocalLightRenderData light{GameObjectId("perf-"+std::to_string(i)),true,
                {{1,1,1},.01f,10},glm::mat4(1)};
            light.world_transform[3]={0,0,1.5f,1};
            if (i%2) {light.kind=LocalLightKind::Spot; light.spot_angles={20,60};}
            source.push_back(std::move(light));
        }
        LocalLightViewBuilder builder;
        std::array<double,200> cull{}, upload{}, unchanged{};
        for (unsigned i=0;i<cull.size()+20;++i) {
            const auto start=std::chrono::steady_clock::now();
            builder.build(source,1,i+1,camera); // Force invalidation, same camera/geometry.
            const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
            if(i>=20)cull[i-20]=ms;
        }
        auto value=builder.build(source,1,1000,camera);
        gpu.lights.upload(0,0,value);
        for (unsigned i=0;i<upload.size();++i) {
            // Metadata-only change forces the exact production 2064-byte memcpy
            // even for zero lights; header.y is not read by the shader.
            value.header.y=i+1;
            auto start=std::chrono::steady_clock::now();
            check(gpu.lights.upload(0,0,value));
            upload[i]=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
            start=std::chrono::steady_clock::now();
            check(!gpu.lights.upload(0,0,value));
            unchanged[i]=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        }
        std::array<double,100> draw{};
        for (unsigned i=0;i<draw.size()+20;++i) {
            const auto pixel=gpu.draw(0,0,true,true);
            check(std::isfinite(pixel.x) && std::isfinite(pixel.y) && std::isfinite(pixel.z));
            if(i>=20)draw[i-20]=gpu.last_gpu_ms;
        }
        report("CPU_cull_pack_rebuild",count,cull);
        report("CPU_upload_changed_2064B",count,upload);
        report("CPU_upload_unchanged",count,unchanged);
        report("GPU_imported_indirect_renderpass",count,draw);
    }
    std::cout << "Scope: fixed imported quad/2 chunks, shared production material/shaders, 512x512, 20 warmups/100 GPU samples; "
        << "timestamps exclude readback/CPU fence waits; NOT full Player/streaming/Hi-Z cost or FPS.\n";
}
}
#ifndef SENTWIN_POINT_LIGHT_FIXTURE_ONLY
int main(int argc, char** argv) try {
    Log::init(std::filesystem::temp_directory_path()/"SenTwinColorSamplingValidation", "SenTwinPointLightValidationTests");
    bool measure=false,pbr_measure=false;
    std::string shader_root=POINT_SHADER_DIR;
    for(int i=1;i<argc;++i) {
        if(std::string_view(argv[i])=="--benchmark")measure=true;
        else if(std::string_view(argv[i])=="--pbr-benchmark"){measure=true;pbr_measure=true;}
        else if(std::string_view(argv[i])=="--shader-root" && i+1<argc)shader_root=argv[++i];
        else throw std::runtime_error("Usage: SenTwinPointLightValidationTests [--benchmark|--pbr-benchmark] [--shader-root directory]");
    }
    {
        Fixture fixture(measure,shader_root);
        if (!fixture.initialize()) {
            std::cout << "SKIP: Vulkan validation layer/device/required limits unavailable\n";
            Log::shutdown();
            return 77;
        }
        if(pbr_measure)fixture.acceptance_measurements();else if(measure)benchmark(fixture);else run_tests(fixture);
    }
    check(validation_errors==0);
    if(measure)std::cout<<"Validation disabled for timing; loader messages (separate): "<<loader_messages<<'\n';
    else std::cout << "Validation errors: " << validation_errors << "; loader messages (separate): " << loader_messages << '\n';
    Log::shutdown();
    return 0;
} catch (const std::exception& error) { std::cerr << error.what() << '\n'; Log::shutdown(); return 1; }
#endif
