#include "PrefabAssetSerializer.h"
#include "../../scene/ModelMaterialOverridesJson.h"
#include "../../scene/UICanvasSerialization.h"
#include "../../scene/UIInputFieldSerialization.h"
#include "PrefabAssetIdentity.h"

#include <nlohmann/json.hpp>
#include "../../scene/LocalLightSerialization.h"

#include <chrono>
#include <fstream>
#include <type_traits>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#endif

namespace sentwin::assets {
namespace {
using Json = nlohmann::json;
using namespace sentwin::scene;

bool fail(std::string* error, const std::string& message) {
    if (error) *error = message;
    return false;
}

Json vec2(const glm::vec2& v) { return Json::array({v.x, v.y}); }
Json vec3(const glm::vec3& v) { return Json::array({v.x, v.y, v.z}); }

glm::vec2 read_vec2(const Json& v) {
    if (!v.is_array() || v.size() != 2) throw std::runtime_error("Expected vec2");
    return {v.at(0).get<float>(), v.at(1).get<float>()};
}
glm::vec3 read_vec3(const Json& v) {
    if (!v.is_array() || v.size() != 3) throw std::runtime_error("Expected vec3");
    return {v.at(0).get<float>(), v.at(1).get<float>(), v.at(2).get<float>()};
}
glm::quat read_quat(const Json& v) {
    if (!v.is_array() || v.size() != 4) throw std::runtime_error("Expected quaternion");
    return {v.at(0).get<float>(), v.at(1).get<float>(),
        v.at(2).get<float>(), v.at(3).get<float>()};
}

Json property_json(const SerializedBehaviorProperty& p) {
    Json result{{"id", p.property_id}};
    std::visit([&](const auto& value) {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, bool>) {
            result["type"] = "bool"; result["value"] = value;
        } else if constexpr (std::is_same_v<T, std::int32_t>) {
            result["type"] = "int32"; result["value"] = value;
        } else if constexpr (std::is_same_v<T, float>) {
            result["type"] = "float"; result["value"] = value;
        } else if constexpr (std::is_same_v<T, glm::vec2>) {
            result["type"] = "vec2"; result["value"] = vec2(value);
        } else if constexpr (std::is_same_v<T, glm::vec3>) {
            result["type"] = "vec3"; result["value"] = vec3(value);
        } else if constexpr (std::is_same_v<T, std::string>) {
            result["type"] = "string"; result["value"] = value;
        } else if constexpr (std::is_same_v<T, GameObjectId>) {
            result["type"] = "game_object_id"; result["value"] = value.value();
        } else {
            result["type"] = "asset_uuid"; result["value"] = value.value;
        }
    }, p.value);
    return result;
}

SerializedBehaviorProperty read_property(const Json& source) {
    SerializedBehaviorProperty result;
    result.property_id = source.at("id").get<std::string>();
    const std::string type = source.at("type").get<std::string>();
    const auto& value = source.at("value");
    if (type == "bool") result.value = value.get<bool>();
    else if (type == "int32") result.value = value.get<std::int32_t>();
    else if (type == "float") result.value = value.get<float>();
    else if (type == "vec2") result.value = read_vec2(value);
    else if (type == "vec3") result.value = read_vec3(value);
    else if (type == "string") result.value = value.get<std::string>();
    else if (type == "game_object_id")
        result.value = GameObjectId::from_string(value.get<std::string>());
    else if (type == "asset_uuid")
        result.value = BehaviorAssetUuid{value.get<std::string>()};
    else throw std::runtime_error("Unknown Behavior property value type");
    return result;
}

Json properties_json(const std::vector<SerializedBehaviorProperty>& values) {
    Json result = Json::array();
    for (const auto& value : values) result.push_back(property_json(value));
    return result;
}

std::vector<SerializedBehaviorProperty> read_properties(const Json& values) {
    if (!values.is_array()) throw std::runtime_error("Properties must be an array");
    std::vector<SerializedBehaviorProperty> result;
    result.reserve(values.size());
    for (const auto& value : values) result.push_back(read_property(value));
    return result;
}

Json component_json(const ComponentSnapshot& snapshot) {
    return std::visit([](const auto& value) -> Json {
        using T = std::decay_t<decltype(value)>;
        Json item{{"version", value.version}};
        if constexpr (std::is_same_v<T, TransformSnapshot>) {
            item["type"] = "Transform";
            item["position"] = vec3(value.local.position);
            item["rotation_xyzw"] = Json::array({value.local.rotation.x,
                value.local.rotation.y, value.local.rotation.z,
                value.local.rotation.w});
            item["scale"] = vec3(value.local.scale);
        } else if constexpr (std::is_same_v<T, MeshRendererSnapshot>) {
            item["type"] = "MeshRenderer";
            item["mesh_uuid"] = value.mesh_ref.uuid;
            item["material_uuid"] = value.material_ref.uuid;
            item["material"] = {{"base_color", vec3(value.material.base_color)},
                {"metallic", value.material.metallic},
                {"roughness", value.material.roughness},
                {"texture_slot", value.material.texture_slot}};
        } else if constexpr (std::is_same_v<T, ModelSnapshot>) {
            item["type"] = "Model"; item["model_uuid"] = value.model_ref.uuid;
            item["material_overrides"]=model_material_overrides_json(value.material_overrides);
        } else if constexpr (std::is_same_v<T, CameraSnapshot>) {
            item["type"] = "Camera";
            item["field_of_view_degrees"] = value.field_of_view_degrees;
            item["near_plane"] = value.near_plane;
            item["far_plane"] = value.far_plane;
        } else if constexpr (std::is_same_v<T, DirectionalLightSnapshot>) {
            item["type"] = "DirectionalLight";
            item["color"] = vec3(value.color);
            item["intensity"] = value.intensity;
            item["cast_shadows"] = value.cast_shadows;
            item["shadow_strength"] = value.shadow_strength;
            item["shadow_bias"] = value.shadow_bias;
            item["shadow_normal_bias"] = value.shadow_normal_bias;
            item["shadow_distance"] = value.shadow_distance;
            item["shadow_resolution"] = value.shadow_resolution;
        } else if constexpr (std::is_same_v<T, PointLightSnapshot> || std::is_same_v<T, SpotLightSnapshot>) {
            item = local_light_to_json(value.data);
            item["version"] = value.version;
        } else if constexpr (std::is_same_v<T, BoxColliderSnapshot> ||
                             std::is_same_v<T, SphereColliderSnapshot>) {
            item["type"] = std::is_same_v<T, BoxColliderSnapshot>
                ? "BoxCollider" : "SphereCollider";
            item["enabled"] = value.common.enabled;
            item["center"] = vec3(value.common.center);
            item["is_trigger"] = value.common.is_trigger;
            item["layer"] = value.common.layer;
            item["contact_enabled"] = value.common.contact_enabled;
            item["friction"] = value.common.friction;
            item["restitution"] = value.common.restitution;
            if constexpr (std::is_same_v<T, BoxColliderSnapshot>)
                item["size"] = vec3(value.size);
            else
                item["radius"] = value.radius;
        } else if constexpr (std::is_same_v<T, UIRectSnapshot>) {
            const auto vec = [](sentwin::runtime::ui::UiVec2 v) {
                return Json::array({v.x, v.y});
            };
            item["type"] = "UIRect";
            item["data_version"] = value.data_version;
            item["enabled"] = value.data.enabled;
            item["anchor_min"] = vec(value.data.anchor_min);
            item["anchor_max"] = vec(value.data.anchor_max);
            item["pivot"] = vec(value.data.pivot);
            item["anchored_position"] = vec(value.data.anchored_position);
            item["size_delta"] = vec(value.data.size_delta);
            item["minimum_size"] = vec(value.data.minimum_size);
            item["rotation_degrees"] = value.data.rotation_degrees;
        } else if constexpr (std::is_same_v<T, UIImageSnapshot>) {
            item["type"] = "UIImage";
            item["data_version"] = value.data_version;
            item["enabled"] = value.data.enabled;
            item["color"] = Json::array({value.data.color.r, value.data.color.g,
                value.data.color.b, value.data.color.a});
            item["opacity"] = value.data.opacity;
            item["texture_uuid"] = value.data.texture_ref.uuid;
            item["maintain_aspect"] = value.data.maintain_aspect;
            item["raycast_target"] = value.data.raycast_target;
        } else if constexpr (std::is_same_v<T, UITextSnapshot>) {
            item["type"] = "UIText";
            item["data_version"] = value.data_version;
            item["enabled"] = value.data.enabled;
            item["text"] = value.data.utf8_text;
            item["font_uuid"] = value.data.font_ref.uuid;
            item["font_size"] = value.data.font_size;
            item["color"] = Json::array({value.data.color.r, value.data.color.g,
                value.data.color.b, value.data.color.a});
            item["horizontal_align"] = static_cast<int>(value.data.horizontal_align);
            item["vertical_align"] = static_cast<int>(value.data.vertical_align);
            item["wrap"] = value.data.wrap;
            item["clip"] = value.data.clip;
            item["raycast_target"] = value.data.raycast_target;
        } else if constexpr (std::is_same_v<T, UIInputFieldSnapshot>) {
            item = input_field_to_json(value.data);
            item["version"] = value.version;
        } else if constexpr (std::is_same_v<T, UIButtonSnapshot>) {
            item["type"] = "UIButton";
            item["data_version"] = value.data_version;
            item["enabled"] = value.data.enabled;
            item["interactable"] = value.data.interactable;
            item["target_graphic_id"] = value.data.target_graphic_id.value();
            item["state_colors"] = Json::array();
            for (const auto& c : value.data.state_colors)
                item["state_colors"].push_back(Json::array({c.r, c.g, c.b, c.a}));
        } else if constexpr (std::is_same_v<T, UICanvasSnapshot>) {
            item["type"] = "UICanvas";
            item["data_version"] = UICanvasComponent::kDataVersion;
            item["enabled"] = value.data.enabled;
            item["reference_resolution"] = Json::array({
                value.data.reference_resolution.x, value.data.reference_resolution.y});
            item["scale_mode"] = value.data.scale_mode ==
                sentwin::runtime::ui::UiCanvasScaleMode::ConstantPixelSize
                ? "ConstantPixelSize" : "ScaleWithScreenSize";
            item["match_width_or_height"] = value.data.match_width_or_height;
            item["sort_order"] = value.data.sort_order;
            write_canvas_world_fields(item, value.data);
        } else if constexpr (std::is_same_v<T, RigidbodySnapshot>) {
            item["type"] = "Rigidbody";
            item["motion_type"] = value.motion_type == RigidbodyMotionType::Kinematic
                ? "Kinematic" : "Dynamic";
            item["mass"] = value.mass;
            item["use_gravity"] = value.use_gravity;
            item["linear_damping"] = value.linear_damping;
            item["angular_damping"] = value.angular_damping;
            item["initial_linear_velocity"] = vec3(value.initial_linear_velocity);
            item["initial_angular_velocity"] = vec3(value.initial_angular_velocity);
            item["freeze_rotation"] = value.freeze_rotation;
            item["allow_sleep"] = value.allow_sleep;
            item["interpolation"] = value.interpolation == RigidbodyInterpolation::Interpolate
                ? "Interpolate" : "None";
            item["collision_detection"] = value.collision_detection == RigidbodyCollisionDetection::Continuous
                ? "Continuous" : "Discrete";
            item["max_linear_velocity"] = value.max_linear_velocity;
            item["max_angular_velocity"] = value.max_angular_velocity;
            item["enabled"] = value.enabled;
        } else if constexpr (std::is_same_v<T, BehaviorSnapshot>) {
            item["type"] = "Behavior";
            item["behavior_type_id"] = value.behavior_type_id.value;
            item["enabled"] = value.enabled;
            item["execution_order"] = value.execution_order;
            item["properties"] = properties_json(value.serialized_properties);
        } else if constexpr (std::is_same_v<T, ScriptSnapshot>) {
            item["type"] = "Script";
            item["script_asset_uuid"] = value.script_asset_uuid;
            item["script_type_id"] = value.script_type_id;
            item["enabled"] = value.enabled;
            item["properties"] = properties_json(value.serialized_properties);
        }
        return item;
    }, snapshot);
}

ComponentSnapshot read_component(const Json& source) {
    const std::string type = source.at("type").get<std::string>();
    const auto version = source.at("version").get<std::uint32_t>();
    if (type == "Transform") {
        TransformSnapshot value;
        value.version = version;
        value.local.position = read_vec3(source.at("position"));
        const auto& rotation = source.at("rotation_xyzw");
        if (!rotation.is_array() || rotation.size() != 4)
            throw std::runtime_error("Expected rotation_xyzw quaternion");
        value.local.rotation = glm::quat(rotation.at(3).get<float>(),
            rotation.at(0).get<float>(), rotation.at(1).get<float>(),
            rotation.at(2).get<float>());
        value.local.scale = read_vec3(source.at("scale"));
        return value;
    }
    if (type == "MeshRenderer") {
        MeshRendererSnapshot value;
        value.version = version;
        value.mesh_ref.uuid = source.at("mesh_uuid").get<std::string>();
        value.material_ref.uuid = source.at("material_uuid").get<std::string>();
        const auto& material = source.at("material");
        value.material.base_color = read_vec3(material.at("base_color"));
        value.material.metallic = material.at("metallic").get<float>();
        value.material.roughness = material.at("roughness").get<float>();
        value.material.texture_slot = material.at("texture_slot").get<std::string>();
        return value;
    }
    if (type == "Model") {
        ModelSnapshot value;
        value.version = version;
        value.model_ref.uuid = source.at("model_uuid").get<std::string>();
        value.material_overrides=read_model_material_overrides(source);
        return value;
    }
    if (type == "Camera") {
        CameraSnapshot value;
        value.version = version;
        value.field_of_view_degrees = source.at("field_of_view_degrees").get<float>();
        value.near_plane = source.at("near_plane").get<float>();
        value.far_plane = source.at("far_plane").get<float>();
        return value;
    }
    if (type == "DirectionalLight") {
        DirectionalLightSnapshot value;
        value.version = version;
        value.color = read_vec3(source.at("color"));
        value.intensity = source.at("intensity").get<float>();
        value.cast_shadows = source.at("cast_shadows").get<bool>();
        value.shadow_strength = source.at("shadow_strength").get<float>();
        value.shadow_bias = source.at("shadow_bias").get<float>();
        value.shadow_normal_bias = source.at("shadow_normal_bias").get<float>();
        value.shadow_distance = source.at("shadow_distance").get<float>();
        value.shadow_resolution = source.at("shadow_resolution").get<std::uint32_t>();
        return value;
    }
    if (type == "PointLight")
        return PointLightSnapshot{local_light_from_json<PointLightData>(source), version};
    if (type == "SpotLight")
        return SpotLightSnapshot{local_light_from_json<SpotLightData>(source), version};
    if (type == "BoxCollider" || type == "SphereCollider") {
        ColliderSnapshotCommon common;
        common.enabled = source.at("enabled").get<bool>();
        common.center = read_vec3(source.at("center"));
        common.is_trigger = source.at("is_trigger").get<bool>();
        common.layer = source.at("layer").get<std::uint32_t>();
        common.contact_enabled = source.at("contact_enabled").get<bool>();
        common.friction = source.value("friction", 0.2f);
        common.restitution = source.value("restitution", 0.0f);
        if (type == "BoxCollider")
            return BoxColliderSnapshot{common, read_vec3(source.at("size")), version};
        return SphereColliderSnapshot{common, source.at("radius").get<float>(), version};
    }
    if (type == "UIImage") {
        UIImageSnapshot value;
        value.version = version;
        value.data_version = source.value("data_version", UIImageComponent::kDataVersion);
        value.data.enabled = source.value("enabled", true);
        const auto& color = source.at("color");
        if (!color.is_array() || color.size() != 4)
            throw std::runtime_error("Invalid UI Image color");
        value.data.color = {color.at(0).get<float>(), color.at(1).get<float>(),
            color.at(2).get<float>(), color.at(3).get<float>()};
        value.data.opacity = source.value("opacity", 1.0f);
        value.data.texture_ref.uuid = source.value(
            "texture_uuid", std::string{});
        value.data.maintain_aspect = source.value("maintain_aspect", true);
        value.data.raycast_target = source.value("raycast_target", true);
        return value;
    }
    if (type == "UIText") {
        UITextSnapshot value;
        value.version = version;
        value.data_version = source.value("data_version", UITextComponent::kDataVersion);
        value.data.enabled = source.value("enabled", true);
        value.data.utf8_text = source.value("text", std::string{});
        value.data.font_ref.uuid = source.value("font_uuid", std::string{});
        value.data.font_size = source.value("font_size", 24.0f);
        const auto& color = source.at("color");
        if (!color.is_array() || color.size() != 4)
            throw std::runtime_error("Invalid UI Text color");
        value.data.color = {color.at(0).get<float>(), color.at(1).get<float>(),
            color.at(2).get<float>(), color.at(3).get<float>()};
        value.data.horizontal_align = static_cast<sentwin::runtime::ui::UiTextHorizontalAlign>(
            source.value("horizontal_align", 0));
        value.data.vertical_align = static_cast<sentwin::runtime::ui::UiTextVerticalAlign>(
            source.value("vertical_align", 0));
        value.data.wrap = source.value("wrap", true);
        value.data.clip = source.value("clip", true);
        value.data.raycast_target = source.value("raycast_target", false);
        return value;
    }
    if (type == "UIInputField") {
        UIInputFieldSnapshot value;
        value.version = source.value("version", kComponentSnapshotVersion);
        value.data = input_field_from_json(source);
        return value;
    }
    if (type == "UIButton") {
        UIButtonSnapshot value;
        value.version = version;
        value.data_version = source.value("data_version", UIButtonComponent::kDataVersion);
        value.data.enabled = source.value("enabled", true);
        value.data.interactable = source.value("interactable", true);
        value.data.target_graphic_id = GameObjectId::from_string(
            source.value("target_graphic_id", std::string{}));
        const auto& colors = source.at("state_colors");
        if (!colors.is_array() || colors.size() != 4)
            throw std::runtime_error("Invalid UI Button colors");
        for (std::size_t i = 0; i < 4; ++i) {
            const auto& c = colors.at(i);
            if (!c.is_array() || c.size() != 4)
                throw std::runtime_error("Invalid UI Button color");
            value.data.state_colors[i] = {c.at(0).get<float>(), c.at(1).get<float>(),
                c.at(2).get<float>(), c.at(3).get<float>()};
        }
        return value;
    }
    if (type == "UIRect") {
        UIRectSnapshot value;
        value.version = version;
        value.data_version = source.value("data_version", UIRectComponent::kDataVersion);
        const auto vec = [&](const char* key, sentwin::runtime::ui::UiVec2 fallback) {
            if (!source.contains(key)) return fallback;
            const auto& item = source.at(key);
            if (!item.is_array() || item.size() != 2)
                throw std::runtime_error("Invalid UI Rect vector");
            return sentwin::runtime::ui::UiVec2{item.at(0).get<float>(), item.at(1).get<float>()};
        };
        value.data.enabled = source.value("enabled", true);
        value.data.anchor_min = vec("anchor_min", value.data.anchor_min);
        value.data.anchor_max = vec("anchor_max", value.data.anchor_max);
        value.data.pivot = vec("pivot", value.data.pivot);
        value.data.anchored_position = vec("anchored_position", value.data.anchored_position);
        value.data.size_delta = vec("size_delta", value.data.size_delta);
        value.data.minimum_size = vec("minimum_size", value.data.minimum_size);
        value.data.rotation_degrees = source.value("rotation_degrees", 0.0f);
        return value;
    }
    if (type == "UICanvas") {
        UICanvasSnapshot value;
        value.version = version;
        value.data_version = source.value("data_version", 1u);
        value.data.enabled = source.value("enabled", true);
        const auto& resolution = source.at("reference_resolution");
        if (!resolution.is_array() || resolution.size() != 2)
            throw std::runtime_error("Invalid UI Canvas reference_resolution");
        value.data.reference_resolution = {
            resolution.at(0).get<float>(), resolution.at(1).get<float>()};
        const auto scale = source.value("scale_mode", std::string{"ScaleWithScreenSize"});
        if (scale == "ConstantPixelSize")
            value.data.scale_mode = sentwin::runtime::ui::UiCanvasScaleMode::ConstantPixelSize;
        else if (scale == "ScaleWithScreenSize")
            value.data.scale_mode = sentwin::runtime::ui::UiCanvasScaleMode::ScaleWithScreenSize;
        else throw std::runtime_error("Invalid UI Canvas scale_mode");
        value.data.match_width_or_height = source.value("match_width_or_height", 0.5f);
        value.data.sort_order = source.value("sort_order", 0);
        if (!read_canvas_world_fields(source, value.data_version, value.data))
            throw std::runtime_error("Invalid UI Canvas world settings or version");
        value.data_version = UICanvasComponent::kDataVersion;
        return value;
    }
    if (type == "Rigidbody") {
        RigidbodySnapshot value;
        value.version = version;
        const std::string motion = source.at("motion_type").get<std::string>();
        if (motion == "Dynamic") value.motion_type = RigidbodyMotionType::Dynamic;
        else if (motion == "Kinematic") value.motion_type = RigidbodyMotionType::Kinematic;
        else throw std::runtime_error("Invalid Rigidbody motion_type");
        value.mass = source.at("mass").get<float>();
        value.use_gravity = source.at("use_gravity").get<bool>();
        value.linear_damping = source.at("linear_damping").get<float>();
        value.angular_damping = source.at("angular_damping").get<float>();
        value.initial_linear_velocity = read_vec3(source.at("initial_linear_velocity"));
        value.initial_angular_velocity = read_vec3(source.at("initial_angular_velocity"));
        value.freeze_rotation = source.at("freeze_rotation").get<bool>();
        value.allow_sleep = source.value("allow_sleep", true);
        const std::string interpolation = source.value("interpolation", "None");
        if (interpolation == "None") value.interpolation = RigidbodyInterpolation::None;
        else if (interpolation == "Interpolate") value.interpolation = RigidbodyInterpolation::Interpolate;
        else throw std::runtime_error("Invalid Rigidbody interpolation");
        const std::string collision = source.value("collision_detection", "Discrete");
        if (collision == "Discrete") value.collision_detection = RigidbodyCollisionDetection::Discrete;
        else if (collision == "Continuous") value.collision_detection = RigidbodyCollisionDetection::Continuous;
        else throw std::runtime_error("Invalid Rigidbody collision_detection");
        value.max_linear_velocity = source.value("max_linear_velocity", 500.0f);
        value.max_angular_velocity = source.value("max_angular_velocity", 47.12389f);
        value.enabled = source.at("enabled").get<bool>();
        return value;
    }
    if (type == "Behavior") {
        BehaviorSnapshot value;
        value.version = version;
        value.behavior_type_id = {source.at("behavior_type_id").get<std::string>()};
        value.enabled = source.at("enabled").get<bool>();
        value.execution_order = source.at("execution_order").get<std::int32_t>();
        value.serialized_properties = read_properties(source.at("properties"));
        return value;
    }
    if (type == "Script") {
        ScriptSnapshot value;
        value.version = version;
        value.script_asset_uuid = source.at("script_asset_uuid").get<std::string>();
        value.script_type_id = source.at("script_type_id").get<std::string>();
        value.enabled = source.at("enabled").get<bool>();
        value.serialized_properties = read_properties(source.at("properties"));
        return value;
    }
    throw std::runtime_error("Unknown Prefab Component type: " + type);
}

Json document_json(const PrefabData& data) {
    Json root{{"asset_type", "Prefab"},
        {"format_version", data.version},
        {"asset_uuid", data.asset_uuid.uuid},
        {"root_node_id", data.root_node_id.value},
        {"nodes", Json::array()},
        {"object_references", Json::array()}};
    for (const auto& node : data.nodes) {
        Json components = Json::array();
        for (const auto& component : node.components)
            components.push_back(component_json(component));
        root["nodes"].push_back({{"id", node.id.value},
            {"parent_id", node.parent_id.value},
            {"sibling_index", node.sibling_index},
            {"name", node.name}, {"active", node.active}, {"layer", node.layer},
            {"components", std::move(components)}});
    }
    for (const auto& reference : data.object_references) {
        root["object_references"].push_back({
            {"owner_node_id", reference.owner_node_id.value},
            {"component_type", reference.component_type == ComponentType::Behavior
                ? "Behavior" : "Script"},
            {"property_id", reference.property_id},
            {"target_node_id", reference.target_node_id.value}});
    }
    return root;
}

PrefabData read_document(const Json& root) {
    if (!root.is_object() || (root.at("asset_type") != "Prefab" &&
            root.at("asset_type") != "SenTwin.Prefab" &&
            root.at("asset_type") != "\x4e\x65\x78\x75\x73.Prefab"))
        throw std::runtime_error("Not a Prefab document");
    PrefabData data;
    data.version = root.at("format_version").get<std::uint32_t>();
    data.asset_uuid.uuid = root.at("asset_uuid").get<std::string>();
    data.root_node_id.value = root.at("root_node_id").get<std::string>();
    for (const auto& source : root.at("nodes")) {
        PrefabNodeData node;
        node.id.value = source.at("id").get<std::string>();
        node.parent_id.value = source.at("parent_id").get<std::string>();
        node.sibling_index = source.at("sibling_index").get<std::size_t>();
        node.name = source.at("name").get<std::string>();
        node.active = source.at("active").get<bool>();
        const int layer = source.value("layer", 0);
        if (layer < 0 || layer > 31)
            throw std::runtime_error("Invalid Prefab GameObject layer");
        node.layer = static_cast<std::uint8_t>(layer);
        for (const auto& component : source.at("components"))
            node.components.push_back(read_component(component));
        data.nodes.push_back(std::move(node));
    }
    for (const auto& source : root.at("object_references")) {
        PrefabObjectReference reference;
        reference.owner_node_id.value = source.at("owner_node_id").get<std::string>();
        const std::string type = source.at("component_type").get<std::string>();
        if (type == "Behavior") reference.component_type = ComponentType::Behavior;
        else if (type == "Script") reference.component_type = ComponentType::Script;
        else throw std::runtime_error("Invalid Prefab reference component type");
        reference.property_id = source.at("property_id").get<std::string>();
        reference.target_node_id.value = source.at("target_node_id").get<std::string>();
        data.object_references.push_back(std::move(reference));
    }
    return data;
}

bool publish(const std::filesystem::path& temporary,
    const std::filesystem::path& destination, std::string* error) {
#ifdef _WIN32
    if (MoveFileExW(temporary.c_str(), destination.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    return fail(error, "Cannot atomically replace Prefab (Windows error " +
        std::to_string(GetLastError()) + ")");
#else
    std::error_code code;
    std::filesystem::rename(temporary, destination, code);
    return code ? fail(error, "Cannot atomically replace Prefab: " + code.message()) : true;
#endif
}

} // namespace

bool PrefabAssetSerializer::save(const PrefabData& data,
    const std::filesystem::path& path, std::string* error) {
    const auto valid = validate_prefab_data(data);
    if (!valid.success()) return fail(error, valid.diagnostic);
    if (path.extension() != kFileExtension && path.extension() != kLegacyFileExtension)
        return fail(error, "Prefab path must end with .prefab (legacy .nprefab is also accepted)");
    std::filesystem::path temporary;
    try {
        std::error_code code;
        if (std::filesystem::exists(path, code)) {
            std::string existing;
            PrefabData existing_data;
            if (!load(path, existing_data, error)) return false;
            existing = existing_data.asset_uuid.uuid;
            if (existing != data.asset_uuid.uuid)
                return fail(error, "Refusing to change an existing Prefab AssetUuid");
        }
        if (!path.parent_path().empty())
            std::filesystem::create_directories(path.parent_path());
        const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
        temporary = path;
#ifdef _WIN32
        temporary += L".tmp." + std::to_wstring(GetCurrentProcessId()) +
            L"." + std::to_wstring(nonce);
#else
        temporary += ".tmp.0." + std::to_string(nonce);
#endif
        const std::string bytes = document_json(data).dump(2, ' ', false,
            Json::error_handler_t::strict) + "\n";
        if (bytes.size() > 64ull * 1024 * 1024)
            return fail(error, "Prefab exceeds 64 MiB");
        {
            std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
            if (!output) return fail(error, "Cannot open temporary Prefab file");
            output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            output.flush();
            if (!output) {
                output.close();
                std::filesystem::remove(temporary, code);
                return fail(error, "Cannot write temporary Prefab file");
            }
        }
        if (!publish(temporary, path, error)) {
            std::filesystem::remove(temporary, code);
            return false;
        }
        return true;
    } catch (const std::exception& exception) {
        if (!temporary.empty()) {
            std::error_code cleanup_error;
            std::filesystem::remove(temporary, cleanup_error);
        }
        return fail(error, std::string("Prefab save failed: ") + exception.what());
    }
}

bool PrefabAssetSerializer::load(const std::filesystem::path& path,
    PrefabData& data, std::string* error) {
    try {
        if (path.extension() != kFileExtension && path.extension() != kLegacyFileExtension)
            return fail(error, "Prefab path must end with .prefab (legacy .nprefab is also accepted)");
        if (std::filesystem::file_size(path) > 64ull * 1024 * 1024)
            return fail(error, "Prefab exceeds 64 MiB");
        std::ifstream input(path, std::ios::binary);
        if (!input) return fail(error, "Cannot open Prefab file");
        Json document;
        input >> document;
        PrefabData candidate = read_document(document);
        const auto valid = validate_prefab_data(candidate);
        if (!valid.success()) return fail(error, valid.diagnostic);
        data = std::move(candidate);
        return true;
    } catch (const std::exception& exception) {
        return fail(error, std::string("Invalid Prefab file: ") + exception.what());
    }
}

bool PrefabAssetSerializer::serialize_to_utf8(const PrefabData& data,
    std::string& bytes, std::string* error) {
    const auto valid = validate_prefab_data(data);
    if (!valid.success()) return fail(error, valid.diagnostic);
    try { bytes = document_json(data).dump(-1, ' ', false, Json::error_handler_t::strict); return true; }
    catch (const std::exception& e) { return fail(error, e.what()); }
}

bool PrefabAssetSerializer::deserialize_from_utf8(std::string_view bytes,
    PrefabData& data, std::string* error) {
    try {
        PrefabData candidate = read_document(Json::parse(bytes));
        const auto valid = validate_prefab_data(candidate);
        if (!valid.success()) return fail(error, valid.diagnostic);
        data = std::move(candidate); return true;
    } catch (const std::exception& e) { return fail(error, e.what()); }
}

} // namespace sentwin::assets
