#pragma once
#include "HierarchyReparentDropPolicy.h"
#include "../scene/Transform.h"
#include <glm/gtc/matrix_inverse.hpp>
#include <array>
#include <cstring>
#include <cmath>
#include <optional>
#include <string_view>

namespace nexus::editor {
// Versioned in-process drag ABI. No filesystem path or native pointer.
struct ModelAssetDrag {
    uint32_t version = 1;
    uint64_t project_generation = 0;
    uint64_t scene_generation = 0;
    std::array<char,128> project{};
    std::array<char,128> source{};
};
inline std::optional<ModelAssetDrag> make_model_asset_drag(std::string_view project,
    uint64_t generation, std::string_view source) {
    ModelAssetDrag result;
    if(project.empty() || source.empty() || project.size()>=result.project.size() ||
        source.size()>=result.source.size() || project.find('\0')!=project.npos || source.find('\0')!=source.npos) return {};
    result.project_generation=generation;
    std::memcpy(result.project.data(),project.data(),project.size());
    std::memcpy(result.source.data(),source.data(),source.size());
    return result;
}
inline std::optional<ModelAssetDrag> read_model_asset_drag(const void* data,size_t bytes,
    std::string_view project,uint64_t generation,uint64_t scene_generation=0) {
    if(!data || bytes!=sizeof(ModelAssetDrag)) return {};
    ModelAssetDrag result; std::memcpy(&result,data,sizeof(result));
    if(result.version!=1 || result.project_generation!=generation || result.scene_generation!=scene_generation ||
        !std::memchr(result.project.data(),0,result.project.size()) ||
        !std::memchr(result.source.data(),0,result.source.size()) ||
        std::string_view(result.project.data())!=project || result.source[0]==0) return {};
    return result;
}
struct ModelDropLocation { GameObjectId parent; size_t index=0; };
inline ModelDropLocation model_hierarchy_drop_location(const GameObjectId& target,
    const nexus::scene::GameObjectHierarchyLocation& location, size_t children,
    size_t roots,HierarchyReparentDropZone zone) {
    if(zone==HierarchyReparentDropZone::RootEnd) return {{},roots};
    if(zone==HierarchyReparentDropZone::Onto) return {target,children};
    return {location.parent_id,location.sibling_index+(zone==HierarchyReparentDropZone::Below?1:0)};
}
inline bool finite_position(const glm::vec3& value) {
    return std::isfinite(value.x)&&std::isfinite(value.y)&&std::isfinite(value.z);
}
struct ModelDropRay { glm::vec3 origin; glm::vec3 direction; };
inline std::optional<ModelDropRay> model_drop_ray(const glm::mat4& view_projection,
    glm::vec2 normalized_mouse) {
    if(!std::isfinite(normalized_mouse.x)||!std::isfinite(normalized_mouse.y)||
        normalized_mouse.x<0||normalized_mouse.y<0||normalized_mouse.x>1||normalized_mouse.y>1||
        !std::isfinite(glm::determinant(view_projection))||std::abs(glm::determinant(view_projection))<1e-12f) return {};
    auto inverse=glm::inverse(view_projection);
    glm::vec4 near=inverse*glm::vec4(normalized_mouse*2.0f-1.0f,0,1);
    glm::vec4 far=inverse*glm::vec4(normalized_mouse*2.0f-1.0f,1,1);
    if(std::abs(near.w)<1e-7f||std::abs(far.w)<1e-7f) return {};
    glm::vec3 a=glm::vec3(near)/near.w,b=glm::vec3(far)/far.w;
    if(!finite_position(a)||!finite_position(b)||glm::length(b-a)<1e-7f) return {};
    return ModelDropRay{a,glm::normalize(b-a)};
}
inline glm::vec3 model_drop_fallback(const ModelDropRay& ray) {
    if(std::abs(ray.direction.y)>1e-6f) {
        float distance=-ray.origin.y/ray.direction.y;
        if(distance>=0 && distance<=10000) return ray.origin+ray.direction*distance;
    }
    return ray.origin+ray.direction*10.0f;
}
} // namespace nexus::editor
