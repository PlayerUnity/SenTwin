#pragma once
#include <cstdint>
#include <string>
namespace sentwin::assets {
// Immutable, project-owned C=.18 preview recipe. Shared by the build-time
// generator and Preview Key; bump when radiance/precomputation changes.
inline constexpr uint64_t kPreviewEnvironmentGeneration=1;
inline std::string preview_environment_texture_uuid(const char* role) {
    return std::string("texture:preview-")+role+"-v"+std::to_string(kPreviewEnvironmentGeneration);
}
}
