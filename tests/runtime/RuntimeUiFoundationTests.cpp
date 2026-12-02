#include "runtime/ui/RuntimeUiContracts.h"
#include "runtime/ui/RuntimeUiSession.h"

#include <cmath>
#include <iostream>
#include <limits>
#include <type_traits>

using namespace sentwin::runtime::ui;

namespace {
bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

UiScope authoring(const char* project = "project-A", const char* scene = "scene-A",
    std::uint64_t generation = 1) {
    UiScope result;
    result.project_uuid = project;
    result.scene_identity.value = scene;
    result.authoring_generation = sentwin::runtime::AuthoringScopeGeneration(generation);
    return result;
}
}

int main() {
    static_assert(!std::is_pointer_v<UiComponentValue>);
    static_assert(!std::is_pointer_v<UiAsyncRequestIdentity>);
    bool passed = true;
    const GameObjectId owner("ui-object-1");
    const UiCanvasData canvas;
    passed &= require(canvas.reference_resolution == UiVec2{1920.0f, 1080.0f} &&
        canvas.scale_mode == UiCanvasScaleMode::ScaleWithScreenSize,
        "Canvas authoring defaults changed");
    passed &= require(component_kind(UiComponentValue{canvas}) == UiComponentKind::Canvas &&
        component_kind(UiComponentValue{UiRectData{}}) == UiComponentKind::Rect &&
        component_kind(UiComponentValue{UiImageData{}}) == UiComponentKind::Image &&
        component_kind(UiComponentValue{UiTextData{}}) == UiComponentKind::Text &&
        component_kind(UiComponentValue{UiButtonData{}}) == UiComponentKind::Button,
        "UI component kind mapping changed");
    passed &= require(validate_authoring_record({owner, canvas}) &&
        validate_authoring_record({owner, UiImageData{}}) &&
        validate_authoring_record({owner, UiTextData{}}),
        "Valid UI authoring data rejected");
    UiCanvasData bad_canvas;
    bad_canvas.reference_resolution.x = 0.0f;
    passed &= require(!validate_authoring_record({owner, bad_canvas}) &&
        !validate_authoring_record({{}, UiRectData{}}),
        "Invalid UI owner or Canvas extent accepted");
    UiRectData bad_rect;
    bad_rect.anchor_min.x = 0.9f;
    bad_rect.anchor_max.x = 0.1f;
    passed &= require(!validate_authoring_record({owner, bad_rect}),
        "Inverted UI anchors accepted");
    UiTextData bad_text;
    bad_text.font_size = std::numeric_limits<float>::quiet_NaN();
    passed &= require(!validate_authoring_record({owner, bad_text}),
        "Non-finite UI font size accepted");
    UiImageData image;
    image.color = {0.2f, 0.4f, 0.6f, 0.8f};
    image.opacity = 0.5f;
    passed &= require(validate_authoring_record({owner, image}) &&
        image.color.a == 0.8f && image.opacity == 0.5f,
        "Solid-color Image data was not retained");

    RuntimeUiSession session;
    auto edit = authoring();
    passed &= require(session.state() == UiSessionState::Inactive &&
        !session.accepts(edit) && session.begin_authoring(edit).success() &&
        session.accepts(edit), "Authoring UI lifecycle failed");
    const auto authoring_generation = edit.authoring_generation;
    auto play = edit;
    play.play_session_generation = sentwin::runtime::PlaySessionGeneration(10);
    play.runtime_epoch = sentwin::runtime::RuntimeEpoch(20);
    auto wrong = play;
    wrong.project_uuid = "project-B";
    passed &= require(session.begin_play(wrong).code == UiSessionResultCode::InvalidScope &&
        session.state() == UiSessionState::Authoring &&
        session.begin_play(play).success() && session.accepts(play) &&
        !session.accepts(edit), "Play scope transition failed");
    passed &= require(session.begin_play(play).code == UiSessionResultCode::InvalidTransition &&
        session.pause().success() &&
        session.pause().code == UiSessionResultCode::NoChange &&
        session.resume().success(), "Pause/resume idempotence failed");

    UiAsyncRequestIdentity request{play, owner, UiComponentKind::Image,
        "texture-uuid", 3, 7, session.generation()};
    passed &= require(session.accepts_async_result(request, owner, "texture-uuid", 3, 7) &&
        !session.accepts_async_result(request, owner, "texture-uuid", 4, 7) &&
        !session.accepts_async_result(request, GameObjectId("deleted"),
            "texture-uuid", 3, 7) &&
        session.validate_async_result(request, owner, "texture-uuid", 4, 7).code ==
            UiSessionResultCode::AsyncResultExpired,
        "UI async identity validation failed");
    session.invalidate_derived_cache();
    passed &= require(!session.accepts_async_result(request, owner, "texture-uuid", 3, 7),
        "Stale derived-cache request was accepted");
    request.ui_generation = session.generation();
    passed &= require(session.begin_stop().success() && !session.accepts(play) &&
        !session.accepts_async_result(request, owner, "texture-uuid", 3, 7) &&
        session.begin_stop().code == UiSessionResultCode::NoChange,
        "Stop did not immediately reject runtime UI work");
    passed &= require(session.finish_stop(edit).success() &&
        session.scope().authoring_generation == authoring_generation &&
        session.accepts(edit), "Stop changed the authoring Scene generation");
    session.invalidate();
    passed &= require(session.state() == UiSessionState::Inactive &&
        !session.accepts(edit) &&
        session.begin_authoring(authoring("project-B", "scene-A", 1)).success(),
        "Project lifecycle failed to isolate UI scope");
    return passed ? 0 : 1;
}
