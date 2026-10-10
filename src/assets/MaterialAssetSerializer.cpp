#include "MaterialAssetSerializer.h"

#include <nlohmann/json.hpp>

#include <array>
#include <fstream>

namespace {

void set_error(std::string* error, const std::string& message) {
    if (error) {
        *error = message;
    }
}

nlohmann::json vec3_to_json(const glm::vec3& value) {
    return nlohmann::json::array({value.x, value.y, value.z});
}

bool read_vec3(
    const nlohmann::json& object,
    const char* field_name,
    glm::vec3& value,
    std::string* error) {
    if (!object.contains(field_name) || !object[field_name].is_array() || object[field_name].size() != 3) {
        set_error(error, std::string("Material field '") + field_name + "' must be a three-number array");
        return false;
    }

    const nlohmann::json& array = object[field_name];
    for (const auto& component : array) {
        if (!component.is_number()) {
            set_error(error, std::string("Material field '") + field_name + "' must contain only numbers");
            return false;
        }
    }

    value = glm::vec3{
        array[0].get<float>(),
        array[1].get<float>(),
        array[2].get<float>()};
    return true;
}

bool read_float(
    const nlohmann::json& object,
    const char* field_name,
    float& value,
    std::string* error) {
    if (!object.contains(field_name) || !object[field_name].is_number()) {
        set_error(error, std::string("Material field '") + field_name + "' must be a number");
        return false;
    }

    value = object[field_name].get<float>();
    return true;
}

bool read_string(
    const nlohmann::json& object,
    const char* field_name,
    std::string& value,
    std::string* error) {
    if (!object.contains(field_name) || !object[field_name].is_string()) {
        set_error(error, std::string("Material field '") + field_name + "' must be a string");
        return false;
    }

    value = object[field_name].get<std::string>();
    return true;
}

} // namespace

namespace MaterialAssetSerializer {

bool save(const MaterialAsset& asset, const std::filesystem::path& path, std::string* error) {
    if (asset.handle.uuid.empty()) {
        set_error(error, "Material asset uuid cannot be empty");
        return false;
    }

    if (asset.name.empty()) {
        set_error(error, "Material asset name cannot be empty");
        return false;
    }

    const nlohmann::json root = {
        {"asset_type", kAssetType},
        {"format_version", kCurrentFormatVersion},
        {"uuid", asset.handle.uuid},
        {"name", asset.name},
        {"material",
            {
                {"base_color", vec3_to_json(asset.material.base_color)},
                {"roughness", asset.material.roughness},
                {"metallic", asset.material.metallic},
                {"texture_slot", asset.material.texture_slot},
            }},
    };

    std::error_code create_directory_error;
    const std::filesystem::path parent_path = path.parent_path();
    if (!parent_path.empty()) {
        std::filesystem::create_directories(parent_path, create_directory_error);
        if (create_directory_error) {
            set_error(error, "Failed to create material directory: " + create_directory_error.message());
            return false;
        }
    }

    std::ofstream output(path, std::ios::out | std::ios::trunc);
    if (!output.is_open()) {
        set_error(error, "Failed to open material file for writing: " + path.string());
        return false;
    }

    output << root.dump(4) << '\n';
    if (!output.good()) {
        set_error(error, "Failed to write material file: " + path.string());
        return false;
    }

    return true;
}

bool load(const std::filesystem::path& path, MaterialAsset& asset, std::string* error) {
    std::ifstream input(path);
    if (!input.is_open()) {
        set_error(error, "Failed to open material file for reading: " + path.string());
        return false;
    }

    nlohmann::json root;
    try {
        input >> root;
    } catch (const nlohmann::json::exception& exception) {
        set_error(error, std::string("Failed to parse material file: ") + exception.what());
        return false;
    }

    if (!root.is_object()) {
        set_error(error, "Material file root must be a JSON object");
        return false;
    }

    std::string asset_type;
    if (!read_string(root, "asset_type", asset_type, error)) {
        return false;
    }
    if (asset_type != kAssetType && asset_type != kLegacyAssetType) {
        set_error(error, "Material asset_type must be Material");
        return false;
    }

    int format_version = 0;
    if (!root.contains("format_version") || !root["format_version"].is_number_integer()) {
        set_error(error, "Material format_version must be an integer");
        return false;
    }
    format_version = root["format_version"].get<int>();
    if (format_version != kCurrentFormatVersion) {
        set_error(error, "Unsupported material format_version: " + std::to_string(format_version));
        return false;
    }

    MaterialAsset loaded_asset{};
    if (!read_string(root, "uuid", loaded_asset.handle.uuid, error)) {
        return false;
    }
    if (loaded_asset.handle.uuid.empty()) {
        set_error(error, "Material uuid cannot be empty");
        return false;
    }

    if (!read_string(root, "name", loaded_asset.name, error)) {
        return false;
    }
    if (loaded_asset.name.empty()) {
        set_error(error, "Material name cannot be empty");
        return false;
    }

    if (!root.contains("material") || !root["material"].is_object()) {
        set_error(error, "Material file must contain a material object");
        return false;
    }

    const nlohmann::json& material_json = root["material"];
    if (!read_vec3(material_json, "base_color", loaded_asset.material.base_color, error)) {
        return false;
    }
    if (!read_float(material_json, "roughness", loaded_asset.material.roughness, error)) {
        return false;
    }
    if (!read_float(material_json, "metallic", loaded_asset.material.metallic, error)) {
        return false;
    }
    if (!read_string(material_json, "texture_slot", loaded_asset.material.texture_slot, error)) {
        return false;
    }

    asset = loaded_asset;
    return true;
}

} // namespace MaterialAssetSerializer
