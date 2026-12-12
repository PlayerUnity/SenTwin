#pragma once
#include "HierarchyController.h"
#include "HierarchyPrefabSavePolicy.h"
#include "EditorSceneSession.h"
#include "SceneViewPresentation.h"
#include <imgui.h>
#include <array>
#include <unordered_map>
#include <unordered_set>

class Scene;
class GameObject;
class ModelInstance;

namespace sentwin::editor {
struct HierarchyAssetIntent {
    enum class Kind { Material, Script };
    EditorCommandScope scope;
    Kind kind;
    GameObjectId target;
    std::filesystem::path path;
};
struct HierarchyModelPlacement {
    EditorCommandScope scope;
    ModelAssetDrag asset;
    ModelDropLocation location;
};
struct HierarchyPanelResult {
    bool show_object_inspector = false, cancel_ui_drag = false;
    std::optional<scene_view::FocusDistance> focus_scene;
    std::vector<HierarchyAssetIntent> assets;
    std::vector<HierarchyPrefabSaveRequest> save_prefabs;
    std::optional<HierarchyModelPlacement> model;
};
// All services are borrowed only for this synchronous draw. No frame, pointer,
// span or label is retained. This panel-specific frame has no Project/Renderer/
// Physics ownership or arbitrary service access.
struct HierarchyPanelFrame {
    Scene* scene;
    EditorSelection& selection;
    HierarchyController& controller;
    EditorCommandStack& commands;
    EditorEditSession& edit_session;
    EditorCommandContext command_context;
    HierarchyPanelResult& result;
    std::filesystem::path scene_path;
    bool authoring = false, modified = false, shortcuts_allowed = false, model_drag_valid = false;
    uint64_t trace_frame = 0;
};
struct HierarchyPanelStatistics { size_t logical_rows = 0, drawn_rows = 0; };

class HierarchyPanel {
public:
    void draw(HierarchyPanelFrame& frame);
    void reset_scene();
    void reset_project();
    void prepare_close();
    void restore_session(const EditorSessionState::HierarchyObservation& observation, const Scene* scene);
    EditorSessionState::HierarchyObservation capture_session() const;
    void reveal_selection(const Scene* scene, const EditorSelection& selection);
    void force_open(const GameObjectId& id);
    void begin_rename(const GameObject& object);
    void cancel_interaction();
    void validate_observation(const Scene* scene);
    HierarchyPanelStatistics statistics() const { return statistics_; }

private:
    enum class HierarchyComponentFilter : uint8_t { All, Transform, MeshRenderer, Model, Camera, DirectionalLight };
    struct HierarchyFlatRow { GameObjectId object_id; uint32_t model_node_index=0; int depth=0; bool model_node=false; };
    void append_hierarchy_object_rows(HierarchyPanelFrame& frame, const GameObjectId& id, int depth, std::vector<HierarchyFlatRow>& rows);
    void append_hierarchy_model_rows(const GameObjectId& id, const ModelInstance& instance, uint32_t index, int depth, std::vector<HierarchyFlatRow>& rows);
    void draw_flat_model_node(HierarchyPanelFrame& frame, const HierarchyFlatRow& row);
    void draw_game_object_node(HierarchyPanelFrame& frame, GameObject& object);
    bool matches_framed_selection(const EditorSelection& selection) const;
    void request_scene_framing(HierarchyPanelFrame& frame);
    void rebuild_hierarchy_filter(HierarchyPanelFrame& frame);
    bool hierarchy_object_visible(const GameObjectId& id) const;
    void draw_hierarchy_create_menu(HierarchyPanelFrame& frame, const HierarchyCreateTarget& target, bool child_menu);
    void start_hierarchy_object_drag(HierarchyPanelFrame& frame, const GameObject& object);
    void accept_hierarchy_object_drop(HierarchyPanelFrame& frame, const ImGuiPayload& payload, const GameObjectId& target, HierarchyReparentDropZone zone, ImVec2 min, ImVec2 max);
    void accept_model_instance_drop(HierarchyPanelFrame& frame, const ImGuiPayload& payload, const ModelDropLocation& location);
    void begin_rename_game_object(HierarchyPanelFrame& frame, const GameObject& object);
    void select_game_object(HierarchyPanelFrame& frame, const GameObjectId& id);
    void validate_selection(HierarchyPanelFrame& frame);
    bool hierarchy_selection_can_delete(const HierarchyPanelFrame& frame) const;
    void request_hierarchy_delete_selection(HierarchyPanelFrame& frame);
    bool copy_selected_game_objects(HierarchyPanelFrame& frame);
    void paste_game_objects_from_clipboard(HierarchyPanelFrame& frame, std::optional<GameObjectId> parent = {});
    void duplicate_selected_object(HierarchyPanelFrame& frame);
    void duplicate_object_with_command(HierarchyPanelFrame& frame, const GameObjectId& id);
    void submit_hierarchy_reparent(HierarchyPanelFrame& frame, const sentwin::scene::GameObjectReparentRequest& request);
    void create_hierarchy_game_object(HierarchyPanelFrame& frame, GameObjectSnapshotKind kind, const HierarchyCreateTarget& target, std::optional<PrimitiveMeshType> primitive = {});
    bool instantiate_prefab_from_path(HierarchyPanelFrame& frame, const std::filesystem::path& path, const GameObjectId& parent = {});
    void process_name_item(HierarchyPanelFrame& frame, GameObject& object, const std::string& before, const std::string& candidate, bool changed);
    GameObjectId renaming_game_object_id_;
    std::array<char, 128> hierarchy_rename_buffer_{};
    bool hierarchy_rename_focus_requested_ = false;
    bool hierarchy_rename_activated_ = false;
    std::array<char, 128> hierarchy_search_buffer_{};
    HierarchyComponentFilter hierarchy_component_filter_ =
        HierarchyComponentFilter::All;
    bool hierarchy_filter_active_ = false;
    std::unordered_set<GameObjectId> hierarchy_visible_objects_;
    std::unordered_map<GameObjectId, std::unordered_set<uint32_t>>
        hierarchy_visible_model_nodes_;
    GameObjectId hierarchy_duplicate_request_;
    GameObjectId hierarchy_delete_request_;
    std::optional<sentwin::editor::HierarchyPrefabSaveRequest>
        hierarchy_save_prefab_request_;
    std::vector<GameObjectId> hierarchy_multi_delete_requests_;
    bool hierarchy_paste_requested_ = false;
    std::optional<GameObjectId> hierarchy_paste_parent_;
    GameObjectId hierarchy_reveal_id_;
    std::optional<uint32_t> hierarchy_reveal_node_;
    GameObjectId hierarchy_pending_selection_id_;
    struct FramedSelection {
        GameObjectId object;
        std::optional<uint32_t> model_node;
        sentwin::editor::scene_view::FocusDistance distance;
    };
    std::optional<FramedSelection> framed_selection_;
    bool hierarchy_pending_ctrl_ = false;
    bool hierarchy_pending_shift_ = false;
    std::vector<GameObjectId> hierarchy_drawn_ids_;
    sentwin::editor::HierarchyCreateTarget hierarchy_context_target_;
    bool hierarchy_row_right_clicked_ = false;
    bool hierarchy_right_click_available_ = false;
    bool hierarchy_context_source_node_ = false;
    sentwin::editor::EditorSessionState::HierarchyObservation hierarchy_observation_;
    sentwin::editor::EditorSessionState::HierarchyObservation hierarchy_close_observation_;
    bool hierarchy_session_closing_ = false;
    std::optional<float> hierarchy_restore_scroll_;
    std::unordered_map<GameObjectId,std::unordered_set<std::string>> hierarchy_restore_nodes_;
    std::optional<sentwin::scene::GameObjectReparentRequest>
        hierarchy_reparent_request_;
    std::unordered_set<GameObjectId> hierarchy_force_open_ids_;
    std::unordered_set<GameObjectId> hierarchy_expanded_ids_;
    std::unordered_map<GameObjectId, std::unordered_set<uint32_t>>
        hierarchy_expanded_model_nodes_;
    bool hierarchy_flat_mode_ = false;
    int hierarchy_flat_depth_ = 0;
    uint64_t hierarchy_drag_scene_generation_ = 0;
    std::string hierarchy_drag_payload_;
    sentwin::editor::HierarchyDragAssist hierarchy_drag_assist_;
    std::optional<sentwin::editor::HierarchyBatchDrop> hierarchy_object_drop_;
    bool hierarchy_drag_cancelled_ = false;
    bool hierarchy_drag_hovered_ = false;
    std::vector<double> hierarchy_cpu_samples_;
    double hierarchy_stats_time_ = 0;
    uint64_t hierarchy_stats_rows_ = 0, hierarchy_stats_drawn_ = 0;
    uint64_t hierarchy_stats_rebuilds_ = 0, hierarchy_stats_search_rebuilds_ = 0;

    HierarchyPanelStatistics statistics_;
    bool reset_ui_pending_ = false;
};
} // namespace sentwin::editor
