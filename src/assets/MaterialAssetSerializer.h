#pragma once

#include "MaterialAsset.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace MaterialAssetSerializer {

constexpr int kCurrentFormatVersion = 1;
constexpr std::string_view kAssetType = "Nexus.Material";
constexpr std::string_view kFileExtension = ".nmat";

bool save(const MaterialAsset& asset, const std::filesystem::path& path, std::string* error = nullptr);
bool load(const std::filesystem::path& path, MaterialAsset& asset, std::string* error = nullptr);

} // namespace MaterialAssetSerializer
