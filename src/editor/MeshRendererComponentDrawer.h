#pragma once
#include "InspectorResourceEdit.h"
#include "../scene/Material.h"
#include "../assets/MaterialResourceStatus.h"
#include <optional>

namespace sentwin::editor {
struct MeshRendererComponentDisplay {
    std::string mesh_uuid, material_uuid, material_name, material_path;
    bool missing_mesh = false, missing_material = false, default_material = false;
    Material material;
    assets::MaterialResourceStatus status;
};
InspectorResourceAction draw_mesh_renderer_reference_fields(const MeshRendererComponentDisplay&);
// Values only. The caller validates the same material identity before applying.
std::optional<Material> draw_mesh_renderer_material_fields(const MeshRendererComponentDisplay&);
}
