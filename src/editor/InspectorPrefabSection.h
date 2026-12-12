#pragma once
#include "InspectorEditController.h"
#include "../scene/PrefabOverrideService.h"
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
class Scene;
namespace sentwin::editor {
struct InspectorPrefabFovValues {
    float template_baseline;
    float instance_value;
};
struct InspectorPrefabOverride {
    sentwin::scene::PrefabOverrideEntry entry;
    std::string node_name;
    std::optional<InspectorPrefabFovValues> fov;
    std::string slot_label;
};
struct InspectorPrefabData {
    std::string uuid;
    std::string source_path;
    std::string sync_error;
    std::string base_name;
    bool missing=false,root=false,inspectable=false,generated=false;
    bool variant=false;
    bool skinned=false;
    bool nested_outer=false, nested_inner=false;
    std::vector<InspectorPrefabOverride> overrides;
};
enum class InspectorPrefabAction { None,Revert,Unpack,RevertField,RetrySync };
std::optional<InspectorPrefabData> read_inspector_prefab(const Scene&,const GameObjectId&);
InspectorPrefabAction draw_inspector_prefab_section(const InspectorPrefabData&, bool editable, std::string_view apply_blocked,
    std::optional<sentwin::scene::PrefabOverrideEntry>& preview_field,
    std::optional<sentwin::scene::PrefabOverrideEntry>& revert_field);
void draw_disabled_prefab_apply(std::string_view reason);
struct InspectorPrefabResult { InspectorEditResult edit; bool stop_drawing=false; };
InspectorPrefabResult apply_inspector_prefab(Scene&,EditorCommandStack&,EditorEditSession&,EditorCommandContext&,
    const EditorCommandScope&,const GameObjectId&,InspectorPrefabAction,bool editable,
    const std::optional<sentwin::scene::PrefabOverrideEntry>& revert_field = {});
}
