#pragma once
#include "UIWorldPointer.h"
#include "RuntimeUIInputFieldSystem.h"
#include "UIRuntimeLayoutSystem.h"
#include "RuntimeUIKeyboardEventSystem.h"
#include "../RuntimeCameraQuery.h"
class Scene;
namespace sentwin::physics {class PhysicsRuntimeSession;class PhysicsSceneBridge;}

namespace sentwin::runtime::ui {
// Derived UI input data only. No Scene/service pointers survive prepare().
class SceneUIInteractionCache {
public:
    void prepare(Scene&,const UIPointerScope&,UiVec2 extent);
    void project(Scene&,const runtime::RuntimeCameraFrame*,const physics::PhysicsRuntimeSession*,
        const physics::PhysicsSceneBridge*,UiVec2 pointer);
    void invalidate();
    const auto& commands() const { return commands_; }
    const auto& fields() const { return fields_; }
    const auto& buttons() const { return buttons_; }
    const auto& button_ids() const { return button_ids_; }
    const auto& pointer() const { return frame_; }
    std::size_t rebuild_count() const { return rebuilds_; }
private:
    UIRuntimeLayoutSystem layout_;
    UIPointerScope scope_;
    UiVec2 extent_{};
    std::uint64_t content_=0,physics_generation_=0,physics_steps_=0,readiness_content_=0;
    bool has_scope_=false,occlusion_ready_=false;
    std::size_t rebuilds_=0;
    std::vector<UiPointerCanvas> canvases_;
    std::vector<UIDrawCommand> commands_;
    std::vector<UiInputFieldCandidate> fields_;
    std::vector<UIKeyboardCandidate> buttons_;
    std::vector<GameObjectId> colliders_;
    std::vector<GameObjectId> button_ids_;
    UiPointerProjectionFrame frame_;
    std::optional<math::PreparedCameraProjection> camera_;
};
}
