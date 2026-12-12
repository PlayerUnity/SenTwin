#include "PrefabOverrideService.h"
#include "Scene.h"
#include "GameObject.h"
#include "TransformComponent.h"
#include "MeshRendererComponent.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace sentwin::scene {
std::string prefab_component_override_id(ComponentPropertyId id) {
    return "component." + std::to_string(static_cast<std::uint32_t>(id));
}

namespace {
const PrefabNodeData* find_node(const PrefabData& p, const std::string& id) {
    auto i=std::find_if(p.nodes.begin(),p.nodes.end(),[&](const auto& n){return n.id.value==id;});
    return i==p.nodes.end()?nullptr:&*i;
}
bool components_equal(const std::vector<ComponentSnapshot>& a,const std::vector<ComponentSnapshot>& b) {
    if(a.size()!=b.size())return false;
    GameObjectSubtreeSnapshot x,y;x.root_id=GameObjectId::from_string("a");x.root.id=x.root_id;
    y.root_id=GameObjectId::from_string("b");y.root.id=y.root_id;
    // Clone validation rejects anonymous nodes. Component comparison uses
    // synthetic nodes, so give both a stable non-empty name.
    x.root.name="component";y.root.name="component";
    x.root.components=a;y.root.components=b;
    return validate_cloned_snapshot(x,y,{{x.root_id,y.root_id}}).success;
}
bool same_component(const ComponentSnapshot&a,const ComponentSnapshot&b){return components_equal({a},{b});}

bool property_value_equal(const BehaviorPropertyValue& lhs,
                          const BehaviorPropertyValue& rhs) {
    if (lhs.index() != rhs.index()) return false;
    return std::visit([](const auto& a, const auto& b) {
        using A = std::decay_t<decltype(a)>;
        using B = std::decay_t<decltype(b)>;
        if constexpr (!std::is_same_v<A, B>) return false;
        else if constexpr (std::is_same_v<A, float>) return std::abs(a - b) <= 1.0e-5f;
        else if constexpr (std::is_same_v<A, glm::vec2> || std::is_same_v<A, glm::vec3>)
            return glm::all(glm::lessThanEqual(glm::abs(a - b), A(1.0e-5f)));
        else return a == b;
    }, lhs, rhs);
}

std::optional<std::pair<ComponentPropertyId, const char*>> behavior_property_id(
    std::string_view id) {
    if (id == "angular_velocity") return {{ComponentPropertyId::BehaviorAngularVelocity, "Angular Velocity"}};
    if (id == "use_local_space") return {{ComponentPropertyId::BehaviorUseLocalSpace, "Use Local Space"}};
    if (id == "move_speed") return {{ComponentPropertyId::BehaviorMoveSpeed, "Move Speed"}};
    if (id == "direction") return {{ComponentPropertyId::BehaviorDirection, "Direction"}};
    if (id == "local_space") return {{ComponentPropertyId::BehaviorMoverLocalSpace, "Local Space"}};
    if (id == "use_input_axis") return {{ComponentPropertyId::BehaviorUseInputAxis, "Use Input Axis"}};
    if (id == "spawn_on_start") return {{ComponentPropertyId::BehaviorSpawnOnStart, "Spawn On Start"}};
    if (id == "spawn_interval") return {{ComponentPropertyId::BehaviorSpawnInterval, "Spawn Interval"}};
    if (id == "max_count") return {{ComponentPropertyId::BehaviorMaxCount, "Max Count"}};
    return std::nullopt;
}

void append_behavior_overrides(PrefabOverrideState& state, const PrefabNodeId& node_id,
                               const BehaviorSnapshot& current,
                               const BehaviorSnapshot& baseline) {
    if (current.enabled != baseline.enabled) {
        state.entries.push_back({node_id, prefab_component_override_id(ComponentPropertyId::BehaviorEnabled), "Behavior Enabled"});
    }
    for (const auto& property : current.serialized_properties) {
        const auto old = std::find_if(baseline.serialized_properties.begin(),
            baseline.serialized_properties.end(), [&](const auto& candidate) {
                return candidate.property_id == property.property_id;
            });
        if (old != baseline.serialized_properties.end() &&
            property_value_equal(property.value, old->value)) continue;
        if (const auto mapped = behavior_property_id(property.property_id)) {
            state.entries.push_back({node_id, prefab_component_override_id(mapped->first), mapped->second});
        }
    }
}

void append_model_prefab_overrides(PrefabOverrideState& state, const GameObject& object,
                                  const PrefabNodeData& baseline) {
    for (const auto& component : baseline.components) {
        if (const auto* transform = std::get_if<TransformSnapshot>(&component)) {
            const auto* current = object.component<TransformComponent>();
            if (!current) continue;
            const auto& a = current->local_transform();
            const auto& b = transform->local;
            const auto near = [](const glm::vec3& lhs, const glm::vec3& rhs) {
                return glm::all(glm::lessThanEqual(glm::abs(lhs - rhs), glm::vec3(1e-5f)));
            };
            if (object.id() != state.identity.instance_root_id) {
                if (!near(a.position, b.position))
                    state.entries.push_back({baseline.id, kPrefabPositionProperty, "Position"});
                const glm::vec4 av{a.rotation.x, a.rotation.y, a.rotation.z, a.rotation.w};
                const glm::vec4 bv{b.rotation.x, b.rotation.y, b.rotation.z, b.rotation.w};
                if (std::min(glm::length(av - bv), glm::length(av + bv)) > 1e-5f)
                    state.entries.push_back({baseline.id, kPrefabRotationProperty, "Rotation"});
            }
            if (!near(a.scale, b.scale))
                state.entries.push_back({baseline.id, kPrefabScaleProperty, "Scale"});
        } else if (const auto* mesh = std::get_if<MeshRendererSnapshot>(&component); mesh && mesh->embedded_model) {
            const auto* current = object.component<MeshRendererComponent>();
            if (!current || !current->embedded_model()) continue;
            const auto& binding = *current->embedded_model();
            for (const auto& [slot, uuid] : binding.material_overrides) {
                const auto* expected = mesh->embedded_model->find_slot(slot);
                const auto* actual = binding.find_slot(slot);
                const bool orphan = !expected || !actual || expected->mesh != actual->mesh;
                state.entries.push_back({baseline.id,
                    prefab_component_override_id(ComponentPropertyId::MeshRendererMaterialReference),
                    orphan ? "Unmatched Slot" : "Material", slot, orphan});
            }
        }
    }
}
}
std::optional<PrefabOverrideState> inspect_prefab_overrides(const Scene& scene,const GameObjectId& root) {
    const auto* root_link=scene.prefab_instance_link(root);
    if(!root_link||!root_link->source_prefab)return std::nullopt;
    PrefabOverrideState s; s.baseline=root_link->source_prefab;s.generation=root_link->source_generation;
    s.identity.prefab_asset_uuid=root_link->prefab_asset_uuid;s.identity.instance_root_id=root;
    const bool generated = model_prefab_binding(*s.baseline) != nullptr;
    if (generated && root_link->generated_overrides) {
        for (const auto& id : root_link->generated_overrides->removed_nodes)
            s.entries.push_back({{id}, "structure.removed_node", "Removed Template Node", {}, false, true});
        for (const auto& id : root_link->generated_overrides->removed_mesh_renderers)
            s.entries.push_back({{id}, "structure.removed_mesh", "Removed Template MeshRenderer", {}, false, true});
    }
    std::unordered_map<std::string_view, const PrefabNodeData*> generated_nodes;
    if (generated)
        for (const auto& node : s.baseline->nodes) generated_nodes.emplace(node.id.value, &node);
    for(const auto& object:scene.game_objects()) { if(!object)continue;const auto* link=scene.prefab_instance_link(object->id());
        if(!link||link->instance_root_id!=root)continue;s.identity.nodes.push_back({link->prefab_node_id,object->id()});
        const auto* old = generated ? (generated_nodes.contains(link->prefab_node_id.value) ?
            generated_nodes.at(link->prefab_node_id.value) : nullptr) : find_node(*s.baseline,link->prefab_node_id.value);
        if (generated && link->orphan)
            s.entries.push_back({link->prefab_node_id, "structure.orphan", "Source Node Removed · Conflict", {}, true, true});
        if(!old)continue;
        if(object->name()!=old->name)s.entries.push_back({link->prefab_node_id,"game_object.name","Name"});
        if(object->active()!=old->active)s.entries.push_back({link->prefab_node_id,"game_object.active","Active"});
        if (generated) {
            append_model_prefab_overrides(s, *object, *old);
            if (const auto* renderer = scene.embedded_model_renderer(object->id()); renderer &&
                renderer->embedded_model()->generation != model_prefab_binding(*s.baseline)->generation)
                s.entries.push_back({link->prefab_node_id, "structure.orphan_mesh", "Source Renderer Removed · Conflict", {}, true, true});
            continue;
        }
        std::string error;auto captured=capture_subtree(scene,object->id(),&error);
        if(captured&&!components_equal(captured->root.components,old->components)) {
            for(const auto& c:old->components){const auto type=component_type(c);
                auto current=std::find_if(captured->root.components.begin(),captured->root.components.end(),[&](const auto& value){return component_type(value)==type;});
                if(current==captured->root.components.end())continue;
                if(same_component(*current,c))continue;
                if(type==ComponentType::Transform){if(object->id()==root)s.entries.push_back({link->prefab_node_id,"transform.local","Root Transform"});continue;}
                if(type==ComponentType::Camera){const auto&a=std::get<CameraSnapshot>(*current);const auto&b=std::get<CameraSnapshot>(c);if(a.field_of_view_degrees!=b.field_of_view_degrees)s.entries.push_back({link->prefab_node_id,prefab_component_override_id(ComponentPropertyId::CameraFieldOfViewDegrees),"Field of View"});if(a.near_plane!=b.near_plane)s.entries.push_back({link->prefab_node_id,prefab_component_override_id(ComponentPropertyId::CameraNearPlane),"Near Plane"});if(a.far_plane!=b.far_plane)s.entries.push_back({link->prefab_node_id,prefab_component_override_id(ComponentPropertyId::CameraFarPlane),"Far Plane"});}
                else if(type==ComponentType::DirectionalLight){const auto&a=std::get<DirectionalLightSnapshot>(*current);const auto&b=std::get<DirectionalLightSnapshot>(c);if(!glm::all(glm::equal(a.color,b.color)))s.entries.push_back({link->prefab_node_id,prefab_component_override_id(ComponentPropertyId::DirectionalLightColor),"Light Color"});if(a.intensity!=b.intensity)s.entries.push_back({link->prefab_node_id,prefab_component_override_id(ComponentPropertyId::DirectionalLightIntensity),"Light Intensity"});if(a.cast_shadows!=b.cast_shadows)s.entries.push_back({link->prefab_node_id,prefab_component_override_id(ComponentPropertyId::DirectionalLightCastShadows),"Cast Shadows"});if(a.shadow_strength!=b.shadow_strength)s.entries.push_back({link->prefab_node_id,prefab_component_override_id(ComponentPropertyId::DirectionalLightShadowStrength),"Shadow Strength"});if(a.shadow_bias!=b.shadow_bias)s.entries.push_back({link->prefab_node_id,prefab_component_override_id(ComponentPropertyId::DirectionalLightShadowBias),"Shadow Bias"});if(a.shadow_normal_bias!=b.shadow_normal_bias)s.entries.push_back({link->prefab_node_id,prefab_component_override_id(ComponentPropertyId::DirectionalLightShadowNormalBias),"Shadow Normal Bias"});if(a.shadow_distance!=b.shadow_distance)s.entries.push_back({link->prefab_node_id,prefab_component_override_id(ComponentPropertyId::DirectionalLightShadowDistance),"Shadow Distance"});if(a.shadow_resolution!=b.shadow_resolution)s.entries.push_back({link->prefab_node_id,prefab_component_override_id(ComponentPropertyId::DirectionalLightShadowResolution),"Shadow Resolution"});}
                else if (type == ComponentType::PointLight || type == ComponentType::SpotLight) {
                    const bool point = type == ComponentType::PointLight;
                    const auto a = point ? std::get<PointLightSnapshot>(*current).data : PointLightData{
                        std::get<SpotLightSnapshot>(*current).data.color, std::get<SpotLightSnapshot>(*current).data.intensity,
                        std::get<SpotLightSnapshot>(*current).data.range,std::get<SpotLightSnapshot>(*current).data.shadow};
                    const auto b = point ? std::get<PointLightSnapshot>(c).data : PointLightData{
                        std::get<SpotLightSnapshot>(c).data.color, std::get<SpotLightSnapshot>(c).data.intensity,
                        std::get<SpotLightSnapshot>(c).data.range,std::get<SpotLightSnapshot>(c).data.shadow};
                    if (a.color != b.color) s.entries.push_back({link->prefab_node_id,
                        prefab_component_override_id(point ? ComponentPropertyId::PointLightColor : ComponentPropertyId::SpotLightColor), "Light Color"});
                    if (a.intensity != b.intensity) s.entries.push_back({link->prefab_node_id,
                        prefab_component_override_id(point ? ComponentPropertyId::PointLightIntensity : ComponentPropertyId::SpotLightIntensity), "Light Intensity"});
                    if (a.range != b.range) s.entries.push_back({link->prefab_node_id,
                        prefab_component_override_id(point ? ComponentPropertyId::PointLightRange : ComponentPropertyId::SpotLightRange), "Light Range"});
                    const auto entry=[&](bool differs,ComponentPropertyId p,ComponentPropertyId cone,const char* label){
                        if(differs)s.entries.push_back({link->prefab_node_id,prefab_component_override_id(point?p:cone),label});
                    };
                    entry(a.shadow.cast_shadows!=b.shadow.cast_shadows,ComponentPropertyId::PointLightCastShadows,ComponentPropertyId::SpotLightCastShadows,"Cast Shadows");
                    entry(a.shadow.strength!=b.shadow.strength,ComponentPropertyId::PointLightShadowStrength,ComponentPropertyId::SpotLightShadowStrength,"Shadow Strength");
                    entry(a.shadow.depth_bias!=b.shadow.depth_bias,ComponentPropertyId::PointLightShadowBias,ComponentPropertyId::SpotLightShadowBias,"Shadow Bias");
                    entry(a.shadow.normal_bias!=b.shadow.normal_bias,ComponentPropertyId::PointLightShadowNormalBias,ComponentPropertyId::SpotLightShadowNormalBias,"Shadow Normal Bias");
                    entry(a.shadow.resolution!=b.shadow.resolution,ComponentPropertyId::PointLightShadowResolution,ComponentPropertyId::SpotLightShadowResolution,"Shadow Resolution");
                    if (!point) {
                        const auto& ca = std::get<SpotLightSnapshot>(*current).data;
                        const auto& cb = std::get<SpotLightSnapshot>(c).data;
                        if (ca.inner_spot_angle != cb.inner_spot_angle || ca.outer_spot_angle != cb.outer_spot_angle)
                            s.entries.push_back({link->prefab_node_id, prefab_component_override_id(ComponentPropertyId::SpotLightAngles), "Spot Angles"});
                    }
                }
                else if(type==ComponentType::Model){
                    const auto& a=std::get<ModelSnapshot>(*current);const auto& b=std::get<ModelSnapshot>(c);
                    if(a.model_ref.uuid!=b.model_ref.uuid)s.entries.push_back({link->prefab_node_id,prefab_component_override_id(ComponentPropertyId::ModelReference),"ModelRef"});
                    if(a.material_overrides!=b.material_overrides)s.entries.push_back({link->prefab_node_id,prefab_component_override_id(ComponentPropertyId::ModelMaterialReference),"Model Materials"});
                }
                else if(type==ComponentType::MeshRenderer){const auto&a=std::get<MeshRendererSnapshot>(*current);const auto&b=std::get<MeshRendererSnapshot>(c);if(a.mesh_ref.uuid!=b.mesh_ref.uuid)s.entries.push_back({link->prefab_node_id,prefab_component_override_id(ComponentPropertyId::MeshRendererMeshReference),"MeshRef"});if(a.material_ref.uuid!=b.material_ref.uuid)s.entries.push_back({link->prefab_node_id,prefab_component_override_id(ComponentPropertyId::MeshRendererMaterialReference),"MaterialRef"});}
                else if(type==ComponentType::Behavior) append_behavior_overrides(s, link->prefab_node_id, std::get<BehaviorSnapshot>(*current), std::get<BehaviorSnapshot>(c));
            }
        }
    }
    return s;
}
std::optional<GameObjectSubtreeSnapshot> build_revert_all_prefab_snapshot(
    const Scene& scene,const PrefabOverrideState& state,std::string* error) {
    if (model_prefab_binding(*state.baseline)) {
        if (error) *error = "Revert Model Prefab fields individually";
        return std::nullopt;
    }
    if (!state.baseline->nested_models.empty()) {
        if (error) *error = "Revert All is unavailable on an outer Prefab with model occurrences";
        return std::nullopt;
    }
    auto snapshot=capture_subtree(scene,state.identity.instance_root_id,error);if(!snapshot)return std::nullopt;
    std::unordered_map<std::string,GameObjectId> ids;for(const auto& n:state.identity.nodes)ids[n.prefab_node_id.value]=n.game_object_id;
    std::function<void(GameObjectSubtreeNodeSnapshot&)> apply=[&](auto& target){
        const auto found=std::find_if(state.identity.nodes.begin(),state.identity.nodes.end(),[&](const auto& n){return n.game_object_id==target.id;});
        if(found==state.identity.nodes.end())return;const auto* source=find_node(*state.baseline,found->prefab_node_id.value);if(!source)return;
        target.name=source->name;target.active=source->active;target.components=source->components;
        for(auto& child:target.children)apply(child);
    };apply(snapshot->root);return snapshot;
}
} // namespace sentwin::scene
