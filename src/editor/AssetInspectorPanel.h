#pragma once
#include "AssetInspectorActions.h"
#include "preview/InspectorAssetPreviewPolicy.h"
#include "MaterialTextureReference.h"
#include "EditorPicker.h"
#include "../assets/MaterialResourceStatus.h"
#include "../assets/model/ModelPrefabSummary.h"
#include <array>

namespace sentwin::editor::preview { class AssetPreviewService; }
namespace sentwin::editor {
struct AssetInspectorFrame {
    std::string project_uuid;
    uint64_t project_token = 0;
    std::filesystem::path path;
    std::optional<MaterialAsset> material;
    std::optional<preview::AssetPreviewRequest> preview_request; // existing Project builder; extent 1
    preview::AssetPreviewService* previews = nullptr; // current draw/hide borrow only
    preview::AssetPreviewTextureResolver texture_resolver; // existing renderer bridge, never retained
    bool editable = false;
    bool material_pending = false;
    bool material_undo = false, material_redo = false, material_conflicted = false;
    uint64_t material_history_revision = 0, material_selection_token = 0;
    std::string material_save_error;
    std::vector<MaterialTextureChoice> texture_choices;
    std::optional<MaterialTextureDrag> texture_drag;
    assets::MaterialResourceStatus material_status;
    std::optional<assets::ModelPrefabSummary> model_prefab;
    std::string model_import_diagnostic;
};
// Project Asset content inside the existing Inspector window/ID scope. No
// Scene, selection, history, compiler or GPU resource ownership.
class AssetInspectorPanel {
public:
    std::optional<AssetInspectorMaterialEdit> draw(const AssetInspectorFrame&, std::string* variant_base = nullptr);
    void hide(preview::AssetPreviewService*); // call before service/project destruction
    void deactivate(preview::AssetPreviewService*);
    std::optional<AssetInspectorMaterialEdit> take_deactivation_edit();
    bool material_shortcuts_blocked() const;
private:
    void clear_material_input();
    bool draw_preview(const AssetInspectorFrame&);
    std::optional<AssetInspectorMaterialEdit> material(const AssetInspectorFrame&);
    preview::InspectorPreviewBinding binding_;
    std::string project_;
    std::string asset_uuid_;
    uint64_t project_token_ = 0;
    std::filesystem::path path_;
    float yaw_=25.f,pitch_=15.f,zoom_=1.f;
    bool dragging_=false;
    uint32_t window_id_=0;
    bool material_inputs_=false;
    bool input_reset_pending_=false;
    uint32_t active_control_=0;
    std::optional<AssetInspectorMaterialEdit> last_material_target_,deactivation_edit_;
    EditorPickerState texture_picker_;
    assets::MaterialTextureSemantic picker_semantic_=assets::MaterialTextureSemantic::BaseColor;
    struct PendingTexture {assets::MaterialTextureSemantic semantic;std::string uuid;};
    std::optional<PendingTexture> pending_texture_;
    std::array<std::array<char,128>,7> uuid_buffers_{};
    std::array<std::string,7> slot_errors_;
    bool show_packed_=false;
};
}
