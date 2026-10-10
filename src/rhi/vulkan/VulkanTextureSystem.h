#pragma once

#include "../../assets/AssetHandle.h"
#include "../../assets/texture/TextureAsset.h"
#include "../../VulkanCommon.h"
#include "GpuTexture.h"
#include "GpuUploadQueue.h"
#include "TextureResidencyManager.h"

#include <glm/glm.hpp>

#include <array>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class AssetManager;

namespace nexus::rhi::vulkan {

constexpr size_t kMaterialTextureSemanticCount = 6;

struct VulkanMaterialTextureDemand {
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
};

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
        std::string* error = nullptr);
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
    VulkanUiTextureBinding request_ui_image(const AssetHandle& texture_ref);
    void touch_descriptor(VkDescriptorSet descriptor_set);
    uint64_t binding_generation() const {
        return binding_generation_;
    }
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
    };

    bool cache_texture(
        const std::shared_ptr<assets::TextureAsset>& texture);
    bool enqueue_upload(
        const TextureResidencyKey& key,
        const std::shared_ptr<assets::TextureAsset>& texture,
        std::optional<TextureEvictionRequest> eviction = std::nullopt);
    void poll_uploads();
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
        bool permanent = false);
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

    TextureResidencyManager residency_;
    std::unordered_map<std::string, std::shared_ptr<GpuTexture>>
        gpu_cache_;
    std::vector<PendingUpload> pending_uploads_;
    std::vector<RetiredTexture> retired_textures_;
    std::unordered_map<std::string, DescriptorEntry> descriptors_;
    std::unordered_map<uintptr_t, std::string> descriptor_keys_;
    std::unordered_set<std::string> missing_warnings_;
    std::unordered_set<std::string> ui_request_traced_;
    VulkanTextureHandle fallback_handle_;
    uint64_t cleanup_resources_ = 0;
    uint64_t cleanup_bytes_ = 0;
    uint64_t binding_generation_ = 1;
};

} // namespace nexus::rhi::vulkan
