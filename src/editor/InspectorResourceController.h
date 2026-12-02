#pragma once
#include "ModelComponentDrawer.h"
#include "MeshRendererComponentDrawer.h"
#include "EditorPicker.h"
#include "InspectorEditController.h"
#include <filesystem>

class Scene;
namespace sentwin::editor {
// Synchronous borrows only. Runtime reference jobs remain owned by Scene/AssetManager.
class InspectorResourceController {
public:
    static std::optional<ModelComponentDisplay> read_model(const Scene&,const InspectorResourceTarget&,const EditorCommandScope&);
    static std::optional<MeshRendererComponentDisplay> read_mesh(const Scene&,const InspectorResourceTarget&,const EditorCommandScope&);
    static std::optional<InspectorUIResourceDisplay> read_ui_resource(const Scene&,const InspectorResourceTarget&,const EditorCommandScope&);
    static std::vector<PickerItem> picker_items(const Scene&,InspectorResourceKind);
    static InspectorEditResult bind(Scene&,EditorCommandStack&,EditorEditSession&,EditorCommandContext&,
        const InspectorResourceTarget&,const std::string& uuid,bool editable);
    static InspectorEditResult assign_path(Scene&,EditorCommandStack&,EditorEditSession&,EditorCommandContext&,
        const InspectorResourceTarget&,const std::filesystem::path&,bool editable,const std::string& expected_uuid = {});
    static InspectorEditResult choose(Scene&,EditorCommandStack&,EditorEditSession&,EditorCommandContext&,
        const InspectorResourceTarget&,const std::string& uuid,bool editable);
    static InspectorEditResult drop(Scene&,EditorCommandStack&,EditorEditSession&,EditorCommandContext&,
        const InspectorResourceTarget&,const std::vector<char>&,std::optional<uint64_t> project_generation,bool editable);
    static EditorCommandResult apply_material_values(Scene&,const InspectorResourceTarget&,const EditorCommandScope&,
        const std::string& expected_uuid,const Material&,bool editable);
};
}
