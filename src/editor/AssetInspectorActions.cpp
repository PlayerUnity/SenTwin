#include "AssetInspectorActions.h"
#include "../scene/Scene.h"
#include "../scene/MeshRendererComponent.h"
#include "../scene/ModelInstance.h"

namespace sentwin::editor {
bool asset_material_edit_current(const AssetInspectorMaterialEdit& edit,std::string_view project,
    uint64_t token,const std::filesystem::path& path,const MaterialAsset* material,
    const std::optional<preview::AssetPreviewKey>& current,bool editable) {
    return editable&&material&&current&&edit.identity==*current&&edit.identity.project_uuid==project&&
        edit.project_token==token&&edit.path==path&&edit.value.handle.uuid==material->handle.uuid&&
        edit.identity.asset_uuid==material->handle.uuid&&edit.identity.preview_type==preview::AssetPreviewType::Material;
}
bool asset_material_history_current(const AssetInspectorMaterialEdit& edit,std::string_view project,
    uint64_t token,uint64_t selection,const std::filesystem::path& path,const MaterialAsset* material,bool editable) {
    return (edit.history_action!=MaterialHistoryAction::None||edit.explicit_save) && !project.empty()&&editable&&material&&
        edit.identity.project_uuid==project&&edit.project_token==token&&edit.selection_token==selection&&
        edit.path==path&&edit.value.handle==material->handle&&edit.identity.asset_uuid==material->handle.uuid;
}
void synchronize_asset_material_display(Scene& scene,const MaterialAsset& selected,std::shared_ptr<MaterialAsset> shared) {
    if(!shared)shared=std::make_shared<MaterialAsset>(selected);
    for(const auto& object:scene.game_objects()) {
        auto* renderer=object?object->component<MeshRendererComponent>():nullptr;
        if(!renderer||renderer->material_ref().handle.uuid!=selected.handle.uuid)continue;
        // The persistent Scene fallback is not the shared asset's edit buffer.
        // All preview users borrow the Project cache identity so cancellation
        // can restore it even after selection changes or the panel is hidden.
        renderer->material_ref().asset=shared;
    }
}
}
