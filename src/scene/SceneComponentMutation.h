#pragma once

#include "ComponentSnapshot.h"

#include <optional>
#include <string>

namespace sentwin::scene {

enum class SceneComponentMutationStatus : std::uint8_t {
    Success,
    NoChange,
    TargetMissing,
    ComponentMissing,
    InvalidComponent,
    InvalidSnapshot,
    InternalError,
};

struct SceneComponentMutationResult {
    SceneComponentMutationStatus status =
        SceneComponentMutationStatus::InternalError;
    std::string diagnostic;
    std::optional<ComponentSnapshot> removed_snapshot;

    [[nodiscard]] bool success() const noexcept {
        return status == SceneComponentMutationStatus::Success;
    }
    static SceneComponentMutationResult ok() {
        return {SceneComponentMutationStatus::Success, {}, std::nullopt};
    }
    static SceneComponentMutationResult failed(
        SceneComponentMutationStatus status,
        std::string diagnostic) {
        return {status, std::move(diagnostic), std::nullopt};
    }
};

} // namespace sentwin::scene
