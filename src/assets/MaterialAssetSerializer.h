#pragma once

#include "MaterialAsset.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace MaterialAssetSerializer {

constexpr int kCurrentFormatVersion = 4;
constexpr std::string_view kAssetType = "Material";
constexpr std::string_view kLegacyAssetType = "SenTwin.Material";
// Historical serialized type identity; never emitted by new writers.
constexpr std::string_view kPreBrandingAssetType = "\x4e\x65\x78\x75\x73.Material";
constexpr std::string_view kFileExtension = ".mat";

enum class SaveStatus { Success, InvalidData, InvalidPath, AlreadyExists, ReadOnly, WriteFailed, PublishFailed, ExternalConflict };
enum class SaveMode { Replace, CreateNew };
struct SaveResult {
    SaveStatus status = SaveStatus::Success;
    std::filesystem::path path;
    std::string diagnostic;
    bool success() const noexcept { return status == SaveStatus::Success; }
};
bool validate(const MaterialAsset& asset, std::string* error = nullptr);
bool same_content(const MaterialAsset&, const MaterialAsset&) noexcept;
// Same-directory, exclusive temporary file. A failed write/publication never
// truncates the destination. CreateNew atomically refuses an existing target.
SaveResult save_atomic(const MaterialAsset&, const std::filesystem::path&, SaveMode = SaveMode::Replace);
bool save(const MaterialAsset& asset, const std::filesystem::path& path, std::string* error = nullptr);
bool load(const std::filesystem::path& path, MaterialAsset& asset, std::string* error = nullptr);
constexpr size_t kEditSourceLimit = 1024 * 1024;
// Parse the very bytes used as the edit version, not a second file read.
bool load_edit_source(const std::filesystem::path&, MaterialAsset&, std::string& version, std::string* error = nullptr);
// Condition checked before staging and just before publication; not a cross-process CAS.
// updated_version is assigned on success only (including a verified no-op).
SaveResult save_edit_source(const MaterialAsset&, const std::filesystem::path&, std::string_view expected_version,
    size_t version_limit, std::string& updated_version);

} // namespace MaterialAssetSerializer
