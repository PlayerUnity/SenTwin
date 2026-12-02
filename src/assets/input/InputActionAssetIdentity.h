#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace sentwin::assets {

bool read_input_action_asset_identity(
    const std::filesystem::path& path,
    std::string_view expected_project_uuid,
    std::string& asset_uuid,
    std::string* error = nullptr);

} // namespace sentwin::assets
