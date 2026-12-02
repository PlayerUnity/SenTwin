#pragma once

#include "../runtime/RuntimeIdentity.h"
#include <compare>
#include <cstdint>
#include <string>
#include <utility>

namespace sentwin::editor {

// Compatibility aliases: authoring controller stays Editor-only.
using runtime::SceneIdentity;
template <typename Tag> using PlayGeneration = runtime::PlayGeneration<Tag>;
using runtime::AuthoringScopeGenerationTag;
using runtime::PlaySessionGenerationTag;
using runtime::RuntimeEpochTag;
using runtime::RenderGenerationTag;
using runtime::AuthoringScopeGeneration;
using runtime::PlaySessionGeneration;
using runtime::RuntimeEpoch;
using runtime::RenderGeneration;
using runtime::AuthoringSceneIdentity;
using runtime::RuntimeSceneIdentity;
using runtime::SceneRenderIdentity;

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

} // namespace sentwin::editor
