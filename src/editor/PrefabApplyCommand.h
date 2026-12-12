#pragma once

#include "PrefabApplyPlan.h"
#include "../scene/PrefabInstanceSyncService.h"

#include <filesystem>

namespace sentwin::editor {

class EditorCommandStack;

class IPrefabApplyCommandResolver : public virtual IEditorCommandTargetResolver {
public:
    virtual Scene* prefab_apply_scene() = 0;
    virtual bool publish_prefab_apply_source(const std::filesystem::path&, std::string_view expected,
        std::string_view replacement, std::string& error);
    virtual bool prepare_prefab_apply_sync(Scene&, std::string_view expected_baseline,
        std::shared_ptr<const sentwin::scene::PrefabData> next,
        std::span<const sentwin::scene::PrefabCameraChange>,
        sentwin::scene::PreparedPrefabCameraSync&, std::string& error);
};

EditorCommandResult submit_prefab_apply_plan(const PrefabApplyPlan&, EditorCommandStack&, EditorCommandContext&);

} // namespace sentwin::editor
