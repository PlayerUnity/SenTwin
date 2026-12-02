#include "SceneCameraQuery.h"
#include "../scene/Scene.h"
#include "../scene/CameraComponent.h"
#include "../scene/TransformComponent.h"
#include <cmath>

namespace sentwin::runtime {
SceneCameraQuery::SceneCameraQuery(Scene& scene, CameraQueryScope scope, glm::vec2 extent, bool ready)
    : scene_(scene), scope_(std::move(scope)), extent_(extent), ready_(ready) {}
math::QueryResult<RuntimeCameraFrame> SceneCameraQuery::read(const CameraQueryScope& caller,
    const RuntimeCameraIdentity* expected) const {
    using Result = math::QueryResult<RuntimeCameraFrame>;
    using math::QueryStatus;
    if (caller != scope_ || scope_.project_uuid.empty() || !scope_.scene.valid() ||
        !scope_.play.valid() || !scope_.epoch.valid()) return Result::failed(QueryStatus::ScopeExpired);
    if (!scene_.runtime_requests_allowed() || (scene_.runtime_epoch()!=0 &&
        (scene_.runtime_epoch()!=scope_.epoch.value() || scene_.play_session_generation()!=scope_.play.value())))
        return Result::failed(QueryStatus::ScopeExpired);
    const auto& data = scene_.extract_render_data();
    if (expected && (expected->scene_lifetime != data.extraction_scope ||
        expected->play != scope_.play.value() || expected->epoch != scope_.epoch.value()))
        return Result::failed(QueryStatus::ScopeExpired);
    const auto id = expected ? expected->object : data.camera.game_object_id;
    const auto* object = scene_.game_object(id);
    if (!id.valid() || !object || !object->component<CameraComponent>())
        return Result::failed(QueryStatus::CameraMissing);
    if (id != data.camera.game_object_id) return Result::failed(QueryStatus::CameraNotPresented);
    if (!ready_ || !std::isfinite(extent_.x) || !std::isfinite(extent_.y) || extent_.x <= 0 || extent_.y <= 0)
        return Result::failed(QueryStatus::ViewUnavailable);
    const auto* transform = object->component<TransformComponent>();
    if (!transform) return Result::failed(QueryStatus::InvalidMatrix);
    const auto& world = transform->world_transform();
    const auto& pose = data.camera.transform;
    const std::array<float,10> render_pose{pose.position.x,pose.position.y,pose.position.z,
        pose.rotation.x,pose.rotation.y,pose.rotation.z,pose.rotation.w,pose.scale.x,pose.scale.y,pose.scale.z};
    const glm::vec3 lens(data.camera.field_of_view_degrees,data.camera.near_plane,data.camera.far_plane);
    if (cached_frame_ && cached_frame_->identity.object==id &&
        cached_frame_->identity.scene_lifetime==data.extraction_scope &&
        cached_world_==world && cached_render_pose_==render_pose && cached_lens_==lens)
        return Result::ok(*cached_frame_);
    cached_frame_.reset();
    for (int column=0;column<4;++column)
        for (int row=0;row<4;++row)
            if (!std::isfinite(world[column][row])) return Result::failed(QueryStatus::InvalidMatrix);
    if (glm::determinant(glm::dmat4(world))==0) return Result::failed(QueryStatus::SingularMatrix);
    Transform validated;
    if (!validated.set_from_matrix(world)) return Result::failed(QueryStatus::InvalidMatrix);
    const auto view=data.camera.view_matrix(), projection=data.camera.projection_matrix(extent_.x / extent_.y);
    const auto prepared = math::prepare_camera_projection({view, projection});
    if (!prepared) return Result::failed(prepared.status);
    RuntimeCameraFrame frame{{id, data.extraction_scope, scope_.play.value(), scope_.epoch.value()},
        *prepared.value, extent_};
    ++preparation_count_;
    cached_world_=world; cached_render_pose_=render_pose; cached_lens_=lens; cached_frame_=frame;
    return Result::ok(std::move(frame));
}
}
