#pragma once

#include "VulkanLocalShadowResources.h"
#include "VulkanSpotShadowDepthPass.h"
#include "../../scene/PointShadowView.h"
#include "../../scene/PointShadowStatus.h"
#include "PointShadowBinding.h"
#include "PointShadowDepthDependency.h"

namespace sentwin::rhi::vulkan {
class VulkanTextureSystem;
class GpuTimestampRecorder;
class ShadowGeometrySnapshot;
enum class PointShadowGenerationState { Unavailable, Disabled, Waiting, NoBudget, AllocationFailed, Invalid, AlphaUnavailable, Capacity, NoCasters, Ready };
struct PointShadowGenerationLimits {
    std::uint32_t faces=6,instances=VulkanSpotShadowDepthPass::kMaxInstances;
};
struct PointShadowGenerationStatistics {
    PointShadowGenerationState state=PointShadowGenerationState::Disabled;
    std::uint32_t faces_recorded=0,complete_mask=0,casters=0,draw_calls=0;
    std::array<std::uint32_t,6> face_casters{};
    std::uint64_t serial=0,caster_generation=0;
    std::uint32_t resolution=0;
    bool depth_reused=false;
    uint64_t redraws=0,cache_hits=0;
};
// Bounded six-face generation and per-view receiver bindings. No asset database
// or residency scheduler; reuses the existing local-light depth implementation.
class VulkanPointShadowSystem {
public:
    explicit VulkanPointShadowSystem(PointShadowGenerationLimits limits={}) : limits_(limits) {}
    ~VulkanPointShadowSystem(){cleanup();}
    VulkanPointShadowSystem(const VulkanPointShadowSystem&)=delete;
    VulkanPointShadowSystem& operator=(const VulkanPointShadowSystem&)=delete;
    bool initialize(VkPhysicalDevice,VkDevice,std::uint32_t frames,VkDescriptorSetLayout,
        const ShadowMapResources&,const std::filesystem::path&,std::string* error=nullptr);
    void cleanup(); // caller has drained original GPU fences
    void initialize_receiver(VkPhysicalDevice,VkDevice,std::size_t images,bool supported);
    void write_view(std::size_t view,std::size_t image,VkDescriptorSet,const scene::LocalLightStatistics&,
        const ShadowMapResources&,VulkanLocalShadowResources&,uint64_t serial);
    scene::PointShadowStatus status(const scene::LocalLightRenderData&,uint64_t scope,uint64_t lifetime) const;
    void cancel(VulkanLocalShadowResources&);
    void record(VkCommandBuffer,std::uint32_t frame,const SceneRenderData&,std::uint64_t lifetime,
        std::uint64_t serial,VulkanLocalShadowResources&,VulkanTextureSystem&,bool enabled,GpuTimestampRecorder* timestamps=nullptr,ShadowGeometrySnapshot* candidates=nullptr);
    const PointShadowGenerationStatistics& statistics() const {return statistics_;}
    const scene::PointShadowView& view() const {return view_;}
    std::optional<LocalShadowToken> ready_token() const {return statistics_.state==PointShadowGenerationState::Ready?token_:std::nullopt;}
private:
    PointShadowGenerationLimits limits_;
    bool initialized_=false;
    std::uint32_t frames_=0;
    VulkanSpotShadowDepthPass pass_;
    scene::PointShadowView view_;
    std::optional<LocalShadowToken> token_;
    PointShadowGenerationStatistics statistics_;
    struct Buffer {VkBuffer buffer{};VkDeviceMemory memory{};void* mapped{};};
    VkDevice device_{};VkSampler sampler_{};bool receiver_supported_=false;
    std::array<std::vector<Buffer>,2> buffers_;
    scene::LocalLightRenderData current_light_;
    bool cache_valid_=false,cache_empty_=false;
    std::optional<LocalShadowToken> depth_token_;
    scene::PointShadowView depth_view_;
    std::array<std::vector<PointShadowCasterDependency>,6> dependencies_;
    std::vector<PointShadowCandidateDependency> candidate_dependencies_;
    std::array<uint32_t,6> cached_casters_{};
    uint64_t redraws_=0,cache_hits_=0;
};
} // namespace sentwin::rhi::vulkan
