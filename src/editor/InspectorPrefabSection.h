#pragma once
#include "InspectorEditController.h"
#include <optional>
#include <string>
#include <utility>
#include <vector>
class Scene;
namespace sentwin::editor {
struct InspectorPrefabData {
    std::string uuid;
    bool missing=false,root=false,inspectable=false;
    std::vector<std::pair<std::string,std::string>> overrides;
};
enum class InspectorPrefabAction { None,Revert,Unpack };
std::optional<InspectorPrefabData> read_inspector_prefab(const Scene&,const GameObjectId&);
InspectorPrefabAction draw_inspector_prefab_section(const InspectorPrefabData&);
struct InspectorPrefabResult { InspectorEditResult edit; bool stop_drawing=false; };
InspectorPrefabResult apply_inspector_prefab(Scene&,EditorCommandStack&,EditorEditSession&,EditorCommandContext&,
    const EditorCommandScope&,const GameObjectId&,InspectorPrefabAction,bool editable);
}
