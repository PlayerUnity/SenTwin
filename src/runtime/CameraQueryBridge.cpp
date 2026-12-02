#include "CameraQueryBridge.h"
#include "RuntimeBehavior.h"
#include "../math/GeometryQuery.h"
#include <algorithm>
#include <cstring>

namespace sentwin::runtime {
void execute_camera_query(const RuntimeBehaviorContext& context, const SenTwinCoordinateRequest& q,
    SenTwinCoordinateResponse& out) {
    using namespace math;
    out = {}; out.Size = sizeof(out); out.AbiVersion = SENTWIN_MANAGED_BRIDGE_ABI_VERSION;
    out.Status = static_cast<std::uint32_t>(QueryStatus::ScopeExpired);
    struct ClearFailure {
        SenTwinCoordinateResponse& out;
        ~ClearFailure() {
            if (out.Status==0) return;
            const auto status=out.Status; out={}; out.Size=sizeof(out);
            out.AbiVersion=SENTWIN_MANAGED_BRIDGE_ABI_VERSION;out.Status=status;
        }
    } clear_failure{out};
    const auto status = [&](QueryStatus s) { out.Status = static_cast<std::uint32_t>(s); };
    if (!context.valid()) return;
    if (q.Operation > 8) { status(QueryStatus::InvalidArgument); return; }
    if (q.Operation == 8) {
        const auto hit = intersect_ray_plane({{q.X,q.Y,q.Z},{q.DX,q.DY,q.DZ}}, {{q.NX,q.NY,q.NZ},q.PlaneOffset});
        status(hit.status);
        if (hit) { out.X=hit.value->point.x; out.Y=hit.value->point.y; out.Z=hit.value->point.z; out.Distance=hit.value->distance; }
        return;
    }
    if (!context.camera_query) { status(QueryStatus::ViewUnavailable); return; }
    RuntimeCameraIdentity expected;
    if (q.Operation != 0) {
        const auto end = std::find(std::begin(q.Camera.ObjectId), std::end(q.Camera.ObjectId), 0);
        if (end == std::end(q.Camera.ObjectId)) { status(QueryStatus::InvalidArgument); return; }
        expected = {GameObjectId::from_string(std::string_view(reinterpret_cast<const char*>(q.Camera.ObjectId),
            end-std::begin(q.Camera.ObjectId))), q.Camera.SceneLifetime, q.Camera.PlaySession, q.Camera.RuntimeEpoch};
        if (!expected.object.valid()) { status(QueryStatus::CameraMissing); return; }
    }
    const auto frame = context.camera_query->read({context.project_uuid, context.scene_identity,
        context.play_session_generation, context.runtime_epoch}, q.Operation == 0 ? nullptr : &expected);
    status(frame.status); if (!frame) return;
    const auto& f = *frame.value;
    const auto& id = f.identity.object.value();
    if (id.size() >= sizeof(out.Camera.ObjectId)) { status(QueryStatus::InvalidArgument); return; }
    out.Camera.SceneLifetime=f.identity.scene_lifetime; out.Camera.PlaySession=f.identity.play;
    out.Camera.RuntimeEpoch=f.identity.epoch; std::memcpy(out.Camera.ObjectId,id.data(),id.size());
    out.Width=f.extent.x; out.Height=f.extent.y;
    const auto& camera = f.projection;
    const ScreenViewportRect image{{0,0},f.extent};
    const auto set_point = [&](const auto& result) {
        status(result.status); if (!result) return;
        out.X=result.value->x; out.Y=result.value->y; out.Z=result.value->z;
    };
    const auto set_ray = [&](const QueryResult<Ray>& result) {
        status(result.status); if (!result) return;
        out.X=result.value->origin.x; out.Y=result.value->origin.y; out.Z=result.value->origin.z;
        out.DX=result.value->direction.x; out.DY=result.value->direction.y; out.DZ=result.value->direction.z;
    };
    if (q.Operation == 0) return;
    if (q.Operation == 1 || q.Operation == 3) {
        const auto p = world_to_viewport(camera,{q.X,q.Y,q.Z}); status(p.status); if (!p) return;
        auto xy = p.value->point.value;
        if (q.Operation == 3) {
            const auto screen=viewport_to_screen(image,p.value->point);
            status(screen.status);if(!screen)return;
            xy=screen.value->pixels;
        }
        out.X=xy.x; out.Y=xy.y; out.Depth=p.value->device_depth;
        out.Flags=(p.value->in_front?1u:0u)|(p.value->inside_image?2u:0u)|(p.value->inside_depth?4u:0u);
    } else if (q.Operation == 2) set_point(viewport_to_world(camera,{{q.X,q.Y}},{q.Depth}));
    else if (q.Operation == 4) set_point(screen_to_world(camera,image,{{q.X,q.Y}},{q.Depth}));
    else if (q.Operation == 5) set_ray(viewport_ray(camera,{{q.X,q.Y}}));
    else if (q.Operation == 6) {
        const auto uv = screen_to_viewport(image,{{q.X,q.Y}});
        if (!uv) status(uv.status);
        else if (!uv.value->inside_image) status(QueryStatus::OutsideImage);
        else set_ray(viewport_ray(camera,uv.value->point));
    } else if (q.Operation == 7) {
        const auto* input=context.input.get();
        if (!input || !input->valid_for(context.project_uuid,context.play_session_generation.value()) ||
            !input->pointer_screen_valid || input->pointer_screen_extent.x!=f.extent.x ||
            input->pointer_screen_extent.y!=f.extent.y) { status(QueryStatus::ViewUnavailable); return; }
        out.X=input->pointer_screen_position.x; out.Y=input->pointer_screen_position.y;
    }
}
}
