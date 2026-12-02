#include "ScriptInspectorModel.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>

namespace {

using PropertyType = sentwin::editor::ScriptInspectorPropertyType;
using PropertyValue = sentwin::scene::BehaviorPropertyValue;

bool parse_type(std::string_view text, PropertyType& result) {
    if (text == "bool") result = PropertyType::Bool;
    else if (text == "int") result = PropertyType::Int;
    else if (text == "float") result = PropertyType::Float;
    else if (text == "string") result = PropertyType::String;
    else if (text == "Vector2") result = PropertyType::Vector2;
    else if (text == "Vector3") result = PropertyType::Vector3;
    else if (text == "Quaternion") result = PropertyType::Quaternion;
    else if (text == "Color") result = PropertyType::Color;
    else if (text == "GameObjectId") result = PropertyType::GameObjectId;
    else if (text == "AssetUuid") result = PropertyType::AssetUuid;
    else return false;
    return true;
}

float number(const nlohmann::json& value, const char* key, float fallback) {
    return value.is_object() && value.contains(key) && value[key].is_number()
        ? value[key].get<float>() : fallback;
}

PropertyValue default_value(PropertyType type, const nlohmann::json& value) {
    switch (type) {
    case PropertyType::Bool:
        return value.is_boolean() ? value.get<bool>() : false;
    case PropertyType::Int:
        return value.is_number_integer() ? value.get<std::int32_t>() : 0;
    case PropertyType::Float:
        return value.is_number() ? value.get<float>() : 0.0f;
    case PropertyType::String:
        return value.is_string() ? value.get<std::string>() : std::string{};
    case PropertyType::Vector2:
        return glm::vec2(number(value, "x", 0), number(value, "y", 0));
    case PropertyType::Vector3:
        return glm::vec3(number(value, "x", 0), number(value, "y", 0),
            number(value, "z", 0));
    case PropertyType::Quaternion:
        return glm::vec4(number(value, "x", 0), number(value, "y", 0),
            number(value, "z", 0), number(value, "w", 1));
    case PropertyType::Color:
        return glm::vec4(number(value, "r", 0), number(value, "g", 0),
            number(value, "b", 0), number(value, "a", 1));
    case PropertyType::GameObjectId:
        return GameObjectId::from_string(value.is_object()
            ? value.value("value", std::string{}) : std::string{});
    case PropertyType::AssetUuid:
        return sentwin::scene::BehaviorAssetUuid{value.is_object()
            ? value.value("value", std::string{}) : std::string{}};
    }
    return false;
}

} // namespace

namespace sentwin::editor {

bool ScriptInspectorManifest::load(
    const std::filesystem::path& path, std::string* error) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        types_.clear();
        if (error) *error = "ScriptManifest.json is unavailable";
        return false;
    }
    try {
        const auto root = nlohmann::json::parse(stream);
        std::vector<ScriptInspectorType> parsed;
        for (const auto& source : root.at("types")) {
            ScriptInspectorType type;
            type.type_id = source.value("typeId", "");
            type.type_name = source.value("typeName", type.type_id);
            type.source_asset_uuids = source.value(
                "sourceAssetUuids", std::vector<std::string>{});
            type.warnings = source.value(
                "warnings", std::vector<std::string>{});
            if (type.type_id.empty() || type.source_asset_uuids.empty()) continue;
            for (const auto& property_source : source.at("properties")) {
                ScriptInspectorProperty property;
                property.property_id = property_source.value("propertyId", "");
                property.name = property_source.value("name", "");
                property.display_name = property_source.value(
                    "displayName", property.name);
                property.tooltip = property_source.value("tooltip", "");
                if (property.property_id.empty() ||
                    !parse_type(property_source.value("type", ""), property.type))
                    continue;
                property.default_value = default_value(
                    property.type, property_source.value(
                        "defaultValue", nlohmann::json{}));
                type.properties.push_back(std::move(property));
            }
            parsed.push_back(std::move(type));
        }
        types_ = std::move(parsed);
        return true;
    } catch (const std::exception& exception) {
        types_.clear();
        if (error) *error = exception.what();
        return false;
    }
}

const ScriptInspectorType* ScriptInspectorManifest::find(
    std::string_view asset_uuid, std::string_view type_id) const noexcept {
    for (const auto& type : types_)
        if (type.type_id == type_id && std::find(type.source_asset_uuids.begin(),
                type.source_asset_uuids.end(), asset_uuid) !=
                type.source_asset_uuids.end())
            return &type;
    return nullptr;
}

std::vector<const ScriptInspectorType*>
ScriptInspectorManifest::available_types(
    const sentwin::assets::AssetRegistry& registry) const {
    std::vector<const ScriptInspectorType*> result;
    for (const auto& type : types_) {
        const bool available = std::any_of(type.source_asset_uuids.begin(),
            type.source_asset_uuids.end(), [&](const std::string& uuid) {
                const auto* entry = registry.find_by_uuid(uuid);
                return entry && !entry->missing &&
                    entry->type == sentwin::assets::AssetType::CSharpScript;
            });
        if (available) result.push_back(&type);
    }
    return result;
}

const ScriptInspectorType* ScriptInspectorManifest::unique_source_type(
    std::string_view asset_uuid, const sentwin::assets::AssetRegistry& registry, bool* ambiguous) const {
    if (ambiguous) *ambiguous = false;
    const auto* entry = registry.find_by_uuid(std::string(asset_uuid));
    if (!entry || entry->missing || entry->type != sentwin::assets::AssetType::CSharpScript) return nullptr;
    const ScriptInspectorType* result = nullptr;
    for (const auto& type : types_) {
        if (std::find(type.source_asset_uuids.begin(), type.source_asset_uuids.end(), asset_uuid) == type.source_asset_uuids.end()) continue;
        if (result) { if (ambiguous) *ambiguous = true; return nullptr; }
        result = &type;
    }
    return result;
}

sentwin::scene::ScriptSnapshot bind_script_type(
    const sentwin::scene::ScriptSnapshot& current,
    const ScriptInspectorType& type,
    std::string asset_uuid) {
    auto result = current;
    result.script_asset_uuid = std::move(asset_uuid);
    result.script_type_id = type.type_id;
    for (const auto& declared : type.properties) {
        const auto existing = std::find_if(result.serialized_properties.begin(),
            result.serialized_properties.end(), [&](const auto& property) {
                return property.property_id == declared.property_id;
            });
        if (existing == result.serialized_properties.end())
            result.serialized_properties.push_back(
                {declared.property_id, declared.default_value});
        // An incompatible old value is deliberately retained under its stable
        // PropertyId. The drawer reports it as a migration warning instead of
        // replacing user data with the new default.
    }
    return result;
}

sentwin::scene::ScriptSnapshot clear_script_binding(
    const sentwin::scene::ScriptSnapshot& current) {
    auto result = current;
    result.script_asset_uuid.clear();
    result.script_type_id.clear();
    return result;
}

} // namespace sentwin::editor
