#pragma once

#include "../assets/MaterialAssetSerializer.h"
#include "../core/ProjectContext.h"
#include <atomic>
#include <optional>

namespace sentwin::editor {
enum class MaterialCreationStatus { Success, Cancelled, InvalidProject, InvalidDirectory, SaveFailed, RegistryFailed };
struct MaterialCreationResult {
    MaterialCreationStatus status = MaterialCreationStatus::Success;
    MaterialAssetSerializer::SaveStatus file_status = MaterialAssetSerializer::SaveStatus::Success;
    std::filesystem::path path;
    std::optional<MaterialAsset> asset;
    std::string diagnostic;
    bool success() const noexcept { return status == MaterialCreationStatus::Success; }
};
// File preparation only. The existing Project owner commits the verified file
// to its Registry/event queue, then selects it. No secondary resource database.
MaterialCreationResult create_material_asset_file(const core::ProjectContext&,
    const std::filesystem::path& directory, const std::atomic_bool* cancelled = nullptr,
    const ::MaterialAsset* initial = nullptr);
// Explicit extraction only. Reject semantics the authored format cannot retain.
bool make_editable_material_copy(const assets::MaterialAsset&,::MaterialAsset&,std::string* error=nullptr);
// Emergency teardown recovery, outside Assets/Registry. Same serializer/UUID,
// never an automatic replacement of a source material.
bool save_material_draft_recovery(const core::ProjectContext&,const std::vector<::MaterialAsset>&,
    std::filesystem::path& folder,std::string& error);
}
