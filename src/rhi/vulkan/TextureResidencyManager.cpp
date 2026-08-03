#include "TextureResidencyManager.h"

#include <algorithm>
#include <chrono>

namespace nexus::rhi::vulkan {

const char* texture_residency_state_name(TextureResidencyState state) {
    switch (state) {
    case TextureResidencyState::Unloaded: return "Unloaded";
    case TextureResidencyState::LoadingArtifact: return "LoadingArtifact";
    case TextureResidencyState::Decoding: return "Decoding";
    case TextureResidencyState::ReadyForUpload: return "ReadyForUpload";
    case TextureResidencyState::Uploading: return "Uploading";
    case TextureResidencyState::Resident: return "Resident";
    case TextureResidencyState::Evicting: return "Evicting";
    case TextureResidencyState::Failed: return "Failed";
    }
    return "Unknown";
}

TextureResidencyManager::TextureResidencyManager(
    uint64_t budget_bytes,
    uint64_t cooldown_frames)
    : budget_bytes_(budget_bytes),
      cooldown_frames_(cooldown_frames) {}

TextureResidencyManager::~TextureResidencyManager() {
    cancel_all();
}

void TextureResidencyManager::begin_frame(uint64_t frame) {
    current_frame_ = frame;
    for (auto& [key, entry] : entries_) {
        (void)key;
        entry.snapshot.reference_count = 0;
    }
}

TextureResidencyManager::LoadResult
TextureResidencyManager::load_artifact(
    TextureResidencyKey key,
    std::filesystem::path path,
    std::shared_ptr<LoadControl> control) {
    LoadResult result;
    result.key = std::move(key);
    if (control->cancelled.load()) {
        result.cancelled = true;
        return result;
    }
    control->state.store(TextureResidencyState::Decoding);
    auto asset = std::make_shared<assets::TextureAsset>();
    if (!assets::ModelArtifactReader::read(path, *asset, &result.error))
        return result;
    if (control->cancelled.load()) {
        result.cancelled = true;
        return result;
    }
    if (asset->handle.uuid != result.key.uuid) {
        result.error = "Texture Artifact UUID changed while loading";
        return result;
    }
    result.asset = std::move(asset);
    return result;
}

bool TextureResidencyManager::request(
    TextureResidencyKey key,
    const std::filesystem::path& artifact_path) {
    if (key.uuid.empty() || artifact_path.empty()) return false;
    if (const Entry* current = find_uuid(key.uuid)) {
        if (current->snapshot.key == key &&
            current->snapshot.state != TextureResidencyState::Unloaded &&
            current->snapshot.state != TextureResidencyState::Failed)
            return true;
        invalidate(key.uuid);
    }
    Entry entry;
    entry.snapshot.key = key;
    entry.snapshot.state = TextureResidencyState::LoadingArtifact;
    entry.snapshot.last_used_frame = current_frame_;
    entry.artifact_path = artifact_path;
    entry.load_control = std::make_shared<LoadControl>();
    auto control = entry.load_control;
    entry.load_future = std::async(
        std::launch::async,
        &TextureResidencyManager::load_artifact,
        key, artifact_path, std::move(control));
    entries_.emplace(std::move(key), std::move(entry));
    return true;
}

void TextureResidencyManager::register_decoded(
    TextureResidencyKey key,
    std::filesystem::path artifact_path,
    std::shared_ptr<assets::TextureAsset> asset) {
    if (!asset || key.uuid.empty()) return;
    invalidate(key.uuid);
    Entry entry;
    entry.snapshot.key = key;
    entry.snapshot.state = TextureResidencyState::ReadyForUpload;
    entry.snapshot.last_used_frame = current_frame_;
    entry.snapshot.total_mip_count = asset->mip_count;
    entry.artifact_path = std::move(artifact_path);
    entry.cpu_asset = std::move(asset);
    entries_.emplace(std::move(key), std::move(entry));
}

void TextureResidencyManager::update() {
    for (auto& [key, entry] : entries_) {
        (void)key;
        if (!entry.load_future.valid()) continue;
        entry.snapshot.state = entry.load_control->state.load();
        if (entry.load_future.wait_for(std::chrono::seconds(0)) !=
            std::future_status::ready)
            continue;
        LoadResult result = entry.load_future.get();
        entry.load_control.reset();
        if (result.cancelled) {
            entry.snapshot.state = TextureResidencyState::Unloaded;
            continue;
        }
        if (!result.asset) {
            entry.snapshot.state = TextureResidencyState::Failed;
            entry.snapshot.error = std::move(result.error);
            continue;
        }
        entry.cpu_asset = std::move(result.asset);
        entry.snapshot.total_mip_count = entry.cpu_asset->mip_count;
        entry.snapshot.state = TextureResidencyState::ReadyForUpload;
        entry.ready_taken = false;
        if (entry.was_evicted) ++reload_count_;
    }
}

std::vector<TextureReadyForUpload>
TextureResidencyManager::take_ready_uploads() {
    std::vector<TextureReadyForUpload> result;
    for (auto& [key, entry] : entries_) {
        if (entry.snapshot.state != TextureResidencyState::ReadyForUpload ||
            entry.ready_taken || !entry.cpu_asset)
            continue;
        result.push_back({key, entry.cpu_asset});
        entry.ready_taken = true;
    }
    return result;
}

TextureResidencyManager::Entry*
TextureResidencyManager::find_key(const TextureResidencyKey& key) {
    const auto found = entries_.find(key);
    return found == entries_.end() ? nullptr : &found->second;
}

const TextureResidencyManager::Entry*
TextureResidencyManager::find_uuid(const std::string& uuid) const {
    const auto found = std::find_if(
        entries_.begin(), entries_.end(),
        [&](const auto& pair) {
            return pair.second.snapshot.key.uuid == uuid;
        });
    return found == entries_.end() ? nullptr : &found->second;
}

bool TextureResidencyManager::mark_uploading(
    const TextureResidencyKey& key) {
    Entry* entry = find_key(key);
    if (!entry ||
        entry->snapshot.state != TextureResidencyState::ReadyForUpload)
        return false;
    entry->snapshot.state = TextureResidencyState::Uploading;
    entry->snapshot.pending_upload = true;
    return true;
}

bool TextureResidencyManager::mark_resident(
    const TextureResidencyKey& key,
    uint64_t resident_bytes,
    uint32_t resident_mips) {
    Entry* entry = find_key(key);
    if (!entry ||
        (entry->snapshot.state != TextureResidencyState::Uploading &&
         entry->snapshot.state != TextureResidencyState::Evicting))
        return false;
    entry->snapshot.state = TextureResidencyState::Resident;
    entry->snapshot.pending_upload = false;
    entry->snapshot.resident_bytes = resident_bytes;
    entry->snapshot.resident_mip_count = resident_mips;
    entry->snapshot.error.clear();
    return true;
}

bool TextureResidencyManager::mark_upload_failed(
    const TextureResidencyKey& key,
    std::string error) {
    Entry* entry = find_key(key);
    if (!entry) return false;
    entry->snapshot.state = TextureResidencyState::Failed;
    entry->snapshot.pending_upload = false;
    entry->snapshot.error = std::move(error);
    return true;
}

bool TextureResidencyManager::touch(const std::string& uuid) {
    for (auto& [key, entry] : entries_) {
        (void)key;
        if (entry.snapshot.key.uuid != uuid) continue;
        entry.snapshot.last_used_frame = current_frame_;
        ++entry.snapshot.reference_count;
        return entry.snapshot.state == TextureResidencyState::Resident;
    }
    return false;
}

void TextureResidencyManager::invalidate(const std::string& uuid) {
    for (auto iterator = entries_.begin(); iterator != entries_.end();) {
        if (iterator->second.snapshot.key.uuid != uuid) {
            ++iterator;
            continue;
        }
        if (iterator->second.load_control)
            iterator->second.load_control->cancelled.store(true);
        if (iterator->second.load_future.valid())
            iterator->second.load_future.wait();
        iterator = entries_.erase(iterator);
    }
}

std::vector<TextureEvictionRequest>
TextureResidencyManager::collect_evictions() {
    uint64_t resident = 0;
    for (const auto& [key, entry] : entries_) {
        (void)key;
        resident += entry.snapshot.resident_bytes;
    }
    std::vector<TextureEvictionRequest> result;
    if (resident <= budget_bytes_) return result;
    std::vector<Entry*> candidates;
    for (auto& [key, entry] : entries_) {
        (void)key;
        const auto& snapshot = entry.snapshot;
        const bool cooled =
            current_frame_ >= snapshot.last_used_frame &&
            current_frame_ - snapshot.last_used_frame >= cooldown_frames_;
        if (snapshot.state == TextureResidencyState::Resident &&
            snapshot.reference_count == 0 &&
            !snapshot.pending_upload && cooled)
            candidates.push_back(&entry);
    }
    std::sort(candidates.begin(), candidates.end(),
        [](const Entry* left, const Entry* right) {
            return left->snapshot.last_used_frame <
                right->snapshot.last_used_frame;
        });
    for (Entry* entry : candidates) {
        if (resident <= budget_bytes_) break;
        TextureEvictionRequest request;
        request.key = entry->snapshot.key;
        if (entry->snapshot.resident_mip_count > 1) {
            request.kind = TextureEvictionKind::DropHighestDetailMip;
            request.target_resident_mips =
                entry->snapshot.resident_mip_count - 1;
            const uint64_t estimated =
                std::max<uint64_t>(
                    1, entry->snapshot.resident_bytes / 4);
            resident -= std::min(resident, estimated);
        } else {
            request.kind = TextureEvictionKind::EntireTexture;
            resident -= std::min(
                resident, entry->snapshot.resident_bytes);
        }
        entry->snapshot.state = TextureResidencyState::Evicting;
        result.push_back(std::move(request));
    }
    return result;
}

bool TextureResidencyManager::complete_eviction(
    const TextureEvictionRequest& request,
    uint64_t remaining_bytes) {
    Entry* entry = find_key(request.key);
    if (!entry ||
        entry->snapshot.state != TextureResidencyState::Evicting)
        return false;
    if (request.kind == TextureEvictionKind::DropHighestDetailMip &&
        remaining_bytes > 0) {
        entry->snapshot.state = TextureResidencyState::Resident;
        entry->snapshot.resident_mip_count =
            request.target_resident_mips;
        entry->snapshot.resident_bytes = remaining_bytes;
        ++mip_eviction_count_;
    } else {
        entry->snapshot.state = TextureResidencyState::Unloaded;
        entry->snapshot.resident_mip_count = 0;
        entry->snapshot.resident_bytes = 0;
        entry->cpu_asset.reset();
        entry->ready_taken = false;
        entry->was_evicted = true;
        ++eviction_count_;
    }
    return true;
}

void TextureResidencyManager::cancel_all() {
    for (auto& [key, entry] : entries_) {
        (void)key;
        if (entry.load_control)
            entry.load_control->cancelled.store(true);
    }
    for (auto& [key, entry] : entries_) {
        (void)key;
        if (entry.load_future.valid()) entry.load_future.wait();
    }
}

void TextureResidencyManager::clear() {
    cancel_all();
    entries_.clear();
}

std::optional<TextureResidencySnapshot>
TextureResidencyManager::find(const std::string& uuid) const {
    const Entry* entry = find_uuid(uuid);
    return entry
        ? std::optional<TextureResidencySnapshot>{entry->snapshot}
        : std::nullopt;
}

std::shared_ptr<assets::TextureAsset>
TextureResidencyManager::cpu_asset(const std::string& uuid) const {
    const Entry* entry = find_uuid(uuid);
    return entry ? entry->cpu_asset : nullptr;
}

TextureResidencyStatistics
TextureResidencyManager::statistics() const {
    TextureResidencyStatistics result;
    result.budget_bytes = budget_bytes_;
    result.entry_count = entries_.size();
    result.eviction_count = eviction_count_;
    result.mip_eviction_count = mip_eviction_count_;
    result.reload_count = reload_count_;
    for (const auto& [key, entry] : entries_) {
        (void)key;
        result.resident_bytes += entry.snapshot.resident_bytes;
        result.reference_count += entry.snapshot.reference_count;
        if (entry.snapshot.pending_upload ||
            entry.snapshot.state == TextureResidencyState::LoadingArtifact ||
            entry.snapshot.state == TextureResidencyState::Decoding ||
            entry.snapshot.state == TextureResidencyState::ReadyForUpload)
            ++result.pending_count;
        if (entry.snapshot.state == TextureResidencyState::Failed)
            ++result.failed_count;
    }
    return result;
}

} // namespace nexus::rhi::vulkan
