#pragma once

#include "../assets/registry/AssetRegistry.h"
#include "../scene/ComponentSnapshot.h"

#include <filesystem>
#include <string>
#include <vector>

namespace sentwin::editor {

enum class ScriptInspectorPropertyType : std::uint8_t {
    Bool, Int, Float, String, Vector2, Vector3, Quaternion, Color,
    GameObjectId, AssetUuid,
};

struct ScriptInspectorProperty {
    std::string property_id;
    std::string name;
    std::string display_name;
    std::string tooltip;
    ScriptInspectorPropertyType type = ScriptInspectorPropertyType::Bool;
    sentwin::scene::BehaviorPropertyValue default_value = false;
};

struct ScriptInspectorType {
    std::string type_id;
    std::string type_name;
    std::vector<std::string> source_asset_uuids;
    std::vector<ScriptInspectorProperty> properties;
    std::vector<std::string> warnings;
};

class ScriptInspectorManifest {
public:
    bool load(const std::filesystem::path& path, std::string* error = nullptr);
    const std::vector<ScriptInspectorType>& types() const noexcept {
        return types_;
    }
    void clear() noexcept { types_.clear(); }
    const ScriptInspectorType* find(
        std::string_view asset_uuid,
        std::string_view type_id) const noexcept;
    std::vector<const ScriptInspectorType*> available_types(
        const sentwin::assets::AssetRegistry& registry) const;
    // A file can declare several behaviours. Never guess which one to attach.
    const ScriptInspectorType* unique_source_type(std::string_view asset_uuid,
        const sentwin::assets::AssetRegistry& registry, bool* ambiguous = nullptr) const;

private:
    std::vector<ScriptInspectorType> types_;
};

sentwin::scene::ScriptSnapshot bind_script_type(
    const sentwin::scene::ScriptSnapshot& current,
    const ScriptInspectorType& type,
    std::string asset_uuid);
sentwin::scene::ScriptSnapshot clear_script_binding(
    const sentwin::scene::ScriptSnapshot& current);

} // namespace sentwin::editor
