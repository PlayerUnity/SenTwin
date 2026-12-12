#pragma once
#include "IEditorCommand.h"
#include "../scene/GameObjectId.h"
#include <vector>
#include <string>
#include <string_view>
#include <functional>
#include <cstdint>

namespace sentwin::editor {
using InspectorMaterialPreview = std::function<std::uint64_t(std::string_view uuid, std::uint32_t extent)>;

enum class InspectorResourceKind { Model, Mesh, Material, UITexture, UIFont, ModelMaterial };
struct InspectorUIResourceDisplay {
    std::string uuid, label;
    bool known=false, missing=false;
    std::string path;
    bool wrong_type=false;
};
struct InspectorResourceTarget {
    EditorCommandScope scope;
    GameObjectId object;
    InspectorResourceKind kind = InspectorResourceKind::Model;
    std::string stable_slot_id;
    std::uint64_t renderer_generation = 0;
    std::uint64_t artifact_generation = 0;
};
struct InspectorResourceAction {
    enum class Kind { None, Select, Clear, Drop } kind = Kind::None;
    // Owned bytes, consumed synchronously after drawing. Never an ImGui payload pointer.
    std::vector<char> payload;
};
struct InspectorMissingReference { std::string label, uuid, fallback, material_uuid, name, path; };
}
