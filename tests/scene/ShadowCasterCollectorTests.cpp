#include "scene/ShadowCasterCollector.h"

#include <iostream>

#include <glm/gtc/matrix_transform.hpp>

using namespace nexus::scene;

namespace {

bool require(bool value, const char* message) {
    if (!value) std::cerr << "FAILED: " << message << '\n';
    return value;
}

DirectionalShadowView test_shadow_view() {
    DirectionalShadowView view;
    view.light_view_projection = glm::orthoRH_ZO(
        -10.0f, 10.0f, -10.0f, 10.0f, 0.1f, 30.0f) *
        glm::lookAtRH(glm::vec3(0.0f, 10.0f, 10.0f),
                     glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    view.light_frustum = Frustum::from_view_projection(
        view.light_view_projection);
    view.valid = true;
    return view;
}

RenderProxyNode node(const char* id, const Aabb& bounds) {
    RenderProxyNode result;
    result.node_index = 0;
    result.name = id;
    result.world_bounds = bounds;
    return result;
}

ModelRenderProxy chunk_model(const char* object_id,
                             bool active = true) {
    ModelRenderProxy model;
    model.game_object_id = GameObjectId::from_string(object_id);
    model.active = active;
    model.render_ready = true;
    model.nodes.push_back(node(
        object_id, Aabb(glm::vec3(-1.0f), glm::vec3(1.0f))));
    RenderProxyMeshRange range;
    range.mesh_ref.uuid = "mesh:shared-model";
    range.node_index = 0;
    range.geometry_ready = true;
    range.chunk_world_bounds = {
        Aabb(glm::vec3(-1.0f), glm::vec3(0.0f)),
        Aabb(glm::vec3(0.0f), glm::vec3(1.0f))};
    model.mesh_ranges.push_back(std::move(range));
    return model;
}

} // namespace

int main() {
    bool passed = true;
    SceneRenderData data;
    SceneMeshRenderData primitive;
    primitive.game_object_id = GameObjectId::from_string("outside-camera");
    primitive.active = true;
    primitive.mesh_ready = true;
    primitive.mesh_ref.uuid = "mesh:primitive:cube";
    primitive.world_bounds = Aabb(glm::vec3(-0.5f), glm::vec3(0.5f));
    data.mesh_renderers.push_back(primitive);

    SceneMeshRenderData inactive = primitive;
    inactive.game_object_id = GameObjectId::from_string("inactive");
    inactive.active = false;
    data.mesh_renderers.push_back(inactive);
    SceneMeshRenderData missing = primitive;
    missing.game_object_id = GameObjectId::from_string("missing");
    missing.mesh_ready = false;
    data.mesh_renderers.push_back(missing);

    data.models.push_back(chunk_model("instance-a"));
    data.models.push_back(chunk_model("instance-b"));
    auto detached = chunk_model("detached");
    detached.runtime_detached = true;
    data.models.push_back(std::move(detached));

    const std::vector<ShadowChunkLodState> lods{
        {"mesh:shared-model", 0, 2, 1, 0,
         {{0, 0, 12}, {1, 12, 9}}},
        {"mesh:shared-model", 1, 2, 1, 0,
         {{0, 0, 12}, {2, 12, 6}}}
    };
    const DirectionalShadowView shadow_view = test_shadow_view();
    const auto list = ShadowCasterCollector::collect(
        {data, shadow_view, lods});

    passed &= require(list.casters.size() == 5,
        "primitive plus two chunks for each shared instance");
    passed &= require(list.stats.shadow_chunk_count == 4,
        "exactly one LOD draw is selected per instance chunk");
    passed &= require(list.stats.instance_count == 3,
        "shared geometry preserves independent instance identities");
    passed &= require(list.casters.front().kind ==
        ShadowCasterKind::Primitive,
        "built-in mesh is classified as primitive");

    std::uint32_t lod_one = 0;
    std::uint32_t lod_two = 0;
    for (const ShadowCaster& caster : list.casters) {
        lod_one += caster.selected_lod == 1;
        lod_two += caster.selected_lod == 2;
    }
    passed &= require(lod_one == 2 && lod_two == 2,
        "target resident LOD is used and missing target falls back once");

    // No residency snapshot means no chunk caster. This is the important
    // boundary that prevents Warm Cache from becoming a demand source.
    const auto without_residency = ShadowCasterCollector::collect(
        {data, shadow_view, {}});
    passed &= require(without_residency.casters.size() == 1,
        "warm or GPU cache presence alone cannot create chunk demand");

    SceneRenderData culled_data;
    SceneMeshRenderData far_mesh = primitive;
    far_mesh.world_bounds = Aabb(
        glm::vec3(1000.0f), glm::vec3(1001.0f));
    culled_data.mesh_renderers.push_back(far_mesh);
    const auto culled = ShadowCasterCollector::collect(
        {culled_data, shadow_view, {}});
    passed &= require(culled.casters.empty() &&
        culled.stats.culled_caster_count == 1,
        "light frustum, not camera visibility, filters casters");

    return passed ? 0 : 1;
}
