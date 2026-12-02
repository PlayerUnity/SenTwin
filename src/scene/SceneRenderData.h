#pragma once

#include "GameObjectId.h"
#include "RenderProxy.h"
#include "Transform.h"
#include "LocalLightRenderData.h"
#include "../assets/core/AssetBounds.h"

#include <glm/gtc/matrix_transform.hpp>
#include <vector>
#include <atomic>

inline uint64_t next_scene_render_scope() {
    static std::atomic<uint64_t> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}

class CameraComponent;
class DirectionalLightComponent;
class MeshRendererComponent;

struct SceneMeshRenderData {
    GameObjectId game_object_id;
    bool active = true;
    const MeshRendererComponent* component = nullptr;
    glm::mat4 world_transform{1.0f};
    Aabb local_bounds = Aabb::invalid();
    Aabb world_bounds = Aabb::invalid();
    bool mesh_ready = false;
    // Stable identity copied during extraction. Consumers such as the shadow
    // collector must not retain the component pointer merely to identify the
    // mesh.
    AssetHandle mesh_ref;
};

struct SceneCameraRenderData {
    GameObjectId game_object_id;
    bool active = true;
    Transform transform;
    float field_of_view_degrees = 45.0f;
    float near_plane = 0.1f;
    float far_plane = 10000.0f;

    glm::mat4 view_matrix() const {
        return glm::inverse(transform.matrix());
    }
    glm::mat4 projection_matrix(float aspect_ratio) const {
        glm::mat4 projection = glm::perspective(
            glm::radians(field_of_view_degrees),
            aspect_ratio,
            near_plane,
            far_plane);
        projection[1][1] *= -1.0f;
        return projection;
    }
};

struct SceneDirectionalLightRenderData {
    GameObjectId game_object_id;
    bool active = true;
    Transform transform;
    glm::vec3 color{1.0f};
    float intensity = 1.0f;
    bool cast_shadows = true;
    float shadow_strength = 1.0f;
    float shadow_bias = 0.001f;
    float shadow_normal_bias = 0.02f;
    float shadow_distance = 100.0f;
    std::uint32_t shadow_resolution = 2048;
};

struct SceneRenderData {
    // Scene lifetime identity, independent of camera/content edits; not serialized.
    uint64_t extraction_scope = 0;
    uint64_t generation = 0;
    uint64_t camera_generation = 0;
    uint64_t lighting_generation = 0;
    uint64_t local_lighting_generation = 0;
    uint64_t shadow_settings_generation = 0;
    uint64_t mesh_renderer_generation = 0;
    SceneCameraRenderData camera;
    SceneDirectionalLightRenderData directional_light;
    std::vector<sentwin::scene::LocalLightRenderData> local_lights;
    std::vector<SceneMeshRenderData> mesh_renderers;
    std::vector<SceneModelRenderData> models;
};
