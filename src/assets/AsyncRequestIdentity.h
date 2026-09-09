#pragma once

#include <cstdint>
#include <string>

namespace nexus::assets {

// Value-only identity carried by asynchronous CPU/GPU work. It deliberately
// contains no Scene, Component, Asset, cache, upload-ticket, or Vulkan pointer.
struct AsyncRequestIdentity {
    std::string project_uuid;
    std::string scene_identity;
    std::uint64_t scene_generation = 0;
    std::uint64_t runtime_epoch = 0;
    // Zero denotes an Authoring request. Runtime requests carry the active
    // PlaySessionGeneration so Stop can reject only Runtime-owned work.
    std::uint64_t play_session_generation = 0;
    std::string game_object_id;
    std::uint16_t component_type = 0;
    std::uint32_t property_id = 0;
    std::string asset_uuid;
    std::uint64_t request_generation = 0;
    std::uint64_t artifact_generation = 0;

    bool valid() const noexcept {
        return !project_uuid.empty() && !scene_identity.empty() &&
            scene_generation != 0 && runtime_epoch != 0 &&
            !game_object_id.empty() &&
            !asset_uuid.empty() && request_generation != 0 &&
            artifact_generation != 0;
    }
    bool operator==(const AsyncRequestIdentity&) const = default;
};

enum class AsyncRequestValidationStatus : std::uint8_t {
    Success,
    AsyncResultExpired,
};

struct AsyncRequestValidationResult {
    AsyncRequestValidationStatus status =
        AsyncRequestValidationStatus::AsyncResultExpired;
    std::string diagnostic;

    bool success() const noexcept {
        return status == AsyncRequestValidationStatus::Success;
    }
};

inline AsyncRequestValidationResult validate_async_request_identity(
    const AsyncRequestIdentity& completed,
    const AsyncRequestIdentity& current) {
    if (!completed.valid() || !current.valid())
        return {AsyncRequestValidationStatus::AsyncResultExpired,
            "AsyncResultExpired: request identity is incomplete"};
    if (completed.project_uuid != current.project_uuid)
        return {AsyncRequestValidationStatus::AsyncResultExpired,
            "AsyncResultExpired: Project UUID changed"};
    if (completed.scene_identity != current.scene_identity ||
        completed.scene_generation != current.scene_generation)
        return {AsyncRequestValidationStatus::AsyncResultExpired,
            "AsyncResultExpired: Scene identity/generation changed"};
    if (completed.runtime_epoch != current.runtime_epoch)
        return {AsyncRequestValidationStatus::AsyncResultExpired,
            "AsyncResultExpired: Runtime epoch changed"};
    if (completed.play_session_generation !=
        current.play_session_generation)
        return {AsyncRequestValidationStatus::AsyncResultExpired,
            "AsyncResultExpired: Play session changed"};
    if (completed.game_object_id != current.game_object_id)
        return {AsyncRequestValidationStatus::AsyncResultExpired,
            "AsyncResultExpired: GameObjectId changed"};
    if (completed.component_type != current.component_type ||
        completed.property_id != current.property_id)
        return {AsyncRequestValidationStatus::AsyncResultExpired,
            "AsyncResultExpired: Component/property changed"};
    if (completed.asset_uuid != current.asset_uuid)
        return {AsyncRequestValidationStatus::AsyncResultExpired,
            "AsyncResultExpired: Asset UUID changed"};
    if (completed.request_generation != current.request_generation)
        return {AsyncRequestValidationStatus::AsyncResultExpired,
            "AsyncResultExpired: request generation changed"};
    if (completed.artifact_generation != current.artifact_generation)
        return {AsyncRequestValidationStatus::AsyncResultExpired,
            "AsyncResultExpired: Artifact generation changed"};
    return {AsyncRequestValidationStatus::Success, {}};
}

} // namespace nexus::assets
