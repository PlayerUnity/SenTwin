#pragma once

#include "../../assets/AssetHandle.h"
#include "../../assets/texture/TextureAsset.h"
#include "../../VulkanCommon.h"
#include "GpuTexture.h"
#include "GpuUploadQueue.h"
#include "TextureResidencyManager.h"

#include <glm/glm.hpp>

#include <array>
#include <chrono>
#include <filesystem>
#include <memory>
#include <map>
#include <list>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class AssetManager;

namespace sentwin::rhi::vulkan {

constexpr size_t kMaterialTextureSemanticCount = 6;

struct VulkanMaterialTextureDemand {
    // w=1 enables the explicit factor even without a texture. w=0 preserves
    // the legacy texture-only/default/UI descriptor contract.
    glm::vec4 emissive_factor{1,1,1,0};
    float normal_scale=1.0f,occlusion_strength=1.0f;
    std::array<AssetHandle, kMaterialTextureSemanticCount> texture_refs;
    std::array<uint32_t, kMaterialTextureSemanticCount> texcoord_sets{};
    std::array<glm::mat3, kMaterialTextureSemanticCount> uv_transforms{
        glm::mat3(1.0f),
        glm::mat3(1.0f),
        glm::mat3(1.0f),
        glm::mat3(1.0f),
        glm::mat3(1.0f),
        glm::mat3(1.0f)};
};

class VulkanTextureHandle {
public:
    VulkanTextureHandle() = default;
    bool valid() const {
        return descriptor_set_ != VK_NULL_HANDLE;
    }
    VkDescriptorSet bindable_descriptor() const {
        return descriptor_set_;
    }
    auto operator<=>(const VulkanTextureHandle&) const = default;

private:
    friend class VulkanTextureSystem;
    explicit VulkanTextureHandle(VkDescriptorSet descriptor_set)
        : descriptor_set_(descriptor_set) {}

    VkDescriptorSet descriptor_set_ = VK_NULL_HANDLE;
};

struct VulkanTextureSystemStatistics {
    TextureResidencyStatistics residency;
    uint64_t gpu_cache_entries = 0;
    uint64_t pending_uploads = 0;
    uint64_t retired_textures = 0;
    uint64_t descriptor_count = 0;
    uint64_t cleanup_resources = 0;
    uint64_t cleanup_bytes = 0;
    uint64_t sampling_mismatches = 0; // state changes, not a per-draw warning count
};

enum class VulkanUiTextureState : std::uint8_t {
    None,
    Loading,
    Ready,
    Missing,
    Failed,
};

struct VulkanUiTextureBinding {
    VulkanTextureHandle handle;
    VulkanUiTextureState state = VulkanUiTextureState::None;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint64_t generation = 0;
};

struct alignas(16) VulkanMaterialGpuUvData {
    std::array<glm::mat4, kMaterialTextureSemanticCount> transforms{};
    glm::uvec4 texcoord_sets_0{0u};
    glm::uvec4 texcoord_sets_1{0u};
    glm::vec4 emissive_factor{1,1,1,0};
    glm::vec4 surface_strengths{1,1,0,0}; // normal XY gain, diffuse AO interpolation
};
static_assert(sizeof(VulkanMaterialGpuUvData)==448);
static_assert(offsetof(VulkanMaterialGpuUvData,surface_strengths)==432);

class VulkanTextureSystem {
public:
    VulkanTextureSystem() = default;
    ~VulkanTextureSystem();
    VulkanTextureSystem(const VulkanTextureSystem&) = delete;
    VulkanTextureSystem& operator=(const VulkanTextureSystem&) = delete;

    bool init(
        VkPhysicalDevice physical_device,
        VkDevice device,
        GpuUploadQueue& upload_queue,
        ::AssetManager& asset_manager,
        std::string* error = nullptr,
        float sampler_anisotropy_limit = 1.0f);
    void shutdown();
    void begin_shutdown();

    void begin_frame(uint64_t frame);
    void notify_scene_changed(uint64_t scene_generation);
    void invalidate(
        const std::string& uuid,
        const std::string& reason);
    bool register_texture(
        const std::shared_ptr<assets::TextureAsset>& texture);

    VulkanTextureHandle request_material(
        const VulkanMaterialTextureDemand& demand);
    // Reuse the same cache/upload/UV descriptors. Mask never casts a solid
    // fallback while its alpha image is missing, invalid or still loading.
    VulkanTextureHandle request_shadow_material(const VulkanMaterialTextureDemand&,bool mask,bool& alpha_ready);
    uint64_t shadow_texture_generation(const AssetHandle& ref) const {
        const auto state=residency_.find(ref.uuid);return state?state->generation:0;
    }
    VulkanUiTextureBinding request_ui_image(const AssetHandle& texture_ref);
    // A retained image from the SAME cache/residency authority. It becomes
    // available only after the entire queued image upload has completed.
    std::shared_ptr<GpuTexture> request_environment_texture(const AssetHandle&);
    bool environment_texture_failed(const AssetHandle& ref) const {const auto s=residency_.find(ref.uuid);return s && s->state==TextureResidencyState::Failed;}
    void touch_descriptor(VkDescriptorSet descriptor_set);
    uint64_t binding_generation() const {
        return binding_generation_;
    }
    uint64_t residency_generation() const { return residency_generation_; }
    VulkanTextureHandle fallback_handle() const {
        return fallback_handle_;
    }
    VkDescriptorSetLayout descriptor_set_layout() const {
        return descriptor_set_layout_;
    }

    VulkanTextureSystemStatistics statistics() const;
    std::vector<std::string> resident_texture_uuids() const;

private:
    struct PendingUpload {
        TextureResidencyKey key;
        std::shared_ptr<assets::TextureAsset> asset;
        std::shared_ptr<GpuTexture> texture;
        std::shared_ptr<TextureUploadTicket> ticket;
        std::optional<TextureEvictionRequest> eviction;
        uint64_t generation = 0;
        bool publication_observed=false;
        std::chrono::steady_clock::time_point publication_ready_at{};
    };

    struct RetiredTexture {
        std::shared_ptr<GpuTexture> texture;
        uint64_t release_after_frame = 0;
        uint64_t resident_bytes = 0;
    };

    struct DescriptorEntry {
        VkDescriptorSet descriptor_set = VK_NULL_HANDLE;
        VkBuffer uv_buffer = VK_NULL_HANDLE;
        VkDeviceMemory uv_memory = VK_NULL_HANDLE;
        uint64_t last_used_frame = 0;
        bool permanent = false;
        std::array<AssetHandle, kMaterialTextureSemanticCount> texture_refs;
    };

    bool cache_texture(
        const std::shared_ptr<assets::TextureAsset>& texture,
        const TextureResidencyKey* expected=nullptr,uint64_t generation=0);
    bool enqueue_upload(
        const TextureResidencyKey& key,
        const std::shared_ptr<assets::TextureAsset>& texture,
        std::optional<TextureEvictionRequest> eviction = std::nullopt);
    void poll_uploads();
    void erase_pending_upload(std::list<PendingUpload>::iterator);
    void cancel_uploads(
        const std::string& uuid,
        const std::string& reason);
    void retire_texture(
        const std::string& uuid,
        uint64_t resident_bytes = 0);
    void process_residency();
    void collect_unused();
    void collect_descriptors();
    VulkanTextureHandle create_material_handle(
        const VulkanMaterialTextureDemand& demand,
        bool permanent = false,
        bool native_base_color_sampling = false);
    VkSampler material_sampler(const GpuTexture& texture);
    void request_if_needed(
        const AssetHandle& texture_ref,
        const char* semantic);

    VkPhysicalDevice physical_device_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    std::filesystem::path artifact_root_;
    VkDescriptorSetLayout descriptor_set_layout_ = VK_NULL_HANDLE;
    VkDescriptorPool descriptor_pool_ = VK_NULL_HANDLE;
    GpuUploadQueue* upload_queue_ = nullptr;
    ::AssetManager* asset_manager_ = nullptr;
    uint64_t frame_ = 0;
    uint64_t scene_generation_ = 0;
    float sampler_anisotropy_limit_ = 1.0f;
    std::map<std::tuple<VkSamplerAddressMode, VkSamplerAddressMode, VkSamplerAddressMode, float>,
        VkSampler> material_samplers_;

    TextureResidencyManager residency_;
    std::unordered_map<std::string, std::shared_ptr<GpuTexture>>
        gpu_cache_;
    std::list<PendingUpload> pending_uploads_;
    std::multiset<std::chrono::steady_clock::time_point> publication_times_;
    uint64_t publication_bytes_=0,publication_count_=0;
    std::list<RetiredTexture> retired_textures_;
    std::map<std::string, DescriptorEntry> descriptors_;
    std::optional<std::string> descriptor_cursor_;
    std::unordered_map<uintptr_t, std::string> descriptor_keys_;
    std::unordered_set<std::string> missing_warnings_;
    std::unordered_set<std::string> ui_request_traced_;
    VulkanTextureHandle fallback_handle_;
    uint64_t cleanup_resources_ = 0;
    uint64_t cleanup_bytes_ = 0;
    uint64_t binding_generation_ = 1;
    uint64_t residency_generation_ = 1; // GPU cache membership, not descriptor churn
    uint64_t sampling_mismatches_ = 0;
};

} // namespace sentwin::rhi::vulkan
