#pragma once

#include "IEditorCommand.h"
#include "../scene/PrefabOverrideService.h"
#include "../scene/PrefabInstanceSyncService.h"
#include <filesystem>

namespace sentwin::editor {

struct PrefabApplyTarget {
    EditorCommandScope scope;
    sentwin::scene::PrefabNodeId node_id;
    std::string property_id;
    std::string stable_slot_id;
};

enum class PrefabApplyStatus {
    Ready, ScopeExpired, ReadOnly, InstanceMissing, SourceMissing, InvalidSource,
    StaleBaseline, FieldMismatch, UnsupportedProperty, UnsafeReference, UnsupportedStructure, NoOverride,
};

enum class PrefabApplyImpactKind { Inherits, KeepsOverride };

struct PrefabApplyImpact {
    GameObjectId instance_root_id;
    GameObjectId instance_node_id;
    PrefabApplyImpactKind kind;
    float current_value;
    float predicted_value;
    bool operator==(const PrefabApplyImpact&) const = default;
};

struct PrefabVariantApply {
    std::string slot_id;
    std::string base_generation;
    AssetHandle template_material;
    AssetHandle proposed_material;
    std::string replacement_bytes;
    std::vector<sentwin::scene::PrefabMaterialChange> changes;
    bool operator==(const PrefabVariantApply&) const = default;
};

struct PrefabApplyPlan {
    EditorCommandScope scope;
    AssetHandle asset_uuid;
    sentwin::scene::PrefabNodeId node_id;
    sentwin::scene::ComponentPropertyId property_id;
    GameObjectId initiating_instance_root_id;
    std::uint64_t source_generation;
    // Canonical serialized data from the complete, validated source Prefab.
    std::string source_baseline_utf8;
    float template_old_value;
    float proposed_value;
    std::vector<PrefabApplyImpact> current_scene_impact;
    std::string source_file_bytes;
    std::optional<PrefabVariantApply> variant;
};

struct PrefabApplyPlanResult {
    PrefabApplyStatus status;
    std::string diagnostic;
    std::optional<PrefabApplyPlan> plan;
};

struct PrefabApplySourceStamp {
    std::filesystem::path path;
    std::uintmax_t file_size = 0;
    std::filesystem::file_time_type write_time;
    bool operator==(const PrefabApplySourceStamp&) const = default;
};

PrefabApplyStatus resolve_prefab_apply_source(const Scene&, const AssetHandle&,
    std::filesystem::path& resolved, std::string& diagnostic);
std::optional<PrefabApplySourceStamp> inspect_prefab_apply_source(
    const Scene&, const AssetHandle&, std::string& diagnostic);

// Takes an Overrides inspection and one row identity. Reads the registered
// source and the current Scene synchronously without executing an editor command.
PrefabApplyPlanResult build_prefab_apply_plan(const Scene& scene,
    const EditorCommandScope& current_scope, const sentwin::scene::PrefabOverrideState& inspection,
    const PrefabApplyTarget& target, bool editable);
PrefabApplyPlanResult revalidate_prefab_apply_plan(
    const Scene&, const EditorCommandScope&, const PrefabApplyPlan&);

} // namespace sentwin::editor
