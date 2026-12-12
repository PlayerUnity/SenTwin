#pragma once
#include "InspectorResourceEdit.h"
#include "../assets/MaterialResourceStatus.h"
#include <span>

namespace sentwin::editor {
struct ModelMaterialSlotDisplay {
    std::string id,node_path,mesh_uuid,source_name,uuid,label,path,effective_uuid;
    uint32_t submesh_index=0;
    bool bindable=false,orphan=false,missing=false,duplicate_source_name=false;
    assets::MaterialResourceStatus status;
};
struct ModelMaterialAction {
    std::string slot_id;
    InspectorResourceAction action;
    bool copy_source=false;
};
struct ModelComponentDisplay {
    enum class State { Unassigned, Loading, Missing, Failed, Cancelled, Ready } state = State::Unassigned;
    std::string uuid, filename, path;
    bool has_runtime = false, complete_lod0 = false;
    size_t nodes = 0;
    float progress = 0;
};
InspectorResourceAction draw_model_reference_fields(const ModelComponentDisplay&);
void draw_model_runtime_fields(const ModelComponentDisplay&, std::span<const InspectorMissingReference> = {});
bool model_material_slots_header(size_t count);
std::optional<ModelMaterialAction> draw_model_material_slots(std::span<const ModelMaterialSlotDisplay>,
    bool editable, const InspectorMaterialPreview& preview = {});
}
