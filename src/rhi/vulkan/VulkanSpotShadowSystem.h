#pragma once
#include "VulkanLocalShadowResources.h"
#include "VulkanSpotShadowDepthPass.h"
#include "SpotShadowBinding.h"
#include "../../scene/SpotShadowView.h"
#include "../../scene/SpotShadowStatus.h"
namespace sentwin::rhi::vulkan {
class VulkanTextureSystem;
class GpuTimestampRecorder;
class ShadowGeometrySnapshot;
class VulkanSpotShadowSystem {
public:
    ~VulkanSpotShadowSystem(){cleanup();}
    bool initialize(VkPhysicalDevice,VkDevice,std::size_t images,std::uint32_t frames,VkDescriptorSetLayout,const ShadowMapResources&,const std::filesystem::path&);
    void cleanup(); // caller already drained original GPU frame fences
    void record(VkCommandBuffer,std::uint32_t frame,const SceneRenderData&,std::uint64_t lifetime,std::uint64_t serial,
        VulkanLocalShadowResources&,VulkanTextureSystem&,bool enabled,GpuTimestampRecorder* timestamps=nullptr,ShadowGeometrySnapshot* candidates=nullptr);
    void write_view(std::size_t view,std::size_t image,VkDescriptorSet,const scene::LocalLightStatistics&,const ShadowMapResources& fallback,VulkanLocalShadowResources&,std::uint64_t serial);
    scene::SpotShadowStatus status(const scene::LocalLightRenderData&,std::uint64_t scope,std::uint64_t lifetime) const;
    std::optional<LocalShadowToken> ready_token(const GameObjectId&) const;
    VkSampler sampler()const{return sampler_;}
private:
    struct Buffer {VkBuffer buffer{};VkDeviceMemory memory{};void* mapped{};};
    struct Active {GameObjectId id;LocalShadowToken token;scene::SpotShadowView view;scene::SpotShadowStatus status;scene::LocalShadowSettings settings;};
    VkDevice device_{};VkSampler sampler_{};bool ready_=false;
    VulkanSpotShadowDepthPass pass_;std::array<std::vector<Buffer>,2> buffers_;
    std::array<Active,4> active_{};std::uint64_t scope_=0,lifetime_=0,content_=0;
};
}
