#pragma once

#include "../../assets/artifact/ModelArtifact.h"

#include <atomic>
#include <compare>
#include <filesystem>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace nexus::rhi::vulkan {

enum class TextureResidencyState : uint8_t {
    Unloaded,
    LoadingArtifact,
    Decoding,
    ReadyForUpload,
    Uploading,
    Resident,
    Evicting,
    Failed,
};

const char* texture_residency_state_name(TextureResidencyState state);

struct TextureResidencyKey {
    std::string uuid;
    uint32_t artifact_version = 0;
    std::string content_hash;
    uint32_t gpu_format = 0;

    auto operator<=>(const TextureResidencyKey&) const = default;
};

struct TextureResidencySnapshot {
    TextureResidencyKey key;
    TextureResidencyState state = TextureResidencyState::Unloaded;
    uint64_t last_used_frame = 0;
    uint32_t reference_count = 0;
    uint64_t resident_bytes = 0;
    uint32_t resident_mip_count = 0;
    uint32_t total_mip_count = 0;
    bool pending_upload = false;
    std::string error;
};

struct TextureResidencyStatistics {
    uint64_t resident_bytes = 0;
    uint64_t budget_bytes = 0;
    uint64_t entry_count = 0;
    uint64_t pending_count = 0;
    uint64_t eviction_count = 0;
    uint64_t mip_eviction_count = 0;
    uint64_t reload_count = 0;
    uint64_t failed_count = 0;
    uint64_t reference_count = 0;
};

enum class TextureEvictionKind : uint8_t {
    DropHighestDetailMip,
    EntireTexture,
};

struct TextureEvictionRequest {
    TextureResidencyKey key;
    TextureEvictionKind kind = TextureEvictionKind::EntireTexture;
    uint32_t target_resident_mips = 0;
};

struct TextureReadyForUpload {
    TextureResidencyKey key;
    std::shared_ptr<assets::TextureAsset> asset;
};

class TextureResidencyManager {
public:
    explicit TextureResidencyManager(
        uint64_t budget_bytes = 1024ull * 1024ull * 1024ull,
        uint64_t cooldown_frames = 300);
    ~TextureResidencyManager();

    void begin_frame(uint64_t frame);
    bool request(
        TextureResidencyKey key,
        const std::filesystem::path& artifact_path);
    void register_decoded(
        TextureResidencyKey key,
        std::filesystem::path artifact_path,
        std::shared_ptr<assets::TextureAsset> asset);
    void update();
    std::vector<TextureReadyForUpload> take_ready_uploads();

    bool mark_uploading(const TextureResidencyKey& key);
    bool mark_resident(
        const TextureResidencyKey& key,
        uint64_t resident_bytes,
        uint32_t resident_mips);
    bool mark_upload_failed(
        const TextureResidencyKey& key,
        std::string error);
    bool touch(const std::string& uuid);
    void invalidate(const std::string& uuid);
    std::vector<TextureEvictionRequest> collect_evictions();
    bool complete_eviction(
        const TextureEvictionRequest& request,
        uint64_t remaining_bytes);
    void cancel_all();
    void clear();

    std::optional<TextureResidencySnapshot> find(
        const std::string& uuid) const;
    std::shared_ptr<assets::TextureAsset> cpu_asset(
        const std::string& uuid) const;
    TextureResidencyStatistics statistics() const;

private:
    struct LoadControl {
        std::atomic<TextureResidencyState> state{
            TextureResidencyState::LoadingArtifact};
        std::atomic_bool cancelled{false};
    };
    struct LoadResult {
        TextureResidencyKey key;
        std::shared_ptr<assets::TextureAsset> asset;
        std::string error;
        bool cancelled = false;
    };
    struct Entry {
        TextureResidencySnapshot snapshot;
        std::filesystem::path artifact_path;
        std::shared_ptr<assets::TextureAsset> cpu_asset;
        std::shared_ptr<LoadControl> load_control;
        std::future<LoadResult> load_future;
        bool ready_taken = false;
        bool was_evicted = false;
    };

    static LoadResult load_artifact(
        TextureResidencyKey key,
        std::filesystem::path path,
        std::shared_ptr<LoadControl> control);
    Entry* find_key(const TextureResidencyKey& key);
    const Entry* find_uuid(const std::string& uuid) const;

    std::map<TextureResidencyKey, Entry> entries_;
    uint64_t current_frame_ = 0;
    uint64_t budget_bytes_ = 0;
    uint64_t cooldown_frames_ = 0;
    uint64_t eviction_count_ = 0;
    uint64_t mip_eviction_count_ = 0;
    uint64_t reload_count_ = 0;
};

} // namespace nexus::rhi::vulkan
