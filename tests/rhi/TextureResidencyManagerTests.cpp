#include "../../src/rhi/vulkan/TextureResidencyManager.h"
#include "../../src/assets/texture/DefaultTextureAssets.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <thread>

using namespace nexus::assets;
using namespace nexus::rhi::vulkan;

namespace {

bool require(bool value, const std::string& message) {
    if (!value) std::cerr << message << '\n';
    return value;
}

std::shared_ptr<TextureAsset> texture(
    std::string uuid,
    uint32_t mip_count = 3) {
    auto result = std::make_shared<TextureAsset>();
    result->handle.uuid = std::move(uuid);
    result->name = "Residency Texture";
    result->format = PixelFormat::Rgba8Srgb;
    result->color_space = ColorSpace::Srgb;
    result->width = result->height = 4;
    result->mip_count = mip_count;
    uint64_t offset = 0;
    for (uint32_t mip = 0; mip < mip_count; ++mip) {
        const uint32_t size = std::max(1u, 4u >> mip);
        const uint64_t bytes = size * size * 4;
        result->mip_levels.push_back(
            {size, size, 1, 0, mip, offset, bytes});
        result->data.resize(offset + bytes, std::byte{0xff});
        offset += bytes;
    }
    return result;
}

bool wait_ready(TextureResidencyManager& manager) {
    for (int attempt = 0; attempt < 100; ++attempt) {
        manager.update();
        if (!manager.take_ready_uploads().empty()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return false;
}

} // namespace

int main() {
    bool passed = true;
    using nexus::assets::ColorSpace;
    using nexus::assets::DefaultTextureKind;
    const auto base =
        nexus::assets::create_default_texture_asset(
            DefaultTextureKind::BaseColor);
    const auto normal =
        nexus::assets::create_default_texture_asset(
            DefaultTextureKind::Normal);
    const auto metallic =
        nexus::assets::create_default_texture_asset(
            DefaultTextureKind::Metallic);
    const auto roughness =
        nexus::assets::create_default_texture_asset(
            DefaultTextureKind::Roughness);
    const auto occlusion =
        nexus::assets::create_default_texture_asset(
            DefaultTextureKind::Occlusion);
    const auto emissive =
        nexus::assets::create_default_texture_asset(
            DefaultTextureKind::Emissive);
    passed &= require(
        base->validate() && normal->validate() &&
            metallic->validate() && roughness->validate() &&
            occlusion->validate() && emissive->validate() &&
            base->color_space == ColorSpace::Srgb &&
            emissive->color_space == ColorSpace::Srgb &&
            normal->color_space == ColorSpace::Linear &&
            metallic->color_space == ColorSpace::Linear &&
            roughness->color_space == ColorSpace::Linear &&
            occlusion->color_space == ColorSpace::Linear &&
            std::to_integer<uint8_t>(normal->data[0]) == 128 &&
            std::to_integer<uint8_t>(normal->data[2]) == 255 &&
            std::to_integer<uint8_t>(emissive->data[0]) == 0,
        "Semantic default Texture assets are invalid");
    std::string error;
    const auto root = std::filesystem::temp_directory_path() /
        "nexus_texture_residency_tests";
    std::error_code filesystem_error;
    std::filesystem::remove_all(root, filesystem_error);
    std::filesystem::create_directories(root, filesystem_error);
    const auto artifact = root / "texture.texture";
    auto source = texture("texture:test");
    passed &= require(
        ModelArtifactWriter::write(*source, artifact, &error), error);

    const TextureResidencyKey key{
        source->handle.uuid, kTextureArtifactFormatVersion,
        "hash-a", static_cast<uint32_t>(source->format)};
    TextureResidencyManager manager(0, 2);
    manager.begin_frame(1);
    passed &= require(
        manager.request(key, artifact),
        "Texture background request was rejected");
    passed &= require(
        wait_ready(manager),
        "Texture Artifact did not reach ReadyForUpload");
    passed &= require(
        manager.mark_uploading(key),
        "Ready Texture did not enter Uploading");
    passed &= require(
        manager.mark_resident(key, source->data.size(), source->mip_count),
        "Uploading Texture did not enter Resident");
    auto snapshot = manager.find(key.uuid);
    passed &= require(
        snapshot && snapshot->state == TextureResidencyState::Resident &&
            snapshot->resident_mip_count == 3 &&
            !snapshot->pending_upload,
        "Resident Texture statistics are incorrect");

    manager.begin_frame(4);
    auto evictions = manager.collect_evictions();
    passed &= require(
        evictions.size() == 1 &&
            evictions[0].kind ==
                TextureEvictionKind::DropHighestDetailMip,
        "Budget did not evict a high-detail Mip first");
    passed &= require(
        manager.complete_eviction(evictions[0], 20),
        "Mip eviction did not complete");

    for (uint64_t frame = 7; frame < 12; frame += 3) {
        manager.begin_frame(frame);
        evictions = manager.collect_evictions();
        passed &= require(
            !evictions.empty(),
            "Over-budget Texture did not continue eviction");
        for (const auto& eviction : evictions) {
            const uint64_t remaining =
                eviction.kind == TextureEvictionKind::EntireTexture
                ? 0 : eviction.target_resident_mips * 4;
            manager.complete_eviction(eviction, remaining);
        }
    }
    snapshot = manager.find(key.uuid);
    passed &= require(
        snapshot && snapshot->state == TextureResidencyState::Unloaded,
        "Entire Texture eviction did not reach Unloaded");

    passed &= require(
        manager.request(key, artifact) && wait_ready(manager),
        "Evicted Texture did not reload from Artifact");
    manager.invalidate(key.uuid);
    passed &= require(
        !manager.find(key.uuid),
        "Deleted Texture remained in Residency cache");

    const TextureResidencyKey reimported{
        key.uuid, key.artifact_version + 1, "hash-b", key.gpu_format};
    manager.register_decoded(reimported, artifact, source);
    snapshot = manager.find(key.uuid);
    passed &= require(
        snapshot && snapshot->key == reimported,
        "Reimport did not replace the old Texture cache key");
    passed &= require(
        !manager.mark_uploading(key) &&
            !manager.mark_resident(key, source->data.size(), source->mip_count),
        "Expired pre-Reimport upload replaced the current Texture generation");

    TextureResidencyManager missing;
    const TextureResidencyKey missing_key{
        "texture:missing", 3, "missing", 1};
    missing.request(missing_key, root / "missing.texture");
    for (int attempt = 0; attempt < 100; ++attempt) {
        missing.update();
        snapshot = missing.find(missing_key.uuid);
        if (snapshot &&
            snapshot->state == TextureResidencyState::Failed)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    passed &= require(
        snapshot && snapshot->state == TextureResidencyState::Failed,
        "Missing Texture did not enter Failed/default-fallback state");

    manager.clear();
    passed &= require(
        manager.statistics().entry_count == 0,
        "Scene switch/clear retained Texture Residency entries");
    missing.cancel_all();
    missing.clear();

    std::filesystem::remove_all(root, filesystem_error);
    return passed ? 0 : 1;
}
