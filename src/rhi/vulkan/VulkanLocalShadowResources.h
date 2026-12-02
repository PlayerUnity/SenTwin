#pragma once
#include "VulkanDirectionalShadowSystem.h"
#include "../../scene/LocalLightRenderData.h"
#include <array>
#include <span>
#include <optional>
#include <atomic>

namespace sentwin::rhi::vulkan {
struct LocalShadowToken {
    std::uint64_t scope=0,lifetime=0,generation=0,content_generation=0;
    std::uint32_t slot=0;
    std::uint64_t owner=0; // unique pool incarnation, never a pointer/address
    bool operator==(const LocalShadowToken&) const=default;
};
enum class LocalShadowStatus { Empty, WaitingBudget, Allocated, AllocationFailed };
struct LocalShadowResourceStatistics {
    std::uint64_t allocated_bytes=0,retired_bytes=0,allocation_attempts=0,allocation_failures=0,stale_results=0;
    std::uint32_t images=0,retired_images=0,selected=0,budget_dropped=0,faces=0;
};
// Renderer-owned fixed pool, separate from authoring and lighting selection.
// One graphics queue, same completed-serial contract as Directional shadows.
class VulkanLocalShadowResources {
public:
    static constexpr std::size_t kSpotSlots=4,kSlots=5,kMaxImages=32;
    static constexpr std::uint64_t kCurrentBudget=64ull<<20,kTotalBudget=128ull<<20;
    explicit VulkanLocalShadowResources(std::unique_ptr<IDirectionalShadowResourceBackend> backend={});
    ~VulkanLocalShadowResources();
    bool initialize(VkPhysicalDevice,VkDevice,std::uint32_t frames);
    void update(std::span<const scene::LocalLightRenderData>,std::uint64_t scope,std::uint64_t lifetime,
        std::uint64_t generation,std::uint64_t submission,std::uint64_t completed,bool allow_point=true);
    // Clear newly allocated depth to far and transition to shader-read, no
    // geometry or visibility publication in the configuration-only phase.
    void record_initialization(VkCommandBuffer,std::uint64_t submission);
    void reset(std::uint64_t submission);
    void collect(std::uint64_t completed);
    void shutdown(bool device_idle);
    std::optional<LocalShadowToken> token(const GameObjectId&,scene::LocalLightKind) const;
    LocalShadowStatus status(std::size_t slot) const {return slots_.at(slot).status;}
    // Returns fallback for stale/unrendered content. nullptr means the entire
    // new feature is unavailable: caller must not write a local descriptor.
    // Borrow until the next update; copy only into a fence-safe frame/image
    // descriptor and mark_used with the serial of that submission.
    const VkDescriptorImageInfo* descriptor(const LocalShadowToken&,std::size_t face=0) const;
    bool complete_faces(const LocalShadowToken&,std::uint32_t face_mask);
    void mark_used(const LocalShadowToken&,std::uint64_t submission);
    const ShadowMapResources* target(const LocalShadowToken& t,std::size_t face=0) const {
        return matches(t)&&face<slots_[t.slot].maps.size()?&slots_[t.slot].maps[face].resource:nullptr;
    }
    bool invalidate_ready(const LocalShadowToken& t) {if(!matches(t))return false;slots_[t.slot].ready=false;return true;}
    bool ready(const LocalShadowToken& t) const {return matches(t)&&slots_[t.slot].ready;}
    const ShadowMapResources& fallback() const {return fallback_.resource;}
    void invalidate_ready(){for(auto& slot:slots_)slot.ready=false;}
    const LocalShadowResourceStatistics& statistics() const {return statistics_;}
private:
    struct Map {ShadowMapResources resource;bool initialized=false;std::uint64_t last_use=0;};
    struct Slot {
        GameObjectId id;scene::LocalLightKind kind=scene::LocalLightKind::Spot;
        std::uint64_t component=0,generation=0,content=0;
        std::uint32_t resolution=0,attempted_resolution=0;bool ready=false;
        std::uint64_t blocked_bytes=UINT64_MAX;std::uint32_t blocked_images=0,blocked_resolution=0;
        LocalShadowStatus status=LocalShadowStatus::Empty;
        std::vector<Map> maps;
    };
    struct Retired {std::vector<Map> maps;std::uint64_t serial;};
    bool matches(const LocalShadowToken&) const;
    void retire(std::vector<Map>,std::uint64_t);
    void allocate(Slot&);
    void destroy(Map&);
    std::unique_ptr<IDirectionalShadowResourceBackend> backend_;
    VkPhysicalDevice physical_{};VkDevice device_{};std::uint32_t frames_=0;
    std::uint64_t scope_=0,lifetime_=0,source_generation_=0,next_generation_=0;
    Map fallback_;std::array<Slot,kSlots> slots_;std::vector<Retired> retired_;
    inline static std::atomic<std::uint64_t> next_owner_{0};
    const std::uint64_t owner_=++next_owner_;
    LocalShadowResourceStatistics statistics_;
    bool allow_point_=true;
};
}
