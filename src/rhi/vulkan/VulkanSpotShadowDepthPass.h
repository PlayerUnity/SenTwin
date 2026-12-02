#pragma once
#include "VulkanDirectionalShadowDepthPass.h"
#include "../../scene/ModelInstance.h"
#include <array>
namespace sentwin::rhi::vulkan {
struct SpotShadowDrawItem {
    ShadowGpuDrawItem geometry;
    ModelInstanceMaterial material;
    VkDescriptorSet descriptor{}; // existing TextureSystem material binding
    std::uint64_t geometry_identity=0,alpha_generation=0;
    std::string geometry_version;
    std::uint32_t geometry_kind=0,geometry_lod=0;
};
struct alignas(16) SpotShadowInstance {glm::mat4 model{1};glm::vec4 alpha{};};
static_assert(sizeof(SpotShadowInstance)==80);
// Only transient draw/instance data. No mesh allocation, upload or LOD demand.
class VulkanSpotShadowDepthPass {
public:
    static constexpr std::uint32_t kMaxInstances=65536; // TOTAL across four passes/frame, not per light
    ~VulkanSpotShadowDepthPass(){cleanup();}
    bool initialize(VkPhysicalDevice,VkDevice,std::uint32_t frames,VkRenderPass,VkDescriptorSetLayout material_layout,const std::filesystem::path&,std::string*);
    void cleanup();
    void begin_frame(std::uint32_t slot){frame_=slot;cursor_=0;}
    ShadowDepthPassResult execute(VkCommandBuffer,const glm::mat4&,const ShadowMapResources&,std::span<const SpotShadowDrawItem>);
private:
    struct Frame {VkBuffer buffer{};VkDeviceMemory memory{};void* mapped{};};
    VkDevice device_{};VkPipelineLayout layout_{};std::array<VkPipeline,3> pipelines_{};
    std::vector<Frame> frames_;std::uint32_t frame_=0,cursor_=0;
};
}
