#pragma once

#include "AssetRegistry.h"

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace sentwin::assets {

struct AssetRegistryScanIssue {
    std::filesystem::path path;
    std::string code;
    std::string message;
};

struct AssetRegistryScanResult {
    AssetRegistry registry;
    size_t visited_file_count = 0;
    size_t candidate_asset_count = 0;
    size_t registered_asset_count = 0;
    std::vector<AssetRegistryScanIssue> issues;

    bool has_issues() const { return !issues.empty(); }
};

AssetRegistryScanResult scan_asset_registry(
    const std::filesystem::path& asset_root,
    std::string_view expected_project_uuid = {});
bool source_asset_candidate(const std::filesystem::path& path);
bool source_asset_needs_sidecar(const std::filesystem::path& path);
bool read_source_asset_entry(const std::filesystem::path& path, const std::filesystem::path& root,
    std::string_view project_uuid, AssetRegistryEntry& entry, std::string* error = nullptr,
    bool allow_metadata_creation = true, std::string_view recovered_uuid = {});
// Source UUID is persisted in a small .meta sidecar; image bytes are never read here.
bool read_texture_source_entry(const std::filesystem::path& source,
    const std::filesystem::path& asset_root, AssetRegistryEntry& entry,
    std::string* error = nullptr);
// C# source identity is metadata-only. Source contents are never read or compiled
// while the Asset Registry is scanned.
bool read_csharp_script_source_entry(const std::filesystem::path& source,
    const std::filesystem::path& asset_root, AssetRegistryEntry& entry,
    std::string* error = nullptr);
bool read_font_source_entry(const std::filesystem::path& source,
    const std::filesystem::path& asset_root, AssetRegistryEntry& entry,
    std::string* error = nullptr);
// Scene resource identity lives in .meta; it is separate from the in-memory
// Editor command scope and does not change the Scene document format.
bool read_scene_source_entry(const std::filesystem::path& source,
    const std::filesystem::path& asset_root, AssetRegistryEntry& entry,
    std::string* error = nullptr);

} // namespace sentwin::assets
