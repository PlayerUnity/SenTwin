#pragma once
#include "EnvironmentBinding.h"
#include "../../assets/environment/EnvironmentAsset.h"
#include <atomic>
#include <future>
#include <map>
#include <optional>

class AssetManager;
namespace sentwin::rhi::vulkan {
class VulkanTextureSystem;
// A binding/session coordinator, not a texture cache or residency authority.
// All images belong to VulkanTextureSystem; slot pins retain in-flight users.
class VulkanEnvironmentSystem {
public:
    enum class State { NotConfigured, Loading, Ready, Missing, Failed };
    ~VulkanEnvironmentSystem();
    void initialize(VkPhysicalDevice,VkDevice,size_t images);
    void cleanup(); // original host fence/drain boundary only
    void cancel_pending(){if(cancelled_)cancelled_->store(true);++generation_;prepared_.reset();active_={};active_asset_={};requested_=true;}
    void update(AssetManager&,VulkanTextureSystem&,uint64_t scene_scope,uint64_t scene_lifetime,const scene::EnvironmentLightingSettings&);
    void write_slot(size_t view,size_t image,VkDescriptorSet,const scene::EnvironmentLightingSettings&,VulkanTextureSystem&,
        bool neutral_scene_preview = false);
    const std::string& diagnostic() const {return diagnostic_;}
    State state() const;
    const char* state_label() const;
    bool using_previous() const { return active_.complete() && state()==State::Loading; }
    void retry(){if(cancelled_)cancelled_->store(true);++generation_;prepared_.reset();requested_=false;diagnostic_.clear();missing_=false;}
    const std::string& active_uuid() const { return active_asset_.handle.uuid; }
    const EnvironmentImages& active() const {return active_;}
    uint64_t preparations_started() const {return preparations_started_;}
private:
    struct CpuResult {
        uint64_t generation=0;
        assets::EnvironmentAsset asset;
        std::array<std::shared_ptr<assets::TextureAsset>,4> textures; // root order
        std::string error;
        bool missing=false;
    };
    struct Slot {VkBuffer buffer{};VkDeviceMemory memory{};void* mapped{};EnvironmentImages pins;EnvironmentUniform last{};bool written=false;};
    VkDevice device_{};
    std::array<std::vector<Slot>,2> slots_;
    EnvironmentImages active_;
    EnvironmentImages fallback_;
    assets::EnvironmentAsset active_asset_;
    std::optional<CpuResult> prepared_;
    std::future<CpuResult> future_;
    std::shared_ptr<std::atomic_bool> cancelled_;
    std::string project_uuid_,requested_uuid_,diagnostic_;
    uint64_t registry_generation_=0,preparations_started_=0;
    uint64_t scope_=0,lifetime_=0,generation_=0;
    bool requested_=false,missing_=false;
};
} // namespace sentwin::rhi::vulkan
