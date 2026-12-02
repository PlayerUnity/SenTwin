#pragma once
#include "../assets/artifact/PersistentArtifactRegistry.h"
#include <algorithm>
#include <cctype>

namespace sentwin::editor {
inline bool is_model_source(const std::filesystem::path& path) {
    auto extension=path.extension().string();
    std::transform(extension.begin(),extension.end(),extension.begin(),
        [](unsigned char c){return static_cast<char>(std::tolower(c));});
    return extension==".fbx"||extension==".obj"||extension==".gltf"||extension==".glb";
}
// FBX/OBJ sources use Model Artifact UUIDs, not ordinary AssetRegistry entries.
inline std::optional<std::filesystem::path> resolve_model_drop_source(
    const std::string& model_uuid,
    const std::map<std::string,sentwin::assets::PersistentArtifactEntry>& artifacts,
    const std::filesystem::path& assets_root) {
    const auto found=artifacts.find(model_uuid);
    if(found==artifacts.end()) return {};
    const auto& entry=found->second;
    if(entry.type!=sentwin::assets::AssetType::Model ||
        entry.state!=sentwin::assets::ArtifactLifecycleState::Valid || entry.source_path.empty()) return {};
    const auto path=(entry.source_path.is_absolute()?entry.source_path:assets_root/entry.source_path).lexically_normal();
    const auto relative=path.lexically_relative(assets_root.lexically_normal());
    if(relative.empty() || relative.is_absolute()) return {};
    for(const auto& part:relative) if(part=="..") return {};
    return path;
}
}
