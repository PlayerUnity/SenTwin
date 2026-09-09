#pragma once

#include <compare>
#include <cstdint>
#include <string>
#include <utility>

namespace nexus::editor {

struct SceneIdentity {
    std::string value;

    bool valid() const noexcept { return !value.empty(); }
    auto operator<=>(const SceneIdentity&) const = default;
};

template <typename Tag>
class PlayGeneration {
public:
    constexpr PlayGeneration() noexcept = default;
    explicit constexpr PlayGeneration(std::uint64_t value) noexcept
        : value_(value) {}

    constexpr bool valid() const noexcept { return value_ != 0; }
    constexpr std::uint64_t value() const noexcept { return value_; }
    auto operator<=>(const PlayGeneration&) const = default;

private:
    std::uint64_t value_ = 0;
};

struct AuthoringScopeGenerationTag;
struct PlaySessionGenerationTag;
struct RuntimeEpochTag;
struct RenderGenerationTag;

using AuthoringScopeGeneration =
    PlayGeneration<AuthoringScopeGenerationTag>;
using PlaySessionGeneration =
    PlayGeneration<PlaySessionGenerationTag>;
using RuntimeEpoch = PlayGeneration<RuntimeEpochTag>;
using RenderGeneration = PlayGeneration<RenderGenerationTag>;

struct AuthoringSceneIdentity {
    SceneIdentity scene_identity;
    AuthoringScopeGeneration scope_generation;

    bool valid() const noexcept {
        return scene_identity.valid() && scope_generation.valid();
    }
    bool operator==(const AuthoringSceneIdentity&) const = default;
};

struct RuntimeSceneIdentity {
    SceneIdentity scene_identity;
    RuntimeEpoch runtime_epoch;
    PlaySessionGeneration play_session_generation;

    bool valid_for_play() const noexcept {
        return scene_identity.valid() && runtime_epoch.valid() &&
            play_session_generation.valid();
    }
    bool operator==(const RuntimeSceneIdentity&) const = default;
};

struct SceneRenderIdentity {
    SceneIdentity scene_identity;
    RuntimeEpoch runtime_epoch;
    RenderGeneration render_generation;

    bool valid() const noexcept {
        return scene_identity.valid() && runtime_epoch.valid() &&
            render_generation.valid();
    }
    bool operator==(const SceneRenderIdentity&) const = default;
};

enum class PlayIdentityTransitionStatus : std::uint8_t {
    Success,
    InvalidSceneIdentity,
    PlaySessionAlreadyActive,
    PlaySessionInactive,
    ExitAlreadyStarted,
    ExitNotStarted,
};

struct PlayIdentityTransitionResult {
    PlayIdentityTransitionStatus status =
        PlayIdentityTransitionStatus::Success;

    bool success() const noexcept {
        return status == PlayIdentityTransitionStatus::Success;
    }
};

// Pure identity/generation rules for Play Mode. This class owns no Scene,
// Renderer, Asset, command, or UI object and performs no external mutation.
class PlayIdentityModel {
public:
    PlayIdentityTransitionResult begin_authoring_scope(
        SceneIdentity identity) noexcept;
    PlayIdentityTransitionResult begin_play_session() noexcept;
    PlayIdentityTransitionResult cancel_enter_play() noexcept;
    PlayIdentityTransitionResult begin_exit_play() noexcept;
    PlayIdentityTransitionResult complete_authoring_restore() noexcept;
    // Lifecycle-only invalidation for Scene/Project replacement or shutdown.
    void abandon_runtime_session() noexcept;
    PlayIdentityTransitionResult advance_runtime_render() noexcept;

    const SceneIdentity& scene_identity() const noexcept {
        return scene_identity_;
    }
    AuthoringScopeGeneration authoring_scope_generation() const noexcept {
        return authoring_scope_generation_;
    }
    PlaySessionGeneration play_session_generation() const noexcept {
        return play_session_generation_;
    }
    RuntimeEpoch runtime_epoch() const noexcept { return runtime_epoch_; }
    RenderGeneration render_generation() const noexcept {
        return render_generation_;
    }
    bool play_session_active() const noexcept {
        return play_session_generation_.valid();
    }
    bool exit_started() const noexcept { return exit_started_; }

    AuthoringSceneIdentity authoring_identity() const {
        return {scene_identity_, authoring_scope_generation_};
    }
    RuntimeSceneIdentity runtime_identity() const {
        return {scene_identity_, runtime_epoch_, play_session_generation_};
    }
    SceneRenderIdentity render_identity() const {
        return {scene_identity_, runtime_epoch_, render_generation_};
    }

private:
    template <typename Generation>
    static Generation advance(Generation current) noexcept {
        std::uint64_t value = current.value() + 1;
        if (value == 0) value = 1;
        return Generation(value);
    }

    SceneIdentity scene_identity_;
    AuthoringScopeGeneration authoring_scope_generation_;
    PlaySessionGeneration play_session_generation_;
    RuntimeEpoch runtime_epoch_;
    RenderGeneration render_generation_;
    PlaySessionGeneration next_play_session_generation_;
    bool exit_started_ = false;
};

} // namespace nexus::editor
