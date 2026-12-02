#include "RuntimeUIPointerEventSystem.h"

#include <algorithm>

namespace sentwin::runtime::ui {
UIPointerFrameResult RuntimeUIPointerEventSystem::evaluate(
    const UIPointerScope& scope,
    std::span<const UIDrawCommand> draw_commands,
    UiVec2 game_view_size,
    const sentwin::input::RoutedInputFrame& frame) {
    const auto mouse=frame.runtime.mouse_game_view_position();
    UiResolvedPointer resolved{scope};
    resolved.hit.object=UIHitTester::hit_test(draw_commands,{mouse.x,mouse.y},game_view_size);
    std::vector<UiPointerTarget> targets;
    for(const auto& command:draw_commands)if(command.active&&command.raycast_target&&command.color.a>0) {
        targets.push_back({command.game_object_id,command.canvas_id,command.target_identity});
        if(command.game_object_id==resolved.hit.object)resolved.hit=targets.back();
    }
    return evaluate_resolved(scope,targets,resolved,game_view_size,frame);
}

UIPointerFrameResult RuntimeUIPointerEventSystem::evaluate_resolved(const UIPointerScope& scope,
    std::span<const UiPointerTarget> targets,const UiResolvedPointer& resolved,UiVec2 game_view_size,
    const sentwin::input::RoutedInputFrame& frame) {
    UIPointerFrameResult result;
    if (!has_scope_ || scope_ != scope) {
        reset();
        scope_ = scope;
        has_scope_ = true;
    }
    if (resolved.scope != scope || scope.play_session_generation == 0 ||
        scope.input_generation != frame.input_generation ||
        scope.play_session_generation != frame.play_session_generation ||
        !frame.runtime_allowed || !frame.ui_pointer_allowed ||
        !valid_viewport(game_view_size)) {
        // Focus loss, Pause, Stop, invalid viewport and scope changes cancel
        // the press. There is no callback to a now-invalid target.
        reset();
        return result;
    }
    if (last_frame_sequence_ == frame.source_frame_sequence)
        return result;
    last_frame_sequence_ = frame.source_frame_sequence;

    const auto mouse = frame.runtime.mouse_game_view_position();
    const UiVec2 pixel{mouse.x, mouse.y};
    const auto valid=[&](const GameObjectId& id){return id.valid()&&std::ranges::any_of(targets,[&](const auto& t){return t.object==id;});};
    const auto captured_valid=[&]{return pressed_.valid()&&std::ranges::any_of(targets,[&](const auto& t){
        return t.object==pressed_&&t.canvas==pressed_canvas_&&t.identity==pressed_identity_;});};
    const auto hit = std::ranges::any_of(targets,[&](const auto& t){return t.object==resolved.hit.object&&
        t.canvas==resolved.hit.canvas&&t.identity==resolved.hit.identity;}) ? resolved.hit.object : GameObjectId{};
    auto emit = [&](UIPointerEventType type, const GameObjectId& target) {
        result.events.push_back({type, target, pixel, frame.source_frame_sequence});
        auto& e=result.events.back();
        if(target==pressed_){e.component_identity=pressed_identity_;e.canvas_id=pressed_canvas_;}
        else if(target==hit){e.component_identity=resolved.hit.identity;e.canvas_id=resolved.hit.canvas;}
    };
    if (hovered_ != hit) {
        if (valid(hovered_))
            emit(UIPointerEventType::PointerExit, hovered_);
        hovered_ = hit;
        if (hovered_.valid())
            emit(UIPointerEventType::PointerEnter, hovered_);
    }
    if(owns_left_button_&&!captured_valid()){pressed_={};pressed_canvas_={};pressed_identity_=0;click_eligible_=false;}
    if (owns_left_button_ && hit != pressed_)
        click_eligible_ = false;

    const auto phase = frame.runtime.mouse_button_phase(
        sentwin::input::SenTwinMouseButton::Left);
    if (phase == sentwin::input::InputButtonPhase::Pressed && hit.valid()) {
        pressed_ = hit;
        pressed_canvas_=resolved.hit.canvas;pressed_identity_=resolved.hit.identity;
        owns_left_button_ = true;
        click_eligible_ = true;
        emit(UIPointerEventType::PointerDown, pressed_);
    }
    result.consume_left_button = owns_left_button_;
    if (phase == sentwin::input::InputButtonPhase::Released && owns_left_button_) {
        if (captured_valid()) {
            emit(UIPointerEventType::PointerUp, pressed_);
            if (click_eligible_ && hit == pressed_)
                emit(UIPointerEventType::Click, pressed_);
        }
        pressed_ = {};
        pressed_canvas_={};pressed_identity_=0;
        owns_left_button_ = false;
        click_eligible_ = false;
    }
    return result;
}

void RuntimeUIPointerEventSystem::reset() noexcept {
    scope_ = {};
    hovered_ = {};
    pressed_ = {};
    pressed_canvas_={};pressed_identity_=0;
    last_frame_sequence_ = 0;
    has_scope_ = false;
    owns_left_button_ = false;
    click_eligible_ = false;
}

} // namespace sentwin::runtime::ui
