#include "InputActionAssetIdentity.h"

#include <nlohmann/json.hpp>

#include <fstream>

namespace sentwin::assets {
namespace {
bool fail(std::string* error, std::string message) {
    if (error) *error = std::move(message);
    return false;
}
}

bool read_input_action_asset_identity(
    const std::filesystem::path& path,
    std::string_view expected_project_uuid,
    std::string& asset_uuid,
    std::string* error) {
    asset_uuid.clear();
    try {
        if (path.extension() != ".input" && path.extension() != ".ninput")
            return fail(error, "Input Action Asset extension must be .input");
        if (std::filesystem::file_size(path) > 8ull * 1024 * 1024)
            return fail(error, "Input Action Asset exceeds 8 MiB");
        std::ifstream input(path, std::ios::binary);
        if (!input) return fail(error, "Cannot open Input Action Asset");
        nlohmann::json root;
        input >> root;
        if (!root.is_object() ||
            (root.value("asset_type", std::string{}) != "InputAction" &&
             root.value("asset_type", std::string{}) != "SenTwin.InputAction" &&
             root.value("asset_type", std::string{}) != "\x4e\x65\x78\x75\x73.InputAction") ||
            root.value("format_version", 0u) != 1u ||
            !root.contains("asset_uuid") || !root.at("asset_uuid").is_string() ||
            !root.contains("project_uuid") || !root.at("project_uuid").is_string() ||
            !root.contains("action_maps") || !root.at("action_maps").is_array())
            return fail(error, "Invalid or unsupported Input Action Asset envelope");
        const std::string project_uuid = root.at("project_uuid").get<std::string>();
        if (!expected_project_uuid.empty() && project_uuid != expected_project_uuid)
            return fail(error, "Input Action Asset belongs to another Project");
        asset_uuid = root.at("asset_uuid").get<std::string>();
        if (asset_uuid.empty() || project_uuid.empty())
            return fail(error, "Input Action Asset identity is incomplete");
        return true;
    } catch (const std::exception& exception) {
        return fail(error, std::string("Invalid Input Action Asset: ") + exception.what());
    }
}

} // namespace sentwin::assets
