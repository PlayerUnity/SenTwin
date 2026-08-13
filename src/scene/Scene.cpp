#include "Scene.h"

#include "../PrimitiveMeshFactory.h"
#include "../core/Log.h"

#include <glm/gtc/matrix_transform.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>

namespace {

bool matrix_equal(const glm::mat4& left, const glm::mat4& right) {
    for (int column = 0; column < 4; ++column)
        for (int row = 0; row < 4; ++row)
            if (left[column][row] != right[column][row]) return false;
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

} // namespace

void Scene::create_default_scene(VkPhysicalDevice physical_device, VkDevice device) {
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
    NEXUS_INFO("Scene created with component-native primitive objects");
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
    clear();
    game_camera_ = create_default_game_camera();
    directional_light_ = LightObject{};
    directional_light_.transform.set_euler_radians(
        glm::vec3(glm::radians(-45.0f), glm::radians(35.0f), 0.0f));
    attach_camera_game_object();
    attach_directional_light_game_object();
    game_objects_.update_world_transforms();
    NEXUS_INFO("Empty Scene created");
}

void Scene::cleanup() {
    clear();
    asset_manager_.cleanup();
    physical_device_ = VK_NULL_HANDLE;
    device_ = VK_NULL_HANDLE;
}

void Scene::update(float time) {
    (void)time;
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
    bool render_data_changed = render_data_cache_dirty_;
    if (!render_data_cache_dirty_) {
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
                    !matrix_equal(
                        transform->world_transform(),
                        cached_transform);
            };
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
    render_data_cache_dirty_ = render_data_changed;
}

GameObject& Scene::create_game_object(std::string name) {
    render_data_cache_dirty_ = true;
    ++content_generation_;
    return game_objects_.create(std::move(name));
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
    case GameObjectSnapshotKind::DirectionalLight:
        snapshot.name = make_unique_name("Directional Light");
        snapshot.transform.set_euler_radians(
            glm::vec3(glm::radians(-45.0f), glm::radians(35.0f), 0.0f));
        snapshot.directional_light = DirectionalLightComponentSnapshot{};
        break;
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
            material_ref.asset = asset_manager_.default_material_asset();
        material_ref.handle = material_ref.asset->handle;
        const Material material = snapshot.primitive->material_ref.valid()
            ? snapshot.primitive->material
            : material_ref.asset->material;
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
    if (snapshot.parent_id.valid() &&
        !game_objects_.set_parent(
            object.id(), snapshot.parent_id, false)) {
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
    snapshot.name = object->name();
    snapshot.active = object->active();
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
    if (object->component<CameraComponent>() != nullptr &&
        game_camera_.game_object_id == id)
        game_camera_.game_object_id = {};
    if (object->component<DirectionalLightComponent>() != nullptr &&
        directional_light_.game_object_id == id)
        directional_light_.game_object_id = {};
    const bool removed = game_objects_.remove(id);
    if (removed) {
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
    }
    return removed;
}

GameObject* Scene::game_object(const GameObjectId& id) {
    return game_objects_.find(id);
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
                render_data_cache_dirty_ = true;
                ++content_generation_;
            }
            return duplicate_object;
        }
    }
    GameObject* duplicate = game_objects_.duplicate(id);
    if (duplicate != nullptr) {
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
            const bool removed = game_objects_.remove(id);
            if (removed) ++content_generation_;
            return removed;
        }
        if (ModelComponent* model =
                object->component<ModelComponent>();
            model != nullptr && model->runtime_instance() != nullptr) {
            return remove_model_instance(model->runtime_instance());
        }
    }
    const bool removed = game_objects_.remove(id);
    if (removed) ++content_generation_;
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
        for (const std::unique_ptr<ModelInstance>& instance :
             model_instances_) {
            if (instance) sync_model_instance_from_game_object(*instance);
        }
    }
    return changed;
}

void Scene::notify_game_object_changed(const GameObjectId& id) {
    if (game_objects_.find(id) == nullptr) return;
    game_objects_.update_world_transforms();
    if (const GameObject* object = game_objects_.find(id)) {
        if (object->component<CameraComponent>() != nullptr) {
            game_camera_.game_object_id = id;
            sync_camera_from_game_object();
        }
        if (object->component<DirectionalLightComponent>() != nullptr) {
            directional_light_.game_object_id = id;
            sync_directional_light_from_game_object();
        }
    }
    for (const std::unique_ptr<ModelInstance>& instance : model_instances_) {
        if (instance) sync_model_instance_from_game_object(*instance);
    }
    render_data_cache_dirty_ = true;
    ++content_generation_;
}

bool Scene::game_object_active_in_hierarchy(
    const GameObjectId& id) const {
    return game_objects_.active_in_hierarchy(id);
}

const std::vector<std::unique_ptr<GameObject>>&
Scene::game_objects() const {
    return game_objects_.objects();
}

const SceneRenderData& Scene::extract_render_data() const {
    if (!render_data_cache_dirty_) return render_data_cache_;
    std::vector<ModelRenderProxy> previous_models =
        std::move(render_data_cache_.models);
    SceneRenderData result;
    result.generation = content_generation_;
    result.mesh_renderers.reserve(game_objects_.size());
    result.models.reserve(model_instances_.size());
    for (const std::unique_ptr<GameObject>& object :
         game_objects_.objects()) {
        if (!object) continue;
        if (const MeshRendererComponent* renderer =
                object->component<MeshRendererComponent>()) {
            glm::mat4 world_transform(1.0f);
            if (const TransformComponent* transform =
                    object->component<TransformComponent>())
                world_transform = transform->world_transform();
            result.mesh_renderers.push_back({
                object->id(),
                game_objects_.active_in_hierarchy(object->id()),
                renderer,
                world_transform
            });
        }
        if (const ModelComponent* model =
                object->component<ModelComponent>()) {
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
        if (const DirectionalLightComponent* light =
                object->component<DirectionalLightComponent>()) {
            Transform transform;
            if (const TransformComponent* component =
                    object->component<TransformComponent>())
                transform.set_from_matrix(component->world_transform());
            result.directional_light = {
                object->id(),
                game_objects_.active_in_hierarchy(object->id()),
                transform,
                light->color(),
                light->intensity()
            };
        }
    }
    render_data_cache_ = std::move(result);
    render_data_cache_dirty_ = false;
    return render_data_cache_;
}


ModelInstance* Scene::create_model_instance(
    ModelInstanceCreateInfo create_info,
    std::string* error) {
    std::unique_ptr<ModelInstance> instance =
        ModelInstance::create(std::move(create_info), error);
    if (!instance) return nullptr;
    ModelInstance* result = instance.get();
    render_data_cache_dirty_ = true;
    ++content_generation_;
    model_instances_.push_back(std::move(instance));
    attach_model_game_object(*result);
    NEXUS_INFO("Model instance created: '{}' ({} nodes)",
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
    duplicate->transform().position.x += 0.25f;
    duplicate->update_world_transforms();
    ModelInstance* result = duplicate.get();
    model_instances_.push_back(std::move(duplicate));
    attach_model_game_object(*result);
    render_data_cache_dirty_ = true;
    ++content_generation_;
    NEXUS_INFO("Duplicated Model Instance: '{}'", result->name());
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
    NEXUS_INFO("Deleted Model Instance: '{}'", (*found)->name());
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
    for (auto iterator = model_instances_.begin();
         iterator != model_instances_.end();) {
        if (!*iterator || (*iterator)->model_ref().uuid != model_uuid) {
            ++iterator;
            continue;
        }

        ModelInstance* instance = iterator->get();
        GameObject* object = game_object_for_model(instance);

        ModelInstanceDeletionContext deletion;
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

        NEXUS_INFO("Deleted Model Instance: '{}'", instance->name());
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
    }
    game_objects_.update_world_transforms();
}

GameObject& Scene::create_primitive_object(PrimitiveMeshType type) {
    const char* base_name = type == PrimitiveMeshType::Quad
        ? "Quad"
        : type == PrimitiveMeshType::Triangle ? "Triangle" : "Cube";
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
    game_objects_.update_world_transforms();
    render_data_cache_dirty_ = true;
    ++content_generation_;
    NEXUS_INFO("Created component-native primitive: {}", object.name());
    return object;
}

bool Scene::assign_material_asset(
    const GameObjectId& object_id,
    const MaterialAsset& material_asset_data) {
    GameObject* object = game_objects_.find(object_id);
    MeshRendererComponent* renderer = object
        ? object->component<MeshRendererComponent>() : nullptr;
    if (renderer == nullptr ||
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


bool Scene::save_to_file(const std::filesystem::path& path) const {
    try {
        std::filesystem::create_directories(path.parent_path());

        nlohmann::json root{};
        root["version"] = 4;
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
                {"components", nlohmann::json::array()}
            };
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
                         renderer->material_ref().handle.uuid}}}
                });
            }
            if (const ModelComponent* model =
                    object->component<ModelComponent>()) {
                object_json["components"].push_back({
                    {"type", "Model"},
                    {"model_ref", {
                        {"uuid", model->model_ref().uuid}}},
                    {"missing", model->runtime_instance() == nullptr}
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
                    {"intensity", light->intensity()}
                });
            }
            root["game_objects"].push_back(std::move(object_json));
        }
        std::ofstream file(path);
        if (!file.is_open()) {
            NEXUS_ERROR("Failed to open scene file for writing: {}", path.string());
            return false;
        }

        file << root.dump(4);
        NEXUS_INFO("Scene saved: {}", path.string());
        return true;
    } catch (const std::exception& error) {
        NEXUS_ERROR("Failed to save scene '{}': {}", path.string(), error.what());
        return false;
    }
}

bool Scene::load_from_file(const std::filesystem::path& path) {
    try {
        std::ifstream file(path);
        if (!file.is_open()) {
            NEXUS_ERROR("Failed to open scene file for reading: {}", path.string());
            return false;
        }

        nlohmann::json root{};
        file >> root;

        const bool component_scene =
            root.value("version", 0) >= 4 &&
            root.contains("game_objects") &&
            root["game_objects"].is_array();
        const int source_version = root.value("version", 1);
        if (component_scene) {
            nlohmann::json legacy_root{
                {"version", 4},
                {"objects", nlohmann::json::array()},
                {"model_instances", nlohmann::json::array()},
                {"generic_game_objects", nlohmann::json::array()}
            };
            for (const nlohmann::json& game_object :
                 root["game_objects"]) {
                if (!game_object.is_object()) continue;
                nlohmann::json migrated{
                    {"id", game_object.value("id", "")},
                    {"parent_id",
                     game_object.value("parent_id", "")},
                    {"name",
                     game_object.value("name", "GameObject")},
                    {"active", game_object.value("active", true)}
                };
                bool has_runtime_component = false;
                if (game_object.contains("components") &&
                    game_object["components"].is_array()) {
                    for (const nlohmann::json& component :
                         game_object["components"]) {
                        const std::string type =
                            component.value("type", "");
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
                            migrated["missing"] =
                                component.value("missing", false);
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
                if (!has_runtime_component)
                    legacy_root["generic_game_objects"].push_back(
                        migrated);
            }
            root = std::move(legacy_root);
        } else if (source_version < 4) {
            NEXUS_INFO(
                "Scene legacy format v{} detected; it will be "
                "migrated to GameObject/Components v4 on next save",
                source_version);
        }

        if (!root.contains("objects") || !root["objects"].is_array()) {
            NEXUS_ERROR("Invalid scene file: {}", path.string());
            return false;
        }

        asset_manager_.reload_material_assets();

        struct LoadedMeshObject {
            GameObjectId id;
            GameObjectId parent_id;
            std::string name;
            bool active = true;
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
                if (pending.model_ref.uuid.empty()) {
                    NEXUS_ERROR(
                        "Missing Asset: type=Model uuid='' object='{}' fallback=None",
                        pending.name);
                    continue;
                }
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
                    object.mesh.asset =
                        asset_manager_.get_or_create_primitive_mesh(
                            PrimitiveMeshType::Cube);
                    NEXUS_ERROR(
                        "Missing Asset: type=Mesh uuid='{}' object='{}' fallback='mesh:primitive:cube'",
                        mesh_uuid,
                        name);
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
                    object.material_ref.asset = asset_manager_.default_material_asset();
                    NEXUS_ERROR(
                        "Missing Asset: type=Material uuid='{}' object='{}' fallback='material:default'",
                        material_uuid,
                        name);
                }
            } else {
                object.material_ref.asset = asset_manager_.default_material_asset();
                object.material_ref.handle = object.material_ref.asset->handle;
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
        attach_camera_game_object();
        attach_directional_light_game_object();
        std::vector<GameObjectId> loaded_mesh_ids;
        loaded_mesh_ids.reserve(loaded_objects.size());
        for (LoadedMeshObject& loaded : loaded_objects) {
            GameObject& object = game_objects_.create(
                loaded.name, loaded.id);
            object.set_active(loaded.active);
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
            GameObject& object = game_objects_.create(
                loaded.name, loaded.id);
            object.set_active(loaded.active);
            object.add_component<TransformComponent>(
                loaded.transform);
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
        restore_parent(
            game_camera_.game_object_id,
            loaded_camera_parent);
        restore_parent(
            directional_light_.game_object_id,
            loaded_light_parent);
        for (size_t index = 0;
             index < loaded_mesh_ids.size() &&
             index < loaded_object_parents.size();
             ++index) {
            restore_parent(
                loaded_mesh_ids[index],
                loaded_object_parents[index]);
        }
        for (const LoadedGenericGameObject& loaded :
             loaded_generic_game_objects) {
            restore_parent(loaded.id, loaded.parent_id);
        }
        for (const PendingModelInstance& pending :
             loaded_model_instances) {
            restore_parent(
                pending.game_object_id,
                pending.parent_id);
        }
        pending_model_instances_ = std::move(loaded_model_instances);

        NEXUS_INFO(
            "Scene loaded: {} (source format v{}, runtime "
            "GameObjects={})",
            path.string(),
            source_version,
            game_objects_.size());
        return true;
    } catch (const std::exception& error) {
        NEXUS_ERROR("Failed to load scene '{}': {}", path.string(), error.what());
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
    std::vector<PendingModelInstance> result =
        std::move(pending_model_instances_);
    pending_model_instances_.clear();
    return result;
}

void Scene::mark_model_missing(PendingModelInstance instance) {
    const auto found = std::find_if(
        missing_model_instances_.begin(), missing_model_instances_.end(),
        [&](const MissingModelInstance& missing) {
            return missing.model_ref.uuid == instance.model_ref.uuid &&
                missing.name == instance.name;
        });
    if (found == missing_model_instances_.end()) {
        attach_pending_model_game_object(instance);
        missing_model_instances_.push_back(std::move(instance));
    }
}

void Scene::retry_missing_models() {
    std::vector<MissingModelInstance> still_missing;
    for (MissingModelInstance& missing : missing_model_instances_) {
        if (asset_manager_.artifact_registry().contains_uuid(
                missing.model_ref.uuid)) {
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

void Scene::refresh_material_references() {
    const std::shared_ptr<MaterialAsset> default_material =
        asset_manager_.default_material_asset();
    const std::shared_ptr<MeshAsset> default_mesh =
        asset_manager_.get_or_create_primitive_mesh(
            PrimitiveMeshType::Cube);
    bool changed = false;
    for (const std::unique_ptr<GameObject>& object :
         game_objects_.objects()) {
        if (!object) continue;
        MeshRendererComponent* renderer =
            object->component<MeshRendererComponent>();
        if (renderer == nullptr) continue;

        const std::string mesh_uuid = renderer->mesh().handle.uuid;
        if (!mesh_uuid.empty()) {
            std::shared_ptr<MeshAsset> resolved_mesh =
                asset_manager_.mesh_asset(mesh_uuid);
            if (resolved_mesh) {
                if (renderer->mesh().asset != resolved_mesh) {
                    renderer->mesh().asset = std::move(resolved_mesh);
                    changed = true;
                }
            } else if (renderer->mesh().asset != default_mesh) {
                renderer->mesh().asset = default_mesh;
                changed = true;
            }
        }
        const std::string referenced_uuid =
            renderer->material_ref().handle.uuid;
        if (referenced_uuid.empty() || referenced_uuid == default_material->handle.uuid) {
            renderer->material_ref().asset = default_material;
            renderer->material_ref().handle = default_material->handle;
            renderer->material() = default_material->material;
            continue;
        }

        std::shared_ptr<MaterialAsset> resolved =
            asset_manager_.loaded_material_asset(referenced_uuid);
        if (resolved) {
            changed |= renderer->material_ref().asset != resolved;
            renderer->material_ref().asset = std::move(resolved);
            renderer->material() =
                renderer->material_ref().asset->material;
            continue;
        }

        changed |= renderer->material_ref().asset != default_material;
        renderer->material_ref().asset = default_material;
        renderer->material() = default_material->material;
        NEXUS_ERROR(
            "Missing Asset: type=Material uuid='{}' object='{}' fallback='material:default'",
            referenced_uuid,
            object->name());
    }
    if (changed) {
        render_data_cache_dirty_ = true;
        ++content_generation_;
    }
}

void Scene::clear() {
    render_data_cache_dirty_ = true;
    ++content_generation_;
    ++lifetime_generation_;
    model_instances_.clear();
    game_objects_.clear();
    pending_model_instances_.clear();
    missing_model_instances_.clear();
    pending_parent_bindings_.clear();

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
    }

    return "Cube";
}

std::string Scene::make_unique_name(const std::string& base_name) const {
    std::string candidate = base_name;
    int suffix = 1;

    bool exists = true;
    while (exists) {
        exists = false;
        for (const std::unique_ptr<GameObject>& object :
             game_objects_.objects()) {
            if (object && object->name() == candidate) {
                exists = true;
                candidate = base_name + " " + std::to_string(suffix++);

                break;
            }
        }
    }

    return candidate;
}
