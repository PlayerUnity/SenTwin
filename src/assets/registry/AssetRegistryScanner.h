#pragma once

#include "AssetRegistry.h"

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace nexus::assets {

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
    const std::filesystem::path& asset_root);

} // namespace nexus::assets
