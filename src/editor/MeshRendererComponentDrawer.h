#pragma once
#include "InspectorResourceEdit.h"
#include "ModelComponentDrawer.h"
#include "../scene/Material.h"
#include "../assets/MaterialResourceStatus.h"

namespace sentwin::editor {
struct MeshRendererComponentDisplay {
    std::string mesh_uuid, material_uuid, material_name, material_path;
    std::string mesh_name, mesh_path, mesh_fallback, material_fallback;
    bool missing_mesh = false, missing_material = false, default_material = false;
    bool mesh_load_failed = false;
    Material material;
    assets::MaterialResourceStatus status;
};
InspectorResourceAction draw_mesh_renderer_reference_fields(const MeshRendererComponentDisplay&,
    bool editable, const InspectorMaterialPreview& preview = {});
std::optional<ModelMaterialAction> draw_embedded_material_slots(const std::vector<ModelMaterialSlotDisplay>&,
    bool editable, const InspectorMaterialPreview& preview);
}
