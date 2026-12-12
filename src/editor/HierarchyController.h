#pragma once

#include "HierarchyInteraction.h"
#include "HierarchyObjectDrag.h"
#include "HierarchyCreatePolicy.h"
#include "ModelAssetDrop.h"
#include "../scene/GameObjectSnapshot.h"
#include "../scene/GameObjectSubtreeSnapshot.h"
#include <filesystem>

class Scene;
namespace sentwin::editor {
class EditorCommandStack;
class EditorEditSession;

struct HierarchyNameEditEvent {
    bool activated = false, deactivated = false, enter = false, escape = false, changed = false;
    bool any() const { return activated || deactivated || enter || escape || changed; }
};
struct HierarchyDropPreview {
    std::optional<HierarchyBatchDrop> drop;
    std::string reason;
};

// Persistent state is IDs, scopes and snapshots only. Every Scene, selection,
// stack, edit session and execution context argument is borrowed for that call.
// No resolver or Scene pointer is retained, including by command history.
class HierarchyController {
public:
    void reset(); // Host finishes/cancels the shared edit session before reset.
    void clear_anchor() { anchor_ = {}; }
    void clear_selection(EditorSelection& selection) { selection.clear(); clear_anchor(); }
    void set_anchor(GameObjectId id) { anchor_ = std::move(id); }
    const GameObjectId& anchor() const { return anchor_; }
    const GameObjectId& name_target() const { return name_target_; }
    bool owns_name_edit(const EditorEditSession& session) const;
    void clear_name_edit();
    EditorCommandResult prepare_name_edit(Scene& scene, EditorCommandStack& stack, EditorEditSession& session,
        EditorCommandContext& context, bool& cancelled_ui_drag);
    EditorCommandResult cancel_name_edit(EditorEditSession& session, EditorCommandContext& context);
    void validate_selection(const Scene* scene, EditorSelection& selection);
    bool click(const Scene& scene, EditorSelection& selection,
        const std::vector<GameObjectId>& order, const GameObjectId& target, bool ctrl, bool shift);
    bool context_select(const Scene& scene, EditorSelection& selection, const GameObjectId& target);
    bool select_source(const Scene& scene, EditorSelection& selection, const GameObjectId& owner, uint32_t node);
    HierarchyNavigationResult navigate(const std::vector<HierarchyNavigationRow>& rows,
        std::optional<size_t> current, HierarchyDirection direction, bool shift = false) const;
    bool can_delete(const Scene* scene, const EditorSelection& selection) const;
    std::vector<GameObjectId> delete_roots(const Scene& scene, const EditorSelection& selection) const;
    bool copy(const Scene& scene, const EditorSelection& selection, const EditorCommandScope& scope);
    bool can_paste(const EditorCommandScope& scope) const;
    EditorCommandResult paste(Scene& scene, EditorSelection& selection, EditorCommandStack& stack,
        EditorCommandContext& context, std::optional<GameObjectId> parent = {});
    EditorCommandResult erase(Scene& scene, EditorSelection& selection, EditorCommandStack& stack,
        EditorCommandContext& context, const std::vector<GameObjectId>& roots);
    EditorCommandResult duplicate(Scene& scene, EditorSelection& selection, EditorCommandStack& stack,
        EditorCommandContext& context, const GameObjectId& source);
    EditorCommandResult create(Scene& scene, EditorSelection& selection, EditorCommandStack& stack,
        EditorCommandContext& context, GameObjectSnapshot snapshot);
    EditorCommandResult create_object(Scene& scene, EditorSelection& selection, EditorCommandStack& stack,
        EditorCommandContext& context, GameObjectSnapshotKind kind, const HierarchyCreateTarget& target,
        std::optional<PrimitiveMeshType> primitive = {});
    std::optional<HierarchyObjectDrag> begin_drag(const Scene& scene, EditorSelection& selection,
        const GameObjectId& source, const EditorCommandScope& scope);
    HierarchyDropPreview preview_drop(Scene& scene, const HierarchyObjectDrag& drag,
        const EditorCommandScope& scope, const GameObjectId& target, HierarchyReparentDropZone zone);
    EditorCommandResult submit_drop(Scene& scene, EditorSelection& selection, EditorCommandStack& stack,
        EditorCommandContext& context, const HierarchyBatchDrop& drop);
    EditorCommandResult reparent(Scene& scene, EditorSelection& selection, EditorCommandStack& stack,
        EditorCommandContext& context, const sentwin::scene::GameObjectReparentRequest& request);
    EditorCommandResult instantiate_prefab(Scene& scene, EditorSelection& selection, EditorCommandStack& stack,
        EditorCommandContext& context, const std::filesystem::path& path, const GameObjectId& parent);
    // Registry resolution stays in the shared Project integration. The current
    // Artifact UUID (not an ordinary AssetRegistry source UUID) is supplied here.
    EditorCommandResult place_model(Scene& scene, EditorSelection& selection, EditorCommandStack& stack,
        EditorCommandContext& context, const std::string& artifact_uuid, const std::string& name,
        const ModelDropLocation& location, std::optional<glm::vec3> world_position);
    bool can_place_model(const Scene& scene, const ModelDropLocation& location,
        std::optional<glm::vec3> world_position = {}) const;
    EditorCommandResult place_model_prefab(Scene&, EditorCommandStack&, EditorCommandContext&,
        const std::string& artifact_uuid, const std::string& name, const ModelDropLocation&,
        std::optional<glm::vec3> world_position, uint64_t artifact_generation);
    EditorCommandResult edit_name(Scene& scene, EditorCommandStack& stack, EditorEditSession& session,
        EditorCommandContext& context, const GameObjectId& id, const std::string& before_frame,
        const std::string& candidate, HierarchyNameEditEvent event);

private:
    GameObjectId anchor_, name_target_;
    std::string name_before_;
    bool name_changed_ = false;
    EditorCommandScope clipboard_scope_;
    std::vector<sentwin::scene::GameObjectSubtreeSnapshot> clipboard_;
};
} // namespace sentwin::editor
