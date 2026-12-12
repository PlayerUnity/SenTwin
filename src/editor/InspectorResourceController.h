#pragma once
#include "ModelComponentDrawer.h"
#include "MeshRendererComponentDrawer.h"
#include "EditorPicker.h"
#include "InspectorEditController.h"
#include "../scene/ModelMaterialSlot.h"
#include <filesystem>

class Scene;
class ModelComponent;
namespace sentwin::editor {
// One value snapshot owned by the Inspector. The scene and component are
// borrowed only during refresh or when the expanded list requests its rows.
class ModelInspectorMaterials {
public:
    void refresh(const Scene&, const InspectorResourceTarget&, const ModelComponent&);
    size_t slot_count() const { return slot_count_; }
    std::span<const InspectorMissingReference> missing_textures() const { return missing_textures_; }
    std::span<const ModelMaterialSlotDisplay> slots(const Scene&, const ModelComponent&);

private:
    struct Key {
        EditorCommandScope scope;
        GameObjectId object;
        std::string model_uuid;
        uint64_t scene_scope = 0, scene_lifetime = 0;
        uint64_t bindings = 0, model_materials = 0;
        uint64_t source_registry = 0, artifacts = 0, material_status = 0;
        bool operator==(const Key&) const = default;
    };
    std::optional<Key> key_;
    ModelMaterialOverrides overrides_;
    size_t slot_count_ = 0;
    std::vector<InspectorMissingReference> missing_textures_;
    std::optional<std::vector<ModelMaterialSlotDisplay>> slots_;
};

// Synchronous borrows only. Runtime reference jobs remain owned by Scene/AssetManager.
class InspectorResourceController {
public:
    static std::optional<ModelComponentDisplay> read_model(const Scene&,const InspectorResourceTarget&,const EditorCommandScope&);
    static std::optional<MeshRendererComponentDisplay> read_mesh(const Scene&,const InspectorResourceTarget&,const EditorCommandScope&);
    static std::vector<ModelMaterialSlotDisplay> read_embedded_materials(const Scene&, const GameObjectId&);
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
