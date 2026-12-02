#include "LocalLightGizmoGeometry.h"
#include "../scene/LocalLightViewBuilder.h"
#include <glm/gtc/constants.hpp>

namespace sentwin::editor {
LocalLightGizmoGeometry build_local_light_gizmo(const scene::LocalLightRenderData& light) {
    LocalLightGizmoGeometry result;
    if (!light.active || !scene::valid_local_light(light) ||
        !scene::valid_local_light_transform(light.world_transform)) return result;
    const glm::vec3 center(light.world_transform[3]);
    const float range = light.light.range;
    const auto line = [&](glm::vec3 a, glm::vec3 b, LocalLightGizmoPart part = LocalLightGizmoPart::Range) {
        if (result.count < result.lines.size()) result.lines[result.count++] = {a,b,part};
    };
    constexpr int segments = 32;
    const auto ring = [&](glm::vec3 origin, glm::vec3 u, glm::vec3 v, float radius, LocalLightGizmoPart part) {
        for (int i=0;i<segments;++i) {
            const float a = glm::two_pi<float>() * float(i) / segments;
            const float b = glm::two_pi<float>() * float(i+1) / segments;
            line(origin + radius*(u*std::cos(a)+v*std::sin(a)),
                 origin + radius*(u*std::cos(b)+v*std::sin(b)),part);
        }
    };
    if (light.kind == scene::LocalLightKind::Point) {
        ring(center,{1,0,0},{0,1,0},range,LocalLightGizmoPart::Range);
        ring(center,{1,0,0},{0,0,1},range,LocalLightGizmoPart::Range);
        ring(center,{0,1,0},{0,0,1},range,LocalLightGizmoPart::Range);
        return result;
    }
    const auto direction = scene::local_light_direction(light.world_transform);
    if (!direction) return {};
    const auto d = *direction;
    const auto up = std::abs(d.y) < .9f ? glm::vec3(0,1,0) : glm::vec3(1,0,0);
    const auto u = glm::normalize(glm::cross(d,up));
    const auto v = glm::cross(d,u);
    const auto cone = [&](float full_angle, LocalLightGizmoPart part) {
        const float half = glm::radians(full_angle * .5f);
        // Range is a radial support sphere, not axial height. This remains
        // bounded even for the widest supported 175-degree full cone.
        const auto end = center + d*(range*std::cos(half));
        const float radius = range*std::sin(half);
        ring(end,u,v,radius,part);
        for (const auto radial : {u,-u,v,-v}) line(center,end+radial*radius,part);
    };
    cone(light.spot_angles.y,LocalLightGizmoPart::Range);
    cone(light.spot_angles.x,LocalLightGizmoPart::InnerCone);
    const auto tip = center+d*range;
    line(center,tip,LocalLightGizmoPart::Direction);
    line(tip,tip-d*(range*.1f)+u*(range*.05f),LocalLightGizmoPart::Direction);
    line(tip,tip-d*(range*.1f)-u*(range*.05f),LocalLightGizmoPart::Direction);
    return result;
}
}
