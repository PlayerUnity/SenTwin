#include "Scene.h"
#include "EmbeddedModelMeshJson.h"
#include "ModelAnimationPlaybackJson.h"
#include "../assets/model/SkeletonAsset.h"
#include "../assets/model/AnimationAsset.h"
#include "SceneAuthoringSnapshot.h"
#include "ModelMaterialOverridesJson.h"
#include "../core/FrameDiagnostics.h"

namespace fd = sentwin::core::diagnostics;
#include "ColliderComponent.h"
#include "RigidbodyComponent.h"
#include "UICanvasComponent.h"
#include "UICanvasSerialization.h"
#include "UIRectComponent.h"
#include "UIImageComponent.h"
#include "UITextComponent.h"
#include "UIButtonComponent.h"
#include "UIInputFieldSerialization.h"
#include "LocalLightSerialization.h"
#include "PointLightComponent.h"
#include "SpotLightComponent.h"

using sentwin::scene::PointLightComponent;
using sentwin::scene::SpotLightComponent;

#include "../editor/ComponentDescriptorRegistry.h"
#include "../assets/prefab/PrefabAssetSerializer.h"
#include "../assets/prefab/ModelPrefabVariant.h"
#include "PrefabInstanceSyncService.h"
#include "PrefabInstantiationService.h"

#include "../PrimitiveMeshFactory.h"
#include "../core/Log.h"

#include <glm/gtc/matrix_transform.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#endif

namespace {

// Copies configuration only; no pose, identity or ownership is duplicated in a
// component. Used by extraction and all cached publication paths for both kinds.
bool read_local_light_config(const GameObject& object, sentwin::scene::LocalLightKind kind,
    sentwin::scene::PointLightData& data, glm::vec2& angles, std::uint64_t* identity=nullptr) {
    using namespace sentwin::scene;
    if (kind == LocalLightKind::Point) {
        const auto* component = object.component<PointLightComponent>();
        if (!component) return false;
        data = component->data();
        if(identity)*identity=component->instance_identity();
        angles = {20,30};
        return true;
    }
    if (kind == LocalLightKind::Spot) {
        const auto* component = object.component<SpotLightComponent>();
        if (!component) return false;
        const auto& spot = component->data();
        data = {spot.color, spot.intensity, spot.range, spot.shadow};
        if(identity)*identity=component->instance_identity();
        angles = {spot.inner_spot_angle, spot.outer_spot_angle};
        return true;
    }
    return false;
}

bool publish_scene_file_atomically(
    const std::filesystem::path& temporary,
    const std::filesystem::path& destination,
    std::string& error) {
#ifdef _WIN32
    if (MoveFileExW(
            temporary.c_str(), destination.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return true;
    error = "cannot atomically replace Scene file (Windows error " +
        std::to_string(GetLastError()) + ")";
    return false;
#else
    std::error_code code;
    std::filesystem::rename(temporary, destination, code);
    if (!code) return true;
    error = "cannot atomically replace Scene file: " + code.message();
    return false;
#endif
}

bool matrix_equal(const glm::mat4& left, const glm::mat4& right) {
    for (int column = 0; column < 4; ++column)
        for (int row = 0; row < 4; ++row)
            if (left[column][row] != right[column][row]) return false;
    return true;
}

bool matrix_nearly_equal(const glm::mat4& left, const glm::mat4& right) {
    // Camera/light render snapshots are decomposed to Transform and then
    // recomposed. Exact float equality makes an idle Scene appear modified
    // every frame, invalidating visibility for every imported ModelNode.
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            const float a = left[column][row];
            const float b = right[column][row];
            if (!std::isfinite(a) || !std::isfinite(b)) return false;
            const float scale = (std::max)({1.0f, std::abs(a), std::abs(b)});
            if (std::abs(a - b) > 1.0e-6f * scale) return false;
        }
    }
    return true;
}

nlohmann::json vec3_to_json(const glm::vec3& value) {
    return nlohmann::json::array({value.x, value.y, value.z});
}

glm::vec3 json_to_vec3(const nlohmann::json& value, const glm::vec3& fallback) {
    if (!value.is_array() || value.size() != 3) {
        return fallback;
    }

    return glm::vec3(
        value[0].get<float>(),
        value[1].get<float>(),
        value[2].get<float>());
}

nlohmann::json behavior_property_to_json(
    const sentwin::scene::SerializedBehaviorProperty& property) {
    nlohmann::json result{{"id", property.property_id}};
    std::visit([&](const auto& value) {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, bool>) {
            result["value_type"] = "bool"; result["value"] = value;
        } else if constexpr (std::is_same_v<T, std::int32_t>) {
            result["value_type"] = "int"; result["value"] = value;
        } else if constexpr (std::is_same_v<T, float>) {
            result["value_type"] = "float"; result["value"] = value;
        } else if constexpr (std::is_same_v<T, glm::vec2>) {
            result["value_type"] = "vec2";
            result["value"] = nlohmann::json::array({value.x, value.y});
        } else if constexpr (std::is_same_v<T, glm::vec3>) {
            result["value_type"] = "vec3"; result["value"] = vec3_to_json(value);
        } else if constexpr (std::is_same_v<T, glm::vec4>) {
            result["value_type"] = "vec4";
            result["value"] = nlohmann::json::array(
                {value.x, value.y, value.z, value.w});
        } else if constexpr (std::is_same_v<T, std::string>) {
            result["value_type"] = "string"; result["value"] = value;
        } else if constexpr (std::is_same_v<T, GameObjectId>) {
            result["value_type"] = "game_object_id";
            result["value"] = value.value();
        } else {
            result["value_type"] = "asset_uuid"; result["value"] = value.value;
        }
    }, property.value);
    return result;
}

std::optional<sentwin::scene::SerializedBehaviorProperty>
behavior_property_from_json(const nlohmann::json& source) {
    if (!source.is_object()) return std::nullopt;
    sentwin::scene::SerializedBehaviorProperty result;
    result.property_id = source.value("id", "");
    const std::string type = source.value("value_type", "");
    if (result.property_id.empty() || !source.contains("value"))
        return std::nullopt;
    const auto& value = source["value"];
    if (type == "bool" && value.is_boolean()) result.value = value.get<bool>();
    else if (type == "int" && value.is_number_integer())
        result.value = value.get<std::int32_t>();
    else if (type == "float" && value.is_number()) result.value = value.get<float>();
    else if (type == "vec2" && value.is_array() && value.size() == 2)
        result.value = glm::vec2(value[0].get<float>(), value[1].get<float>());
    else if (type == "vec3" && value.is_array() && value.size() == 3)
        result.value = json_to_vec3(value, {});
    else if (type == "vec4" && value.is_array() && value.size() == 4)
        result.value = glm::vec4(value[0].get<float>(), value[1].get<float>(),
            value[2].get<float>(), value[3].get<float>());
    else if (type == "string" && value.is_string()) result.value = value.get<std::string>();
    else if (type == "game_object_id" && value.is_string())
        result.value = GameObjectId::from_string(value.get<std::string>());
    else if (type == "asset_uuid" && value.is_string())
        result.value = sentwin::scene::BehaviorAssetUuid{value.get<std::string>()};
    else return std::nullopt;
    return result;
}

} // namespace

void Scene::create_default_scene(VkPhysicalDevice physical_device, VkDevice device) {
    requires_save_migration_ = false;
    physical_device_ = physical_device;
    device_ = device;
    // Preserve the standalone Scene compatibility path used by tests and
    // tools. The Editor lifecycle initializes these stages explicitly.
    if (asset_manager_.project_context().project_root.empty())
        asset_manager_.init(project_context_);

    clear();
    game_camera_ = create_default_game_camera();
    directional_light_ = LightObject{};
    directional_light_.transform.set_euler_radians(
        glm::vec3(glm::radians(-45.0f), glm::radians(35.0f), 0.0f));
    attach_camera_game_object();
    attach_directional_light_game_object();
    GameObject& cube = create_primitive_object(PrimitiveMeshType::Cube);
    cube.set_name("Cube");
    cube.component<TransformComponent>()->local_transform().position =
        glm::vec3(-0.55f, 0.0f, 0.0f);
    cube.component<TransformComponent>()->local_transform().scale =
        glm::vec3(0.75f);
    GameObject& quad = create_primitive_object(PrimitiveMeshType::Quad);
    quad.set_name("Quad");
    quad.component<TransformComponent>()->local_transform().position =
        glm::vec3(0.75f, 0.0f, -0.2f);
    quad.component<TransformComponent>()->local_transform().scale =
        glm::vec3(0.55f);
    game_objects_.update_world_transforms();
    SENTWIN_INFO("Scene created with component-native primitive objects");
}

void Scene::initialize_asset_manager() {
    asset_manager_.begin_init(project_context_);
}

void Scene::initialize_asset_registry() {
    asset_manager_.initialize_asset_registry();
}

void Scene::initialize_artifact_registry() {
    asset_manager_.initialize_artifact_registry();
}

void Scene::create_empty_scene() {
    requires_save_migration_ = false;
    clear();
    display_settings_ = {sentwin::scene::ToneMapping::FilmicFit, 0.0f};
    display_settings_.environment.procedural_sky_lighting = true;
    game_camera_ = create_default_game_camera();
    directional_light_ = LightObject{};
    directional_light_.color = glm::vec3(1.0f);
    directional_light_.intensity = 2.0f;
    // Unity 6 Universal 3D's sun expressed in SenTwin's -Z-forward convention.
    directional_light_.transform.set_euler_radians(
        glm::vec3(glm::radians(-50.0f), glm::radians(30.0f), 0.0f));
    attach_camera_game_object();
    attach_directional_light_game_object();
    game_objects_.update_world_transforms();
    SENTWIN_INFO("Empty Scene created");
}

void Scene::cleanup() {
    clear();
    asset_manager_.cleanup();
    physical_device_ = VK_NULL_HANDLE;
    device_ = VK_NULL_HANDLE;
}

void Scene::update(float time) {
    if (runtime_updates_enabled_) {
        if (runtime_paused_) return;
        ++runtime_tick_count_;
        runtime_elapsed_seconds_ += time > 0.0f ? time : 0.0f;
    }
    tick_scene_state(time);
}

void Scene::tick_scene_state(float delta_time) {
    fd::Scope profile(fd::Stage::TransformBounds);
    (void)delta_time;
    std::erase_if(
        pending_parent_bindings_,
        [&](const auto& binding) {
            if (game_objects_.find(binding.child_id) == nullptr)
                return true;
            if (game_objects_.find(binding.parent_id) == nullptr)
                return false;
            return game_objects_.set_parent(
                binding.child_id,
                binding.parent_id,
                binding.keep_world_transform);
        });
    game_objects_.update_world_transforms();
    if (runtime_updates_enabled_) tick_model_animations(delta_time);
    bool render_data_changed = render_data_cache_dirty_;
    bool local_lights_changed = false;
    if (!render_data_cache_dirty_) {
        // Mirror the existing camera/mesh published-pose reconciliation for
        // lights, but patch values instead of invalidating all model proxies.
        for (auto& cached : render_data_cache_.local_lights) {
            const auto* object = game_objects_.find(cached.game_object_id);
            const auto* transform = object ? object->component<TransformComponent>() : nullptr;
            sentwin::scene::PointLightData light;
            glm::vec2 angles;
            std::uint64_t identity=0;
            if (!transform || !read_local_light_config(*object, cached.kind, light, angles,&identity)) {
                local_lights_changed = render_data_changed = true;
                continue;
            }
            const bool active = game_objects_.active_in_hierarchy(object->id());
            if (cached.active != active || cached.light != light || cached.spot_angles != angles || cached.component_identity!=identity ||
                !matrix_equal(cached.world_transform, transform->world_transform())) {
                cached.active = active;
                cached.light = light;
                cached.component_identity=identity;
                cached.spot_angles = angles;
                cached.world_transform = transform->world_transform();
                local_lights_changed = true;
            }
        }
        for (const SceneMeshRenderData& cached :
             render_data_cache_.mesh_renderers) {
            const GameObject* object = game_objects_.find(
                cached.game_object_id);
            const TransformComponent* transform = object
                ? object->component<TransformComponent>() : nullptr;
            if (!object ||
                game_objects_.active_in_hierarchy(object->id()) !=
                    cached.active ||
                (transform && !matrix_equal(
                    transform->world_transform(),
                    cached.world_transform))) {
                render_data_changed = true;
                break;
            }
        }
        const auto object_state_changed =
            [&](const GameObjectId& id,
                bool cached_active,
                const glm::mat4& cached_transform) {
                const GameObject* object = game_objects_.find(id);
                const TransformComponent* transform = object
                    ? object->component<TransformComponent>() : nullptr;
                return !object || !transform ||
                    game_objects_.active_in_hierarchy(object->id()) !=
                        cached_active ||
                    !matrix_nearly_equal(
                        transform->world_transform(),
                        cached_transform);
            };
        if (!render_data_changed)
            for (const auto& model : render_data_cache_.models) {
                if (!model.embedded_generation.empty() && !model.nodes.empty() &&
                    object_state_changed(model.game_object_id, model.active, model.nodes.front().transform)) {
                    render_data_changed = true;
                    break;
                }
            }
        if (!render_data_changed &&
            render_data_cache_.camera.game_object_id.valid()) {
            render_data_changed = object_state_changed(
                render_data_cache_.camera.game_object_id,
                render_data_cache_.camera.active,
                render_data_cache_.camera.transform.matrix());
        }
        if (!render_data_changed &&
            render_data_cache_.directional_light.game_object_id.valid()) {
            render_data_changed = object_state_changed(
                render_data_cache_.directional_light.game_object_id,
                render_data_cache_.directional_light.active,
                render_data_cache_.directional_light.transform.matrix());
        }
    }
    sync_camera_from_game_object();
    sync_directional_light_from_game_object();
    for (const std::unique_ptr<ModelInstance>& instance : model_instances_) {
        if (instance)
            render_data_changed |=
                sync_model_instance_from_game_object(*instance);
    }
    if (render_data_changed && !render_data_cache_dirty_)
        ++content_generation_;
    if (local_lights_changed) {
        render_data_cache_.local_lighting_generation = ++local_lighting_generation_;
        if (!render_data_changed) render_data_cache_.generation = ++content_generation_;
    }
    render_data_cache_dirty_ = render_data_changed;
}

GameObject& Scene::create_game_object(std::string name) {
    render_data_cache_dirty_ = true;
    ++content_generation_;
    return game_objects_.create(std::move(name));
}

std::string Scene::make_unique_duplicate_name(
    const std::string& source_name) const {
    return game_objects_.make_unique_duplicate_name(source_name);
}

std::string Scene::make_unique_game_object_name(
    const std::string& base_name) const {
    return make_unique_name(base_name);
}

GameObject& Scene::create_game_object_for_snapshot(
    std::string name, GameObjectId id, std::size_t insertion_index) {
    return game_objects_.create(
        std::move(name), std::move(id), insertion_index);
}

GameObject* Scene::restore_subtree_object(const std::string& name, const GameObjectId& id,
    const GameObjectId& parent_id, std::size_t sibling_index) {
    if (parent_id.valid() && !game_objects_.find(parent_id)) return nullptr;
    auto* object = game_objects_.restore(name, id, parent_id.valid() ? std::size_t(-1) : sibling_index);
    if (!object || !parent_id.valid()) return object;
    try {
        if (game_objects_.attach_restored_child(id, parent_id, sibling_index)) return object;
    } catch (...) {
        game_objects_.remove(id);
        throw;
    }
    game_objects_.remove(id);
    return nullptr;
}

bool Scene::set_game_object_parent_at(
    const GameObjectId& child_id, const GameObjectId& parent_id,
    std::size_t sibling_index) {
    return game_objects_.set_parent_at(child_id, parent_id, sibling_index);
}

std::optional<sentwin::scene::GameObjectHierarchyLocation>
Scene::game_object_hierarchy_location(const GameObjectId& id) const {
    return game_objects_.location_of(id);
}

std::optional<sentwin::scene::GameObjectReparentPlan>
Scene::plan_game_object_reparent(
    const sentwin::scene::GameObjectReparentRequest& request) const {
    return game_objects_.plan_reparent(request);
}

bool Scene::apply_game_object_reparent(
    const sentwin::scene::GameObjectReparentRequest& request,
    sentwin::scene::GameObjectReparentPlan* applied_plan) {
    return game_objects_.apply_reparent(request, applied_plan);
}

std::optional<sentwin::scene::GameObjectHierarchyLocation>
Scene::query_hierarchy_location(const GameObjectId& id) const {
    return game_objects_.location_of(id);
}

std::optional<sentwin::scene::GameObjectReparentPlan> Scene::can_reparent(
    const sentwin::scene::GameObjectReparentRequest& request) {
    if (!can_edit_model_prefab_hierarchy(request)) return std::nullopt;
    return game_objects_.can_reparent(request);
}

std::optional<sentwin::scene::GameObjectReparentPlan>
Scene::reparent_game_object(
    const sentwin::scene::GameObjectReparentRequest& request) {
    if (!can_edit_model_prefab_hierarchy(request)) return std::nullopt;
    sentwin::scene::GameObjectReparentPlan applied;
    if (!game_objects_.apply_reparent(request, &applied)) return std::nullopt;
    return applied;
}

bool Scene::restore_hierarchy_location(
    const GameObjectId& object_id,
    const sentwin::scene::GameObjectHierarchyLocation& location,
    bool keep_world_transform) {
    return reparent_game_object({
        object_id, location.parent_id, location.sibling_index,
        keep_world_transform}).has_value();
}

std::size_t Scene::game_object_index(const GameObjectId& id) const {
    return game_objects_.index_of(id);
}

void Scene::resolve_restored_asset_references(const GameObjectId& root_id) {
    GameObject* object = game_objects_.find(root_id);
    if (object == nullptr) return;
    if (auto* renderer = object->component<MeshRendererComponent>()) {
        if (renderer->embedded_model()) {
            resolve_embedded_material_bindings(root_id);
        } else {
            // Resolve persisted UUIDs against the current registries.
            renderer->mesh().asset = renderer->mesh().handle.valid()
                ? asset_manager_.mesh_asset(renderer->mesh().handle.uuid)
                : nullptr;
            const AssetHandle material_identity = renderer->material_ref().handle;
            renderer->material_ref().asset = material_identity.valid()
                ? asset_manager_.material_asset(material_identity.uuid)
                : nullptr;
            if (!renderer->material_ref().asset) {
                renderer->material_ref().asset = asset_manager_.default_material_asset();
                renderer->material_ref().handle = material_identity;
            } else {
                renderer->material() = renderer->material_ref().asset->material;
            }
            refresh_mesh_renderer_runtime_references(root_id);
            render_data_cache_dirty_ = true;
        }
    }
    for (const GameObjectId& child_id : object->children())
        resolve_restored_asset_references(child_id);
}

GameObjectSnapshot Scene::make_game_object_snapshot(
    GameObjectSnapshotKind kind,
    const GameObjectId& parent_id) const {
    GameObjectSnapshot snapshot;
    snapshot.id = GameObjectId::generate();
    snapshot.parent_id = parent_id;
    snapshot.insertion_index = game_objects_.size();
    snapshot.kind = kind;
    switch (kind) {
    case GameObjectSnapshotKind::Empty:
        snapshot.name = make_unique_name("GameObject");
        break;
    case GameObjectSnapshotKind::Primitive:
        snapshot.name = make_unique_name("Cube");
        snapshot.primitive = PrimitiveComponentSnapshot{};
        break;
    case GameObjectSnapshotKind::Camera:
        snapshot.name = make_unique_name("Camera");
        snapshot.transform.position = glm::vec3(0.0f, 0.0f, 3.0f);
        snapshot.camera = CameraComponentSnapshot{};
        break;
    case GameObjectSnapshotKind::PointLight:
        snapshot.name = make_unique_name("Point Light");
        snapshot.point_light = sentwin::scene::PointLightData{};
        break;
    case GameObjectSnapshotKind::SpotLight:
        snapshot.name = make_unique_name("Spot Light");
        snapshot.spot_light = sentwin::scene::SpotLightData{};
        break;
    case GameObjectSnapshotKind::DirectionalLight:
        snapshot.name = make_unique_name("Directional Light");
        snapshot.transform.set_euler_radians(
            glm::vec3(glm::radians(-45.0f), glm::radians(35.0f), 0.0f));
        snapshot.directional_light = DirectionalLightComponentSnapshot{};
        break;
    case GameObjectSnapshotKind::Model:
        snapshot.name = make_unique_name("Model");
        snapshot.model = ModelComponentSnapshot{};
        break;
    case GameObjectSnapshotKind::UICanvas:
        snapshot.name = make_unique_name("Canvas");
        snapshot.ui_canvas = sentwin::runtime::ui::UiCanvasData{};
        break;
    case GameObjectSnapshotKind::UIEmpty:
        snapshot.name = make_unique_name("UI Object");
        snapshot.ui_rect = sentwin::runtime::ui::UiRectData{};
        break;
    case GameObjectSnapshotKind::UIImage:
        snapshot.name = make_unique_name("Image");
        snapshot.ui_rect = sentwin::runtime::ui::UiRectData{};
        snapshot.ui_image = sentwin::runtime::ui::UiImageData{};
        break;
    case GameObjectSnapshotKind::UIText:
        snapshot.name = make_unique_name("Text");
        snapshot.ui_rect = sentwin::runtime::ui::UiRectData{};
        snapshot.ui_text = sentwin::runtime::ui::UiTextData{};
        snapshot.ui_text->utf8_text = "Text";
        break;
    case GameObjectSnapshotKind::UIButton: {
        snapshot.name = make_unique_name("Button");
        snapshot.ui_rect = sentwin::runtime::ui::UiRectData{};
        snapshot.ui_image = sentwin::runtime::ui::UiImageData{};
        snapshot.ui_image->color = {0.25f, 0.35f, 0.52f, 1.0f};
        snapshot.ui_button = sentwin::runtime::ui::UiButtonData{};
        GameObjectSnapshot label;
        label.id = GameObjectId::generate();
        label.parent_id = snapshot.id;
        label.name = "Text";
        label.kind = GameObjectSnapshotKind::UIText;
        label.ui_rect = sentwin::runtime::ui::UiRectData{};
        label.ui_rect->anchor_min = {0.0f, 0.0f};
        label.ui_rect->anchor_max = {1.0f, 1.0f};
        label.ui_rect->size_delta = {0.0f, 0.0f};
        label.ui_text = sentwin::runtime::ui::UiTextData{};
        label.ui_text->utf8_text = "Button";
        label.ui_text->horizontal_align = sentwin::runtime::ui::UiTextHorizontalAlign::Center;
        label.ui_text->vertical_align = sentwin::runtime::ui::UiTextVerticalAlign::Middle;
        snapshot.children.push_back(std::move(label));
        break;
    }
    }
    return snapshot;
}

bool Scene::restore_game_object_snapshot(
    const GameObjectSnapshot& snapshot,
    std::string* error) {
    if (!snapshot.id.valid() || game_objects_.find(snapshot.id) != nullptr) {
        if (error) *error = "GameObject snapshot ID is invalid or already exists";
        return false;
    }
    if (snapshot.parent_id.valid() &&
        game_objects_.find(snapshot.parent_id) == nullptr) {
        if (error) *error = "GameObject snapshot parent does not exist";
        return false;
    }
    return restore_game_object_snapshot_recursive(snapshot, error);
}

bool Scene::restore_game_object_snapshot_recursive(
    const GameObjectSnapshot& snapshot,
    std::string* error) {
    if (snapshot.ui_image && !snapshot.ui_rect) {
        if (error) *error = "UI Image snapshot requires UI Rect data";
        return false;
    }
    if (snapshot.ui_text && !snapshot.ui_rect) {
        if (error) *error = "UI Text snapshot requires UI Rect data";
        return false;
    }
    if (snapshot.ui_button && (!snapshot.ui_rect || !snapshot.ui_image)) {
        if (error) *error = "UI Button snapshot requires UI Rect and Image data";
        return false;
    }
    if ((snapshot.point_light && !sentwin::scene::valid_local_light(*snapshot.point_light)) ||
        (snapshot.spot_light && !sentwin::scene::valid_local_light(*snapshot.spot_light))) {
        if (error) *error = "Invalid local light creation snapshot";
        return false;
    }
    if (game_objects_.find(snapshot.id) != nullptr) {
        if (error) *error = "GameObject snapshot contains a duplicate ID";
        return false;
    }
    GameObject& object = game_objects_.create(
        snapshot.name, snapshot.id, snapshot.insertion_index);
    if (object.id() != snapshot.id) {
        if (error) *error = "Cannot restore stable GameObject ID";
        return false;
    }
    object.set_name(snapshot.name);
    object.set_active(snapshot.active);
    object.set_layer(snapshot.layer);
    object.add_component<TransformComponent>(snapshot.transform);

    if (snapshot.primitive) {
        MeshRef mesh;
        mesh.asset = asset_manager_.get_or_create_primitive_mesh(
            snapshot.primitive->type);
        mesh.handle = mesh.asset->handle();
        MaterialRef material_ref;
        material_ref.handle = snapshot.primitive->material_ref;
        if (material_ref.handle.valid())
            material_ref.asset = asset_manager_.material_asset(
                material_ref.handle.uuid);
        if (!material_ref.asset)
            material_ref.asset = material_ref.handle.valid()?asset_manager_.missing_material_asset():asset_manager_.default_material_asset();
        // Runtime fallback must not replace the persistent user UUID. This is
        // especially important for Missing and explicitly cleared refs.
        material_ref.handle = snapshot.primitive->material_ref;
        const Material material = material_ref.asset->material;
        object.add_component<MeshRendererComponent>(
            std::move(mesh), std::move(material_ref),
            material);
    }
    if (snapshot.camera) {
        object.add_component<CameraComponent>(
            snapshot.camera->field_of_view_degrees,
            snapshot.camera->near_plane,
            snapshot.camera->far_plane);
        if (!game_camera_.game_object_id.valid() ||
            game_objects_.find(game_camera_.game_object_id) == nullptr)
            game_camera_.game_object_id = object.id();
    }
    if (snapshot.directional_light) {
        object.add_component<DirectionalLightComponent>(
            snapshot.directional_light->color,
            snapshot.directional_light->intensity);
        if (!directional_light_.game_object_id.valid() ||
            game_objects_.find(directional_light_.game_object_id) == nullptr)
            directional_light_.game_object_id = object.id();
    }
    if (snapshot.point_light) {
        object.add_component<PointLightComponent>()->set_data(*snapshot.point_light);
        ++local_lighting_generation_;
    }
    if (snapshot.spot_light) {
        object.add_component<SpotLightComponent>()->set_data(*snapshot.spot_light);
        ++local_lighting_generation_;
    }
    if (snapshot.model) {
        object.add_component<ModelComponent>(snapshot.model->model_ref, nullptr);
        object.component<ModelComponent>()->set_material_overrides(snapshot.model->material_overrides);
    }
    if (snapshot.ui_canvas) {
        auto* canvas = object.add_component<UICanvasComponent>();
        if (!canvas || !canvas->set_data(*snapshot.ui_canvas)) {
            game_objects_.remove(object.id());
            if (error) *error = "Invalid UI Canvas snapshot";
            return false;
        }
    }
    if (snapshot.ui_rect) {
        auto* rect = object.add_component<UIRectComponent>();
        if (!rect || !rect->set_data(*snapshot.ui_rect)) {
            game_objects_.remove(object.id());
            if (error) *error = "Invalid UI Rect snapshot";
            return false;
        }
    }
    if (snapshot.ui_image) {
        auto* image = object.add_component<UIImageComponent>();
        if (!image || !image->set_data(*snapshot.ui_image)) {
            game_objects_.remove(object.id());
            if (error) *error = "Invalid UI Image snapshot";
            return false;
        }
    }
    if (snapshot.ui_text) {
        auto* text = object.add_component<UITextComponent>();
        if (!text || !text->set_data(*snapshot.ui_text)) {
            game_objects_.remove(object.id());
            if (error) *error = "Invalid UI Text snapshot";
            return false;
        }
    }
    if (snapshot.ui_button) {
        auto* button = object.add_component<UIButtonComponent>();
        if (!button || !button->set_data(*snapshot.ui_button)) {
            game_objects_.remove(object.id());
            if (error) *error = "Invalid UI Button snapshot";
            return false;
        }
    }
    const bool parent_restored = snapshot.sibling_index
        ? game_objects_.set_parent_at(object.id(), snapshot.parent_id, *snapshot.sibling_index)
        : (!snapshot.parent_id.valid() || game_objects_.set_parent(object.id(), snapshot.parent_id, false));
    if (!parent_restored) {
        game_objects_.remove(object.id());
        if (error) *error = "Cannot restore GameObject parent";
        return false;
    }
    for (const GameObjectSnapshot& child : snapshot.children) {
        if (!restore_game_object_snapshot_recursive(child, error)) {
            game_objects_.remove(object.id());
            return false;
        }
    }
    game_objects_.update_world_transforms();
    notify_game_object_changed(object.id());
    if (snapshot.model && snapshot.model->model_ref.valid())
        queue_model_reference_runtime(object.id());
    return true;
}

std::optional<GameObjectSnapshot> Scene::capture_game_object_subtree(
    const GameObjectId& id) const {
    const GameObject* object = game_objects_.find(id);
    if (object == nullptr) return std::nullopt;
    GameObjectSnapshot snapshot;
    snapshot.id = object->id();
    snapshot.parent_id = object->parent_id();
    snapshot.insertion_index = game_objects_.index_of(id);
    if (const auto location=game_objects_.location_of(id)) snapshot.sibling_index=location->sibling_index;
    snapshot.name = object->name();
    snapshot.active = object->active();
    snapshot.layer = object->layer();
    if (const TransformComponent* transform =
            object->component<TransformComponent>())
        snapshot.transform = transform->local_transform();
    if (const MeshRendererComponent* renderer =
            object->component<MeshRendererComponent>()) {
        snapshot.kind = GameObjectSnapshotKind::Primitive;
        PrimitiveComponentSnapshot primitive;
        primitive.type = renderer->mesh().asset
            ? renderer->mesh().asset->primitive_type()
            : PrimitiveMeshType::Cube;
        primitive.material_ref = renderer->material_ref().handle;
        primitive.material = renderer->material();
        snapshot.primitive = std::move(primitive);
    } else if (const CameraComponent* camera =
            object->component<CameraComponent>()) {
        snapshot.kind = GameObjectSnapshotKind::Camera;
        snapshot.camera = CameraComponentSnapshot{
            camera->field_of_view_degrees(), camera->near_plane(),
            camera->far_plane()};
    } else if (const DirectionalLightComponent* light =
            object->component<DirectionalLightComponent>()) {
        snapshot.kind = GameObjectSnapshotKind::DirectionalLight;
        snapshot.directional_light = DirectionalLightComponentSnapshot{
            light->color(), light->intensity()};
    } else if (const ModelComponent* model =
                   object->component<ModelComponent>()) {
        snapshot.kind = GameObjectSnapshotKind::Model;
        snapshot.model = ModelComponentSnapshot{model->model_ref(),model->material_overrides()};
    }
    if (const auto* light = object->component<PointLightComponent>())
        snapshot.point_light = light->data();
    if (const auto* light = object->component<SpotLightComponent>())
        snapshot.spot_light = light->data();
    if (const auto* canvas = object->component<UICanvasComponent>()) {
        snapshot.kind = GameObjectSnapshotKind::UICanvas;
        snapshot.ui_canvas = canvas->data();
    }
    if (const auto* rect = object->component<UIRectComponent>()) {
        if (!snapshot.ui_canvas) snapshot.kind = GameObjectSnapshotKind::UIEmpty;
        snapshot.ui_rect = rect->data();
    }
    if (const auto* image = object->component<UIImageComponent>()) {
        snapshot.kind = GameObjectSnapshotKind::UIImage;
        snapshot.ui_image = image->data();
    }
    if (const auto* text = object->component<UITextComponent>()) {
        snapshot.kind = GameObjectSnapshotKind::UIText;
        snapshot.ui_text = text->data();
    }
    if (const auto* button = object->component<UIButtonComponent>()) {
        snapshot.kind = GameObjectSnapshotKind::UIButton;
        snapshot.ui_button = button->data();
    }
    for (const GameObjectId& child_id : object->children()) {
        if (auto child = capture_game_object_subtree(child_id))
            snapshot.children.push_back(std::move(*child));
    }
    return snapshot;
}

bool Scene::remove_game_object_for_command(const GameObjectId& id) {
    GameObject* object = game_objects_.find(id);
    if (object == nullptr) return false;
    prefab_instance_links_.erase(id);
    const std::vector<GameObjectId> children = object->children();
    for (const GameObjectId& child_id : children) {
        if (!remove_game_object_for_command(child_id)) return false;
    }
    object = game_objects_.find(id);
    if (object == nullptr) return true;
    if (object->component<ModelComponent>() != nullptr)
        invalidate_model_runtime_request(id);
    if (ModelComponent* model = object->component<ModelComponent>();
        model != nullptr && model->runtime_instance() != nullptr) {
        const bool local_light = object->component<PointLightComponent>() || object->component<SpotLightComponent>();
        const bool removed = remove_model_instance(model->runtime_instance());
        if (removed && local_light) ++local_lighting_generation_;
        return removed;
    }
    std::optional<ModelInstanceDeletionContext> pending_model_deletion;
    if (const ModelComponent* model = object->component<ModelComponent>();
        model != nullptr && model->model_ref().valid()) {
        pending_model_deletion.emplace();
        pending_model_deletion->game_object_id = object->id();
        pending_model_deletion->model_uuid = model->model_ref().uuid;
        pending_model_deletion->instance_name = object->name();
        if (model_instance_deletion_observer_)
            model_instance_deletion_observer_(
                true, *pending_model_deletion, 0.0);
    }
    if (object->component<CameraComponent>() != nullptr &&
        game_camera_.game_object_id == id)
        game_camera_.game_object_id = {};
    if (object->component<DirectionalLightComponent>() != nullptr &&
        directional_light_.game_object_id == id)
        directional_light_.game_object_id = {};
    if (object->component<MeshRendererComponent>() != nullptr)
        detach_mesh_renderer_runtime_references(id);
    const bool local_light = object->component<PointLightComponent>() || object->component<SpotLightComponent>();
    const bool removed = game_objects_.remove(id);
    if (removed) {
        if (local_light) ++local_lighting_generation_;
        if (!game_camera_.game_object_id.valid()) {
            for (const auto& candidate : game_objects_.objects()) {
                if (candidate && candidate->component<CameraComponent>()) {
                    game_camera_.game_object_id = candidate->id();
                    sync_camera_from_game_object();
                    break;
                }
            }
        }
        if (!directional_light_.game_object_id.valid()) {
            for (const auto& candidate : game_objects_.objects()) {
                if (candidate &&
                    candidate->component<DirectionalLightComponent>()) {
                    directional_light_.game_object_id = candidate->id();
                    sync_directional_light_from_game_object();
                    break;
                }
            }
        }
        render_data_cache_dirty_ = true;
        ++content_generation_;
        if (pending_model_deletion && model_instance_deletion_observer_)
            model_instance_deletion_observer_(
                false, *pending_model_deletion, 0.0);
    }
    return removed;
}

bool Scene::create_runtime_game_object(
    const GameObjectId& id, const std::string& name,
    const GameObjectId& parent_id, const Transform& local_transform,
    bool active) {
    if (!runtime_updates_enabled_ || !runtime_requests_allowed_ ||
        !id.valid() || game_objects_.find(id) != nullptr ||
        (parent_id.valid() && game_objects_.find(parent_id) == nullptr))
        return false;
    GameObject& object = create_game_object_for_snapshot(
        make_unique_name(name.empty() ? "GameObject" : name), id,
        static_cast<std::size_t>(-1));
    object.set_runtime_only(true);
    if (!object.add_component<TransformComponent>(local_transform)) {
        game_objects_.remove(id);
        return false;
    }
    object.set_active(active);
    if (parent_id.valid() && !set_game_object_parent_at(
            id, parent_id, static_cast<std::size_t>(-1))) {
        game_objects_.remove(id);
        return false;
    }
    notify_game_object_changed(id);
    return true;
}

bool Scene::destroy_runtime_game_object(const GameObjectId& id) {
    if (!runtime_updates_enabled_ || !runtime_requests_allowed_)
        return false;
    if (game_objects_.find(id) == nullptr) return true;
    return remove_game_object_for_command(id);
}

bool Scene::set_game_object_layer(const GameObjectId& id, std::uint8_t layer) {
    GameObject* object = game_objects_.find(id);
    return object && object->set_layer(layer);
}

bool Scene::set_runtime_game_object_active(
    const GameObjectId& id, bool active) {
    if (!runtime_updates_enabled_ || !runtime_requests_allowed_)
        return false;
    GameObject* object = game_objects_.find(id);
    if (!object) return false;
    if (object->active() == active) return true;
    object->set_active(active);
    notify_game_object_changed(id);
    return true;
}

bool Scene::set_runtime_rigidbody_mass(const GameObjectId& id, float mass) {
    if (!runtime_updates_enabled_ || !runtime_requests_allowed_) return false;
    auto* object = game_objects_.find(id);
    auto* body = object ? object->component<RigidbodyComponent>() : nullptr;
    return body && body->set_mass(mass);
}

bool Scene::set_runtime_rigidbody_gravity(const GameObjectId& id, bool enabled) {
    if (!runtime_updates_enabled_ || !runtime_requests_allowed_) return false;
    auto* object = game_objects_.find(id);
    auto* body = object ? object->component<RigidbodyComponent>() : nullptr;
    if (!body) return false;
    body->set_use_gravity(enabled);
    return true;
}

bool Scene::set_runtime_rigidbody_kinematic(const GameObjectId& id, bool enabled) {
    if (!runtime_updates_enabled_ || !runtime_requests_allowed_) return false;
    auto* object = game_objects_.find(id);
    auto* body = object ? object->component<RigidbodyComponent>() : nullptr;
    return body && body->set_motion_type(enabled
        ? RigidbodyMotionType::Kinematic : RigidbodyMotionType::Dynamic);
}

bool Scene::set_runtime_game_object_transform(
    const GameObjectId& id, const Transform& local_transform) {
    if (!runtime_updates_enabled_ || !runtime_requests_allowed_)
        return false;
    GameObject* object = game_objects_.find(id);
    TransformComponent* transform = object
        ? object->component<TransformComponent>() : nullptr;
    if (!transform) return false;
    transform->local_transform() = local_transform;
    // Runtime physics/behavior changes are derived state. Update the affected
    // subtree rather than syncing every ModelInstance in the Scene.
    game_objects_.update_world_transforms();
    sync_model_instances_in_subtree(id);
    // A runtime pose only changes this object's subtree. Keep an already
    // extracted render list and patch those entries in place; topology or
    // resource changes still take the normal full extraction path.
    const auto update_cached_subtree = [&](auto&& self,
                                           const GameObjectId& current_id)
        -> void {
        const GameObject* current = game_objects_.find(current_id);
        if (!current) return;
        const auto* world = current->component<TransformComponent>();
        if (!world) return;
        const glm::mat4& matrix = world->world_transform();
        if (embedded_model_renderer(current_id) || is_generated_model_prefab_member(current_id))
            render_data_cache_dirty_ = true;
        if (!render_data_cache_dirty_) {
            patch_cached_local_lights(current_id, &matrix);
            for (SceneMeshRenderData& mesh :
                 render_data_cache_.mesh_renderers) {
                if (mesh.game_object_id != current_id) continue;
                mesh.world_transform = matrix;
                mesh.world_bounds = mesh.local_bounds.transformed(matrix);
                break;
            }
            if (const auto* model = current->component<ModelComponent>()) {
                for (ModelRenderProxy& proxy : render_data_cache_.models) {
                    if (proxy.game_object_id != current_id) continue;
                    update_model_render_proxy(proxy, *current, *model);
                    break;
                }
            }
        }
        if (current_id == game_camera_.game_object_id) {
            sync_camera_from_game_object();
            ++camera_generation_;
            if (!render_data_cache_dirty_) {
                render_data_cache_.camera.transform.set_from_matrix(matrix);
                render_data_cache_.camera_generation = camera_generation_;
            }
        }
        if (current_id == directional_light_.game_object_id) {
            sync_directional_light_from_game_object();
            ++lighting_generation_;
            if (!render_data_cache_dirty_) {
                render_data_cache_.directional_light.transform.set_from_matrix(
                    matrix);
                render_data_cache_.lighting_generation = lighting_generation_;
            }
        }
        for (const GameObjectId& child : current->children())
            self(self, child);
    };
    update_cached_subtree(update_cached_subtree, id);
    if (subtree_has_local_light(id)) {
        ++local_lighting_generation_;
        if (!render_data_cache_dirty_)
            render_data_cache_.local_lighting_generation = local_lighting_generation_;
    }
    ++content_generation_;
    if (!render_data_cache_dirty_)
        render_data_cache_.generation = content_generation_;
    return true;
}

bool Scene::set_runtime_render_pose(const GameObjectId& id,
    const glm::mat4& world_matrix) {
    if (!runtime_updates_enabled_ || !runtime_requests_allowed_) return false;
    const GameObject* object = game_objects_.find(id);
    const auto* transform = object ? object->component<TransformComponent>() : nullptr;
    if (!transform) return false;
    const glm::mat4& authoritative = transform->world_transform();
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r)
            if (!std::isfinite(world_matrix[c][r])) return false;
    const float determinant = glm::determinant(authoritative);
    if (!std::isfinite(determinant) || std::abs(determinant) < 1.0e-7f)
        return false;
    // A topology/resource mutation may have invalidated the cache; extract it
    // once before applying a render-only pose. Subsequent frames patch in place.
    (void)extract_render_data();
    const glm::mat4 new_delta = world_matrix * glm::inverse(authoritative);
    if (subtree_has_local_light(id)) {
        ++local_lighting_generation_;
        render_data_cache_.local_lighting_generation = local_lighting_generation_;
        // Derive every descendant from authoritative world pose, never from
        // last frame's interpolated result (which would compound the delta).
        const auto patch_lights = [&](auto&& self, const GameObjectId& current_id) -> void {
            const auto* current = game_objects_.find(current_id);
            if (!current) return;
            if (const auto* pose = current->component<TransformComponent>()) {
                const auto display = new_delta * pose->world_transform();
                patch_cached_local_lights(current_id, &display);
            }
            for (const auto& child : current->children()) self(self, child);
        };
        patch_lights(patch_lights, id);
    }
    for (SceneMeshRenderData& mesh : render_data_cache_.mesh_renderers) {
        if (mesh.game_object_id != id) continue;
        mesh.world_transform = world_matrix;
        mesh.world_bounds = mesh.local_bounds.transformed(world_matrix);
        break;
    }
    if (render_data_cache_.camera.game_object_id == id) {
        Transform display;
        if (display.set_from_matrix(world_matrix))
            render_data_cache_.camera.transform = display;
    }
    if (render_data_cache_.directional_light.game_object_id == id) {
        Transform display;
        if (display.set_from_matrix(world_matrix))
            render_data_cache_.directional_light.transform = display;
    }
    for (ModelRenderProxy& proxy : render_data_cache_.models) {
        if (proxy.game_object_id != id) continue;
        const ModelInstance* instance = proxy.runtime_instance;
        if (!instance || instance->nodes().size() != proxy.nodes.size()) break;
        for (RenderProxyNode& node : proxy.nodes) {
            if (node.node_index >= instance->nodes().size()) continue;
            const ModelInstanceNode& source = instance->nodes()[node.node_index];
            node.transform = new_delta * source.world_transform;
            node.world_bounds = source.world_bounds.transformed(new_delta);
            node.hierarchy_world_bounds = source.hierarchy_world_bounds.transformed(new_delta);
            ++node.world_transform_generation;
            ++node.bounds_generation;
        }
        ++proxy.published_pose_generation;
        for (RenderProxyMeshRange& range : proxy.mesh_ranges) {
            if (!range.metadata || range.submesh_index != 0 ||
                range.node_index >= proxy.nodes.size()) continue;
            const auto& chunks = range.metadata->chunks;
            range.chunk_world_bounds.resize(chunks.size());
            for (std::size_t index = 0; index < chunks.size(); ++index)
                range.chunk_world_bounds[index] = chunks[index].bounds.transformed(
                    proxy.nodes[range.node_index].transform);
        }
        break;
    }
    render_data_cache_.generation = ++content_generation_;
    return true;
}

bool Scene::set_runtime_behavior_enabled(
    const GameObjectId& id, bool enabled) {
    if (!runtime_updates_enabled_ || !runtime_requests_allowed_)
        return false;
    GameObject* object = game_objects_.find(id);
    auto* behavior = object
        ? object->component<sentwin::scene::BehaviorComponent>() : nullptr;
    if (!behavior) return false;
    behavior->set_enabled(enabled);
    return true;
}

void Scene::queue_restored_model_runtime(const GameObjectId& root_id) {
    GameObject* object = game_objects_.find(root_id);
    if (object == nullptr) return;
    if (ModelComponent* model = object->component<ModelComponent>();
        model != nullptr && model->runtime_instance() == nullptr &&
        model->model_ref().valid()) {
        std::erase_if(
            pending_model_instances_,
            [&root_id](const PendingModelInstance& pending) {
                return pending.game_object_id == root_id;
            });
        const uint64_t runtime_generation =
            ++model_runtime_generations_[root_id];
        Transform local;
        if (const auto* transform = object->component<TransformComponent>())
            local = transform->local_transform();
        pending_model_instances_.push_back({
            model->model_ref(), object->name(), local, object->active(),
            object->id(), object->parent_id(), true, runtime_generation});
    }
    for (const GameObjectId& child_id : object->children())
        queue_restored_model_runtime(child_id);
}

uint64_t Scene::model_runtime_generation(
    const GameObjectId& game_object_id) const {
    const auto found = model_runtime_generations_.find(game_object_id);
    return found == model_runtime_generations_.end() ? 0 : found->second;
}

bool Scene::detach_model_runtime_for_reference_change(
    const GameObjectId& game_object_id) {
    GameObject* object = game_objects_.find(game_object_id);
    ModelComponent* component = object
        ? object->component<ModelComponent>() : nullptr;
    if (!component) return false;
    invalidate_model_runtime_request(game_object_id);

    ModelInstance* instance = component->runtime_instance();
    ModelInstanceDeletionContext deletion;
    deletion.game_object_id = game_object_id;
    deletion.model_uuid = component->model_ref().uuid;
    deletion.instance_name = object->name();
    if (instance) {
        for (const ModelInstanceNode& node : instance->nodes()) {
            for (const ModelInstanceMeshBinding& binding : node.meshes) {
                if (binding.mesh_ref.uuid.empty() ||
                    std::find(deletion.mesh_uuids.begin(),
                        deletion.mesh_uuids.end(), binding.mesh_ref.uuid) !=
                        deletion.mesh_uuids.end()) continue;
                deletion.mesh_uuids.push_back(binding.mesh_ref.uuid);
            }
        }
        instance->set_runtime_detached(true);
    }
    if (deletion.model_uuid.empty() && !instance) return true;
    const auto started = std::chrono::steady_clock::now();
    if (model_instance_deletion_observer_)
        model_instance_deletion_observer_(true, deletion, 0.0);
    component->set_runtime_instance(nullptr);
    if (instance) {
        std::erase_if(model_instances_, [instance](const auto& candidate) {
            return candidate.get() == instance;
        });
    }
    render_data_cache_dirty_ = true;
    ++content_generation_;
    if (model_instance_deletion_observer_)
        model_instance_deletion_observer_(
            false, deletion,
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - started).count());
    return true;
}

uint64_t Scene::queue_model_reference_runtime(
    const GameObjectId& game_object_id) {
    if (!runtime_requests_allowed_) return 0;
    GameObject* object = game_objects_.find(game_object_id);
    ModelComponent* component = object
        ? object->component<ModelComponent>() : nullptr;
    if (!component) return 0;
    std::erase_if(pending_model_instances_, [&](const auto& pending) {
        return pending.game_object_id == game_object_id;
    });
    std::erase_if(missing_model_instances_, [&](const auto& missing) {
        return missing.game_object_id == game_object_id;
    });
    const uint64_t generation =
        ++model_runtime_generations_[game_object_id];
    if (!component->model_ref().valid()) {
        render_data_cache_dirty_ = true;
        ++content_generation_;
        return generation;
    }
    Transform local;
    if (const auto* transform = object->component<TransformComponent>())
        local = transform->local_transform();
    PendingModelInstance pending{
        component->model_ref(), object->name(), local, object->active(),
        game_object_id, object->parent_id(), true, generation};
    if (asset_manager_.artifact_registry().contains_uuid(
            component->model_ref().uuid))
        pending_model_instances_.push_back(std::move(pending));
    else
        missing_model_instances_.push_back(std::move(pending));
    render_data_cache_dirty_ = true;
    ++content_generation_;
    return generation;
}

void Scene::invalidate_model_runtime_request(
    const GameObjectId& game_object_id) {
    if (!game_object_id.valid()) return;
    ++model_runtime_generations_[game_object_id];
    std::erase_if(
        pending_model_instances_,
        [&game_object_id](const PendingModelInstance& pending) {
            return pending.game_object_id == game_object_id;
        });
    std::erase_if(
        missing_model_instances_,
        [&game_object_id](const MissingModelInstance& missing) {
            return missing.game_object_id == game_object_id;
        });
}

GameObject* Scene::game_object(const GameObjectId& id) {
    return game_objects_.find(id);
}

namespace {

std::vector<ComponentType> scene_component_types(const GameObject& object) {
    std::vector<ComponentType> result;
    for (const auto& descriptor :
         sentwin::editor::component_descriptors()) {
        if (object.has_component(descriptor.component_type))
            result.push_back(descriptor.component_type);
    }
    return result;
}

sentwin::scene::SceneComponentMutationResult component_constraint_failure(
    const sentwin::editor::ComponentConstraintResult& constraint,
    bool removing) {
    using Code = sentwin::editor::ComponentConstraintCode;
    using Status = sentwin::scene::SceneComponentMutationStatus;
    switch (constraint.code) {
    case Code::Allowed:
        return sentwin::scene::SceneComponentMutationResult::ok();
    case Code::AlreadyPresent:
        return sentwin::scene::SceneComponentMutationResult::failed(
            Status::NoChange, "GameObject already contains this component");
    case Code::ComponentMissing:
        return sentwin::scene::SceneComponentMutationResult::failed(
            Status::ComponentMissing, "GameObject does not contain this component");
    case Code::NotRegistered:
        return sentwin::scene::SceneComponentMutationResult::failed(
            Status::InvalidComponent, "Component type is not registered");
    case Code::NotAddable:
        return sentwin::scene::SceneComponentMutationResult::failed(
            Status::InvalidComponent, "Component type cannot be added");
    case Code::NotRemovable:
        return sentwin::scene::SceneComponentMutationResult::failed(
            Status::InvalidComponent, "Component type cannot be removed");
    case Code::MissingDependency:
        return sentwin::scene::SceneComponentMutationResult::failed(
            Status::InvalidComponent, "Required component is missing");
    case Code::Conflict:
        return sentwin::scene::SceneComponentMutationResult::failed(
            Status::InvalidComponent, "A conflicting component is present");
    case Code::RequiredByOther:
        return sentwin::scene::SceneComponentMutationResult::failed(
            Status::InvalidComponent,
            removing ? "Another component depends on this component"
                     : "Component dependency validation failed");
    }
    return sentwin::scene::SceneComponentMutationResult::failed(
        Status::InternalError, "Unknown component constraint result");
}

std::unique_ptr<Component> make_default_component(ComponentType type) {
    switch (type) {
    case ComponentType::Camera:
        return std::make_unique<CameraComponent>();
    case ComponentType::DirectionalLight:
        return std::make_unique<DirectionalLightComponent>();
    case ComponentType::PointLight:
        return std::make_unique<PointLightComponent>();
    case ComponentType::SpotLight:
        return std::make_unique<SpotLightComponent>();
    case ComponentType::MeshRenderer:
        return std::make_unique<MeshRendererComponent>();
    case ComponentType::Model:
        return std::make_unique<ModelComponent>();
    case ComponentType::Behavior:
        return std::make_unique<sentwin::scene::BehaviorComponent>(
            sentwin::scene::BehaviorTypeId{"sentwin.builtin.rotator"}, true,
            std::vector<sentwin::scene::SerializedBehaviorProperty>{
                {"angular_velocity", glm::vec3(0.0f, 45.0f, 0.0f)},
                {"use_local_space", true}});
    case ComponentType::Script:
        return std::make_unique<sentwin::scene::ScriptComponent>();
    case ComponentType::BoxCollider:
        return std::make_unique<BoxColliderComponent>();
    case ComponentType::SphereCollider:
        return std::make_unique<SphereColliderComponent>();
    case ComponentType::Rigidbody:
        return std::make_unique<RigidbodyComponent>();
    case ComponentType::UICanvas:
        return std::make_unique<UICanvasComponent>();
    case ComponentType::UIRect:
        return std::make_unique<UIRectComponent>();
    case ComponentType::UIImage:
        return std::make_unique<UIImageComponent>();
    case ComponentType::UIText:
        return std::make_unique<UITextComponent>();
    case ComponentType::UIButton:
        return std::make_unique<UIButtonComponent>();
    case ComponentType::UIInputField:
        return std::make_unique<UIInputFieldComponent>();
    default:
        return nullptr;
    }
}

} // namespace

sentwin::scene::SceneComponentMutationResult Scene::add_component(
    const GameObjectId& id,
    ComponentType type) {
    using Result = sentwin::scene::SceneComponentMutationResult;
    using Status = sentwin::scene::SceneComponentMutationStatus;
    GameObject* object = game_objects_.find(id);
    if (!object)
        return Result::failed(Status::TargetMissing,
            "Target GameObject does not exist");
    const auto existing = scene_component_types(*object);
    const auto constraint = sentwin::editor::can_add_component(existing, type);
    if (!constraint.allowed())
        return component_constraint_failure(constraint, false);

    // Build the complete candidate before touching the component container.
    std::unique_ptr<Component> candidate = make_default_component(type);
    if (!candidate || candidate->type() != type)
        return Result::failed(Status::InternalError,
            "Component factory could not create a matching component");
    if (!object->add_component(std::move(candidate)))
        return Result::failed(Status::InternalError,
            "Component insertion failed; GameObject was not modified");
    game_objects_.update_world_transforms();
    notify_component_structure_changed(id, type);
    return Result::ok();
}

sentwin::scene::SceneComponentMutationResult Scene::remove_component(
    const GameObjectId& id,
    ComponentType type) {
    using Result = sentwin::scene::SceneComponentMutationResult;
    using Status = sentwin::scene::SceneComponentMutationStatus;
    GameObject* object = game_objects_.find(id);
    if (!object)
        return Result::failed(Status::TargetMissing,
            "Target GameObject does not exist");
    const auto existing = scene_component_types(*object);
    const auto constraint = sentwin::editor::can_remove_component(existing, type);
    if (!constraint.allowed())
        return component_constraint_failure(constraint, true);

    Component* component = object->component(type);
    std::string capture_error;
    auto snapshot = sentwin::scene::capture_component_snapshot(
        *component, &capture_error);
    if (!snapshot)
        return Result::failed(Status::InvalidSnapshot,
            capture_error.empty() ? "Component snapshot capture failed"
                                  : std::move(capture_error));
    if (type == ComponentType::Model &&
        !detach_model_runtime_for_reference_change(id))
        return Result::failed(Status::InternalError,
            "Model runtime could not be detached before component removal");
    if (type == ComponentType::MeshRenderer)
        detach_mesh_renderer_runtime_references(id);
    if (!object->remove_component(type)) {
        if (type == ComponentType::MeshRenderer)
            refresh_mesh_renderer_runtime_references(id);
        return Result::failed(Status::InternalError,
            "Component removal failed; GameObject was not modified");
    }
    game_objects_.update_world_transforms();
    notify_component_structure_changed(id, type);
    Result result = Result::ok();
    result.removed_snapshot = std::move(snapshot);
    return result;
}

namespace {

sentwin::scene::SceneComponentMutationResult restore_component_on_object(
    GameObject* object,
    const sentwin::scene::ComponentSnapshot& snapshot) {
    using Result = sentwin::scene::SceneComponentMutationResult;
    using Status = sentwin::scene::SceneComponentMutationStatus;
    if (!object)
        return Result::failed(Status::TargetMissing,
            "Target GameObject does not exist");
    if (auto validation = sentwin::scene::validate_component_snapshot(snapshot);
        !validation.success)
        return Result::failed(Status::InvalidSnapshot,
            std::move(validation.error));

    const ComponentType type = sentwin::scene::component_type(snapshot);
    const auto existing = scene_component_types(*object);
    const auto constraint = sentwin::editor::can_add_component(existing, type);
    if (!constraint.allowed())
        return component_constraint_failure(constraint, false);

    std::unique_ptr<Component> candidate = make_default_component(type);
    if (!candidate || candidate->type() != type)
        return Result::failed(Status::InternalError,
            "Component factory could not create a matching component");
    if (auto restored = sentwin::scene::restore_component_snapshot(
            *candidate, snapshot); !restored.success)
        return Result::failed(Status::InvalidSnapshot,
            std::move(restored.error));
    if (!object->add_component(std::move(candidate)))
        return Result::failed(Status::InternalError,
            "Component insertion failed; GameObject was not modified");
    return Result::ok();
}

} // namespace

sentwin::scene::SceneComponentMutationResult Scene::restore_component(
    const GameObjectId& id,
    const sentwin::scene::ComponentSnapshot& snapshot) {
    auto result = restore_component_on_object(game_objects_.find(id), snapshot);
    if (result.success()) {
        game_objects_.update_world_transforms();
        notify_component_structure_changed(id, sentwin::scene::component_type(snapshot));
    }
    return result;
}

void Scene::reconcile_camera_selection() {
    const GameObject* selected = game_objects_.find(game_camera_.game_object_id);
    if (selected && selected->component<CameraComponent>()) {
        sync_camera_from_game_object();
        return;
    }
    game_camera_ = create_default_game_camera();
    game_camera_.game_object_id = {};
    for (const auto& candidate : game_objects_.objects()) {
        if (!candidate || !candidate->component<CameraComponent>()) continue;
        game_camera_.game_object_id = candidate->id();
        sync_camera_from_game_object();
        break;
    }
}

void Scene::reconcile_directional_light_selection() {
    const GameObject* selected = game_objects_.find(
        directional_light_.game_object_id);
    if (selected && selected->component<DirectionalLightComponent>()) {
        sync_directional_light_from_game_object();
        return;
    }
    directional_light_ = LightObject{};
    directional_light_.active = false;
    directional_light_.game_object_id = {};
    for (const auto& candidate : game_objects_.objects()) {
        if (!candidate ||
            !candidate->component<DirectionalLightComponent>()) continue;
        directional_light_.game_object_id = candidate->id();
        sync_directional_light_from_game_object();
        break;
    }
}

void Scene::notify_component_structure_changed(
    const GameObjectId& object_id,
    ComponentType component_type) {
    if (component_type == ComponentType::Camera) {
        if (!game_camera_.game_object_id.valid() &&
            game_objects_.find(object_id) &&
            game_objects_.find(object_id)->component<CameraComponent>())
            game_camera_.game_object_id = object_id;
        reconcile_camera_selection();
        ++camera_generation_;
    } else if (component_type == ComponentType::DirectionalLight) {
        if (!directional_light_.game_object_id.valid() &&
            game_objects_.find(object_id) &&
            game_objects_.find(object_id)->component<DirectionalLightComponent>())
            directional_light_.game_object_id = object_id;
        reconcile_directional_light_selection();
        ++lighting_generation_;
        ++shadow_settings_generation_;
    } else if (component_type == ComponentType::PointLight || component_type == ComponentType::SpotLight) {
        ++local_lighting_generation_;
    } else if (component_type == ComponentType::MeshRenderer) {
        if (embedded_model_renderer(object_id)) {
            resolve_embedded_material_bindings(object_id);
        } else if (GameObject* object = game_objects_.find(object_id);
            object && object->component<MeshRendererComponent>()) {
            const std::uint64_t request_generation =
                mesh_reference_request_generation(object_id) + 1;
            resolve_mesh_reference_binding(
                object_id, 0, request_generation, nullptr);
            resolve_material_reference_binding(object_id, 0, nullptr);
            refresh_mesh_renderer_runtime_references(object_id);
        } else {
            detach_mesh_renderer_runtime_references(object_id);
        }
        ++mesh_renderer_generation_;
    } else if (component_type == ComponentType::Model) {
        GameObject* object = game_objects_.find(object_id);
        if (object && object->component<ModelComponent>())
            queue_model_reference_runtime(object_id);
    }
    render_data_cache_dirty_ = true;
    ++content_generation_;
}

const GameObject* Scene::game_object(const GameObjectId& id) const {
    return game_objects_.find(id);
}

GameObject* Scene::duplicate_game_object(const GameObjectId& id) {
    if (GameObject* source = game_objects_.find(id)) {
        const GameObjectId source_parent = source->parent_id();
        if (source->component<CameraComponent>() != nullptr ||
            source->component<DirectionalLightComponent>() != nullptr) {
            return nullptr;
        }
        if (source->component<MeshRendererComponent>() != nullptr) {
            GameObject* duplicate = game_objects_.duplicate(id);
            if (duplicate != nullptr && source_parent.valid())
                set_game_object_parent(
                    duplicate->id(), source_parent, true);
            if (duplicate != nullptr) {
                if (subtree_has_local_light(duplicate->id())) ++local_lighting_generation_;
                refresh_mesh_renderer_runtime_references(duplicate->id());
                ++mesh_renderer_generation_;
                render_data_cache_dirty_ = true;
                ++content_generation_;
            }
            return duplicate;
        }
        if (ModelComponent* model =
                source->component<ModelComponent>();
            model != nullptr && model->runtime_instance() != nullptr) {
            ModelInstance* duplicate =
                duplicate_model_instance(model->runtime_instance());
            GameObject* duplicate_object =
                game_object_for_model(duplicate);
            if (duplicate_object != nullptr && source_parent.valid())
                set_game_object_parent(
                    duplicate_object->id(), source_parent, true);
            if (duplicate_object != nullptr) {
                if (subtree_has_local_light(duplicate_object->id())) ++local_lighting_generation_;
                render_data_cache_dirty_ = true;
                ++content_generation_;
            }
            return duplicate_object;
        }
    }
    GameObject* duplicate = game_objects_.duplicate(id);
    if (duplicate != nullptr) {
        if (subtree_has_local_light(duplicate->id())) ++local_lighting_generation_;
        render_data_cache_dirty_ = true;
        ++content_generation_;
    }
    return duplicate;
}

bool Scene::remove_game_object(const GameObjectId& id) {
    render_data_cache_dirty_ = true;
    if (GameObject* object = game_objects_.find(id)) {
        const auto contains_protected_object =
            [&](const auto& self, const GameObject& candidate) -> bool {
                if (candidate.component<CameraComponent>() != nullptr ||
                    candidate.component<DirectionalLightComponent>() !=
                        nullptr) {
                    return true;
                }
                for (const GameObjectId& child_id :
                     candidate.children()) {
                    const GameObject* child =
                        game_objects_.find(child_id);
                    if (child != nullptr && self(self, *child))
                        return true;
                }
                return false;
            };
        if (contains_protected_object(
                contains_protected_object, *object)) {
            return false;
        }
        const std::vector<GameObjectId> children = object->children();
        for (const GameObjectId& child_id : children) {
            if (!remove_game_object(child_id)) return false;
        }
        if (object->component<CameraComponent>() != nullptr ||
            object->component<DirectionalLightComponent>() != nullptr) {
            return false;
        }
        if (object->component<MeshRendererComponent>() != nullptr) {
            detach_mesh_renderer_runtime_references(id);
            const bool local_light = object->component<PointLightComponent>() || object->component<SpotLightComponent>();
            const bool removed = game_objects_.remove(id);
            if (removed) { ++content_generation_; if (local_light) ++local_lighting_generation_; }
            return removed;
        }
        if (ModelComponent* model =
                object->component<ModelComponent>();
            model != nullptr && model->runtime_instance() != nullptr) {
            const bool local_light = object->component<PointLightComponent>() || object->component<SpotLightComponent>();
            const bool removed = remove_model_instance(model->runtime_instance());
            if (removed && local_light) ++local_lighting_generation_;
            return removed;
        }
    }
    const auto* object = game_objects_.find(id);
    const bool local_light = object && (object->component<PointLightComponent>() || object->component<SpotLightComponent>());
    const bool removed = game_objects_.remove(id);
    if (removed) { ++content_generation_; if (local_light) ++local_lighting_generation_; }
    return removed;
}

bool Scene::set_game_object_parent(
    const GameObjectId& child_id,
    const GameObjectId& parent_id,
    bool keep_world_transform) {
    const bool changed = game_objects_.set_parent(
        child_id,
        parent_id,
        keep_world_transform);
    if (changed) {
        render_data_cache_dirty_ = true;
        ++content_generation_;
        if (subtree_has_local_light(child_id)) ++local_lighting_generation_;
        for (const std::unique_ptr<ModelInstance>& instance :
             model_instances_) {
            if (instance) sync_model_instance_from_game_object(*instance);
        }
    }
    return changed;
}

bool Scene::attach_prefab_instance(
    const sentwin::scene::PrefabInstanceIdentity& identity,
    bool missing_prefab,
    std::shared_ptr<const sentwin::scene::PrefabData> source_prefab,
    std::uint64_t source_generation) {
    if (!identity.prefab_asset_uuid.valid() || !identity.instance_root_id.valid() ||
        game_object(identity.instance_root_id) == nullptr) return false;
    for (const auto& mapping : identity.nodes) {
        if (!mapping.prefab_node_id.valid() || game_object(mapping.game_object_id) == nullptr)
            return false;
    }
    detach_prefab_instance(identity.instance_root_id);
    for (const auto& mapping : identity.nodes)
        prefab_instance_links_[mapping.game_object_id] = {
            identity.prefab_asset_uuid, mapping.prefab_node_id,
            identity.instance_root_id, missing_prefab,
            source_generation, source_prefab};
    ++content_generation_;
    return true;
}

bool Scene::attach_nested_prefab_source(const sentwin::scene::PrefabInstanceIdentity& identity,
    std::shared_ptr<const sentwin::scene::PrefabData> baseline, uint64_t generation,
    const std::unordered_map<GameObjectId, sentwin::scene::PrefabNodeId>& source_ids) {
    using namespace sentwin::scene;
    if (!baseline || baseline->nested_models.empty() || !validate_prefab_instance_identity(*baseline, identity).success())
        return false;
    std::unordered_map<std::string, GameObjectId> ids;
    for (const auto& [object, node] : source_ids)
        if (!game_object(object) || !ids.emplace(node.value, object).second) return false;
    if (ids.size() != baseline->nodes.size()) return false;
    for (const auto& node : baseline->nodes) {
        if (!ids.contains(node.id.value) ||
            (node.parent_id.valid() && (!ids.contains(node.parent_id.value) ||
                game_object(ids.at(node.id.value))->parent_id() != ids.at(node.parent_id.value)))) return false;
    }
    auto links = prefab_instance_links_;
    for (const auto& entry : identity.nodes)
        if (!links.emplace(entry.game_object_id, PrefabInstanceLink{identity.prefab_asset_uuid, entry.prefab_node_id,
            identity.instance_root_id, false, generation, baseline}).second) return false;
    for (const auto& occurrence : baseline->nested_models) {
        const auto root = ids.find(occurrence.occurrence.value);
        if (root == ids.end()) return false;
        for (const auto& entry : occurrence.nodes) {
            const auto object = ids.find(entry.outer_node.value);
            if (object == ids.end()) return false;
            const auto link = links.find(object->second);
            if (link == links.end() || link->second.instance_root_id != root->second ||
                link->second.source_prefab != occurrence.source || link->second.prefab_node_id != entry.source_node ||
                link->second.orphan != entry.orphan) return false;
        }
        auto& root_link = links.at(root->second);
        if (root_link.outer_instance_root_id.valid()) return false;
        root_link.outer_instance_root_id = identity.instance_root_id;
        root_link.outer_occurrence = occurrence.occurrence;
    }
    prefab_instance_links_.swap(links);
    ++content_generation_;
    return true;
}

sentwin::scene::SnapshotResult Scene::restore_nested_prefab_instance(const sentwin::scene::PreparedPrefabInstance& instance) {
    using namespace sentwin::scene;
    const auto& source = instance.source_prefab;
    const auto& identity = instance.identity;
    const auto& snapshot = instance.snapshot;
    if (source.nested_models.empty() || snapshot.root_id != identity.instance_root_id)
        return SnapshotResult::failed("Invalid nested Prefab placement");
    if (const auto valid = validate_prefab_instance_identity(source, identity); !valid.success())
        return SnapshotResult::failed(valid.diagnostic);
    for (const auto* parent = game_object(snapshot.original_parent_id); parent; parent = game_object(parent->parent_id()))
        if (prefab_instance_link(parent->id()))
            return SnapshotResult::failed("A Prefab with nested models requires an ordinary Scene parent");
    std::string error;
    const auto& project = asset_manager_.project_context();
    const auto asset_path = sentwin::assets::model_variant_path(asset_manager_.asset_registry(), project.assets_root, source.asset_uuid);
    PrefabData current;
    std::string before, after;
    using sentwin::assets::PrefabAssetSerializer;
    if (asset_path.empty() || !PrefabAssetSerializer::load(asset_path, current, &error) ||
        !PrefabAssetSerializer::serialize_to_utf8(source, before, &error) ||
        !PrefabAssetSerializer::serialize_to_utf8(current, after, &error) || before != after)
        return SnapshotResult::failed("The outer Prefab changed since this placement was prepared. " + error);
    if (!PrefabInstanceSyncService::nested_placement_sources_current(snapshot, asset_manager_, error))
        return SnapshotResult::failed(std::move(error));
    auto links = prefab_instance_links_;
    auto baseline = std::make_shared<const PrefabData>(source);
    for (const auto& entry : identity.nodes)
        if (!links.emplace(entry.game_object_id, PrefabInstanceLink{source.asset_uuid, entry.prefab_node_id,
            identity.instance_root_id, false, instance.source_generation, baseline}).second)
            return SnapshotResult::failed("Nested Prefab placement overlaps an existing instance");
    for (const auto& [id, link] : snapshot.generated_prefab_links)
        if (!links.emplace(id, link).second)
            return SnapshotResult::failed("Nested Prefab placement overlaps an existing model");
    const auto result = restore_subtree(*this, snapshot, snapshot.original_parent_id, snapshot.original_sibling_index);
    if (!result.success) return result;
    prefab_instance_links_.swap(links);
    ++content_generation_;
    return result;
}

bool Scene::set_nested_prefab_unpacked(const sentwin::scene::PrefabInstanceIdentity& identity,
    const sentwin::scene::PrefabInstanceLinks& previous, bool unpack) {
    using namespace sentwin::scene;
    const auto outer = previous.find(identity.instance_root_id);
    if (outer == previous.end() || !outer->second.source_prefab ||
        outer->second.source_prefab->nested_models.empty()) return false;
    auto links = prefab_instance_links_;
    for (const auto& entry : identity.nodes) {
        const auto expected = previous.find(entry.game_object_id);
        const auto live = links.find(entry.game_object_id);
        if (!game_object(entry.game_object_id) || expected == previous.end() ||
            expected->second.prefab_node_id != entry.prefab_node_id ||
            expected->second.instance_root_id != identity.instance_root_id) return false;
        if (unpack) {
            if (live == links.end() || live->second.instance_root_id != identity.instance_root_id ||
                live->second.source_prefab != expected->second.source_prefab ||
                live->second.source_generation != expected->second.source_generation) return false;
            links.erase(live);
        } else if (!links.emplace(entry.game_object_id, expected->second).second) return false;
    }
    for (const auto& [id, expected] : previous) {
        if (expected.outer_instance_root_id != identity.instance_root_id) continue;
        const auto live = links.find(id);
        if (live == links.end() || live->second.instance_root_id != id ||
            live->second.prefab_asset_uuid != expected.prefab_asset_uuid ||
            live->second.prefab_node_id != expected.prefab_node_id ||
            (unpack ? live->second.outer_instance_root_id != identity.instance_root_id ||
                live->second.outer_occurrence != expected.outer_occurrence : live->second.outer_instance_root_id.valid()))
            return false;
        if (live->second.source_prefab != expected.source_prefab) {
            std::string current, original;
            using sentwin::assets::PrefabAssetSerializer;
            if (!live->second.source_prefab || !expected.source_prefab ||
                !PrefabAssetSerializer::serialize_to_utf8(*live->second.source_prefab, current) ||
                !PrefabAssetSerializer::serialize_to_utf8(*expected.source_prefab, original) || current != original)
                return false;
        }
        live->second.outer_instance_root_id = unpack ? GameObjectId{} : expected.outer_instance_root_id;
        live->second.outer_occurrence = unpack ? PrefabNodeId{} : expected.outer_occurrence;
    }
    prefab_instance_links_.swap(links);
    ++content_generation_;
    return true;
}

std::vector<GameObjectId> Scene::prefab_instance_roots(
    const std::string& asset_uuid) const {
    std::vector<GameObjectId> result;
    for (const auto& [id, link] : prefab_instance_links_)
        if (id == link.instance_root_id && link.prefab_asset_uuid.uuid == asset_uuid)
            result.push_back(id);
    return result;
}

void Scene::detach_prefab_instance(const GameObjectId& instance_root_id) {
    const auto removed = std::erase_if(prefab_instance_links_, [&](const auto& item) {
        return item.second.instance_root_id == instance_root_id;
    });
    if (removed) {
        for (auto& [id, link] : prefab_instance_links_)
            if (link.outer_instance_root_id == instance_root_id) {
                link.outer_instance_root_id = {};
                link.outer_occurrence = {};
            }
        ++content_generation_;
    }
}

const sentwin::scene::PrefabInstanceLink* Scene::prefab_instance_link(
    const GameObjectId& object_id) const {
    const auto found = prefab_instance_links_.find(object_id);
    return found == prefab_instance_links_.end() ? nullptr : &found->second;
}

bool Scene::is_generated_model_prefab_member(const GameObjectId& id) const {
    const auto* link = prefab_instance_link(id);
    if (!link) return false;
    if (link->source_prefab) return sentwin::scene::model_prefab_binding(*link->source_prefab) != nullptr;
    return asset_manager_.persistent_artifact_registry().find_model_prefab(link->prefab_asset_uuid.uuid) != nullptr;
}

bool Scene::can_edit_model_prefab_hierarchy(const sentwin::scene::GameObjectReparentRequest& request) const {
    const auto* member = prefab_instance_link(request.object_id);
    if (member && (member->outer_instance_root_id.valid() ||
        (member->source_prefab && !member->source_prefab->nested_models.empty() &&
         member->instance_root_id != request.object_id))) return false;
    for (const auto* parent = game_object(request.target_parent_id); parent; parent = game_object(parent->parent_id())) {
        if (!prefab_instance_link(parent->id())) continue;
        for (const auto& [id, instance] : prefab_instance_links_) {
            if (id != instance.instance_root_id || !instance.source_prefab) continue;
            const auto* base = sentwin::scene::model_prefab_binding(*instance.source_prefab);
            if (instance.source_prefab->nested_models.empty() && (!base || base->prefab == instance.prefab_asset_uuid)) continue;
            for (const auto* object = game_object(id); object; object = game_object(object->parent_id()))
                if (object->id() == request.object_id) return false;
        }
        break;
    }
    const auto* link = prefab_instance_link(request.object_id);
    if (is_generated_model_prefab_member(request.object_id))
        return request.object_id == link->instance_root_id && !is_generated_model_prefab_member(request.target_parent_id);
    return !is_generated_model_prefab_member(request.target_parent_id) ||
        (!link && !subtree_contains_generated_model_prefab(request.object_id));
}

bool Scene::subtree_contains_generated_model_prefab(const GameObjectId& root) const {
    const auto* object = game_object(root);
    if (!object) return false;
    if (is_generated_model_prefab_member(root)) return true;
    for (const auto& child : object->children())
        if (subtree_contains_generated_model_prefab(child)) return true;
    return false;
}

bool Scene::set_generated_model_prefab_unpacked(const sentwin::scene::PrefabInstanceIdentity& identity,
    std::shared_ptr<const sentwin::scene::PrefabData> baseline, uint64_t generation, bool unpack,
    const sentwin::scene::PrefabInstanceLinks* saved) {
    const auto* binding = baseline ? sentwin::scene::model_prefab_binding(*baseline) : nullptr;
    if (unpack && baseline && sentwin::scene::model_prefab_has_skin(*baseline)) return false;
    if (const auto* root = prefab_instance_link(identity.instance_root_id);
        root && root->outer_instance_root_id.valid()) return false;
    if (!binding || (saved && !saved->empty() ? saved->size() != identity.nodes.size()
        : !sentwin::scene::validate_prefab_instance_identity(*baseline, identity).success())) return false;
    for (const auto& entry : identity.nodes) {
        if (!game_object(entry.game_object_id)) return false;
        const auto* link = prefab_instance_link(entry.game_object_id);
        if (unpack) {
            if (!link || link->instance_root_id != identity.instance_root_id ||
                link->source_prefab != baseline || link->source_generation != generation ||
                link->prefab_node_id != entry.prefab_node_id) return false;
        } else if (link) return false;
    }
    if (unpack) {
        detach_prefab_instance(identity.instance_root_id);
        return true;
    }
    if (saved && !saved->empty()) return restore_generated_prefab_links(*saved);
    const auto* source = asset_manager_.persistent_artifact_registry().find_model_prefab(binding->prefab.uuid);
    const bool missing = !source || source->uuid != binding->model.uuid || source->model_generation != binding->generation;
    return attach_prefab_instance(identity, missing, std::move(baseline), generation);
}

void Scene::capture_generated_prefab_links(sentwin::scene::GameObjectSubtreeSnapshot& snapshot) const {
    const auto visit = [&](auto&& self, const auto& node) -> void {
        if (const auto* link = prefab_instance_link(node.id); link && (is_generated_model_prefab_member(node.id) ||
                (link->source_prefab && !link->source_prefab->nested_models.empty()))) {
            snapshot.generated_prefab_links.emplace(node.id, *link);
            snapshot.generated_prefab_links.emplace(link->instance_root_id, prefab_instance_links_.at(link->instance_root_id));
        }
        for (const auto& child : node.children) self(self, child);
    };
    visit(visit, snapshot.root);
}

bool Scene::restore_generated_prefab_links(const sentwin::scene::PrefabInstanceLinks& saved) {
    if (saved.empty()) return true;
    if (!generated_prefab_history_is_current(saved)) return false;
    auto prepared = prefab_instance_links_;
    for (const auto& [id, link] : saved) {
        if (!game_object(id) || !game_object(link.instance_root_id) || !link.source_prefab || !saved.contains(link.instance_root_id))
            return false;
        const auto existing = prepared.find(id);
        if (existing != prepared.end() && (id != link.instance_root_id ||
            existing->second.source_prefab != link.source_prefab ||
            existing->second.source_generation != link.source_generation)) return false;
        prepared.insert_or_assign(id, link);
    }
    prefab_instance_links_.swap(prepared);
    ++content_generation_;
    return true;
}

bool Scene::generated_prefab_history_is_current(const sentwin::scene::PrefabInstanceLinks& saved) const {
    for (const auto& [id, link] : saved) {
        if (id != link.instance_root_id) continue;
        if (link.source_prefab && !link.source_prefab->nested_models.empty()) continue;
        const auto* binding = link.source_prefab ? sentwin::scene::model_prefab_binding(*link.source_prefab) : nullptr;
        const auto* current = binding ?
            asset_manager_.persistent_artifact_registry().find_model_prefab(binding->prefab.uuid) : nullptr;
        if (!binding || (current && (current->uuid != binding->model.uuid ||
            current->model_generation != binding->generation))) return false;
        if (binding->prefab != link.prefab_asset_uuid) {
            using namespace sentwin::assets;
            ModelPrefabVariant variant;
            sentwin::scene::PrefabData effective;
            std::string expected, actual;
            const auto path = model_variant_path(asset_manager_.asset_registry(), project_context_.assets_root,
                link.prefab_asset_uuid);
            if (path.empty() || !PrefabAssetSerializer::load_variant(path, variant) ||
                variant.asset != link.prefab_asset_uuid || variant.base != binding->prefab ||
                !resolve_model_prefab_variant(variant, asset_manager_.persistent_artifact_registry(),
                    project_context_.artifact_root(), effective, nullptr) ||
                !PrefabAssetSerializer::serialize_to_utf8(*link.source_prefab, expected) ||
                !PrefabAssetSerializer::serialize_to_utf8(effective, actual) || expected != actual) return false;
        }
    }
    return true;
}

bool Scene::delete_generated_prefab_subtree(const GameObjectId& id) {
    const auto* object = game_object(id);
    if (!object) return false;
    const auto* member = prefab_instance_link(id);
    if (member && (member->outer_instance_root_id.valid() ||
        (member->source_prefab && !member->source_prefab->nested_models.empty() && member->instance_root_id != id)))
        return false;
    if (!member || member->instance_root_id == id || !is_generated_model_prefab_member(id))
        return remove_game_object_for_command(id);
    if (member->source_prefab && sentwin::scene::model_prefab_has_skin(*member->source_prefab))
        return false;
    const auto root_id = member->instance_root_id;
    auto& root = prefab_instance_links_.at(root_id);
    auto overrides = std::make_shared<sentwin::scene::GeneratedPrefabOverrides>();
    if (root.generated_overrides) *overrides = *root.generated_overrides;
    const auto mark = [&](auto&& self, const GameObject& entry) -> void {
        const auto* link = prefab_instance_link(entry.id());
        if (link && link->instance_root_id == root_id && !link->orphan)
            overrides->removed_nodes.insert(link->prefab_node_id.value);
        for (const auto& child : entry.children()) self(self, *game_object(child));
    };
    mark(mark, *object);
    if (!remove_game_object_for_command(id)) return false;
    root.generated_overrides = std::move(overrides);
    ++content_generation_;
    return true;
}

bool Scene::generated_prefab_owns_mesh_renderer(const GameObjectId& id) const {
    const auto* link = prefab_instance_link(id);
    if (!link || !link->source_prefab || link->orphan || !is_generated_model_prefab_member(id)) return false;
    const auto& nodes = link->source_prefab->nodes;
    const auto node = std::ranges::find(nodes, link->prefab_node_id, &sentwin::scene::PrefabNodeData::id);
    return node != nodes.end() && std::ranges::any_of(node->components, [](const auto& component) {
        return std::holds_alternative<sentwin::scene::MeshRendererSnapshot>(component);
    });
}

void Scene::set_generated_prefab_mesh_removed(const GameObjectId& id, bool removed) {
    if (!generated_prefab_owns_mesh_renderer(id)) return;
    const auto& member = prefab_instance_links_.at(id);
    auto& root = prefab_instance_links_.at(member.instance_root_id);
    auto overrides = std::make_shared<sentwin::scene::GeneratedPrefabOverrides>();
    if (root.generated_overrides) *overrides = *root.generated_overrides;
    if (removed) overrides->removed_mesh_renderers.insert(member.prefab_node_id.value);
    else overrides->removed_mesh_renderers.erase(member.prefab_node_id.value);
    root.generated_overrides = std::move(overrides);
    ++content_generation_;
}

const MeshRendererComponent* Scene::embedded_model_renderer(const GameObjectId& id) const {
    const auto* object = game_object(id);
    const auto* mesh = object ? object->component<MeshRendererComponent>() : nullptr;
    return mesh && mesh->embedded_model() ? mesh : nullptr;
}

bool Scene::matches_embedded_material_slot(const GameObjectId& id, const sentwin::scene::EmbeddedModelSlot& slot) const {
    const auto* link = prefab_instance_link(id);
    if (!link || !is_generated_model_prefab_member(id)) return true;
    if (!link->source_prefab) return false;
    if (link->orphan) return true; // only the held exact Artifact can supply these ranges
    const auto& nodes = link->source_prefab->nodes;
    const auto node = std::ranges::find(nodes, link->prefab_node_id, &sentwin::scene::PrefabNodeData::id);
    if (node == nodes.end()) return false;
    for (const auto& component : node->components) {
        if (const auto* renderer = std::get_if<sentwin::scene::MeshRendererSnapshot>(&component);
            renderer && renderer->embedded_model) {
            const auto* original = renderer->embedded_model->find_slot(slot.slot_id);
            return original && original->mesh == slot.mesh;
        }
    }
    // A removed renderer can remain as a conflict, using its old exact binding.
    const auto* renderer = embedded_model_renderer(id);
    return renderer && renderer->embedded_model()->generation !=
        sentwin::scene::model_prefab_binding(*link->source_prefab)->generation;
}

std::shared_ptr<const std::vector<glm::mat4>> Scene::skin_palette_for(const GameObjectId& id,
    const sentwin::scene::EmbeddedModelMesh& binding, const sentwin::assets::SkeletonAsset& skeleton,
    const AssetHandle& mesh) const {
    using sentwin::assets::valid_skin_matrix;
    const auto* link = prefab_instance_link(id);
    if (!link || link->orphan || link->prefab_asset_uuid != skeleton.prefab || link->prefab_node_id.value != binding.skin_owner ||
        binding.skeleton != skeleton.handle || binding.model != skeleton.model) return {};
    const auto skin = std::ranges::find(skeleton.meshes, mesh, &sentwin::assets::SkinMeshBinding::mesh);
    if (skin == skeleton.meshes.end() || skin->owner_node != binding.skin_owner) return {};
    const auto* root = game_object(link->instance_root_id);
    const auto* placement = root ? root->component<TransformComponent>() : nullptr;
    if (!placement || !valid_skin_matrix(placement->world_transform())) return {};
    std::map<std::string_view, std::pair<const GameObject*, const TransformComponent*>> transforms;
    for (const auto& [object_id, member] : prefab_instance_links_) {
        if (member.instance_root_id != link->instance_root_id || member.orphan) continue;
        const auto* object = game_object(object_id);
        if (object) transforms.emplace(member.prefab_node_id.value, std::pair{object, object->component<TransformComponent>()});
    }
    const auto in_mesh_bind = glm::inverse(skin->bind_model) * glm::inverse(placement->world_transform());
    auto palette = std::make_shared<std::vector<glm::mat4>>();
    palette->reserve(skin->joints.size());
    for (const auto& joint : skin->joints) {
        const auto found = transforms.find(joint.bone);
        if (found == transforms.end() || !found->second.second) return {};
        const auto matrix = in_mesh_bind * model_animation_world(*found->second.first, *found->second.second) * joint.inverse_bind;
        if (!valid_skin_matrix(matrix)) return {};
        palette->push_back(matrix);
    }
    return palette;
}

std::span<const std::shared_ptr<const sentwin::assets::AnimationAsset>> Scene::model_animation_clips(const GameObjectId& id) const {
    const auto* link = prefab_instance_link(id);
    if (!link || id != link->instance_root_id || !link->source_prefab) return {};
    const auto* binding = sentwin::scene::model_prefab_binding(*link->source_prefab);
    if (!binding) return {};
    const auto* published = asset_manager_.persistent_artifact_registry().find_model_prefab(binding->prefab.uuid);
    if (!published || published->uuid != binding->model.uuid || published->model_generation != binding->generation)
        return {};
    const auto loaded = embedded_models_.find({binding->model.uuid, binding->generation});
    return loaded == embedded_models_.end() ? std::span<const std::shared_ptr<const sentwin::assets::AnimationAsset>>{} :
        std::span(loaded->second.animations);
}

bool Scene::set_model_animation(const GameObjectId& id, std::optional<sentwin::scene::ModelAnimationPlayback> playback) {
    auto link = prefab_instance_links_.find(id);
    if (runtime_updates_enabled_ || runtime_stop_requested_ || asset_manager_.project_context().runtime_read_only ||
        link == prefab_instance_links_.end() || link->second.instance_root_id != id || !link->second.source_prefab ||
        !sentwin::scene::model_prefab_has_skin(*link->second.source_prefab) || (playback && !playback->valid()))
        return false;
    link->second.animation = std::move(playback);
    model_animation_state_.erase(id);
    ++content_generation_;
    return true;
}

bool Scene::set_model_animation_running(const GameObjectId& id, bool running) {
    const auto* link = prefab_instance_link(id);
    if (!runtime_updates_enabled_ || runtime_stop_requested_ || !link || id != link->instance_root_id || !link->animation)
        return false;
    model_animation_state_[id] = {link->animation->offset_seconds, running};
    render_data_cache_dirty_ = true;
    ++content_generation_;
    return true;
}

bool Scene::model_animation_running(const GameObjectId& id) const {
    const auto state = model_animation_state_.find(id);
    return state != model_animation_state_.end() && state->second.running && state->second.diagnostic.empty();
}

std::string Scene::model_animation_diagnostic(const GameObjectId& id) const {
    const auto* link = prefab_instance_link(id);
    if (!link || !link->animation) return {};
    const auto state = model_animation_state_.find(id);
    if (state != model_animation_state_.end() && !state->second.diagnostic.empty()) return state->second.diagnostic;
    const auto clips = model_animation_clips(id);
    if (std::ranges::none_of(clips, [&](const auto& clip) { return clip->handle == link->animation->clip; }))
        return "Selected Clip is unavailable. Check the rig publication or select an available Clip.";
    return {};
}

void Scene::tick_model_animations(float delta_time) {
    using sentwin::assets::sample_animation_keys;
    bool changed = false;
    std::erase_if(model_animation_state_, [&](const auto& item) {
        const auto* link = prefab_instance_link(item.first);
        if (link && link->animation) return false;
        changed |= !item.second.local_pose.empty();
        return true;
    });
    for (const auto& [id, link] : prefab_instance_links_) {
        if (id != link.instance_root_id || !link.animation) continue;
        const auto& settings = *link.animation;
        auto& state = model_animation_state_.try_emplace(id,
            ModelAnimationState{settings.offset_seconds, settings.autoplay}).first->second;
        if (!state.running) continue;
        const auto clips = model_animation_clips(id);
        const auto clip = std::ranges::find_if(clips, [&](const auto& item) { return item->handle == settings.clip; });
        const auto clear_pose = [&](const char* diagnostic) {
            changed |= !state.local_pose.empty();
            state.local_pose.clear();
            state.diagnostic = diagnostic;
        };
        if (clip == clips.end()) {
            clear_pose("Selected Clip is unavailable. The instance uses its authored pose.");
            continue;
        }
        std::map<std::string_view, const GameObject*> by_bone;
        for (const auto& [object, member] : prefab_instance_links_)
            if (member.instance_root_id == id && !member.orphan)
                by_bone.emplace(member.prefab_node_id.value, game_object(object));
        std::unordered_map<GameObjectId, glm::mat4> pose;
        const double delta = std::isfinite(delta_time) && delta_time > 0 ? double(delta_time) * settings.speed : 0.0;
        const double seconds = (*clip)->sample_time(state.seconds + delta, settings.loop);
        for (const auto& track : (*clip)->tracks) {
            const auto found = by_bone.find(track.bone);
            const auto* object = found == by_bone.end() ? nullptr : found->second;
            const auto* transform = object ? object->component<TransformComponent>() : nullptr;
            if (!transform) break;
            auto local = transform->local_transform();
            const auto mix = [](const glm::vec3& a, const glm::vec3& b, float fraction) { return glm::mix(a, b, fraction); };
            local.position = sample_animation_keys(track.translations, seconds, local.position, mix);
            local.scale = sample_animation_keys(track.scales, seconds, local.scale, mix);
            local.rotation = sample_animation_keys(track.rotations, seconds, local.rotation,
                [](const glm::quat& a, const glm::quat& b, float fraction) {
                    return glm::normalize(glm::slerp(a, b, fraction));
                });
            const auto matrix = local.matrix();
            if (!sentwin::assets::valid_skin_matrix(matrix)) break;
            pose.emplace(object->id(), matrix);
        }
        if (pose.size() != (*clip)->tracks.size()) {
            clear_pose("Clip tracks have missing joints or invalid poses. The instance uses its authored pose.");
            continue;
        }
        state.diagnostic.clear();
        changed |= state.local_pose != pose;
        state.local_pose = std::move(pose);
        state.seconds = seconds;
    }
    if (changed) {
        render_data_cache_dirty_ = true;
        ++content_generation_;
    }
}

glm::mat4 Scene::model_animation_world(const GameObject& object, const TransformComponent& authored) const {
    if (model_animation_state_.empty()) return authored.world_transform();
    const auto* link = prefab_instance_link(object.id());
    if (!link) return authored.world_transform();
    const auto state = model_animation_state_.find(link->instance_root_id);
    if (state == model_animation_state_.end() || state->second.local_pose.empty()) return authored.world_transform();
    glm::mat4 world(1.f);
    const auto* current = &object;
    while (current && current->id() != link->instance_root_id) {
        const auto* transform = current->component<TransformComponent>();
        if (!transform) return authored.world_transform();
        const auto sampled = state->second.local_pose.find(current->id());
        world = (sampled == state->second.local_pose.end() ? transform->local_transform().matrix() : sampled->second) * world;
        current = game_object(current->parent_id());
    }
    const auto* placement = current ? current->component<TransformComponent>() : nullptr;
    return placement ? placement->world_transform() * world : authored.world_transform();
}

ModelInstance* Scene::publish_embedded_model(ModelInstanceCreateInfo info,
    std::string generation, std::map<std::string, std::vector<std::string>> slots,
    std::string* error) {
    if (!runtime_requests_allowed_ || !info.model || generation.empty() || slots.empty()) return nullptr;
    const auto uuid = info.model->handle.uuid;
    const auto* published_source = asset_manager_.persistent_artifact_registry().find(uuid);
    if (!published_source || published_source->state != sentwin::assets::ArtifactLifecycleState::Valid ||
        published_source->model_generation != generation || published_source->model_prefab.uuid.empty()) {
        if (error) *error = "Embedded Model publication belongs to an expired Artifact generation";
        return nullptr;
    }
    auto metadata = info.meshes;
    auto skeleton = info.skeleton;
    auto animations = std::move(info.animations);
    info.game_object_id = {};
    info.parent_id = {};
    auto resources = ModelInstance::create(std::move(info), error);
    if (!resources) return nullptr;
    auto& published = embedded_models_[{uuid, std::move(generation)}];
    published = {std::move(resources), std::move(metadata), std::move(slots), std::move(skeleton), std::move(animations)};
    render_data_cache_dirty_ = true;
    ++content_generation_;
    return published.resources.get();
}

void Scene::remove_embedded_model(const std::string& model_uuid) {
    const auto removed = model_uuid.empty() ? embedded_models_.size() :
        std::erase_if(embedded_models_, [&](const auto& entry) { return entry.first.first == model_uuid; });
    if (model_uuid.empty()) embedded_models_.clear();
    if (removed) {
        render_data_cache_dirty_ = true;
        ++content_generation_;
    }
}

bool Scene::has_embedded_model_resources(const sentwin::scene::EmbeddedModelMesh& binding) const {
    return embedded_models_.contains({binding.model.uuid, binding.generation});
}

void Scene::release_unused_embedded_models() {
    if (embedded_models_.empty()) return;
    const auto& models = extract_render_data().models;
    const auto removed = std::erase_if(embedded_models_, [&](const auto& entry) {
        return std::ranges::none_of(models, [&](const auto& model) {
            return model.model_ref.uuid == entry.first.first && model.embedded_generation == entry.first.second;
        });
    });
    if (removed) {
        render_data_cache_dirty_ = true;
        ++content_generation_;
    }
}

void Scene::notify_game_object_changed(const GameObjectId& id) {
    if (game_objects_.find(id) == nullptr) return;
    if (subtree_has_local_light(id)) ++local_lighting_generation_;
    game_objects_.update_world_transforms();
    if (const GameObject* object = game_objects_.find(id)) {
        if (object->component<CameraComponent>() != nullptr) {
            game_camera_.game_object_id = id;
            sync_camera_from_game_object();
            ++camera_generation_;
        }
        if (object->component<DirectionalLightComponent>() != nullptr) {
            directional_light_.game_object_id = id;
            sync_directional_light_from_game_object();
            ++lighting_generation_;
        }
    }
    for (const std::unique_ptr<ModelInstance>& instance : model_instances_) {
        if (instance) sync_model_instance_from_game_object(*instance);
    }
    render_data_cache_dirty_ = true;
    ++content_generation_;
}

bool Scene::notify_component_changed(
    const GameObjectId& id,
    ComponentType component_type,
    sentwin::scene::ComponentPropertyChangeImpact impacts) {
    const GameObject* object = game_objects_.find(id);
    if (object == nullptr || object->component(component_type) == nullptr)
        return false;
    using Impact = sentwin::scene::ComponentPropertyChangeImpact;
    if (sentwin::scene::has_change_impact(impacts, Impact::Camera)) {
        game_camera_.game_object_id = id;
        sync_camera_from_game_object();
        ++camera_generation_;
    }
    if (sentwin::scene::has_change_impact(impacts, Impact::Lighting)) {
        directional_light_.game_object_id = id;
        sync_directional_light_from_game_object();
        ++lighting_generation_;
    }
    if (sentwin::scene::has_change_impact(impacts, Impact::ShadowSettings))
        ++shadow_settings_generation_;
    if (sentwin::scene::has_change_impact(impacts, Impact::LocalLighting))
        ++local_lighting_generation_;
    if (sentwin::scene::has_change_impact(impacts, Impact::RenderData) ||
        sentwin::scene::has_change_impact(impacts, Impact::RenderProxy) ||
        sentwin::scene::has_change_impact(impacts, Impact::Bounds) ||
        sentwin::scene::has_change_impact(impacts, Impact::Picking) ||
        sentwin::scene::has_change_impact(impacts, Impact::Visibility) ||
        sentwin::scene::has_change_impact(impacts, Impact::Material) ||
        sentwin::scene::has_change_impact(impacts, Impact::Pipeline)) {
        render_data_cache_dirty_ = true;
    }
    ++content_generation_;
    if (!render_data_cache_dirty_ && sentwin::scene::has_change_impact(impacts, Impact::LocalLighting)) {
        // A configuration edit must not snap an already-published interpolated
        // pose back to the authoritative physics pose within this frame.
        patch_cached_local_lights(id, nullptr);
        render_data_cache_.generation = content_generation_;
        render_data_cache_.local_lighting_generation = local_lighting_generation_;
    }
    return true;
}

void Scene::notify_game_object_reparented(
    const sentwin::scene::GameObjectReparentPlan& plan) {
    if (plan.kind == sentwin::scene::GameObjectReparentKind::NoChange ||
        game_objects_.find(plan.request.object_id) == nullptr) {
        return;
    }

    // GameObjectContainer has already refreshed the moved subtree's world
    // transforms. Only ModelInstances owned by that subtree need their root
    // transform propagated into ModelNode/chunk bounds. Unrelated instances
    // keep their Transform/Bounds/RenderProxy generations unchanged.
    sync_model_instances_in_subtree(plan.request.object_id);
    if (subtree_has_local_light(plan.request.object_id)) ++local_lighting_generation_;
    render_data_cache_dirty_ = true;
    ++content_generation_;
}

bool Scene::subtree_has_local_light(const GameObjectId& root_id) const {
    const auto* object = game_objects_.find(root_id);
    if (!object) return false;
    if (object->component<PointLightComponent>() || object->component<SpotLightComponent>()) return true;
    for (const auto& child : object->children())
        if (subtree_has_local_light(child)) return true;
    return false;
}

void Scene::patch_cached_local_lights(const GameObjectId& id, const glm::mat4* matrix) {
    if (render_data_cache_dirty_) return;
    const auto* object = game_objects_.find(id);
    if (!object) return; // Topology changes use full extraction.
    auto& lights = render_data_cache_.local_lights;
    auto found = std::lower_bound(lights.begin(), lights.end(), id,
        [](const auto& value, const auto& key) { return value.game_object_id < key; });
    while (found != lights.end() && found->game_object_id == id) {
        read_local_light_config(*object, found->kind, found->light, found->spot_angles,&found->component_identity);
        found->active = game_objects_.active_in_hierarchy(id);
        if (matrix) found->world_transform = *matrix;
        ++found;
    }
}

bool Scene::sync_model_instances_in_subtree(const GameObjectId& root_id) {
    GameObject* object = game_objects_.find(root_id);
    if (object == nullptr) return false;
    bool changed = false;
    if (ModelComponent* model = object->component<ModelComponent>()) {
        if (ModelInstance* instance = model->runtime_instance())
            changed |= sync_model_instance_from_game_object(*instance);
    }
    for (const GameObjectId& child_id : object->children())
        changed |= sync_model_instances_in_subtree(child_id);
    return changed;
}

bool Scene::game_object_active_in_hierarchy(
    const GameObjectId& id) const {
    return game_objects_.active_in_hierarchy(id);
}

const std::vector<std::unique_ptr<GameObject>>&
Scene::game_objects() const {
    return game_objects_.objects();
}

std::size_t Scene::mark_script_asset_missing(
    const std::string& script_asset_uuid, std::string diagnostic) {
    if (script_asset_uuid.empty()) return 0;
    std::size_t affected = 0;
    for (const auto& object : game_objects_.objects()) {
        auto* script = object->component<sentwin::scene::ScriptComponent>();
        if (!script || script->script_asset_uuid() != script_asset_uuid)
            continue;
        script->set_runtime_status(
            sentwin::scene::ScriptRuntimeState::Missing, diagnostic);
        ++affected;
    }
    return affected;
}

const SceneRenderData& Scene::extract_render_data() const {
    fd::Scope profile(fd::Stage::SceneExtract);
    fd::count(render_data_cache_dirty_ ? fd::Counter::ExtractRebuild : fd::Counter::ExtractHit);
    if (!render_data_cache_dirty_) return render_data_cache_;
    std::vector<ModelRenderProxy> previous_models =
        std::move(render_data_cache_.models);
    SceneRenderData result;
    result.generation = content_generation_;
    result.extraction_scope = render_extraction_scope_;
    result.camera_generation = camera_generation_;
    result.lighting_generation = lighting_generation_;
    result.local_lighting_generation = local_lighting_generation_;
    result.shadow_settings_generation = shadow_settings_generation_;
    result.mesh_renderer_generation = mesh_renderer_generation_;
    result.mesh_renderers.reserve(game_objects_.size());
    result.models.reserve(model_instances_.size());
    for (const std::unique_ptr<GameObject>& object :
         game_objects_.objects()) {
        if (!object) continue;
        if (const auto* transform = object->component<TransformComponent>()) {
            for (const auto kind : {sentwin::scene::LocalLightKind::Point, sentwin::scene::LocalLightKind::Spot}) {
                sentwin::scene::LocalLightRenderData light;
                light.kind = kind;
                if (!read_local_light_config(*object, kind, light.light, light.spot_angles,&light.component_identity)) continue;
                light.game_object_id = object->id();
                light.active = game_objects_.active_in_hierarchy(object->id());
                light.world_transform = transform->world_transform();
                result.local_lights.push_back(std::move(light));
            }
        }
        if (const MeshRendererComponent* renderer =
                object->component<MeshRendererComponent>()) {
            glm::mat4 world_transform(1.0f);
            if (const TransformComponent* transform =
                    object->component<TransformComponent>())
                world_transform = model_animation_world(*object, *transform);
            if (const auto& embedded = renderer->embedded_model()) {
                ModelRenderProxy proxy;
                proxy.game_object_id = object->id();
                proxy.selection_id = {object->id(), kInvalidRenderProxyNodeIndex};
                proxy.active = game_objects_.active_in_hierarchy(object->id());
                proxy.model_ref = embedded->model;
                proxy.embedded_generation = embedded->generation;
                proxy.embedded_material_generation = material_binding_generation_;
                proxy.source_update_generation = content_generation_;
                const auto loaded = embedded_models_.find({embedded->model.uuid, embedded->generation});
                if (loaded != embedded_models_.end()) {
                    const auto& resources = loaded->second;
                    RenderProxyNode node;
                    node.node_index = 0;
                    node.name = object->name();
                    node.transform = world_transform;
                    node.world_transform_generation = content_generation_;
                    node.bounds_generation = content_generation_;
                    Aabb local_bounds = Aabb::invalid();
                    node.selection_id = proxy.selection_id;
                    uint32_t binding_index = 0;
                    std::shared_ptr<ModelRenderMaterialOverrides> overrides;
                    std::shared_ptr<const std::vector<glm::mat4>> palette;
                    for (const auto& slot : embedded->slots) {
                        const auto mesh = resources.meshes.find(slot.mesh.uuid);
                        const auto slots = resources.slots.find(slot.mesh.uuid);
                        if (mesh == resources.meshes.end() || slots == resources.slots.end() ||
                            !mesh->second.metadata || slot.submesh_index >= slots->second.size() ||
                            slot.submesh_index >= mesh->second.metadata->submeshes.size() ||
                            slots->second[slot.submesh_index] != slot.slot_id) {
                            proxy.mesh_ranges.clear();
                            break;
                        }
                        const auto& binding = mesh->second;
                        if (slot.submesh_index == 0) {
                            palette.reset();
                            if (binding.skin_source) {
                                if (!resources.skeleton || !sentwin::assets::valid_skin_matrix(world_transform)) {
                                    proxy.mesh_ranges.clear(); break;
                                }
                                palette = skin_palette_for(object->id(), *embedded, *resources.skeleton, slot.mesh);
                                if (!palette) { proxy.mesh_ranges.clear(); break; }
                                const auto& vertices = binding.skin_source->geometry.vertices;
                                Aabb posed = Aabb::invalid();
                                for (std::size_t i = 0; i < vertices.positions.size(); ++i) {
                                    const auto p = sentwin::assets::skin_position(vertices, i, *palette);
                                    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
                                        posed = Aabb::invalid(); break;
                                    }
                                    posed.expand(p);
                                }
                                if (!posed.valid()) { proxy.mesh_ranges.clear(); break; }
                                local_bounds.expand(posed);
                            }
                        }
                        const auto& submesh = binding.metadata->submeshes[slot.submesh_index];
                        RenderProxyMeshRange range;
                        range.mesh_ref = slot.mesh;
                        range.material_key = submesh.material_ref;
                        range.node_index = 0;
                        range.submesh_index = slot.submesh_index;
                        if (slot.submesh_index == 0) ++binding_index;
                        range.mesh_binding_index = binding_index;
                        range.first_index = submesh.first_index;
                        range.index_count = submesh.index_count;
                        range.content_version = binding.content_version;
                        range.metadata = binding.metadata;
                        range.geometry_ready = true;
                        range.skin_palette = palette;
                        if (!palette) local_bounds.expand(submesh.bounds);
                        if (slot.submesh_index == 0)
                            for (const auto& chunk : binding.metadata->chunks)
                                range.chunk_world_bounds.push_back(chunk.bounds.transformed(world_transform));
                        proxy.mesh_ranges.push_back(std::move(range));
                        const auto authored = embedded->material_overrides.find(slot.slot_id);
                        const auto& inherited = resources.resources->material_source_uuid(submesh.material_ref);
                        const bool has_override = authored != embedded->material_overrides.end() &&
                            matches_embedded_material_slot(object->id(), slot);
                        const auto& effective = has_override ? authored->second : slot.material.uuid;
                        if (!effective.empty() && (has_override || effective != inherited)) {
                            const auto material = asset_manager_.loaded_material_asset(effective);
                            static const auto missing = resolve_model_material(material_surface_data(make_missing_material_asset(), true));
                            if (!overrides) overrides = std::make_shared<ModelRenderMaterialOverrides>();
                            (*overrides)[slot.mesh.uuid].emplace(slot.submesh_index,
                                ModelRenderMaterialOverride{{effective},
                                    std::make_shared<ModelInstanceMaterial>(
                                        material ? resolve_model_material(material_surface_data(*material, true)) : missing)});
                        }
                    }
                    if (!proxy.mesh_ranges.empty()) {
                        // Match the legacy node's world AABB, including rotated
                        // multi-range meshes. Chunk bounds remain per chunk.
                        node.world_bounds = local_bounds.transformed(world_transform);
                        node.mesh_range_count = static_cast<uint32_t>(proxy.mesh_ranges.size());
                        node.hierarchy_world_bounds = node.world_bounds;
                        proxy.nodes.push_back(std::move(node));
                        proxy.embedded_resources = resources.resources;
                        proxy.embedded_materials = std::move(overrides);
                        proxy.runtime_instance = resources.resources.get();
                        proxy.render_ready = proxy.runtime_instance->render_ready();
                        proxy.source_resource_binding_version = proxy.runtime_instance->resource_binding_version();
                    }
                }
                result.models.push_back(std::move(proxy));
            } else result.mesh_renderers.push_back({
                object->id(),
                game_objects_.active_in_hierarchy(object->id()),
                renderer,
                world_transform,
                renderer->mesh().asset
                    ? renderer->mesh().asset->local_bounds()
                    : Aabb::invalid(),
                renderer->mesh().asset
                    ? renderer->mesh().asset->local_bounds().transformed(
                          world_transform)
                    : Aabb::invalid(),
                renderer->mesh().asset != nullptr,
                renderer->mesh().handle
            });
        }
        if (const ModelComponent* model = object->component<ModelComponent>();
            model && !embedded_model_renderer(object->id())) {
            if (model->runtime_instance() &&
                model->runtime_instance()->runtime_detached())
                continue;
            const auto previous = std::find_if(
                previous_models.begin(),
                previous_models.end(),
                [&](const ModelRenderProxy& proxy) {
                    return proxy.game_object_id == object->id();
                });
            if (previous == previous_models.end()) {
                ModelRenderProxy proxy =
                    extract_model_render_proxy(*object, *model);
                proxy.active = game_objects_.active_in_hierarchy(
                    object->id());
                result.models.push_back(std::move(proxy));
            } else {
                ModelRenderProxy proxy = std::move(*previous);
                update_model_render_proxy(proxy, *object, *model);
                proxy.active = game_objects_.active_in_hierarchy(
                    object->id());
                result.models.push_back(std::move(proxy));
            }
        }
        if (const CameraComponent* camera =
                object->component<CameraComponent>()) {
            if (object->id() == game_camera_.game_object_id) {
                Transform transform;
                if (const TransformComponent* component =
                        object->component<TransformComponent>())
                    transform.set_from_matrix(component->world_transform());
                result.camera = {
                    object->id(),
                    game_objects_.active_in_hierarchy(object->id()),
                    transform,
                    camera->field_of_view_degrees(),
                    camera->near_plane(),
                    camera->far_plane()
                };
            }
        }
        if (const DirectionalLightComponent* light =
                object->component<DirectionalLightComponent>()) {
            if (object->id() == directional_light_.game_object_id) {
                Transform transform;
                if (const TransformComponent* component =
                        object->component<TransformComponent>())
                    transform.set_from_matrix(component->world_transform());
                result.directional_light = {
                    object->id(),
                    game_objects_.active_in_hierarchy(object->id()),
                    transform,
                    light->color(),
                    light->intensity(),
                    light->cast_shadows(),
                    light->shadow_strength(),
                    light->shadow_bias(),
                    light->shadow_normal_bias(),
                    light->shadow_distance(),
                    light->shadow_resolution()
                };
            }
        }
    }
    std::sort(result.local_lights.begin(), result.local_lights.end(),
        sentwin::scene::local_light_key_less);
    render_data_cache_ = std::move(result);
    render_data_cache_dirty_ = false;
    return render_data_cache_;
}


ModelInstance* Scene::create_model_instance(
    ModelInstanceCreateInfo create_info,
    std::string* error) {
    if (!runtime_requests_allowed_) {
        if (error) *error = "Scene no longer accepts Runtime requests";
        return nullptr;
    }
    std::unique_ptr<ModelInstance> instance =
        ModelInstance::create(std::move(create_info), error);
    if (!instance) return nullptr;
    ModelInstance* result = instance.get();
    for(const auto& [slot,uuid]:result->material_remaps())
        if(const auto shared=asset_manager_.loaded_material_asset(uuid))
            result->publish_material(uuid,material_surface_data(*shared,true));
    render_data_cache_dirty_ = true;
    ++content_generation_;
    model_instances_.push_back(std::move(instance));
    attach_model_game_object(*result);
    SENTWIN_INFO("Model instance created: '{}' ({} nodes)",
        result->name(), result->nodes().size());
    return result;
}

std::vector<std::unique_ptr<ModelInstance>>& Scene::model_instances() {
    return model_instances_;
}

const std::vector<std::unique_ptr<ModelInstance>>& Scene::model_instances() const {
    return model_instances_;
}

ModelInstance* Scene::duplicate_model_instance(const ModelInstance* source) {
    if (source == nullptr) return nullptr;
    const auto source_it = std::find_if(
        model_instances_.begin(),
        model_instances_.end(),
        [source](const std::unique_ptr<ModelInstance>& instance) {
            return instance.get() == source;
        });
    if (source_it == model_instances_.end()) return nullptr;

    const std::string base_name = source->name() + " Copy";
    std::string unique_name = base_name;
    for (uint32_t suffix = 2; std::any_of(
             model_instances_.begin(),
             model_instances_.end(),
             [&unique_name](const std::unique_ptr<ModelInstance>& instance) {
                 return instance && instance->name() == unique_name;
             });
         ++suffix) {
        unique_name = base_name + " " + std::to_string(suffix);
    }

    std::unique_ptr<ModelInstance> duplicate = source->clone(unique_name);
    const auto* source_object=game_object_for_model(source);
    const auto* source_component=source_object?source_object->component<ModelComponent>():nullptr;
    const auto overrides=source_component?source_component->material_overrides():ModelMaterialOverrides{};
    duplicate->transform().position.x += 0.25f;
    duplicate->update_world_transforms();
    ModelInstance* result = duplicate.get();
    model_instances_.push_back(std::move(duplicate));
    auto& duplicate_object=attach_model_game_object(*result);
    duplicate_object.component<ModelComponent>()->set_material_overrides(overrides);
    resolve_model_material_bindings(duplicate_object.id());
    render_data_cache_dirty_ = true;
    ++content_generation_;
    SENTWIN_INFO("Duplicated Model Instance: '{}'", result->name());
    return result;
}

bool Scene::remove_model_instance(const ModelInstance* instance) {
    const auto found = std::find_if(
        model_instances_.begin(),
        model_instances_.end(),
        [instance](const std::unique_ptr<ModelInstance>& candidate) {
            return candidate.get() == instance;
        });
    if (found == model_instances_.end()) return false;
    ModelInstanceDeletionContext deletion;
    deletion.model_uuid = (*found)->model_ref().uuid;
    deletion.instance_name = (*found)->name();
    if (const GameObject* object = game_object_for_model(found->get()))
        deletion.game_object_id = object->id();
    for (const ModelInstanceNode& node : (*found)->nodes()) {
        for (const ModelInstanceMeshBinding& binding : node.meshes) {
            if (binding.mesh_ref.uuid.empty()) continue;
            if (std::find(
                    deletion.mesh_uuids.begin(),
                    deletion.mesh_uuids.end(),
                    binding.mesh_ref.uuid) == deletion.mesh_uuids.end()) {
                deletion.mesh_uuids.push_back(binding.mesh_ref.uuid);
            }
        }
    }
    const auto deletion_begin = std::chrono::steady_clock::now();
    (*found)->set_runtime_detached(true);
    if (model_instance_deletion_observer_)
        model_instance_deletion_observer_(true, deletion, 0.0);
    SENTWIN_INFO("Deleted Model Instance: '{}'", (*found)->name());
    if (GameObject* object = game_object_for_model(found->get())) {
        game_objects_.remove(object->id());
    }
    model_instances_.erase(found);
    render_data_cache_dirty_ = true;
    ++content_generation_;
    if (model_instance_deletion_observer_) {
        const double elapsed_milliseconds =
            std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - deletion_begin).count();
        model_instance_deletion_observer_(
            false, deletion, elapsed_milliseconds);
    }
    return true;
}

size_t Scene::remove_model_instances(
    const std::string& model_uuid,
    bool mark_missing) {
    if (model_uuid.empty()) return 0;
    last_model_cleanup_queued_ = 0;
    last_model_cleanup_queued_bytes_ = 0;
    size_t removed = 0;
    std::set<std::string> embedded_meshes;
    for (const auto& object : game_objects_.objects()) {
        const auto* renderer = embedded_model_renderer(object->id());
        if (!renderer || renderer->embedded_model()->model.uuid != model_uuid) continue;
        for (const auto& slot : renderer->embedded_model()->slots)
            embedded_meshes.insert(slot.mesh.uuid);
    }
    if (!embedded_meshes.empty()) {
        ModelInstanceDeletionContext deletion;
        deletion.model_uuid = model_uuid;
        deletion.instance_name = "Generated Model Prefab";
        deletion.detach_all_model_instances = true;
        deletion.mesh_uuids.assign(embedded_meshes.begin(), embedded_meshes.end());
        if (model_instance_deletion_observer_)
            model_instance_deletion_observer_(true, deletion, 0.0);
        remove_embedded_model(model_uuid);
        last_model_cleanup_queued_ += deletion.cleanup_queued;
        last_model_cleanup_queued_bytes_ += deletion.cleanup_queued_bytes;
        if (model_instance_deletion_observer_)
            model_instance_deletion_observer_(false, deletion, 0.0);
    }
    for (auto iterator = model_instances_.begin();
         iterator != model_instances_.end();) {
        if (!*iterator || (*iterator)->model_ref().uuid != model_uuid) {
            ++iterator;
            continue;
        }

        ModelInstance* instance = iterator->get();
        GameObject* object = game_object_for_model(instance);

        ModelInstanceDeletionContext deletion;
        deletion.detach_all_model_instances = true;
        deletion.model_uuid = instance->model_ref().uuid;
        deletion.instance_name = instance->name();
        if (object != nullptr) deletion.game_object_id = object->id();
        for (const ModelInstanceNode& node : instance->nodes()) {
            for (const ModelInstanceMeshBinding& binding : node.meshes) {
                if (binding.mesh_ref.uuid.empty()) continue;
                if (std::find(
                        deletion.mesh_uuids.begin(),
                        deletion.mesh_uuids.end(),
                        binding.mesh_ref.uuid) ==
                    deletion.mesh_uuids.end()) {
                    deletion.mesh_uuids.push_back(binding.mesh_ref.uuid);
                }
            }
        }

        const auto deletion_begin = std::chrono::steady_clock::now();
        instance->set_runtime_detached(true);
        if (model_instance_deletion_observer_)
            model_instance_deletion_observer_(true, deletion, 0.0);
        last_model_cleanup_queued_ += deletion.cleanup_queued;
        last_model_cleanup_queued_bytes_ +=
            deletion.cleanup_queued_bytes;

        if (mark_missing) {
            Transform missing_transform = instance->transform();
            if (object != nullptr) {
                if (const TransformComponent* transform =
                        object->component<TransformComponent>()) {
                    missing_transform = transform->local_transform();
                }
            }
            mark_model_missing({
                instance->model_ref(), instance->name(),
                missing_transform, instance->active(),
                object ? object->id() : GameObjectId{},
                object ? object->parent_id() : GameObjectId{},
                true});
        }

        if (object != nullptr && !mark_missing) {
            game_objects_.remove(object->id());
        }

        SENTWIN_INFO("Deleted Model Instance: '{}'", instance->name());
        iterator = model_instances_.erase(iterator);
        ++removed;
        render_data_cache_dirty_ = true;
        ++content_generation_;

        if (model_instance_deletion_observer_) {
            const double elapsed_milliseconds =
                std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - deletion_begin)
                    .count();
            model_instance_deletion_observer_(
                false, deletion, elapsed_milliseconds);
        }
    }
    return removed;
}

GameObject* Scene::game_object_for_model(ModelInstance* instance) {
    if (instance == nullptr) return nullptr;
    for (const std::unique_ptr<GameObject>& object :
         game_objects_.objects()) {
        if (ModelComponent* model = object->component<ModelComponent>();
            model != nullptr && model->runtime_instance() == instance) {
            return object.get();
        }
    }
    return nullptr;
}

const GameObject* Scene::game_object_for_model(
    const ModelInstance* instance) const {
    if (instance == nullptr) return nullptr;
    for (const std::unique_ptr<GameObject>& object :
         game_objects_.objects()) {
        if (const ModelComponent* model =
                object->component<ModelComponent>();
            model != nullptr && model->runtime_instance() == instance) {
            return object.get();
        }
    }
    return nullptr;
}

bool Scene::sync_model_instance_from_game_object(
    ModelInstance& instance) {
    GameObject* object = game_object_for_model(&instance);
    if (object == nullptr) {
        return instance.update_world_transforms();
    }
    const bool state_changed =
        instance.name() != object->name() ||
        instance.active() != object->active();
    instance.set_name(object->name());
    instance.set_active(object->active());
    if (const TransformComponent* transform =
            object->component<TransformComponent>()) {
        Transform world_transform = instance.transform();
        if (world_transform.set_from_matrix(
                transform->world_transform())) {
            instance.transform() = world_transform;
        }
    }
    return instance.update_world_transforms() || state_changed;
}

void Scene::sync_game_object_from_model_instance(
    ModelInstance& instance) {
    GameObject* object = game_object_for_model(&instance);
    if (object == nullptr) return;
    object->set_name(instance.name());
    object->set_active(instance.active());
    if (TransformComponent* transform =
            object->component<TransformComponent>()) {
        glm::mat4 parent_world(1.0f);
        if (const GameObject* parent =
                game_objects_.find(object->parent_id())) {
            if (const TransformComponent* parent_transform =
                    parent->component<TransformComponent>()) {
                parent_world = parent_transform->world_transform();
            }
        }
        Transform local_transform = transform->local_transform();
        if (local_transform.set_from_matrix(
                glm::inverse(parent_world) *
                instance.transform().matrix())) {
            transform->local_transform() = local_transform;
        }
    }
    if (ModelComponent* model = object->component<ModelComponent>()) {
        model->set_model_ref(instance.model_ref());
        model->set_runtime_instance(&instance);
    }
    game_objects_.update_world_transforms();
    render_data_cache_dirty_ = true;
    ++content_generation_;
}

CameraObject& Scene::game_camera() {
    return game_camera_;
}

const CameraObject& Scene::game_camera() const {
    return game_camera_;
}

LightObject& Scene::directional_light() {
    return directional_light_;
}

const LightObject& Scene::directional_light() const {
    return directional_light_;
}

GameObject* Scene::game_object_for_camera() {
    return game_objects_.find(game_camera_.game_object_id);
}

const GameObject* Scene::game_object_for_camera() const {
    return game_objects_.find(game_camera_.game_object_id);
}

GameObject* Scene::game_object_for_directional_light() {
    return game_objects_.find(directional_light_.game_object_id);
}

const GameObject* Scene::game_object_for_directional_light() const {
    return game_objects_.find(directional_light_.game_object_id);
}

void Scene::sync_camera_from_game_object() {
    GameObject* object = game_object_for_camera();
    if (object == nullptr) return;
    game_camera_.name = object->name();
    game_camera_.active = object->active();
    if (const TransformComponent* transform =
            object->component<TransformComponent>()) {
        Transform world = game_camera_.transform;
        if (world.set_from_matrix(transform->world_transform()))
            game_camera_.transform = world;
    }
    if (const CameraComponent* camera =
            object->component<CameraComponent>()) {
        game_camera_.field_of_view_degrees =
            camera->field_of_view_degrees();
        game_camera_.near_plane = camera->near_plane();
        game_camera_.far_plane = camera->far_plane();
    }
}

void Scene::sync_game_object_from_camera() {
    GameObject* object = game_object_for_camera();
    if (object == nullptr) return;
    object->set_name(game_camera_.name);
    object->set_active(game_camera_.active);
    if (TransformComponent* transform =
            object->component<TransformComponent>()) {
        transform->local_transform() = game_camera_.transform;
    }
    if (CameraComponent* camera = object->component<CameraComponent>()) {
        camera->set_field_of_view_degrees(
            game_camera_.field_of_view_degrees);
        camera->set_near_plane(game_camera_.near_plane);
        camera->set_far_plane(game_camera_.far_plane);
    }
    game_objects_.update_world_transforms();
}

void Scene::sync_directional_light_from_game_object() {
    GameObject* object = game_object_for_directional_light();
    if (object == nullptr) return;
    directional_light_.name = object->name();
    directional_light_.active = object->active();
    if (const TransformComponent* transform =
            object->component<TransformComponent>()) {
        Transform world = directional_light_.transform;
        if (world.set_from_matrix(transform->world_transform()))
            directional_light_.transform = world;
    }
    if (const DirectionalLightComponent* light =
            object->component<DirectionalLightComponent>()) {
        directional_light_.color = light->color();
        directional_light_.intensity = light->intensity();
        directional_light_.cast_shadows = light->cast_shadows();
        directional_light_.shadow_strength = light->shadow_strength();
        directional_light_.shadow_bias = light->shadow_bias();
        directional_light_.shadow_normal_bias = light->shadow_normal_bias();
        directional_light_.shadow_distance = light->shadow_distance();
        directional_light_.shadow_resolution = light->shadow_resolution();
    }
}

void Scene::sync_game_object_from_directional_light() {
    GameObject* object = game_object_for_directional_light();
    if (object == nullptr) return;
    object->set_name(directional_light_.name);
    object->set_active(directional_light_.active);
    if (TransformComponent* transform =
            object->component<TransformComponent>()) {
        transform->local_transform() = directional_light_.transform;
    }
    if (DirectionalLightComponent* light =
            object->component<DirectionalLightComponent>()) {
        light->set_color(directional_light_.color);
        light->set_intensity(directional_light_.intensity);
        light->set_cast_shadows(directional_light_.cast_shadows);
        light->set_shadow_strength(directional_light_.shadow_strength);
        light->set_shadow_bias(directional_light_.shadow_bias);
        light->set_shadow_normal_bias(directional_light_.shadow_normal_bias);
        light->set_shadow_distance(directional_light_.shadow_distance);
        light->set_shadow_resolution(directional_light_.shadow_resolution);
    }
    game_objects_.update_world_transforms();
}

GameObject& Scene::create_primitive_object(PrimitiveMeshType type) {
    const char* base_name = "Cube";
    switch (type) {
    case PrimitiveMeshType::Triangle: base_name = "Triangle"; break;
    case PrimitiveMeshType::Quad: base_name = "Quad"; break;
    case PrimitiveMeshType::Cube: break;
    case PrimitiveMeshType::Sphere: base_name = "Sphere"; break;
    case PrimitiveMeshType::Capsule: base_name = "Capsule"; break;
    case PrimitiveMeshType::Cylinder: base_name = "Cylinder"; break;
    case PrimitiveMeshType::Plane: base_name = "Plane"; break;
    }
    GameObject& object =
        game_objects_.create(make_unique_name(base_name));
    object.add_component<TransformComponent>();
    MeshRef mesh;
    mesh.asset = asset_manager_.get_or_create_primitive_mesh(type);
    mesh.handle = mesh.asset->handle();
    MaterialRef material_ref;
    material_ref.asset = asset_manager_.default_material_asset();
    material_ref.handle = material_ref.asset->handle;
    object.add_component<MeshRendererComponent>(
        std::move(mesh),
        std::move(material_ref),
        asset_manager_.default_material_asset()->material);
    refresh_mesh_renderer_runtime_references(object.id());
    ++mesh_renderer_generation_;
    game_objects_.update_world_transforms();
    render_data_cache_dirty_ = true;
    ++content_generation_;
    SENTWIN_INFO("Created component-native primitive: {}", object.name());
    return object;
}

bool Scene::assign_material_asset(
    const GameObjectId& object_id,
    const MaterialAsset& material_asset_data) {
    GameObject* object = game_objects_.find(object_id);
    MeshRendererComponent* renderer = object
        ? object->component<MeshRendererComponent>() : nullptr;
    if (renderer == nullptr ||
        renderer->embedded_model() ||
        material_asset_data.handle.uuid.empty())
        return false;
    std::shared_ptr<MaterialAsset> material_asset =
        asset_manager_.register_material_asset(material_asset_data);
    if (!material_asset) return false;
    renderer->material_ref().asset = std::move(material_asset);
    renderer->material_ref().handle =
        renderer->material_ref().asset->handle;
    renderer->material() =
        renderer->material_ref().asset->material;
    render_data_cache_dirty_ = true;
    ++content_generation_;
    return true;
}

bool Scene::resolve_material_reference_binding(
    const GameObjectId& object_id, std::uint32_t slot_index, bool* missing) {
    if (missing) *missing = false;
    GameObject* object = game_objects_.find(object_id);
    MeshRendererComponent* renderer = object
        ? object->component<MeshRendererComponent>() : nullptr;
    if (renderer == nullptr || renderer->embedded_model() || slot_index != 0) return false;
    ++material_reference_generations_[object_id];

    const std::string uuid = renderer->material_ref().handle.uuid;
    const std::shared_ptr<MaterialAsset> fallback =
        asset_manager_.default_material_asset();
    std::shared_ptr<MaterialAsset> resolved;
    if (uuid == fallback->handle.uuid) {
        resolved = fallback;
    } else if (!uuid.empty()) {
        resolved = asset_manager_.loaded_material_asset(uuid);
        const bool registered =
            asset_manager_.artifact_registry().find_by_uuid(uuid) != nullptr ||
            asset_manager_.asset_registry().find_by_uuid(uuid) != nullptr;
        if (!resolved && registered)
            resolved = asset_manager_.material_asset(uuid);
    }
    const bool is_missing = !uuid.empty() && !resolved;
    renderer->material_ref().asset = resolved ? resolved : (uuid.empty()?fallback:asset_manager_.missing_material_asset());
    renderer->material() = renderer->material_ref().asset->material;
    // Deliberately do not replace handle with the fallback handle. Empty is a
    // cleared user reference and an unresolved UUID is a persistent Missing ref.
    renderer->material_ref().handle.uuid = uuid;
    if (missing) *missing = is_missing;
    render_data_cache_dirty_ = true;
    ++material_binding_generation_;
    ++content_generation_;
    ++mesh_renderer_generation_;
    refresh_mesh_renderer_runtime_references(object_id);
    return true;
}

bool Scene::resolve_model_material_bindings(const GameObjectId& object_id,bool* missing) {
    if(missing)*missing=false;
    auto* object=game_objects_.find(object_id);
    auto* component=object?object->component<ModelComponent>():nullptr;
    if(!component)return false;
    auto* instance=component->runtime_instance();
    if(!instance)return true; // persisted during async loading; latest values applied at attach
    bool changed=instance->set_material_overrides(component->material_overrides());
    for(const auto& [slot,uuid]:component->material_overrides()) {
        if(!instance->material_slot(slot))continue; // orphan: never guess another slot
        // Model-only materials may be cold on Scene reopen. Resolve the indexed
        // UUID through the same demand-load path used by MeshRenderer.
        auto asset=asset_manager_.material_asset(uuid);
        if(!asset&&missing)*missing=true;
        changed|=instance->publish_material(uuid,material_surface_data(
            asset?*asset:*asset_manager_.missing_material_asset(),true));
    }
    if(changed)++material_binding_generation_;
    return true;
}

bool Scene::resolve_embedded_material_bindings(const GameObjectId& object_id, bool* missing) {
    if (missing) *missing = false;
    const auto* renderer = embedded_model_renderer(object_id);
    if (!renderer) return false;
    const auto& binding = *renderer->embedded_model();
    for (const auto& slot : binding.slots)
        if (const auto* asset = asset_manager_.asset_registry().find_by_uuid(slot.material.uuid);
            asset && asset->type == sentwin::assets::AssetType::Material)
            (void)asset_manager_.material_asset(slot.material.uuid);
    for (const auto& [slot, uuid] : binding.material_overrides) {
        if (!binding.find_slot(slot)) continue;
        const bool available = asset_manager_.material_asset(uuid) != nullptr;
        if (!available && missing) *missing = true;
    }
    ++material_binding_generation_;
    render_data_cache_dirty_ = true;
    ++content_generation_;
    return true;
}

std::uint64_t Scene::material_reference_request_generation(
    const GameObjectId& object_id) const {
    const auto found = material_reference_generations_.find(object_id);
    return found == material_reference_generations_.end()
        ? 0 : found->second;
}

bool Scene::resolve_mesh_reference_binding(
    const GameObjectId& object_id, std::uint32_t slot_index,
    std::uint64_t request_generation, bool* missing) {
    if (missing) *missing = false;
    if (!runtime_requests_allowed_) return false;
    GameObject* object = game_objects_.find(object_id);
    MeshRendererComponent* renderer = object
        ? object->component<MeshRendererComponent>() : nullptr;
    if (!renderer || renderer->embedded_model() || slot_index != 0) return false;
    std::uint64_t& current_generation =
        mesh_reference_generations_[object_id];
    if (request_generation <= current_generation) return false;
    current_generation = request_generation;

    const std::string uuid = renderer->mesh().handle.uuid;
    std::shared_ptr<MeshAsset> resolved;
    const bool builtin = asset_manager_.is_builtin_primitive_mesh_id(uuid);
    if (builtin) resolved = asset_manager_.mesh_asset(uuid);
    renderer->mesh().asset = resolved;
    renderer->mesh().handle.uuid = uuid;
    if (missing) *missing = !uuid.empty() && !resolved;
    render_data_cache_dirty_ = true;
    ++content_generation_;
    ++mesh_renderer_generation_;
    refresh_mesh_renderer_runtime_references(object_id);
    return true;
}

namespace {
void decrement_runtime_reference(
    std::unordered_map<std::string, std::uint32_t>& counts,
    const std::string& uuid) {
    if (uuid.empty()) return;
    const auto found = counts.find(uuid);
    if (found == counts.end()) return;
    if (found->second <= 1) counts.erase(found);
    else --found->second;
}
} // namespace

void Scene::detach_mesh_renderer_runtime_references(
    const GameObjectId& object_id) {
    if (const auto found = mesh_renderer_mesh_runtime_refs_.find(object_id);
        found != mesh_renderer_mesh_runtime_refs_.end()) {
        decrement_runtime_reference(mesh_runtime_reference_counts_, found->second);
        mesh_renderer_mesh_runtime_refs_.erase(found);
    }
    if (const auto found = mesh_renderer_material_runtime_refs_.find(object_id);
        found != mesh_renderer_material_runtime_refs_.end()) {
        decrement_runtime_reference(
            material_runtime_reference_counts_, found->second);
        mesh_renderer_material_runtime_refs_.erase(found);
    }
}

void Scene::refresh_mesh_renderer_runtime_references(
    const GameObjectId& object_id) {
    GameObject* object = game_objects_.find(object_id);
    MeshRendererComponent* renderer = object
        ? object->component<MeshRendererComponent>() : nullptr;
    if (!renderer) {
        detach_mesh_renderer_runtime_references(object_id);
        return;
    }
    const std::string mesh_uuid = renderer->mesh().asset
        ? renderer->mesh().asset->handle().uuid : std::string{};
    const std::string material_uuid = renderer->material_ref().asset
        ? renderer->material_ref().asset->handle.uuid : std::string{};
    const auto replace = [](auto& owners, auto& counts,
                            const GameObjectId& id,
                            const std::string& uuid) {
        const auto found = owners.find(id);
        if (found != owners.end() && found->second == uuid) return;
        if (found != owners.end()) {
            decrement_runtime_reference(counts, found->second);
            owners.erase(found);
        }
        if (!uuid.empty()) {
            owners[id] = uuid;
            ++counts[uuid];
        }
    };
    replace(mesh_renderer_mesh_runtime_refs_, mesh_runtime_reference_counts_,
        object_id, mesh_uuid);
    replace(mesh_renderer_material_runtime_refs_,
        material_runtime_reference_counts_, object_id, material_uuid);
}

std::uint32_t Scene::mesh_runtime_reference_count(
    const std::string& uuid) const {
    const auto found = mesh_runtime_reference_counts_.find(uuid);
    return found == mesh_runtime_reference_counts_.end() ? 0 : found->second;
}

std::uint32_t Scene::material_runtime_reference_count(
    const std::string& uuid) const {
    const auto found = material_runtime_reference_counts_.find(uuid);
    return found == material_runtime_reference_counts_.end() ? 0 : found->second;
}

std::uint64_t Scene::mesh_reference_request_generation(
    const GameObjectId& object_id) const {
    const auto found = mesh_reference_generations_.find(object_id);
    return found == mesh_reference_generations_.end() ? 0 : found->second;
}


bool Scene::save_to_file(const std::filesystem::path& path) const {
    if (project_context_.runtime_read_only) return false;
    try {
        std::filesystem::create_directories(path.parent_path());

        nlohmann::json root{};
        root["version"] = 6;
        root["display_settings"] = sentwin::scene::display_settings_json(display_settings_);
        root["game_objects"] = nlohmann::json::array();
        const auto transform_component_json =
            [](const Transform& transform) {
                return nlohmann::json{
                    {"type", "Transform"},
                    {"position", vec3_to_json(transform.position)},
                    {"rotation", vec3_to_json(
                        transform.euler_radians())},
                    {"scale", vec3_to_json(transform.scale)}
                };
            };
        for (const std::unique_ptr<GameObject>& object :
             game_objects_.objects()) {
            if (!object) continue;
            nlohmann::json object_json{
                {"id", object->id().value()},
                {"parent_id", object->parent_id().value()},
                {"name", object->name()},
                {"active", object->active()},
                {"layer", object->layer()},
                {"components", nlohmann::json::array()}
            };
            if (const auto location = game_objects_.location_of(object->id()))
                object_json["sibling_index"] = location->sibling_index;
            if (const auto* link = prefab_instance_link(object->id())) {
                object_json["prefab_instance"] = {
                    {"asset_uuid", link->prefab_asset_uuid.uuid},
                    {"node_id", link->prefab_node_id.value},
                    {"instance_root_id", link->instance_root_id.value()}};
                if (link->orphan) object_json["prefab_instance"]["orphan"] = true;
                if (link->outer_instance_root_id.valid()) {
                    object_json["prefab_instance"]["outer_instance_root_id"] = link->outer_instance_root_id.value();
                    object_json["prefab_instance"]["outer_occurrence_id"] = link->outer_occurrence.value;
                }
                if (link->generated_overrides) {
                    object_json["generated_prefab_overrides"] = {
                        {"removed_nodes", link->generated_overrides->removed_nodes},
                        {"removed_mesh_renderers", link->generated_overrides->removed_mesh_renderers}};
                }
                if (link->animation && object->id() == link->instance_root_id)
                    object_json["model_animation"] = sentwin::scene::write_model_animation_playback(*link->animation);
                if (object->id() == link->instance_root_id && link->source_prefab) {
                    std::string source;
                    if (sentwin::assets::PrefabAssetSerializer::serialize_to_utf8(
                            *link->source_prefab, source)) {
                        object_json["prefab_source"] = nlohmann::json::parse(source);
                        object_json["prefab_generation"] = link->source_generation;
                    }
                }
            }
            if (const TransformComponent* transform =
                    object->component<TransformComponent>()) {
                object_json["components"].push_back(
                    transform_component_json(
                        transform->local_transform()));
            }
            if (const MeshRendererComponent* renderer =
                    object->component<MeshRendererComponent>()) {
                object_json["components"].push_back({
                    {"type", "MeshRenderer"},
                    {"mesh_ref", {
                        {"uuid", renderer->mesh().handle.uuid}}},
                    {"material_ref", {
                        {"uuid",
                         renderer->material_ref().handle.uuid}}},
                    {"material", {
                        {"base_color", vec3_to_json(
                            renderer->material().base_color)},
                        {"roughness", renderer->material().roughness},
                        {"metallic", renderer->material().metallic},
                        {"texture_slot", renderer->material().texture_slot}}}
                });
                if (renderer->embedded_model())
                    object_json["components"].back()["embedded_model"] =
                        sentwin::scene::embedded_model_mesh_json(*renderer->embedded_model());
            }
            if (const ModelComponent* model =
                    object->component<ModelComponent>()) {
                object_json["components"].push_back({
                    {"type", "Model"},
                    {"model_ref", {
                        {"uuid", model->model_ref().uuid}}},
                    {"material_overrides",model_material_overrides_json(model->material_overrides())}
                });
            }
            if (const CameraComponent* camera =
                    object->component<CameraComponent>()) {
                object_json["components"].push_back({
                    {"type", "Camera"},
                    {"field_of_view_degrees",
                     camera->field_of_view_degrees()},
                    {"near_plane", camera->near_plane()},
                    {"far_plane", camera->far_plane()}
                });
            }
            if (const DirectionalLightComponent* light =
                    object->component<DirectionalLightComponent>()) {
                object_json["components"].push_back({
                    {"type", "DirectionalLight"},
                    {"color", vec3_to_json(light->color())},
                    {"intensity", light->intensity()},
                    {"cast_shadows", light->cast_shadows()},
                    {"shadow_strength", light->shadow_strength()},
                    {"shadow_bias", light->shadow_bias()},
                    {"shadow_normal_bias", light->shadow_normal_bias()},
                    {"shadow_distance", light->shadow_distance()},
                    {"shadow_resolution", light->shadow_resolution()}
                });
            }
            if (const auto* light = object->component<PointLightComponent>())
                object_json["components"].push_back(sentwin::scene::local_light_to_json(light->data()));
            if (const auto* light = object->component<SpotLightComponent>())
                object_json["components"].push_back(sentwin::scene::local_light_to_json(light->data()));
            if (const auto* collider = object->component<BoxColliderComponent>()) {
                object_json["components"].push_back({
                    {"type", "BoxCollider"}, {"enabled", collider->enabled()},
                    {"center", vec3_to_json(collider->center())},
                    {"is_trigger", collider->is_trigger()},
                    {"layer", collider->layer()},
                    {"contact_enabled", collider->contact_enabled()},
                    {"friction", collider->friction()},
                    {"restitution", collider->restitution()},
                    {"size", vec3_to_json(collider->size())}});
            }
            if (const auto* collider = object->component<SphereColliderComponent>()) {
                object_json["components"].push_back({
                    {"type", "SphereCollider"}, {"enabled", collider->enabled()},
                    {"center", vec3_to_json(collider->center())},
                    {"is_trigger", collider->is_trigger()},
                    {"layer", collider->layer()},
                    {"contact_enabled", collider->contact_enabled()},
                    {"friction", collider->friction()},
                    {"restitution", collider->restitution()},
                    {"radius", collider->radius()}});
            }
            if (const auto* body = object->component<RigidbodyComponent>()) {
                object_json["components"].push_back({
                    {"type", "Rigidbody"},
                    {"motion_type", body->motion_type() == RigidbodyMotionType::Kinematic
                        ? "Kinematic" : "Dynamic"},
                    {"mass", body->mass()}, {"use_gravity", body->use_gravity()},
                    {"linear_damping", body->linear_damping()},
                    {"angular_damping", body->angular_damping()},
                    {"initial_linear_velocity", vec3_to_json(body->initial_linear_velocity())},
                    {"initial_angular_velocity", vec3_to_json(body->initial_angular_velocity())},
                    {"freeze_rotation", body->freeze_rotation()},
                    {"allow_sleep", body->allow_sleep()},
                    {"interpolation", body->interpolation() == RigidbodyInterpolation::Interpolate
                        ? "Interpolate" : "None"},
                    {"collision_detection", body->collision_detection() == RigidbodyCollisionDetection::Continuous
                        ? "Continuous" : "Discrete"},
                    {"max_linear_velocity", body->max_linear_velocity()},
                    {"max_angular_velocity", body->max_angular_velocity()},
                    {"enabled", body->enabled()}});
            }
            if (const auto* canvas = object->component<UICanvasComponent>()) {
                const auto& data = canvas->data();
                object_json["components"].push_back({
                    {"type", "UICanvas"}, {"data_version", UICanvasComponent::kDataVersion},
                    {"enabled", data.enabled},
                    {"reference_resolution", nlohmann::json::array({
                        data.reference_resolution.x, data.reference_resolution.y})},
                    {"scale_mode", data.scale_mode == sentwin::runtime::ui::UiCanvasScaleMode::ConstantPixelSize
                        ? "ConstantPixelSize" : "ScaleWithScreenSize"},
                    {"match_width_or_height", data.match_width_or_height},
                    {"sort_order", data.sort_order}});
                sentwin::scene::write_canvas_world_fields(object_json["components"].back(), data);
            }
            if (const auto* rect = object->component<UIRectComponent>()) {
                const auto& data = rect->data();
                const auto vec2 = [](sentwin::runtime::ui::UiVec2 v) {
                    return nlohmann::json::array({v.x, v.y});
                };
                object_json["components"].push_back({
                    {"type", "UIRect"}, {"data_version", UIRectComponent::kDataVersion},
                    {"enabled", data.enabled},
                    {"anchor_min", vec2(data.anchor_min)},
                    {"anchor_max", vec2(data.anchor_max)},
                    {"pivot", vec2(data.pivot)},
                    {"anchored_position", vec2(data.anchored_position)},
                    {"size_delta", vec2(data.size_delta)},
                    {"minimum_size", vec2(data.minimum_size)}, {"rotation_degrees", data.rotation_degrees}});
            }
            if (const auto* image = object->component<UIImageComponent>()) {
                const auto& data = image->data();
                object_json["components"].push_back({
                    {"type", "UIImage"}, {"data_version", UIImageComponent::kDataVersion},
                    {"enabled", data.enabled},
                    {"color", nlohmann::json::array({data.color.r, data.color.g,
                        data.color.b, data.color.a})},
                    {"opacity", data.opacity},
                    {"texture_uuid", data.texture_ref.uuid},
                    {"maintain_aspect", data.maintain_aspect},
                    {"raycast_target", data.raycast_target}});
            }
            if (const auto* text = object->component<UITextComponent>()) {
                const auto& data = text->data();
                object_json["components"].push_back({
                    {"type", "UIText"}, {"data_version", UITextComponent::kDataVersion},
                    {"enabled", data.enabled}, {"text", data.utf8_text},
                    {"font_uuid", data.font_ref.uuid}, {"font_size", data.font_size},
                    {"color", nlohmann::json::array({data.color.r, data.color.g,
                        data.color.b, data.color.a})},
                    {"horizontal_align", static_cast<int>(data.horizontal_align)},
                    {"vertical_align", static_cast<int>(data.vertical_align)},
                    {"wrap", data.wrap}, {"clip", data.clip},
                    {"raycast_target", data.raycast_target}});
            }
            if (const auto* field = object->component<UIInputFieldComponent>())
                object_json["components"].push_back(sentwin::scene::input_field_to_json(field->data()));
            if (const auto* button = object->component<UIButtonComponent>()) {
                const auto& data = button->data();
                nlohmann::json colors = nlohmann::json::array();
                for (const auto& color : data.state_colors)
                    colors.push_back(nlohmann::json::array({
                        color.r, color.g, color.b, color.a}));
                object_json["components"].push_back({
                    {"type", "UIButton"}, {"data_version", UIButtonComponent::kDataVersion},
                    {"enabled", data.enabled}, {"interactable", data.interactable},
                    {"target_graphic_id", data.target_graphic_id.value()},
                    {"state_colors", std::move(colors)}});
            }
            if (const sentwin::scene::BehaviorComponent* behavior =
                    object->component<sentwin::scene::BehaviorComponent>()) {
                nlohmann::json properties = nlohmann::json::array();
                for (const auto& property : behavior->serialized_properties())
                    properties.push_back(behavior_property_to_json(property));
                object_json["components"].push_back({
                    {"type", "Behavior"},
                    {"behavior_type_id", behavior->behavior_type_id().value},
                    {"enabled", behavior->enabled()},
                    {"execution_order", behavior->execution_order()},
                    {"serialized_properties", std::move(properties)}
                });
            }
            if (const sentwin::scene::ScriptComponent* script =
                    object->component<sentwin::scene::ScriptComponent>()) {
                nlohmann::json properties = nlohmann::json::array();
                for (const auto& property : script->serialized_properties())
                    properties.push_back(behavior_property_to_json(property));
                object_json["components"].push_back({
                    {"type", "Script"},
                    {"script_asset_uuid", script->script_asset_uuid()},
                    {"script_type_id", script->script_type_id()},
                    {"enabled", script->enabled()},
                    {"serialized_properties", std::move(properties)}
                });
            }
            root["game_objects"].push_back(std::move(object_json));
        }
        const auto nonce = std::chrono::steady_clock::now().
            time_since_epoch().count();
        std::filesystem::path temporary = path;
        temporary += ".tmp-" + std::to_string(nonce);
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        if (!file.is_open()) {
            SENTWIN_ERROR("Failed to open scene file for writing: {}", path.string());
            return false;
        }

        file << root.dump(4);
        file.flush();
        if (!file.good()) {
            file.close();
            std::error_code ignored;
            std::filesystem::remove(temporary, ignored);
            SENTWIN_ERROR("Failed to write scene file: {}", path.string());
            return false;
        }
        file.close();
        std::string publish_error;
        if (!publish_scene_file_atomically(
                temporary, path, publish_error)) {
            std::error_code ignored;
            std::filesystem::remove(temporary, ignored);
            SENTWIN_ERROR(
                "Failed to save scene '{}': {}", path.string(),
                publish_error);
            return false;
        }
        SENTWIN_INFO("Scene saved: {}", path.string());
        return true;
    } catch (const std::exception& error) {
        SENTWIN_ERROR("Failed to save scene '{}': {}", path.string(), error.what());
        return false;
    }
}

namespace {
std::uint8_t read_physics_layer(const nlohmann::json& object_json) {
            const int layer = object_json.value("layer", 0);
            if (layer < 0 || layer > 31)
                throw std::runtime_error("Invalid GameObject Physics Layer");
            return static_cast<std::uint8_t>(layer);
}
std::optional<sentwin::scene::ComponentSnapshot> read_persistent_component(
    const nlohmann::json& component, const GameObjectId& id) {
    const std::string type = component.value("type", "");
    std::optional<sentwin::scene::ComponentSnapshot> snapshot;
    if (type == "MeshRenderer") {
        sentwin::scene::MeshRendererSnapshot value;
        if (component.contains("embedded_model"))
            value.embedded_model = sentwin::scene::read_embedded_model_mesh(component.at("embedded_model"));
        if (component.contains("mesh_ref") &&
            component["mesh_ref"].is_object())
            value.mesh_ref.uuid =
                component["mesh_ref"].value("uuid", "");
        if (component.contains("material_ref") &&
            component["material_ref"].is_object())
            value.material_ref.uuid = component["material_ref"]
                .value("uuid", "");
        if (component.contains("material") &&
            component["material"].is_object()) {
            const auto& material = component["material"];
            value.material.base_color = json_to_vec3(
                material.value("base_color",
                    nlohmann::json::array()),
                glm::vec3(1.0f));
            value.material.roughness =
                material.value("roughness", 0.5f);
            value.material.metallic =
                material.value("metallic", 0.0f);
            value.material.texture_slot =
                material.value("texture_slot", "");
        }
        snapshot = std::move(value);
    } else if (type == "Model") {
        sentwin::scene::ModelSnapshot value;
        value.material_overrides=read_model_material_overrides(component);
        if (component.contains("model_ref") &&
            component["model_ref"].is_object())
            value.model_ref.uuid =
                component["model_ref"].value("uuid", "");
        snapshot = std::move(value);
    } else if (type == "Camera") {
        snapshot = sentwin::scene::CameraSnapshot{
            component.value("field_of_view_degrees", 45.0f),
            component.value("near_plane", 0.1f),
            component.value("far_plane", 10000.0f)};
    } else if (type == "DirectionalLight") {
        snapshot = sentwin::scene::DirectionalLightSnapshot{
            json_to_vec3(component.value(
                "color", nlohmann::json::array()),
                glm::vec3(1.0f, 0.96f, 0.84f)),
            component.value("intensity", 1.0f),
            component.value("cast_shadows", true),
            component.value("shadow_strength", 1.0f),
            component.value("shadow_bias",
                DirectionalLightComponent::kDefaultShadowBias),
            component.value("shadow_normal_bias",
                DirectionalLightComponent::kDefaultShadowNormalBias),
            component.value("shadow_distance",
                DirectionalLightComponent::kDefaultShadowDistance),
            component.value("shadow_resolution",
                DirectionalLightComponent::kDefaultShadowResolution)};
    } else if (type == "PointLight") {
        snapshot = sentwin::scene::PointLightSnapshot{
            sentwin::scene::local_light_from_json<sentwin::scene::PointLightData>(component)};
    } else if (type == "SpotLight") {
        snapshot = sentwin::scene::SpotLightSnapshot{
            sentwin::scene::local_light_from_json<sentwin::scene::SpotLightData>(component)};
    } else if (type == "BoxCollider" || type == "SphereCollider") {
        sentwin::scene::ColliderSnapshotCommon common;
        common.enabled = component.value("enabled", true);
        common.center = json_to_vec3(component.value(
            "center", nlohmann::json::array()), glm::vec3(0.0f));
        common.is_trigger = component.value("is_trigger", false);
        common.layer = component.value("layer", std::uint32_t{0});
        common.contact_enabled = component.value("contact_enabled", true);
        common.friction = component.value("friction", 0.2f);
        common.restitution = component.value("restitution", 0.0f);
        if (type == "BoxCollider")
            snapshot = sentwin::scene::BoxColliderSnapshot{
                common, json_to_vec3(component.value(
                    "size", nlohmann::json::array()), glm::vec3(1.0f))};
        else
            snapshot = sentwin::scene::SphereColliderSnapshot{
                common, component.value("radius", 0.5f)};
    } else if (type == "UIImage") {
        sentwin::scene::UIImageSnapshot value;
        value.data_version = component.value("data_version", UIImageComponent::kDataVersion);
        value.data.enabled = component.value("enabled", true);
        const auto color = component.value("color",
            nlohmann::json::array({1.0f, 1.0f, 1.0f, 1.0f}));
        if (!color.is_array() || color.size() != 4) throw std::runtime_error("Invalid component payload: " + type);
        value.data.color = {color.at(0).get<float>(),
            color.at(1).get<float>(), color.at(2).get<float>(),
            color.at(3).get<float>()};
        value.data.opacity = component.value("opacity", 1.0f);
        value.data.texture_ref.uuid = component.value(
            "texture_uuid", std::string{});
        value.data.maintain_aspect = component.value(
            "maintain_aspect", true);
        value.data.raycast_target = component.value("raycast_target", true);
        snapshot = value;
    } else if (type == "UIText") {
        sentwin::scene::UITextSnapshot value;
        value.data_version = component.value("data_version", UITextComponent::kDataVersion);
        value.data.enabled = component.value("enabled", true);
        value.data.utf8_text = component.value("text", std::string{});
        value.data.font_ref.uuid = component.value("font_uuid", std::string{});
        value.data.font_size = component.value("font_size", 24.0f);
        const auto color = component.value("color",
            nlohmann::json::array({1.0f, 1.0f, 1.0f, 1.0f}));
        if (!color.is_array() || color.size() != 4) throw std::runtime_error("Invalid component payload: " + type);
        value.data.color = {color.at(0).get<float>(), color.at(1).get<float>(),
            color.at(2).get<float>(), color.at(3).get<float>()};
        value.data.horizontal_align = static_cast<sentwin::runtime::ui::UiTextHorizontalAlign>(
            component.value("horizontal_align", 0));
        value.data.vertical_align = static_cast<sentwin::runtime::ui::UiTextVerticalAlign>(
            component.value("vertical_align", 0));
        value.data.wrap = component.value("wrap", true);
        value.data.clip = component.value("clip", true);
        value.data.raycast_target = component.value("raycast_target", false);
        snapshot = value;
    } else if (type == "UIInputField") {
        sentwin::scene::UIInputFieldSnapshot value;
        value.data = sentwin::scene::input_field_from_json(component);
        snapshot = value;
    } else if (type == "UIButton") {
        sentwin::scene::UIButtonSnapshot value;
        value.data_version = component.value("data_version", UIButtonComponent::kDataVersion);
        value.data.enabled = component.value("enabled", true);
        value.data.interactable = component.value("interactable", true);
        value.data.target_graphic_id = GameObjectId::from_string(
            component.value("target_graphic_id", std::string{}));
        const auto colors = component.value("state_colors", nlohmann::json::array());
        if (!colors.is_array() || colors.size() != 4) throw std::runtime_error("Invalid component payload: " + type);
        for (std::size_t i = 0; i < 4; ++i) {
            const auto& color = colors.at(i);
            if (!color.is_array() || color.size() != 4) throw std::runtime_error("Invalid component payload: " + type);
            value.data.state_colors[i] = {color.at(0).get<float>(),
                color.at(1).get<float>(), color.at(2).get<float>(),
                color.at(3).get<float>()};
        }
        snapshot = value;
    } else if (type == "UIRect") {
        sentwin::scene::UIRectSnapshot value;
        value.data_version = component.value("data_version", UIRectComponent::kDataVersion);
        const auto read_vec2 = [&](const char* key, sentwin::runtime::ui::UiVec2 fallback) {
            const auto json = component.value(key,
                nlohmann::json::array({fallback.x, fallback.y}));
            if (!json.is_array() || json.size() != 2)
                throw std::runtime_error("Invalid UI Rect vector");
            return sentwin::runtime::ui::UiVec2{
                json.at(0).get<float>(), json.at(1).get<float>()};
        };
        value.data.enabled = component.value("enabled", true);
        value.data.anchor_min = read_vec2("anchor_min", value.data.anchor_min);
        value.data.anchor_max = read_vec2("anchor_max", value.data.anchor_max);
        value.data.pivot = read_vec2("pivot", value.data.pivot);
        value.data.anchored_position = read_vec2("anchored_position", value.data.anchored_position);
        value.data.size_delta = read_vec2("size_delta", value.data.size_delta);
        value.data.minimum_size = read_vec2("minimum_size", value.data.minimum_size);
        value.data.rotation_degrees = component.value("rotation_degrees", 0.0f);
        snapshot = value;
    } else if (type == "UICanvas") {
        sentwin::scene::UICanvasSnapshot value;
        value.data_version = component.value("data_version", 1u);
        value.data.enabled = component.value("enabled", true);
        const auto resolution = component.value("reference_resolution",
            nlohmann::json::array({1920.0f, 1080.0f}));
        if (!resolution.is_array() || resolution.size() != 2) throw std::runtime_error("Invalid component payload: " + type);
        value.data.reference_resolution = {
            resolution.at(0).get<float>(), resolution.at(1).get<float>()};
        const std::string scale = component.value("scale_mode", "ScaleWithScreenSize");
        if (scale == "ConstantPixelSize")
            value.data.scale_mode = sentwin::runtime::ui::UiCanvasScaleMode::ConstantPixelSize;
        else if (scale == "ScaleWithScreenSize")
            value.data.scale_mode = sentwin::runtime::ui::UiCanvasScaleMode::ScaleWithScreenSize;
        else throw std::runtime_error("Invalid component payload: " + type);
        value.data.match_width_or_height = component.value("match_width_or_height", 0.5f);
        value.data.sort_order = component.value("sort_order", 0);
        if (!sentwin::scene::read_canvas_world_fields(component, value.data_version, value.data)) throw std::runtime_error("Invalid component payload: " + type);
        value.data_version = UICanvasComponent::kDataVersion;
        snapshot = value;
    } else if (type == "Rigidbody") {
        sentwin::scene::RigidbodySnapshot value;
        const std::string motion = component.value("motion_type", "Dynamic");
        if (motion == "Dynamic") value.motion_type = RigidbodyMotionType::Dynamic;
        else if (motion == "Kinematic") value.motion_type = RigidbodyMotionType::Kinematic;
        else throw std::runtime_error("Invalid component payload: " + type);
        value.mass = component.value("mass", 1.0f);
        value.use_gravity = component.value("use_gravity", true);
        value.linear_damping = component.value("linear_damping", 0.05f);
        value.angular_damping = component.value("angular_damping", 0.05f);
        value.initial_linear_velocity = json_to_vec3(component.value(
            "initial_linear_velocity", nlohmann::json::array()), glm::vec3(0.0f));
        value.initial_angular_velocity = json_to_vec3(component.value(
            "initial_angular_velocity", nlohmann::json::array()), glm::vec3(0.0f));
        value.freeze_rotation = component.value("freeze_rotation", false);
        value.allow_sleep = component.value("allow_sleep", true);
        const std::string interpolation = component.value("interpolation", "None");
        if (interpolation == "None") value.interpolation = RigidbodyInterpolation::None;
        else if (interpolation == "Interpolate") value.interpolation = RigidbodyInterpolation::Interpolate;
        else throw std::runtime_error("Invalid component payload: " + type);
        const std::string collision = component.value("collision_detection", "Discrete");
        if (collision == "Discrete") value.collision_detection = RigidbodyCollisionDetection::Discrete;
        else if (collision == "Continuous") value.collision_detection = RigidbodyCollisionDetection::Continuous;
        else throw std::runtime_error("Invalid component payload: " + type);
        value.max_linear_velocity = component.value("max_linear_velocity", 500.0f);
        value.max_angular_velocity = component.value("max_angular_velocity", 47.12389f);
        value.enabled = component.value("enabled", true);
        snapshot = value;
    } else if (type == "Behavior") {
        sentwin::scene::BehaviorSnapshot value;
        value.behavior_type_id.value =
            component.value("behavior_type_id", "");
        value.enabled = component.value("enabled", true);
        value.execution_order =
            component.value("execution_order", 0);
        if (component.contains("serialized_properties") &&
            component["serialized_properties"].is_array()) {
            for (const auto& property :
                 component["serialized_properties"]) {
                auto parsed = behavior_property_from_json(property);
                if (!parsed) {
                    SENTWIN_ERROR(
                        "Invalid Behavior property on '{}'",
                        id.value());
                    throw std::runtime_error("Invalid component payload: " + type);
                }
                value.serialized_properties.push_back(
                    std::move(*parsed));
            }
        }
        snapshot = std::move(value);
    } else if (type == "Script") {
        sentwin::scene::ScriptSnapshot value;
        value.script_asset_uuid =
            component.value("script_asset_uuid", "");
        value.script_type_id =
            component.value("script_type_id", "");
        value.enabled = component.value("enabled", true);
        if (component.contains("serialized_properties") &&
            component["serialized_properties"].is_array()) {
            for (const auto& property :
                 component["serialized_properties"]) {
                auto parsed = behavior_property_from_json(property);
                if (!parsed) {
                    SENTWIN_ERROR(
                        "Invalid Script property on '{}'",
                        id.value());
                    throw std::runtime_error("Invalid component payload: " + type);
                }
                value.serialized_properties.push_back(
                    std::move(*parsed));
            }
        }
        snapshot = std::move(value);
    }
    return snapshot;
}
}
namespace {
bool scene_has_nested_prefabs(const nlohmann::json& objects) {
    return std::ranges::any_of(objects, [](const auto& object) {
        return (object.contains("prefab_instance") &&
                (object.at("prefab_instance").contains("outer_occurrence_id") ||
                 object.at("prefab_instance").contains("outer_instance_root_id"))) ||
            (object.contains("prefab_source") &&
             (object.at("prefab_source").contains("nested_models") ||
              object.at("prefab_source").value("format_version", 1u) == sentwin::scene::kNestedPrefabDataVersion));
    });
}

sentwin::scene::PrefabInstanceLinks read_scene_prefab_links(const nlohmann::json& objects) {
    using namespace sentwin::scene;
    PrefabInstanceLinks links;
    std::unordered_set<GameObjectId> ids;
    for (const auto& object : objects) ids.insert(GameObjectId::from_string(object.at("id").get<std::string>()));
    for (const auto& object : objects) {
        if (!object.contains("prefab_instance")) {
            if (object.contains("prefab_source") || object.contains("model_animation"))
                throw std::runtime_error("Prefab baseline or animation has no instance association");
            continue;
        }
        const auto id = GameObjectId::from_string(object.at("id").get<std::string>());
        const auto& row = object.at("prefab_instance");
        PrefabInstanceLink link{{row.at("asset_uuid")}, {row.at("node_id")},
            GameObjectId::from_string(row.at("instance_root_id").get<std::string>())};
        if (!id.valid() || !link.prefab_asset_uuid.valid() || !link.prefab_node_id.valid() ||
            !link.instance_root_id.valid() || !ids.contains(link.instance_root_id))
            throw std::runtime_error("Invalid Prefab instance association");
        link.orphan = row.value("orphan", false);
        if (row.contains("outer_instance_root_id") || row.contains("outer_occurrence_id")) {
            link.outer_instance_root_id = GameObjectId::from_string(row.at("outer_instance_root_id").get<std::string>());
            link.outer_occurrence.value = row.at("outer_occurrence_id");
            if (!link.outer_instance_root_id.valid() || !link.outer_occurrence.valid() || id != link.instance_root_id)
                throw std::runtime_error("Invalid nested Prefab occurrence association");
        }
        if (object.contains("prefab_source")) {
            auto baseline = std::make_shared<PrefabData>();
            std::string error;
            if (id != link.instance_root_id || !sentwin::assets::PrefabAssetSerializer::deserialize_from_utf8(
                    object.at("prefab_source").dump(), *baseline, &error) || baseline->asset_uuid != link.prefab_asset_uuid)
                throw std::runtime_error("Invalid Prefab instance baseline: " + error);
            link.source_prefab = std::move(baseline);
            link.source_generation = object.value("prefab_generation", std::uint64_t{1});
            if (link.source_generation == 0) throw std::runtime_error("Invalid Prefab baseline generation");
        }
        if (object.contains("generated_prefab_overrides")) {
            if (id != link.instance_root_id) throw std::runtime_error("Model Prefab overrides must belong to the root");
            auto overrides = std::make_shared<GeneratedPrefabOverrides>();
            const auto& custom = object.at("generated_prefab_overrides");
            const auto read_ids = [&](const char* key, auto& values) {
                const auto& array = custom.at(key);
                if (!array.is_array() || array.size() > 65536) throw std::runtime_error("Invalid Model Prefab removal list");
                for (const auto& value : array) {
                    const auto stable = value.get<std::string>();
                    if (!EmbeddedModelMesh::valid_identity(stable) || !values.insert(stable).second)
                        throw std::runtime_error("Invalid or repeated Model Prefab removal ID");
                }
            };
            read_ids("removed_nodes", overrides->removed_nodes);
            read_ids("removed_mesh_renderers", overrides->removed_mesh_renderers);
            link.generated_overrides = std::move(overrides);
        }
        if (object.contains("model_animation")) {
            if (id != link.instance_root_id || !link.source_prefab || !model_prefab_has_skin(*link.source_prefab))
                throw std::runtime_error("Model animation must belong to a rigged instance root");
            link.animation = read_model_animation_playback(object.at("model_animation"));
        }
        if (!links.emplace(id, std::move(link)).second) throw std::runtime_error("Duplicate Prefab Scene object");
    }
    for (auto& [id, member] : links) {
        const auto root = links.find(member.instance_root_id);
        if (root == links.end() || root->second.instance_root_id != root->first ||
            root->second.prefab_asset_uuid != member.prefab_asset_uuid || root->second.orphan)
            throw std::runtime_error("Invalid Prefab instance root");
        member.source_prefab = root->second.source_prefab;
        member.source_generation = root->second.source_generation;
    }
    return links;
}
} // namespace

sentwin::scene::SceneAuthoringSnapshotResult sentwin::scene::parse_component_scene_snapshot(
    const nlohmann::json& root, SceneAuthoringSnapshot& output) {
    try {
        const int version = root.at("version").get<int>();
        if (version < 4 || version > 6 || !root.at("game_objects").is_array())
            throw std::runtime_error("Expected component Scene v4/v5/v6");
        SceneAuthoringSnapshot candidate;
        candidate.configuration.display_settings = read_display_settings(root);
        std::unordered_map<std::string, std::size_t> siblings;
        for (const auto& object : root.at("game_objects")) {
            SceneAuthoringGameObjectSnapshot row;
            row.id = GameObjectId::from_string(object.at("id").get<std::string>());
            row.parent_id = GameObjectId::from_string(object.value("parent_id", std::string{}));
            row.sibling_index = object.value("sibling_index", siblings[row.parent_id.value()]++);
            row.name = object.value("name", std::string{"GameObject"});
            row.active = object.value("active", true);
            row.layer = read_physics_layer(object);
            if (!object.at("components").is_array()) throw std::runtime_error("Invalid component table");
            for (const auto& component : object.at("components")) {
                const auto type = component.at("type").get<std::string>();
                if (type == "Transform") {
                    TransformSnapshot transform;
                    const auto vector = [&](const char* key) {
                        const auto& value = component.at(key);
                        if (!value.is_array() || value.size() != 3) throw std::runtime_error("Invalid Transform vector");
                        return glm::vec3(value.at(0).get<float>(), value.at(1).get<float>(), value.at(2).get<float>());
                    };
                    transform.local.position = vector("position");
                    transform.local.set_euler_radians(vector("rotation"));
                    transform.local.scale = vector("scale");
                    row.components.emplace_back(transform);
                } else {
                    auto decoded = read_persistent_component(component, row.id);
                    if (!decoded) throw std::runtime_error("Unsupported Scene component: " + type);
                    row.components.push_back(std::move(*decoded));
                    if (type == "Camera" && !candidate.configuration.active_camera_id.valid()) candidate.configuration.active_camera_id = row.id;
                    if (type == "DirectionalLight" && !candidate.configuration.directional_light_id.valid()) candidate.configuration.directional_light_id = row.id;
                }
            }
            candidate.game_objects.push_back(std::move(row));
        }
        candidate.prefab_links = read_scene_prefab_links(root.at("game_objects"));
        auto valid = validate_authoring_snapshot(candidate);
        if (!valid.success()) return valid;
        output = std::move(candidate);
        return {};
    } catch (const std::exception& error) {
        return {SceneAuthoringSnapshotStatus::InvalidComponent, error.what()};
    }
}

bool Scene::load_from_file(const std::filesystem::path& path) {
    try {
        std::ifstream file(path);
        if (!file) return false;
        nlohmann::json root; file >> root;
        return load_from_document(std::move(root), path);
    } catch (const std::exception& error) {
        SENTWIN_ERROR("Failed to read Scene '{}': {}", path.string(), error.what());
        return false;
    }
}
bool Scene::load_from_document(nlohmann::json root, const std::filesystem::path& path) {
    try {
        if (project_context_.runtime_read_only || root.value("version", 0) < 4 ||
            !root.contains("game_objects") || !root["game_objects"].is_array() ||
            !scene_has_nested_prefabs(root["game_objects"]))
            return load_unpublished_document(std::move(root), path);
        if (runtime_updates_enabled_ || play_session_generation_)
            throw std::runtime_error("Stop the running Scene before opening a nested Prefab Scene");

        // Reuse the current index in a stopped candidate. The candidate can
        // reconcile saved baselines, but cannot import or publish asset data.
        Scene staged;
        staged.set_project_context(project_context_);
        sentwin::assets::RuntimeAssetRegistrySnapshot indexed{
            asset_manager_.project_context().project_uuid, asset_manager_.asset_registry(),
            asset_manager_.artifact_registry(), asset_manager_.persistent_artifact_registry()};
        std::string error;
        if (!staged.asset_manager_.install_runtime_registry_snapshot(asset_manager_.project_context(),
                std::move(indexed), &error))
            throw std::runtime_error(error);
        if (!staged.load_unpublished_document(std::move(root), path)) return false;
        replace_runtime_publication(staged);
        return true;
    } catch (const std::exception& error) {
        SENTWIN_ERROR("Failed to load scene '{}': {}", path.string(), error.what());
        return false;
    }
}

bool Scene::load_unpublished_document(nlohmann::json root, const std::filesystem::path& path) {
    try {
        bool rebased_model_prefabs = false;
        const auto loaded_display_settings = sentwin::scene::read_display_settings(root);

        const bool component_scene =
            root.value("version", 0) >= 4 &&
            root.contains("game_objects") &&
            root["game_objects"].is_array();
        const nlohmann::json serialized_component_objects = component_scene
            ? root["game_objects"] : nlohmann::json::array();
        const int source_version = root.value("version", 1);
        sentwin::scene::PrefabInstanceLinks validated_nested_links;
        const bool nested_scene = component_scene && scene_has_nested_prefabs(serialized_component_objects);
        if (nested_scene) {
            sentwin::scene::SceneAuthoringSnapshot checked;
            const auto valid = sentwin::scene::parse_component_scene_snapshot(root, checked);
            if (!valid.success()) throw std::runtime_error(valid.diagnostic);
            validated_nested_links = std::move(checked.prefab_links);
        }
        if (component_scene) {
            // Validate new component payloads before the compatibility loader
            // replaces any Scene state. Share the exact validator with Prefab/preflight.
            for (const auto& object : serialized_component_objects) {
                if (!object.contains("components")) continue;
                for (const auto& component : object["components"]) {
                    const auto type = component.value("type", "");
                    if (type == "PointLight") (void)sentwin::scene::local_light_from_json<sentwin::scene::PointLightData>(component);
                    if (type == "SpotLight") (void)sentwin::scene::local_light_from_json<sentwin::scene::SpotLightData>(component);
                    if (type == "MeshRenderer" && component.contains("embedded_model"))
                        (void)sentwin::scene::read_embedded_model_mesh(component.at("embedded_model"));
                }
            }
            nlohmann::json legacy_root{
                {"version", source_version},
                {"objects", nlohmann::json::array()},
                {"model_instances", nlohmann::json::array()},
                {"generic_game_objects", nlohmann::json::array()},
                {"hierarchy_locations", nlohmann::json::array()}
            };
            std::unordered_map<std::string, std::size_t>
                compatibility_sibling_indices;
            for (const nlohmann::json& game_object :
                 root["game_objects"]) {
                if (!game_object.is_object()) continue;
                nlohmann::json migrated{
                    {"id", game_object.value("id", "")},
                    {"parent_id",
                     game_object.value("parent_id", "")},
                    {"name",
                     game_object.value("name", "GameObject")},
                    {"active", game_object.value("active", true)},
                    {"layer", game_object.value("layer", 0)}
                };
                const std::string parent_id =
                    game_object.value("parent_id", "");
                const std::size_t sibling_index =
                    game_object.contains("sibling_index")
                    ? game_object.value("sibling_index", std::size_t{0})
                    : compatibility_sibling_indices[parent_id]++;
                legacy_root["hierarchy_locations"].push_back({
                    {"id", game_object.value("id", "")},
                    {"parent_id", parent_id},
                    {"sibling_index", sibling_index}
                });
                bool has_runtime_component = false;
                if (game_object.contains("components") &&
                    game_object["components"].is_array()) {
                    for (const nlohmann::json& component :
                         game_object["components"]) {
                        const std::string type =
                            component.value("type", "");
                        // Component scenes are reconstructed from the saved
                        // component array below. This compatibility document
                        // only establishes each stable GameObject once.
                        if (type != "Transform") continue;
                        if (type == "Transform") {
                            migrated["transform"] = {
                                {"position", component.value(
                                    "position",
                                    nlohmann::json::array())},
                                {"rotation", component.value(
                                    "rotation",
                                    nlohmann::json::array())},
                                {"scale", component.value(
                                    "scale",
                                    nlohmann::json::array())}
                            };
                        } else if (type == "MeshRenderer") {
                            migrated["mesh_ref"] = component.value(
                                "mesh_ref",
                                nlohmann::json::object());
                            migrated["material_ref"] = component.value(
                                "material_ref",
                                nlohmann::json::object());
                            legacy_root["objects"].push_back(
                                migrated);
                            has_runtime_component = true;
                        } else if (type == "Model") {
                            migrated["model_ref"] = component.value(
                                "model_ref",
                                nlohmann::json::object());
                            legacy_root["model_instances"].push_back(
                                migrated);
                            has_runtime_component = true;
                        } else if (type == "Camera") {
                            migrated["field_of_view_degrees"] =
                                component.value(
                                    "field_of_view_degrees", 45.0f);
                            migrated["near_plane"] =
                                component.value("near_plane", 0.1f);
                            migrated["far_plane"] =
                                component.value(
                                    "far_plane", 10000.0f);
                            legacy_root["game_camera"] = migrated;
                            has_runtime_component = true;
                        } else if (type == "DirectionalLight") {
                            migrated["color"] = component.value(
                                "color", nlohmann::json::array());
                            migrated["intensity"] =
                                component.value("intensity", 1.0f);
                            legacy_root["directional_light"] =
                                migrated;
                            has_runtime_component = true;
                        }
                    }
                }
                legacy_root["generic_game_objects"].push_back(migrated);
            }
            root = std::move(legacy_root);
        } else if (source_version < 4) {
            SENTWIN_INFO(
                "Scene legacy format v{} detected; it will be "
                "migrated to GameObject/Components v4 on next save",
                source_version);
        }

        if (!root.contains("objects") || !root["objects"].is_array()) {
            SENTWIN_ERROR("Invalid scene file: {}", path.string());
            return false;
        }

        // The project lifecycle already indexed assets. Loading a Scene must
        // not repeat full Artifact repair before the first Editor frame.
        asset_manager_.reload_material_assets(false);

        struct LoadedHierarchyLocation {
            GameObjectId id;
            sentwin::scene::GameObjectHierarchyLocation location;
        };
        std::vector<LoadedHierarchyLocation> loaded_hierarchy_locations;
        if (root.contains("hierarchy_locations") &&
            root["hierarchy_locations"].is_array()) {
            for (const nlohmann::json& location_json :
                 root["hierarchy_locations"]) {
                LoadedHierarchyLocation loaded;
                loaded.id = GameObjectId::from_string(
                    location_json.value("id", ""));
                loaded.location.parent_id = GameObjectId::from_string(
                    location_json.value("parent_id", ""));
                loaded.location.sibling_index = location_json.value(
                    "sibling_index", std::size_t{0});
                if (loaded.id.valid())
                    loaded_hierarchy_locations.push_back(std::move(loaded));
            }
        }

        struct LoadedMeshObject {
            GameObjectId id;
            GameObjectId parent_id;
            std::string name;
            bool active = true;
            std::uint8_t layer = 0;
            MeshRef mesh;
            Transform transform;
            MaterialRef material_ref;
            Material material;
        };
        std::vector<LoadedMeshObject> loaded_objects;
        std::vector<GameObjectId> loaded_object_parents;
        loaded_objects.reserve(root["objects"].size());
        struct LoadedGenericGameObject {
            GameObjectId id;
            GameObjectId parent_id;
            std::string name;
            bool active = true;
            std::uint8_t layer = 0;
            Transform transform;
        };
        std::vector<LoadedGenericGameObject>
            loaded_generic_game_objects;
        if (root.contains("generic_game_objects") &&
            root["generic_game_objects"].is_array()) {
            for (const nlohmann::json& object_json :
                 root["generic_game_objects"]) {
                LoadedGenericGameObject object;
                object.id = GameObjectId::from_string(
                    object_json.value("id", ""));
                object.parent_id = GameObjectId::from_string(
                    object_json.value("parent_id", ""));
                object.name =
                    object_json.value("name", "GameObject");
                object.active = object_json.value("active", true);
                object.layer = read_physics_layer(object_json);
                const nlohmann::json& transform_json =
                    object_json.contains("transform")
                    ? object_json["transform"]
                    : nlohmann::json::object();
                object.transform.position = json_to_vec3(
                    transform_json.value(
                        "position", nlohmann::json::array()),
                    glm::vec3(0.0f));
                object.transform.set_euler_radians(json_to_vec3(
                    transform_json.value(
                        "rotation", nlohmann::json::array()),
                    glm::vec3(0.0f)));
                object.transform.scale = json_to_vec3(
                    transform_json.value(
                        "scale", nlohmann::json::array()),
                    glm::vec3(1.0f));
                loaded_generic_game_objects.push_back(
                    std::move(object));
            }
        }
        std::vector<PendingModelInstance> loaded_model_instances;
        if (root.contains("model_instances") &&
            root["model_instances"].is_array()) {
            loaded_model_instances.reserve(root["model_instances"].size());
            for (const nlohmann::json& instance_json :
                 root["model_instances"]) {
                PendingModelInstance pending;
                pending.name = instance_json.value("name", "Model");
                pending.active = instance_json.value("active", true);
                pending.game_object_id = GameObjectId::from_string(
                    instance_json.value("id", ""));
                pending.parent_id = GameObjectId::from_string(
                    instance_json.value("parent_id", ""));
                pending.transform_is_local = component_scene;
                if (instance_json.contains("model_ref") &&
                    instance_json["model_ref"].is_object()) {
                    pending.model_ref.uuid =
                        instance_json["model_ref"].value("uuid", "");
                }
                // Empty is a valid cleared ModelRef. Keep the ModelComponent
                // and GameObject, but do not queue runtime loading below.
                const nlohmann::json& transform_json =
                    instance_json.contains("transform")
                    ? instance_json["transform"]
                    : nlohmann::json::object();
                pending.transform.position = json_to_vec3(
                    transform_json.value(
                        "position", nlohmann::json::array()),
                    glm::vec3(0.0f));
                pending.transform.set_euler_radians(json_to_vec3(
                    transform_json.value(
                        "rotation", nlohmann::json::array()),
                    glm::vec3(0.0f)));
                pending.transform.scale = json_to_vec3(
                    transform_json.value(
                        "scale", nlohmann::json::array()),
                    glm::vec3(1.0f));
                loaded_model_instances.push_back(std::move(pending));
            }
        }

        CameraObject loaded_camera = create_default_game_camera();
        GameObjectId loaded_camera_parent;
        if (root.contains("game_camera") && root["game_camera"].is_object()) {
            const nlohmann::json& camera_json = root["game_camera"];
            loaded_camera.game_object_id = GameObjectId::from_string(
                camera_json.value("id", ""));
            loaded_camera_parent = GameObjectId::from_string(
                camera_json.value("parent_id", ""));
            loaded_camera.name = camera_json.value("name", "Main Camera");
            loaded_camera.active = camera_json.value("active", true);
            loaded_camera.field_of_view_degrees =
                camera_json.value("field_of_view_degrees", 45.0f);
            loaded_camera.near_plane = camera_json.value("near_plane", 0.1f);
            loaded_camera.far_plane = camera_json.value("far_plane", 10000.0f);

            const nlohmann::json& transform_json =
                camera_json.contains("transform") ? camera_json["transform"] : nlohmann::json::object();
            loaded_camera.transform.position = json_to_vec3(
                transform_json.value("position", nlohmann::json::array()),
                glm::vec3(0.0f, 0.0f, 3.0f));
            loaded_camera.transform.set_euler_radians(json_to_vec3(
                transform_json.value("rotation", nlohmann::json::array()),
                glm::vec3(0.0f)));
            loaded_camera.transform.scale = json_to_vec3(
                transform_json.value("scale", nlohmann::json::array()),
                glm::vec3(1.0f));
        }

        LightObject loaded_light{};
        GameObjectId loaded_light_parent;
        if (root.contains("directional_light") && root["directional_light"].is_object()) {
            const nlohmann::json& light_json = root["directional_light"];
            loaded_light.game_object_id = GameObjectId::from_string(
                light_json.value("id", ""));
            loaded_light_parent = GameObjectId::from_string(
                light_json.value("parent_id", ""));
            loaded_light.name = light_json.value("name", "Directional Light");
            loaded_light.active = light_json.value("active", true);
            loaded_light.color = json_to_vec3(
                light_json.value("color", nlohmann::json::array()),
                glm::vec3(1.0f, 0.96f, 0.84f));
            loaded_light.intensity = light_json.value("intensity", 1.0f);

            const nlohmann::json& transform_json =
                light_json.contains("transform") ? light_json["transform"] : nlohmann::json::object();
            loaded_light.transform.position = json_to_vec3(
                transform_json.value("position", nlohmann::json::array()),
                glm::vec3(0.0f));
            loaded_light.transform.set_euler_radians(json_to_vec3(
                transform_json.value("rotation", nlohmann::json::array()),
                glm::vec3(glm::radians(-45.0f), glm::radians(35.0f), 0.0f)));
            loaded_light.transform.scale = json_to_vec3(
                transform_json.value("scale", nlohmann::json::array()),
                glm::vec3(1.0f));
        }

        for (const nlohmann::json& object_json : root["objects"]) {
            const std::string name = object_json.value("name", "Object");
            LoadedMeshObject object{};
            object.id = GameObjectId::from_string(
                object_json.value("id", ""));
            object.name = name;
            object.active = object_json.value("active", true);
            object.layer = read_physics_layer(object_json);

            std::string mesh_uuid;
            if (object_json.contains("mesh_ref") && object_json["mesh_ref"].is_object()) {
                mesh_uuid = object_json["mesh_ref"].value("uuid", "");
            } else {
                mesh_uuid = object_json.value("mesh_asset_uuid", "");
                if (mesh_uuid.empty()) {
                    const std::string legacy_mesh_type = object_json.value("mesh", "Cube");
                    if (legacy_mesh_type != "None") {
                        mesh_uuid = "mesh:primitive:";
                        std::string type_name = legacy_mesh_type;
                        std::transform(type_name.begin(), type_name.end(), type_name.begin(),
                            [](unsigned char character) {
                                return static_cast<char>(std::tolower(character));
                            });
                        mesh_uuid += type_name;
                    }
                }
            }

            if (!mesh_uuid.empty()) {
                object.mesh.asset = asset_manager_.mesh_asset(mesh_uuid);
                object.mesh.handle.uuid = mesh_uuid;
                if (object.mesh.asset) {
                    object.mesh.handle = object.mesh.asset->handle();
                } else {
                    // Component scenes retain a Missing Mesh with no runtime
                    // mesh. Legacy scenes keep their historical Cube fallback.
                    if (!component_scene) {
                        object.mesh.asset =
                            asset_manager_.get_or_create_primitive_mesh(
                                PrimitiveMeshType::Cube);
                    }
                    SENTWIN_ERROR(
                        "Missing Asset: type=Mesh uuid='{}' object='{}' fallback='{}'",
                        mesh_uuid,
                        name,
                        component_scene ? "None" : "mesh:primitive:cube");
                }
            }

            const nlohmann::json& transform_json =
                object_json.contains("transform") ? object_json["transform"] : nlohmann::json::object();
            object.transform.position = json_to_vec3(
                transform_json.value("position", nlohmann::json::array()),
                glm::vec3(0.0f));
            object.transform.set_euler_radians(json_to_vec3(
                transform_json.value("rotation", nlohmann::json::array()),
                glm::vec3(0.0f)));
            object.transform.scale = json_to_vec3(
                transform_json.value("scale", nlohmann::json::array()),
                glm::vec3(1.0f));

            std::string material_uuid;
            if (object_json.contains("material_ref") && object_json["material_ref"].is_object()) {
                material_uuid = object_json["material_ref"].value("uuid", "");
            }

            if (material_uuid.empty() &&
                object_json.contains("material") && object_json["material"].is_object()) {
                const nlohmann::json& material_json = object_json["material"];
                material_uuid = material_json.value("material_asset_uuid", "");

                // Version 1 compatibility: retain inline values when the referenced
                // Material asset no longer exists. Version 2 never writes these values.
                object.material.base_color = json_to_vec3(
                    material_json.value("base_color", nlohmann::json::array()),
                    glm::vec3(1.0f));
                object.material.roughness = material_json.value("roughness", 0.5f);
                object.material.metallic = material_json.value("metallic", 0.0f);
                object.material.texture_slot = material_json.value("texture_slot", "");
            }

            if (!material_uuid.empty()) {
                object.material_ref.asset = asset_manager_.material_asset(material_uuid);
                object.material_ref.handle.uuid = material_uuid;
                if (!object.material_ref.asset) {
                    object.material_ref.asset = asset_manager_.missing_material_asset();
                    SENTWIN_TRACE(
                        "Missing Asset: type=Material uuid='{}' object='{}' fallback='material:missing'",
                        material_uuid,
                        name);
                }
            } else {
                object.material_ref.asset = asset_manager_.default_material_asset();
                if (!component_scene)
                    object.material_ref.handle = object.material_ref.asset->handle;
                else
                    object.material_ref.handle.uuid.clear();
            }
            if (object.material_ref.asset) {
                object.material = object.material_ref.asset->material;
            }

            loaded_objects.push_back(std::move(object));
            loaded_object_parents.push_back(
                GameObjectId::from_string(
                    object_json.value("parent_id", "")));
        }

        clear();
        game_camera_ = loaded_camera;
        directional_light_ = loaded_light;
        if (!component_scene) {
            attach_camera_game_object();
            attach_directional_light_game_object();
        } else {
            game_camera_ = create_default_game_camera();
            game_camera_.game_object_id = {};
            directional_light_ = LightObject{};
            directional_light_.active = false;
            directional_light_.game_object_id = {};
        }
        std::vector<GameObjectId> loaded_mesh_ids;
        loaded_mesh_ids.reserve(loaded_objects.size());
        for (LoadedMeshObject& loaded : loaded_objects) {
            GameObject& object = game_objects_.create(
                loaded.name, loaded.id);
            object.set_active(loaded.active);
            object.set_layer(loaded.layer);
            object.add_component<TransformComponent>(
                loaded.transform);
            object.add_component<MeshRendererComponent>(
                std::move(loaded.mesh),
                std::move(loaded.material_ref),
                std::move(loaded.material));
            loaded_mesh_ids.push_back(object.id());
        }
        for (const LoadedGenericGameObject& loaded :
             loaded_generic_game_objects) {
            auto* restored = component_scene ? game_objects_.restore(loaded.name, loaded.id)
                : &game_objects_.create(loaded.name, loaded.id);
            if (!restored) throw std::runtime_error("Could not restore Scene GameObject identity");
            auto& object = *restored;
            object.set_active(loaded.active);
            object.set_layer(loaded.layer);
            object.add_component<TransformComponent>(
                loaded.transform);
        }
        if (component_scene) {
            for (const nlohmann::json& object_json :
                 serialized_component_objects) {
                const GameObjectId id = GameObjectId::from_string(
                    object_json.value("id", ""));
                if (!id.valid() || !object_json.contains("components") ||
                    !object_json["components"].is_array()) continue;
                if (auto* object = game_objects_.find(id)) {
                    if (!object->set_layer(read_physics_layer(object_json)))
                        throw std::runtime_error("Invalid GameObject layer");
                }
                for (const nlohmann::json& component :
                     object_json["components"]) {
                    const std::string type = component.value("type", "");
                    auto snapshot = read_persistent_component(component, id);
                    if (!snapshot) continue;
                    const auto* mesh = std::get_if<sentwin::scene::MeshRendererSnapshot>(&*snapshot);
                    const bool embedded_mesh = mesh && mesh->embedded_model;
                    const auto restored = embedded_mesh
                        ? restore_component_on_object(game_objects_.find(id), *snapshot)
                        : restore_component(id, *snapshot);
                    if (!restored.success()) {
                        SENTWIN_ERROR(
                            "Failed to restore Scene component '{}' on '{}': {}",
                            type, id.value(), restored.diagnostic);
                        return false;
                    }
                    if (embedded_mesh) {
                        // Binding an embedded mesh only needs its resource identity.
                        // The authored hierarchy below updates the world matrices once.
                        notify_component_structure_changed(id, ComponentType::MeshRenderer);
                    }
                }
            }
        }
        for (PendingModelInstance& pending : loaded_model_instances)
            attach_pending_model_game_object(pending);
        game_objects_.update_world_transforms();
        const auto restore_parent =
            [&](const GameObjectId& child,
                const GameObjectId& parent) {
                if (!parent.valid()) return;
                if (!set_game_object_parent(
                        child, parent, !component_scene))
                    pending_parent_bindings_.emplace_back(
                        PendingParentBinding{
                            child, parent, !component_scene});
            };
        if (!loaded_hierarchy_locations.empty()) {
            for (const LoadedHierarchyLocation& loaded :
                 loaded_hierarchy_locations) {
                if (loaded.location.parent_id.valid() && game_objects_.attach_restored_child(
                        loaded.id, loaded.location.parent_id, loaded.location.sibling_index)) continue;
                if (!game_objects_.set_parent_at(
                        loaded.id, loaded.location.parent_id,
                        loaded.location.sibling_index)) {
                    pending_parent_bindings_.emplace_back(
                        PendingParentBinding{
                            loaded.id, loaded.location.parent_id, false});
                }
            }
        } else {
            restore_parent(game_camera_.game_object_id, loaded_camera_parent);
            restore_parent(
                directional_light_.game_object_id, loaded_light_parent);
            for (size_t index = 0;
                 index < loaded_mesh_ids.size() &&
                 index < loaded_object_parents.size(); ++index) {
                restore_parent(
                    loaded_mesh_ids[index], loaded_object_parents[index]);
            }
            for (const LoadedGenericGameObject& loaded :
                 loaded_generic_game_objects)
                restore_parent(loaded.id, loaded.parent_id);
            for (const PendingModelInstance& pending :
                 loaded_model_instances)
                restore_parent(pending.game_object_id, pending.parent_id);
        }
        game_objects_.update_world_transforms();
        std::erase_if(
            loaded_model_instances,
            [](const PendingModelInstance& pending) {
                return !pending.model_ref.valid();
            });
        if (!component_scene)
            pending_model_instances_ = std::move(loaded_model_instances);

        if (nested_scene) {
            using namespace sentwin::scene;
            const auto& assets = asset_manager_;
            for (auto& [id, link] : validated_nested_links) {
                const auto* binding = link.source_prefab ? model_prefab_binding(*link.source_prefab) : nullptr;
                const auto* asset = assets.asset_registry().find_by_uuid(link.prefab_asset_uuid.uuid);
                const bool registered = asset && !asset->missing && asset->type == sentwin::assets::AssetType::Prefab;
                const auto* model = binding
                    ? assets.persistent_artifact_registry().find_model_prefab(binding->prefab.uuid) : nullptr;
                link.missing_prefab = binding
                    ? !model || model->uuid != binding->model.uuid || model->model_generation != binding->generation ||
                        (link.prefab_asset_uuid != binding->prefab && !registered)
                    : !registered;
            }
            prefab_instance_links_.swap(validated_nested_links);
        }
        if (component_scene && !nested_scene) {
            struct PendingPrefab {
                AssetHandle asset;
                GameObjectId root;
                std::vector<sentwin::scene::PrefabInstanceNodeLink> nodes;
                std::shared_ptr<sentwin::scene::PrefabData> source;
                std::shared_ptr<sentwin::scene::GeneratedPrefabOverrides> overrides;
                std::optional<sentwin::scene::ModelAnimationPlayback> animation;
                std::vector<GameObjectId> orphans;
                std::uint64_t generation = 1;
            };
            std::unordered_map<GameObjectId, PendingPrefab> prefabs;
            for (const auto& saved : serialized_component_objects) {
                if (!saved.contains("prefab_instance") || !saved["prefab_instance"].is_object()) {
                    if (saved.contains("model_animation")) throw std::runtime_error("Model animation has no instance association");
                    continue;
                }
                const auto& link = saved["prefab_instance"];
                const GameObjectId object_id = GameObjectId::from_string(saved.value("id", ""));
                const GameObjectId root_id = GameObjectId::from_string(link.value("instance_root_id", ""));
                const std::string asset_uuid = link.value("asset_uuid", "");
                const std::string node_id = link.value("node_id", "");
                if (!object_id.valid() || !root_id.valid() || asset_uuid.empty() || node_id.empty())
                    throw std::runtime_error("Invalid Prefab instance association");
                auto& value = prefabs[root_id];
                if (value.asset.valid() && value.asset.uuid != asset_uuid)
                    throw std::runtime_error("Mixed source assets in saved Prefab instance mapping");
                value.asset.uuid = asset_uuid;
                value.root = root_id;
                value.nodes.push_back({{node_id}, object_id});
                if (link.value("orphan", false)) value.orphans.push_back(object_id);
                if (saved.contains("generated_prefab_overrides")) {
                    if (object_id != root_id) throw std::runtime_error("Model Prefab overrides must belong to the instance root");
                    value.overrides = std::make_shared<sentwin::scene::GeneratedPrefabOverrides>();
                    const auto& custom = saved["generated_prefab_overrides"];
                    const auto load_ids = [&](const char* key, auto& ids) {
                        const auto& array = custom.at(key);
                        if (!array.is_array() || array.size() > 65536)
                            throw std::runtime_error("Invalid Model Prefab removal list");
                        for (const auto& item : array) {
                            const auto id = item.get<std::string>();
                            if (!sentwin::scene::EmbeddedModelMesh::valid_identity(id) || !ids.insert(id).second)
                                throw std::runtime_error("Invalid or repeated Model Prefab removal ID");
                        }
                    };
                    load_ids("removed_nodes", value.overrides->removed_nodes);
                    load_ids("removed_mesh_renderers", value.overrides->removed_mesh_renderers);
                }
                if (object_id == root_id && saved.contains("prefab_source")) {
                    value.source = std::make_shared<sentwin::scene::PrefabData>();
                    std::string source_error;
                    if (!sentwin::assets::PrefabAssetSerializer::deserialize_from_utf8(
                            saved["prefab_source"].dump(), *value.source, &source_error))
                        throw std::runtime_error("Invalid saved Prefab source baseline: " + source_error);
                    value.generation = saved.value("prefab_generation", std::uint64_t{1});
                }
                if (saved.contains("model_animation")) {
                    if (object_id != root_id || !value.source || !sentwin::scene::model_prefab_has_skin(*value.source))
                        throw std::runtime_error("Model animation must belong to a rigged instance root");
                    value.animation = sentwin::scene::read_model_animation_playback(saved.at("model_animation"));
                }
            }
            for (auto& [root_id, value] : prefabs) {
                const auto* binding = value.source ? sentwin::scene::model_prefab_binding(*value.source) : nullptr;
                const auto* model = binding
                    ? asset_manager_.persistent_artifact_registry().find_model_prefab(binding->prefab.uuid) : nullptr;
                const auto* asset = asset_manager_.asset_registry().find_by_uuid(value.asset.uuid);
                const bool missing = binding
                    ? !model || model->uuid != binding->model.uuid || model->model_generation != binding->generation ||
                        (value.asset != binding->prefab && (!asset || asset->missing || asset->type != sentwin::assets::AssetType::Prefab))
                    : !asset;
                if (!attach_prefab_instance({value.asset, root_id, std::move(value.nodes)}, missing,
                        std::move(value.source), value.generation))
                    throw std::runtime_error("Cannot restore Prefab instance association");
                prefab_instance_links_.at(root_id).generated_overrides = std::move(value.overrides);
                prefab_instance_links_.at(root_id).animation = std::move(value.animation);
                for (const auto& orphan : value.orphans) {
                    if (orphan == root_id) throw std::runtime_error("A Prefab instance root cannot be orphaned");
                    prefab_instance_links_.at(orphan).orphan = true;
                }
            }
        }
        if (component_scene) {
            if (!asset_manager_.project_context().runtime_read_only) {
                sentwin::scene::PrefabInstanceSyncService::refresh_saved_camera_baselines(*this);
                const auto merged = sentwin::scene::PrefabInstanceSyncService::synchronize_generated_models(*this);
                rebased_model_prefabs = merged.instances_updated != 0;
                for (const auto& conflict : merged.conflicts)
                    SENTWIN_WARN("Model Prefab on Scene open ({}): {}", conflict.instance_root_id.value(), conflict.diagnostic);
            }
        }

        SENTWIN_INFO(
            "Scene loaded: {} (source format v{}, runtime "
            "GameObjects={})",
            path.string(),
            source_version,
            game_objects_.size());
        display_settings_ = loaded_display_settings;
        requires_save_migration_ = source_version < 6 || rebased_model_prefabs;
        return true;
    } catch (const std::exception& error) {
        SENTWIN_ERROR("Failed to load scene '{}': {}", path.string(), error.what());
        return false;
    }
}

bool Scene::validate_scene_file(
    const std::filesystem::path& path,
    std::string* error) {
    try {
        std::ifstream file(path);
        if (!file.is_open()) {
            if (error) *error = "Scene file cannot be opened";
            return false;
        }
        nlohmann::json root;
        file >> root;
        (void)sentwin::scene::read_display_settings(root);
        const bool component_scene = root.value("version", 0) >= 4 &&
            root.contains("game_objects") && root["game_objects"].is_array();
        const bool legacy_scene = root.contains("objects") &&
            root["objects"].is_array();
        if (!component_scene && !legacy_scene) {
            if (error) *error = "Scene root contains no valid object collection";
            return false;
        }
        if (component_scene && scene_has_nested_prefabs(root.at("game_objects"))) {
            sentwin::scene::SceneAuthoringSnapshot checked;
            const auto valid = sentwin::scene::parse_component_scene_snapshot(root, checked);
            if (!valid.success()) {
                if (error) *error = valid.diagnostic;
                return false;
            }
        }
        if (error) error->clear();
        return true;
    } catch (const std::exception& exception) {
        if (error) *error = exception.what();
        return false;
    }
}

AssetManager& Scene::asset_manager() {
    return asset_manager_;
}

const AssetManager& Scene::asset_manager() const {
    return asset_manager_;
}

std::vector<Scene::PendingModelInstance>
Scene::take_pending_model_instances() {
    if (!runtime_requests_allowed_) return {};
    std::vector<PendingModelInstance> result =
        std::move(pending_model_instances_);
    pending_model_instances_.clear();
    return result;
}

void Scene::mark_model_missing(PendingModelInstance instance) {
    if (!runtime_requests_allowed_) return;
    // A load result belongs to one concrete incarnation of a restored model
    // object. Undo/redo can reuse the stable GameObjectId, so existence alone
    // is insufficient: an older result must not mutate the newer incarnation.
    if (instance.runtime_generation != 0 &&
        instance.runtime_generation !=
            model_runtime_generation(instance.game_object_id)) {
        return;
    }
    GameObject* object = game_objects_.find(instance.game_object_id);
    if (object == nullptr) return;
    ModelComponent* model = object->component<ModelComponent>();
    if (model == nullptr ||
        model->model_ref().uuid != instance.model_ref.uuid) {
        return;
    }
    const auto found = std::find_if(
        missing_model_instances_.begin(), missing_model_instances_.end(),
        [&](const MissingModelInstance& missing) {
            return missing.game_object_id == instance.game_object_id;
        });
    if (found == missing_model_instances_.end()) {
        attach_pending_model_game_object(instance);
        missing_model_instances_.push_back(std::move(instance));
    }
}

void Scene::retry_missing_models() {
    if (!runtime_requests_allowed_) return;
    std::vector<MissingModelInstance> still_missing;
    for (MissingModelInstance& missing : missing_model_instances_) {
        if (asset_manager_.artifact_registry().contains_uuid(
                missing.model_ref.uuid)) {
            // A registry change (move, rename or reimport) starts a fresh
            // request against the current registry/artifact generation.
            missing.runtime_generation =
                ++model_runtime_generations_[missing.game_object_id];
            pending_model_instances_.push_back(std::move(missing));
        } else {
            still_missing.push_back(std::move(missing));
        }
    }
    missing_model_instances_ = std::move(still_missing);
}

const std::vector<Scene::MissingModelInstance>&
Scene::missing_model_instances() const {
    return missing_model_instances_;
}

void Scene::publish_material_updates() {
    bool model_material_changed=false;
    bool embedded_material_changed = false;
    for(const auto& uuid:asset_manager_.take_material_updates()) {
        auto shared=asset_manager_.loaded_material_asset(uuid);
        const auto surface=material_surface_data(shared?*shared:*asset_manager_.missing_material_asset(),true);
        for(const auto& instance:model_instances_)if(instance)model_material_changed|=instance->publish_material(uuid,surface);
        for (const auto& [model, binding] : embedded_models_)
            if (binding.resources) model_material_changed |= binding.resources->publish_material(uuid, surface);
        // Reference objects normally already share this cache allocation. Only
        // missing/restored references require a pointer replacement.
        for(const auto& object:game_objects_.objects()) {
            auto* renderer=object?object->component<MeshRendererComponent>():nullptr;
            if (!renderer) continue;
            if (const auto& binding = renderer->embedded_model()) {
                embedded_material_changed |= std::ranges::any_of(binding->material_overrides,
                    [&](const auto& entry) { return entry.second == uuid && binding->find_slot(entry.first); });
                embedded_material_changed |= std::ranges::any_of(binding->slots,
                    [&](const auto& slot) { return slot.material.uuid == uuid; });
            } else if (renderer->material_ref().handle.uuid == uuid)
                renderer->material_ref().asset=shared?shared:asset_manager_.missing_material_asset();
        }
    }
    if (embedded_material_changed) {
        render_data_cache_dirty_ = true;
        ++content_generation_;
    }
    if (model_material_changed || embedded_material_changed) ++material_binding_generation_;
}

void Scene::refresh_material_references() {
    const std::shared_ptr<MaterialAsset> default_material =
        asset_manager_.default_material_asset();
    bool changed = false;
    for (const std::unique_ptr<GameObject>& object :
         game_objects_.objects()) {
        if (!object) continue;
        MeshRendererComponent* renderer =
            object->component<MeshRendererComponent>();
        if (renderer == nullptr || renderer->embedded_model()) continue;

        const std::string mesh_uuid = renderer->mesh().handle.uuid;
        const bool builtin_mesh =
            asset_manager_.is_builtin_primitive_mesh_id(mesh_uuid);
        std::shared_ptr<MeshAsset> resolved_mesh = builtin_mesh
            ? asset_manager_.mesh_asset(mesh_uuid) : nullptr;
        if (renderer->mesh().asset != resolved_mesh) {
            renderer->mesh().asset = std::move(resolved_mesh);
            changed = true;
        }
        const std::string referenced_uuid =
            renderer->material_ref().handle.uuid;
        if (referenced_uuid.empty() ||
            referenced_uuid == default_material->handle.uuid) {
            changed |= renderer->material_ref().asset != default_material;
            renderer->material_ref().asset = default_material;
            // Empty remains the canonical "no user override" value. Preserve
            // legacy explicit default UUIDs without creating new ones.
            renderer->material_ref().handle.uuid = referenced_uuid;
            renderer->material() = default_material->material;
            refresh_mesh_renderer_runtime_references(object->id());
            continue;
        }

        std::shared_ptr<MaterialAsset> resolved =
            asset_manager_.loaded_material_asset(referenced_uuid);
        if (resolved) {
            changed |= renderer->material_ref().asset != resolved;
            renderer->material_ref().asset = std::move(resolved);
            renderer->material() =
                renderer->material_ref().asset->material;
            refresh_mesh_renderer_runtime_references(object->id());
            continue;
        }

        const auto missing_material=asset_manager_.missing_material_asset();
        changed |= renderer->material_ref().asset != missing_material;
        renderer->material_ref().asset = missing_material;
        renderer->material() = missing_material->material;
        SENTWIN_TRACE(
            "Missing Asset: type=Material uuid='{}' object='{}' fallback='material:default'",
            referenced_uuid,
            object->name());
        refresh_mesh_renderer_runtime_references(object->id());
    }
    if (changed) {
        render_data_cache_dirty_ = true;
        ++material_binding_generation_;
        ++mesh_renderer_generation_;
        ++content_generation_;
    }
}

void Scene::replace_runtime_publication(Scene& prepared) {
    if (this == &prepared || runtime_updates_enabled_ || prepared.runtime_updates_enabled_)
        throw std::runtime_error("Runtime Scene publication requires two stopped Scenes");
    clear(); // Original CPU clear rotates scope/lifetime; never clears AssetManager caches.
    using std::swap;
    swap(game_objects_, prepared.game_objects_);
    swap(model_instances_, prepared.model_instances_);
    swap(pending_model_instances_, prepared.pending_model_instances_);
    swap(missing_model_instances_, prepared.missing_model_instances_);
    swap(model_runtime_generations_, prepared.model_runtime_generations_);
    swap(mesh_reference_generations_, prepared.mesh_reference_generations_);
    swap(material_reference_generations_, prepared.material_reference_generations_);
    swap(mesh_renderer_mesh_runtime_refs_, prepared.mesh_renderer_mesh_runtime_refs_);
    swap(mesh_renderer_material_runtime_refs_, prepared.mesh_renderer_material_runtime_refs_);
    swap(mesh_runtime_reference_counts_, prepared.mesh_runtime_reference_counts_);
    swap(material_runtime_reference_counts_, prepared.material_runtime_reference_counts_);
    swap(prefab_instance_links_, prepared.prefab_instance_links_);
    swap(generated_prefab_sync_error_, prepared.generated_prefab_sync_error_);
    swap(pending_parent_bindings_, prepared.pending_parent_bindings_);
    swap(game_camera_, prepared.game_camera_);
    swap(directional_light_, prepared.directional_light_);
    swap(display_settings_, prepared.display_settings_);
    requires_save_migration_ = prepared.requires_save_migration_;
    game_objects_.update_world_transforms();
    reconcile_camera_selection(); reconcile_directional_light_selection();
    // Reuse the stable project's cached primitive/material objects after adoption.
    for (const auto& object : game_objects_.objects()) {
        const auto location = game_objects_.location_of(object->id());
        if (location && !location->parent_id.valid()) resolve_restored_asset_references(object->id());
    }
    render_data_cache_dirty_ = true;
}

void Scene::clear() {
    runtime_scene_uuid_.clear();
    display_settings_ = {};
    render_extraction_scope_ = next_scene_render_scope();
    runtime_ui_button_presentation_.clear();
    runtime_ui_input_fields_.clear();
    runtime_ui_text_geometry_.clear();
    runtime_ui_text_events_.clear();
    // Clear borrowed runtime pointers before destroying CPU instances. GPU
    // leases belong to the renderer's resolved publication, not this cache.
    render_data_cache_ = {};
    render_data_cache_dirty_ = true;
    ++content_generation_;
    ++camera_generation_;
    ++lighting_generation_;
    ++shadow_settings_generation_;
    ++mesh_renderer_generation_;
    ++local_lighting_generation_;
    ++lifetime_generation_;
    model_instances_.clear();
    embedded_models_.clear();
    game_objects_.clear();
    pending_model_instances_.clear();
    missing_model_instances_.clear();
    model_runtime_generations_.clear();
    mesh_reference_generations_.clear();
    material_reference_generations_.clear();
    mesh_renderer_mesh_runtime_refs_.clear();
    mesh_renderer_material_runtime_refs_.clear();
    mesh_runtime_reference_counts_.clear();
    material_runtime_reference_counts_.clear();
    prefab_instance_links_.clear();
    model_animation_state_.clear();
    generated_prefab_sync_error_.clear();
    pending_parent_bindings_.clear();
    runtime_epoch_ = 0;
    play_session_generation_ = 0;
    runtime_updates_enabled_ = false;
    runtime_requests_allowed_ = true;
    runtime_stop_requested_ = false;
    runtime_paused_ = false;
    runtime_tick_count_ = 0;
    runtime_elapsed_seconds_ = 0.0;

}

void Scene::begin_play_runtime(
    std::uint64_t runtime_epoch,
    std::uint64_t play_session_generation) noexcept {
    runtime_outline_ = {};
    if (!model_animation_state_.empty()) ++content_generation_;
    model_animation_state_.clear();
    render_data_cache_dirty_ = true;
    runtime_epoch_ = runtime_epoch;
    play_session_generation_ = play_session_generation;
    runtime_updates_enabled_ = runtime_epoch != 0 &&
        play_session_generation != 0;
    runtime_requests_allowed_ = runtime_updates_enabled_;
    runtime_stop_requested_ = false;
    runtime_paused_ = false;
    runtime_tick_count_ = 0;
    runtime_elapsed_seconds_ = 0.0;
}

void Scene::cancel_play_runtime_enter() noexcept {
    runtime_outline_ = {};
    if (!model_animation_state_.empty()) ++content_generation_;
    model_animation_state_.clear();
    render_data_cache_dirty_ = true;
    runtime_updates_enabled_ = false;
    play_session_generation_ = 0;
    runtime_requests_allowed_ = true;
    runtime_stop_requested_ = false;
    runtime_paused_ = false;
}

void Scene::begin_stop_runtime(
    std::uint64_t invalidated_runtime_epoch) noexcept {
    runtime_outline_ = {};
    // Publish removal of the transient palette to renderer-side caches.
    if (!model_animation_state_.empty()) ++content_generation_;
    model_animation_state_.clear();
    render_data_cache_dirty_ = true;
    runtime_epoch_ = invalidated_runtime_epoch;
    runtime_updates_enabled_ = false;
    runtime_requests_allowed_ = false;
    runtime_stop_requested_ = true;
    runtime_paused_ = false;

    // Keep resident/cache objects alive. Advancing request identities rejects
    // results from the Runtime epoch that just ended without synchronous GPU
    // destruction or cache eviction.
    ++lifetime_generation_;
    for (auto& [object_id, generation] : model_runtime_generations_)
        ++generation;
    for (auto& [object_id, generation] : mesh_reference_generations_)
        ++generation;
    for (auto& [object_id, generation] : material_reference_generations_)
        ++generation;
}

bool Scene::set_runtime_outline(const GameObjectId& id, glm::vec4 color, glm::vec3 center, glm::vec3 half_size) {
    if (!runtime_updates_enabled_ || !runtime_requests_allowed_) return false;
    for (int i = 0; i < 3; ++i)
        if (!std::isfinite(center[i]) || !std::isfinite(half_size[i]) ||
            (half_size != glm::vec3(0) && half_size[i] <= 0)) return false;
    for (int i = 0; i < 4; ++i)
        if (!std::isfinite(color[i]) || color[i] < 0.0f || color[i] > 1.0f) return false;
    if (color.a == 0.0f) {
        if (id == runtime_outline_.object) runtime_outline_ = {};
        return true;
    }
    const auto* object = game_object(id);
    if (!object || (!object->has_component(ComponentType::MeshRenderer) &&
                    !object->has_component(ComponentType::Model))) return false;
    runtime_outline_ = {id, color, center, half_size};
    return true;
}

bool Scene::pause_runtime() noexcept {
    if (!runtime_updates_enabled_ || runtime_paused_) return false;
    runtime_paused_ = true;
    return true;
}

bool Scene::resume_runtime() noexcept {
    if (!runtime_updates_enabled_ || !runtime_paused_) return false;
    runtime_paused_ = false;
    return true;
}

bool Scene::step_runtime(float fixed_delta) {
    if (!runtime_updates_enabled_ || !runtime_paused_ ||
        !std::isfinite(fixed_delta) || fixed_delta <= 0.0f) {
        return false;
    }
    ++runtime_tick_count_;
    runtime_elapsed_seconds_ += fixed_delta;
    tick_scene_state(fixed_delta);
    return true;
}

GameObject& Scene::attach_model_game_object(ModelInstance& instance) {
    GameObject* existing = game_objects_.find(instance.game_object_id());
    GameObject& object = existing != nullptr
        ? *existing
        : game_objects_.create(
            instance.name(), instance.game_object_id());
    object.set_name(instance.name());
    object.set_active(instance.active());
    instance.set_name(object.name());
    TransformComponent* transform =
        object.component<TransformComponent>();
    if (transform == nullptr) {
        object.add_component<TransformComponent>(instance.transform());
    } else {
        transform->local_transform() = instance.transform();
    }
    ModelComponent* model = object.component<ModelComponent>();
    if (model == nullptr) {
        object.add_component<ModelComponent>(
            instance.model_ref(), &instance);
    } else {
        model->set_model_ref(instance.model_ref());
        model->set_runtime_instance(&instance);
    }
    // Never copy bindings out of an old async load request: authoring values
    // may have changed while GPU upload was in flight.
    resolve_model_material_bindings(object.id());
    if (instance.requested_parent_id().valid() &&
        !game_objects_.set_parent(
            object.id(),
            instance.requested_parent_id(),
            !instance.requested_transform_is_local())) {
        pending_parent_bindings_.emplace_back(
            PendingParentBinding{
                object.id(),
                instance.requested_parent_id(),
                !instance.requested_transform_is_local()});
    }
    game_objects_.update_world_transforms();
    return object;
}

GameObject& Scene::attach_pending_model_game_object(
    PendingModelInstance& pending) {
    GameObject* existing = game_objects_.find(pending.game_object_id);
    GameObject& object = existing != nullptr
        ? *existing
        : game_objects_.create(pending.name, pending.game_object_id);
    pending.game_object_id = object.id();
    object.set_name(pending.name);
    object.set_active(pending.active);
    TransformComponent* transform =
        object.component<TransformComponent>();
    if (transform == nullptr) {
        object.add_component<TransformComponent>(pending.transform);
    } else {
        transform->local_transform() = pending.transform;
    }
    ModelComponent* model = object.component<ModelComponent>();
    if (model == nullptr) {
        object.add_component<ModelComponent>(pending.model_ref, nullptr);
    } else {
        model->set_model_ref(pending.model_ref);
        model->set_runtime_instance(nullptr);
    }
    return object;
}

GameObject& Scene::attach_camera_game_object() {
    GameObject& object = game_objects_.create(
        game_camera_.name, game_camera_.game_object_id);
    game_camera_.game_object_id = object.id();
    game_camera_.name = object.name();
    object.set_active(game_camera_.active);
    object.add_component<TransformComponent>(game_camera_.transform);
    object.add_component<CameraComponent>(
        game_camera_.field_of_view_degrees,
        game_camera_.near_plane,
        game_camera_.far_plane);
    game_objects_.update_world_transforms();
    return object;
}

GameObject& Scene::attach_directional_light_game_object() {
    GameObject& object = game_objects_.create(
        directional_light_.name,
        directional_light_.game_object_id);
    directional_light_.game_object_id = object.id();
    directional_light_.name = object.name();
    object.set_active(directional_light_.active);
    object.add_component<TransformComponent>(
        directional_light_.transform);
    object.add_component<DirectionalLightComponent>(
        directional_light_.color,
        directional_light_.intensity);
    game_objects_.update_world_transforms();
    return object;
}

CameraObject Scene::create_default_game_camera() const {
    CameraObject camera{};
    camera.name = "Main Camera";
    camera.transform.position = glm::vec3(0.0f, 0.0f, 3.0f);
    camera.transform.set_euler_radians(glm::vec3(0.0f));
    camera.transform.scale = glm::vec3(1.0f);
    camera.field_of_view_degrees = 45.0f;
    camera.near_plane = 0.1f;
    camera.far_plane = 10000.0f;
    return camera;
}

PrimitiveMeshType Scene::primitive_type_from_string(const std::string& value) const {
    if (value == "Triangle") {
        return PrimitiveMeshType::Triangle;
    }

    if (value == "Quad") {
        return PrimitiveMeshType::Quad;
    }

    if (value == "Sphere") return PrimitiveMeshType::Sphere;
    if (value == "Capsule") return PrimitiveMeshType::Capsule;
    if (value == "Cylinder") return PrimitiveMeshType::Cylinder;
    if (value == "Plane") return PrimitiveMeshType::Plane;

    return PrimitiveMeshType::Cube;
}

std::string Scene::primitive_type_to_string(PrimitiveMeshType type) const {
    switch (type) {
    case PrimitiveMeshType::Triangle:
        return "Triangle";
    case PrimitiveMeshType::Quad:
        return "Quad";
    case PrimitiveMeshType::Cube:
        return "Cube";
    case PrimitiveMeshType::Sphere:
        return "Sphere";
    case PrimitiveMeshType::Capsule:
        return "Capsule";
    case PrimitiveMeshType::Cylinder:
        return "Cylinder";
    case PrimitiveMeshType::Plane:
        return "Plane";
    }

    return "Cube";
}

std::string Scene::make_unique_name(const std::string& base_name) const {
    return game_objects_.make_unique_game_object_name(base_name);
}
