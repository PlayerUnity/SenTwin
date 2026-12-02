#pragma once

#include "EditorPicker.h"
#include "EditorCommandStack.h"
#include "ScriptComponentDrawer.h"
#include "AssetInspectorPanel.h"
#include "InspectorObjectController.h"
#include "InspectorResourceEdit.h"
#include "../scene/Component.h"
#include "../scene/GameObjectId.h"
#include "../scene/SpotShadowStatus.h"
#include "../scene/PointShadowStatus.h"
#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

class Scene;
class GameObject;
class EditorSelection;
namespace sentwin::editor {
class HierarchyController;
class EditorEditSession;

struct InspectorPanelFrame {
    Scene* scene;
    EditorSelection& selection;
    HierarchyController& names;
    EditorCommandStack& commands;
    EditorEditSession& edit_session;
    EditorCommandContext context;
    bool authoring;
    bool project_asset;
    std::filesystem::path asset_path;
    std::optional<uint64_t> model_drag_generation; // current Project drag ABI, absent while closing
    std::optional<uint64_t> button_clicks; // borrowed value only; runtime event state remains in host
    ScriptInspectorController* scripts = nullptr; // synchronous borrow, never retained
    const ScriptInspectorStatus* script_status = nullptr; // current frame only
    std::filesystem::path assets_root;
    const AssetInspectorFrame* asset = nullptr; // current frame only
    const sentwin::runtime::RuntimeBehaviorRegistry* behaviors = nullptr; // current frame only
    sentwin::scene::SpotShadowInspectorQuery spot_shadows;
    sentwin::scene::PointShadowInspectorQuery point_shadows;
};
struct InspectorPanelResult {
    std::optional<InspectorComponentRequest> component;
    bool cancel_ui_drag = false;
    std::vector<ScriptSourceRequest> script_sources;
    std::optional<AssetInspectorMaterialEdit> asset_edit;
    std::optional<InspectorResourceTarget> material_copy;
};

// Owns presentation values only. Scene and all services are synchronous borrows.
class InspectorPanel {
public:
    void draw(InspectorPanelFrame& frame, InspectorPanelResult& result);
    void reset();
    void hide_asset_preview(preview::AssetPreviewService* service) { assets_.deactivate(service); }
    void validate(const InspectorPanelFrame& frame); // also called when collapsed
    bool add_popup_open() const { return component_picker_.model.active(); }
    bool material_shortcuts_blocked() const {return assets_.material_shortcuts_blocked();}
    bool component_header(GameObject& object, ComponentType type,
        const char* label, bool default_open = true);
    static std::string picker_scope(const EditorCommandContext&, const GameObjectId&);
    static const std::array<ComponentType, 18>& component_order();
private:
    bool finish_edit(InspectorPanelFrame&, InspectorPanelResult&);
    void header(InspectorPanelFrame&, GameObject&, InspectorPanelResult&);
    void add_menu(InspectorPanelFrame&, GameObject&, InspectorPanelResult&);
    void submit_remove(InspectorPanelFrame&, const GameObjectId&, InspectorPanelResult&);
    void script(InspectorPanelFrame&, GameObject&, bool read_only, InspectorPanelResult&);
    std::array<char, 128> name_buffer_{};
    GameObjectId name_object_, add_object_;
    struct RemoveRequest { GameObjectId object; ComponentType type; };
    std::optional<RemoveRequest> remove_;
    EditorPickerState component_picker_, model_picker_, material_picker_,
        texture_picker_, font_picker_, script_picker_;
    std::string scene_scope_;
    std::string model_material_picker_slot_;
    bool reset_ui_pending_ = false;
    // UI ownership observation of the shared session's begin counter, not a
    // second transaction. Hierarchy renames use the same Inspector source tag.
    uint64_t observed_edit_begin_ = 0;
    uint64_t script_epoch_ = 0;
    AssetInspectorPanel assets_;
    bool show_spot_depth_=false;
};
} // namespace sentwin::editor
