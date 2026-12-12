#pragma once
#include "ScriptInspectorModel.h"
#include "ScriptCompilationQuery.h"
#include "InspectorPropertyEdit.h"
#include "InspectorEditController.h"
#include <optional>

class Scene;
namespace sentwin::editor {
struct ScriptInspectorTarget {
    EditorCommandScope scope;
    GameObjectId object;
    uint64_t manifest_epoch = 0;
};
struct ScriptInspectorEdit {
    ScriptInspectorTarget target;
    std::string property;
    sentwin::scene::ScriptSnapshot candidate;
    InspectorPropertyItemEvent event;
};
// Published Manifest presentation cache only. Does not own compiler/runtime or
// retain Scene/services. All service references are synchronous call borrows.
class ScriptInspectorController {
public:
    bool refresh(const ScriptCompilationSnapshot&, std::string_view project_uuid);
    uint64_t epoch() const { return epoch_; }
    const ScriptInspectorManifest& manifest() const { return manifest_; }
    const std::string& error() const { return error_; }
    static std::optional<sentwin::scene::ScriptSnapshot> read(const Scene&, const ScriptInspectorTarget&, const EditorCommandScope&);
    static EditorCommandResult reconcile(const Scene*,EditorCommandStack&,EditorEditSession&,EditorCommandContext&,
        const GameObjectId& selected,bool editable,bool escape,bool focus_lost,bool modal);
    InspectorEditResult apply(Scene&, EditorCommandStack&, EditorEditSession&, EditorCommandContext&, const ScriptInspectorEdit&, bool editable) const;
    std::optional<sentwin::scene::ScriptSnapshot> binding_snapshot(std::string_view project_uuid,
        const sentwin::assets::AssetRegistry&, std::string_view choice,
        const sentwin::scene::ScriptSnapshot& before = {}) const;
    InspectorEditResult choose(Scene&, EditorCommandStack&, EditorEditSession&, EditorCommandContext&,
        const ScriptInspectorTarget&, const sentwin::assets::AssetRegistry*, std::string_view choice, bool replace, bool editable) const;
    InspectorEditResult drop(Scene&, EditorCommandStack&, EditorEditSession&, EditorCommandContext&,
        const ScriptInspectorTarget&, const sentwin::assets::AssetRegistry*, const std::filesystem::path& assets_root,
        const std::filesystem::path& path, bool replace, bool editable) const;
private:
    bool valid(const ScriptInspectorTarget&, const EditorCommandStack&, const EditorCommandContext&, bool editable) const;
    ScriptInspectorManifest manifest_;
    ScriptCompilationSnapshot published_;
    std::string project_uuid_, error_;
    uint64_t epoch_ = 0;
};
}
