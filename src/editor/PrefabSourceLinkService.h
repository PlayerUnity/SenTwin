#pragma once

#include "../assets/prefab/PrefabCreationService.h"

#include <cstdint>
#include <string>

class Scene;

namespace sentwin::editor {

enum class PrefabSourceLinkStatus : std::uint8_t {
    Success,
    InvalidCreationResult,
    TargetMissing,
    AlreadyLinked,
    InvalidIdentity,
    AttachFailed,
    BaselineMismatch,
};

struct PrefabSourceLinkResult {
    PrefabSourceLinkStatus status = PrefabSourceLinkStatus::InvalidCreationResult;
    sentwin::scene::PrefabInstanceIdentity identity;
    std::string diagnostic;
    bool success() const noexcept { return status == PrefabSourceLinkStatus::Success; }
};

class PrefabSourceLinkService {
public:
    static PrefabSourceLinkResult link_existing_subtree(
        Scene& scene,
        const sentwin::assets::PrefabCreationResult& creation,
        std::uint64_t source_generation = 1);
};

} // namespace sentwin::editor
