#pragma once

#include <filesystem>

namespace nexus::runtime_paths {

inline std::filesystem::path shader(const std::filesystem::path& filename) {
    const auto portable_path = std::filesystem::path("shaders") / filename;
    if (std::filesystem::exists(portable_path)) {
        return portable_path;
    }

#ifdef NEXUS_DEVELOPMENT_SHADER_DIR
    return std::filesystem::path(NEXUS_DEVELOPMENT_SHADER_DIR) / filename;
#else
    return portable_path;
#endif
}

}  // namespace nexus::runtime_paths
