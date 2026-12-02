#include "editor/PlayModeIdentity.h"

#include <iostream>
#include <type_traits>

namespace {

bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

} // namespace

int main() {
    using namespace sentwin::editor;

    static_assert(!std::is_same_v<
        AuthoringScopeGeneration, PlaySessionGeneration>);
    static_assert(!std::is_same_v<RuntimeEpoch, RenderGeneration>);
    static_assert(!std::is_convertible_v<
        AuthoringScopeGeneration, RuntimeEpoch>);
    static_assert(!std::is_convertible_v<RenderGeneration, std::uint64_t>);

    bool passed = true;
    PlayIdentityModel identities;

    passed &= require(
        !identities.begin_play_session().success(),
        "Play began without a valid Authoring Scene identity");
    passed &= require(
        !identities.begin_authoring_scope(SceneIdentity{}).success(),
        "An empty SceneIdentity was accepted");

    passed &= require(
        identities.begin_authoring_scope(
            SceneIdentity{"scene-document:alpha"}).success(),
        "Initial Authoring Scope was rejected");
    const AuthoringSceneIdentity authoring_before_play =
        identities.authoring_identity();
    const RuntimeEpoch edit_epoch = identities.runtime_epoch();
    const RenderGeneration edit_render = identities.render_generation();
    passed &= require(
        authoring_before_play.valid() && edit_epoch.valid() &&
            edit_render.valid(),
        "Initialized identities contain an invalid Generation");

    passed &= require(
        identities.begin_play_session().success(),
        "Play Session could not begin");
    const PlaySessionGeneration first_session =
        identities.play_session_generation();
    passed &= require(
        first_session.valid(), "Play Session Generation was not allocated");
    passed &= require(
        identities.authoring_identity() == authoring_before_play,
        "Enter Play changed the Authoring Scope");
    passed &= require(
        identities.runtime_epoch() != edit_epoch,
        "Enter Play did not advance RuntimeEpoch");
    passed &= require(
        identities.render_generation() != edit_render,
        "Enter Play did not advance RenderGeneration");
    passed &= require(
        !identities.begin_play_session().success(),
        "A second concurrent Play Session was accepted");

    PlayIdentityModel cancelled_enter;
    passed &= require(cancelled_enter.begin_authoring_scope(
            SceneIdentity{"cancelled-scene"}).success() &&
            cancelled_enter.begin_play_session().success() &&
            cancelled_enter.cancel_enter_play().success() &&
            !cancelled_enter.play_session_active(),
        "Failed Enter could not release its PlaySessionGeneration");

    const AuthoringSceneIdentity authoring_during_play =
        identities.authoring_identity();
    const RuntimeEpoch playing_epoch = identities.runtime_epoch();
    const RenderGeneration playing_render = identities.render_generation();
    passed &= require(
        identities.advance_runtime_render().success(),
        "Runtime render mutation was rejected while Playing");
    passed &= require(
        identities.render_generation() != playing_render &&
            identities.runtime_epoch() == playing_epoch &&
            identities.authoring_identity() == authoring_during_play,
        "Runtime render mutation changed a non-render identity");

    const RuntimeEpoch before_exit_epoch = identities.runtime_epoch();
    const RenderGeneration before_exit_render = identities.render_generation();
    passed &= require(
        identities.begin_exit_play().success(),
        "Exit Play could not begin");
    passed &= require(
        identities.runtime_epoch() != before_exit_epoch,
        "Stop start did not advance RuntimeEpoch");
    passed &= require(
        identities.render_generation() == before_exit_render &&
            identities.authoring_identity() == authoring_before_play &&
            identities.play_session_generation() == first_session,
        "Stop start changed Authoring, Play Session, or Render identity");
    passed &= require(
        !identities.advance_runtime_render().success(),
        "Runtime mutation was accepted while exiting Play");
    passed &= require(
        !identities.begin_exit_play().success(),
        "Exit Play was allowed to begin twice");

    const RuntimeEpoch before_restore_epoch = identities.runtime_epoch();
    const RenderGeneration before_restore_render =
        identities.render_generation();
    passed &= require(
        identities.complete_authoring_restore().success(),
        "Authoring restore completion was rejected");
    passed &= require(
        identities.runtime_epoch() != before_restore_epoch &&
            identities.render_generation() != before_restore_render,
        "Restore completion did not advance Runtime/Render generations");
    passed &= require(
        identities.authoring_identity() == authoring_before_play,
        "Stop restore changed the Authoring Scope");
    passed &= require(
        !identities.play_session_generation().valid(),
        "Completed Stop retained an active Play Session identity");
    passed &= require(
        !identities.complete_authoring_restore().success(),
        "Restore completion was accepted outside Play");

    passed &= require(
        identities.begin_play_session().success(),
        "Second Play Session could not begin");
    passed &= require(
        identities.play_session_generation() != first_session,
        "A new Play reused the previous PlaySessionGeneration");
    passed &= require(
        !identities.begin_authoring_scope(
            SceneIdentity{"scene-document:beta"}).success(),
        "Authoring Scope changed during an active Play Session");
    passed &= require(identities.begin_exit_play().success(),
        "Second Play could not begin exit");
    passed &= require(identities.complete_authoring_restore().success(),
        "Second Play could not complete restore");

    const AuthoringScopeGeneration old_scope =
        identities.authoring_scope_generation();
    passed &= require(
        identities.begin_authoring_scope(
            SceneIdentity{"scene-document:beta"}).success(),
        "New Authoring Scene Scope was rejected in Edit mode");
    passed &= require(
        identities.scene_identity() == SceneIdentity{"scene-document:beta"} &&
            identities.authoring_scope_generation() != old_scope,
        "New/Open Scene did not change Authoring identity/generation");

    PlayIdentityModel abandoned;
    passed &= require(abandoned.begin_authoring_scope(
            SceneIdentity{"scene-document:shutdown"}).success() &&
            abandoned.begin_play_session().success(),
        "Could not establish lifecycle abandonment test");
    const RuntimeEpoch before_abandon = abandoned.runtime_epoch();
    abandoned.abandon_runtime_session();
    passed &= require(!abandoned.play_session_active() &&
            !abandoned.exit_started() &&
            abandoned.runtime_epoch() != before_abandon,
        "Scene/Project lifecycle did not invalidate Runtime identity");

    return passed ? 0 : 1;
}
