#pragma once
#include "../assets/MaterialAsset.h"
#include "preview/AssetPreviewTypes.h"
#include <optional>
#include <string_view>

class Scene;
namespace sentwin::editor {
enum class MaterialHistoryAction { None, Undo, Redo, ReloadDisk };
// Asset edit intent, not a Scene command. Identity is checked again by the
// existing Project asset owner before saving/emitting Registry events.
struct AssetInspectorMaterialEdit {
    preview::AssetPreviewKey identity; // canonical request at extent 1
    uint64_t project_token = 0;
    std::filesystem::path path;
    MaterialAsset value;
    bool changed = false, finish_renaming = false;
    bool commit = false;
    uint32_t activated_control = 0, changed_control = 0, commit_control = 0, cancel_control = 0;
    bool cancel = false; // lifecycle cancellation, never a disk operation
    bool explicit_save = false; // retry, distinct from unchanged field deactivation
    MaterialHistoryAction history_action = MaterialHistoryAction::None;
    uint64_t history_revision = 0, selection_token = 0;
};
bool asset_material_edit_current(const AssetInspectorMaterialEdit&,std::string_view project,
    uint64_t token,const std::filesystem::path&,const MaterialAsset*,
    const std::optional<preview::AssetPreviewKey>& current,bool editable);
bool asset_material_history_current(const AssetInspectorMaterialEdit&,std::string_view project,
    uint64_t project_token,uint64_t selection_token,const std::filesystem::path&,const MaterialAsset*,bool editable);
void synchronize_asset_material_display(Scene&,const MaterialAsset&,
    std::shared_ptr<MaterialAsset> shared = {});
}
