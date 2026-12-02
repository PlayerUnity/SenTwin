#pragma once
#include "RuntimeCameraQuery.h"
#include <array>
class Scene;
namespace sentwin::runtime {
// Stack-local adapter. Scene and scope are borrowed for one synchronous dispatch.
// Extent is published by the existing output owner, never a resize request.
class SceneCameraQuery final : public IRuntimeCameraQuery {
public:
    SceneCameraQuery(Scene& scene, CameraQueryScope scope, glm::vec2 extent, bool ready);
    math::QueryResult<RuntimeCameraFrame> read(const CameraQueryScope&,
        const RuntimeCameraIdentity* expected = nullptr) const override;
    std::uint64_t matrix_preparation_count() const noexcept { return preparation_count_; }
private:
    Scene& scene_;
    CameraQueryScope scope_;
    glm::vec2 extent_;
    bool ready_;
    // Derived cache, scoped to this dispatch. Authority remains the Scene's
    // published camera. Never cache Component/RenderData pointers or permissions.
    mutable std::optional<RuntimeCameraFrame> cached_frame_;
    mutable glm::mat4 cached_world_{0};
    mutable std::array<float,10> cached_render_pose_{};
    mutable glm::vec3 cached_lens_{};
    mutable std::uint64_t preparation_count_ = 0;
};
}
