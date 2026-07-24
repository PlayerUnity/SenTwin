#include "Scene.h"

#include "../PrimitiveMeshFactory.h"
#include "../core/Log.h"

#include <glm/gtc/matrix_transform.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>

namespace {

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
    asset_manager_.init(physical_device_, device_);

    clear();
    game_camera_ = create_default_game_camera();
    directional_light_ = LightObject{};
    directional_light_.transform.set_euler_radians(
        glm::vec3(glm::radians(-45.0f), glm::radians(35.0f), 0.0f));
    reserve_render_objects(2);

    RenderObject cube = create_render_object(PrimitiveMeshType::Cube, "Cube");
    cube.transform.position = glm::vec3(-0.55f, 0.0f, 0.0f);
    cube.transform.scale = glm::vec3(0.75f);
    add_render_object(std::move(cube));

    RenderObject quad = create_render_object(PrimitiveMeshType::Quad, "Quad");
    quad.transform.position = glm::vec3(0.75f, 0.0f, -0.2f);
    quad.transform.scale = glm::vec3(0.55f);
    add_render_object(std::move(quad));

    NEXUS_INFO("Scene created with render objects: {}", render_objects_.size());
}

void Scene::cleanup() {
    clear();
    asset_manager_.cleanup();
    physical_device_ = VK_NULL_HANDLE;
    device_ = VK_NULL_HANDLE;
}

void Scene::update(float time) {
    (void)time;
    for (const std::unique_ptr<ModelInstance>& instance : model_instances_) {
        if (instance) instance->update_world_transforms();
    }
}

std::vector<RenderObject>& Scene::render_objects() {
    return render_objects_;
}

const std::vector<RenderObject>& Scene::render_objects() const {
    return render_objects_;
}

ModelInstance* Scene::create_model_instance(
    ModelInstanceCreateInfo create_info,
    std::string* error) {
    std::unique_ptr<ModelInstance> instance =
        ModelInstance::create(std::move(create_info), error);
    if (!instance) return nullptr;
    ModelInstance* result = instance.get();
    model_instances_.push_back(std::move(instance));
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

size_t Scene::remove_model_instances(const std::string& model_uuid) {
    if (model_uuid.empty()) return 0;
    const size_t previous_size = model_instances_.size();
    const bool has_match = std::any_of(
        model_instances_.begin(), model_instances_.end(),
        [&](const std::unique_ptr<ModelInstance>& instance) {
            return instance && instance->model_ref().uuid == model_uuid;
        });
    if (has_match && device_ != VK_NULL_HANDLE)
        vkDeviceWaitIdle(device_);
    for (const std::unique_ptr<ModelInstance>& instance : model_instances_) {
        if (instance && instance->model_ref().uuid == model_uuid) {
            mark_model_missing({
                instance->model_ref(), instance->name(),
                instance->transform()});
        }
    }
    std::erase_if(
        model_instances_,
        [&](const std::unique_ptr<ModelInstance>& instance) {
            return instance && instance->model_ref().uuid == model_uuid;
        });
    return previous_size - model_instances_.size();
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

size_t Scene::render_object_count() const {
    return render_objects_.size();
}

RenderObject* Scene::render_object_at(size_t index) {
    if (index >= render_objects_.size()) {
        return nullptr;
    }

    return &render_objects_[index];
}

const RenderObject* Scene::render_object_at(size_t index) const {
    if (index >= render_objects_.size()) {
        return nullptr;
    }

    return &render_objects_[index];
}

size_t Scene::create_primitive_object(PrimitiveMeshType type) {
    const char* base_name = "Object";
    switch (type) {
    case PrimitiveMeshType::Triangle:
        base_name = "Triangle";
        break;
    case PrimitiveMeshType::Quad:
        base_name = "Quad";
        break;
    case PrimitiveMeshType::Cube:
        base_name = "Cube";
        break;
    }

    RenderObject object = create_render_object(type, make_unique_name(base_name));
    add_render_object(std::move(object));

    const size_t index = render_objects_.size() - 1;
    NEXUS_INFO("Created scene object: {}", render_objects_[index].name);
    return index;
}

size_t Scene::duplicate_render_object(size_t index) {
    const RenderObject* source = render_object_at(index);
    if (source == nullptr) {
        return render_objects_.size();
    }

    RenderObject object{};
    object.name = make_unique_name(source->name + " Copy");
    object.mesh = source->mesh;
    object.transform = source->transform;
    object.transform.position.x += 0.25f;
    object.material = source->material;
    object.material_ref = source->material_ref;
    add_render_object(std::move(object));

    const size_t new_index = render_objects_.size() - 1;
    NEXUS_INFO("Duplicated scene object: {}", render_objects_[new_index].name);
    return new_index;
}

bool Scene::remove_render_object(size_t index) {
    if (index >= render_objects_.size()) {
        return false;
    }

    if (device_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
    }

    NEXUS_INFO("Deleted scene object: {}", render_objects_[index].name);
    destroy_render_object(render_objects_[index]);
    render_objects_.erase(render_objects_.begin() + static_cast<std::ptrdiff_t>(index));
    return true;
}

bool Scene::assign_material_asset(size_t index, const MaterialAsset& material_asset_data) {
    RenderObject* object = render_object_at(index);
    if (object == nullptr || material_asset_data.handle.uuid.empty()) {
        return false;
    }

    std::shared_ptr<MaterialAsset> material_asset =
        asset_manager_.register_material_asset(material_asset_data);
    if (!material_asset) {
        return false;
    }

    object->material_ref.asset = std::move(material_asset);
    object->material_ref.handle = object->material_ref.asset->handle;
    object->material = object->material_ref.asset->material;
    return true;
}

bool Scene::save_to_file(const std::filesystem::path& path) const {
    try {
        std::filesystem::create_directories(path.parent_path());

        nlohmann::json root{};
        root["version"] = 3;
        root["game_camera"] = {
            {"name", game_camera_.name},
            {"field_of_view_degrees", game_camera_.field_of_view_degrees},
            {"near_plane", game_camera_.near_plane},
            {"far_plane", game_camera_.far_plane},
            {"transform", {
                {"position", vec3_to_json(game_camera_.transform.position)},
                {"rotation", vec3_to_json(game_camera_.transform.euler_radians())},
                {"scale", vec3_to_json(game_camera_.transform.scale)}
            }}
        };
        root["directional_light"] = {
            {"name", directional_light_.name},
            {"type", "Directional"},
            {"color", vec3_to_json(directional_light_.color)},
            {"intensity", directional_light_.intensity},
            {"transform", {
                {"position", vec3_to_json(directional_light_.transform.position)},
                {"rotation", vec3_to_json(directional_light_.transform.euler_radians())},
                {"scale", vec3_to_json(directional_light_.transform.scale)}
            }}
        };
        root["objects"] = nlohmann::json::array();

        for (const RenderObject& object : render_objects_) {
            nlohmann::json object_json{};
            object_json["name"] = object.name;
            object_json["mesh_ref"] = {{"uuid", object.mesh.handle.uuid}};
            object_json["transform"] = {
                {"position", vec3_to_json(object.transform.position)},
                {"rotation", vec3_to_json(object.transform.euler_radians())},
                {"scale", vec3_to_json(object.transform.scale)}
            };
            object_json["material_ref"] = {{"uuid", object.material_ref.handle.uuid}};

            root["objects"].push_back(object_json);
        }
        root["model_instances"] = nlohmann::json::array();
        for (const std::unique_ptr<ModelInstance>& instance : model_instances_) {
            if (!instance || !instance->model_ref().valid()) continue;
            root["model_instances"].push_back({
                {"name", instance->name()},
                {"model_ref", {{"uuid", instance->model_ref().uuid}}},
                {"transform", {
                    {"position", vec3_to_json(instance->transform().position)},
                    {"rotation", vec3_to_json(instance->transform().euler_radians())},
                    {"scale", vec3_to_json(instance->transform().scale)}
                }}
            });
        }
        for (const MissingModelInstance& missing :
             missing_model_instances_) {
            root["model_instances"].push_back({
                {"name", missing.name},
                {"model_ref", {{"uuid", missing.model_ref.uuid}}},
                {"missing", true},
                {"transform", {
                    {"position", vec3_to_json(missing.transform.position)},
                    {"rotation", vec3_to_json(
                        missing.transform.euler_radians())},
                    {"scale", vec3_to_json(missing.transform.scale)}
                }}
            });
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

        if (!root.contains("objects") || !root["objects"].is_array()) {
            NEXUS_ERROR("Invalid scene file: {}", path.string());
            return false;
        }

        asset_manager_.reload_material_assets();

        std::vector<RenderObject> loaded_objects;
        loaded_objects.reserve(root["objects"].size());
        std::vector<PendingModelInstance> loaded_model_instances;
        if (root.contains("model_instances") &&
            root["model_instances"].is_array()) {
            loaded_model_instances.reserve(root["model_instances"].size());
            for (const nlohmann::json& instance_json :
                 root["model_instances"]) {
                PendingModelInstance pending;
                pending.name = instance_json.value("name", "Model");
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
        if (root.contains("game_camera") && root["game_camera"].is_object()) {
            const nlohmann::json& camera_json = root["game_camera"];
            loaded_camera.name = camera_json.value("name", "Main Camera");
            loaded_camera.field_of_view_degrees =
                camera_json.value("field_of_view_degrees", 45.0f);
            loaded_camera.near_plane = camera_json.value("near_plane", 0.1f);
            loaded_camera.far_plane = camera_json.value("far_plane", 100.0f);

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
        if (root.contains("directional_light") && root["directional_light"].is_object()) {
            const nlohmann::json& light_json = root["directional_light"];
            loaded_light.name = light_json.value("name", "Directional Light");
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
            RenderObject object{};
            object.name = name;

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
                    NEXUS_ERROR(
                        "Missing Asset: type=Mesh uuid='{}' object='{}' fallback=None",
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
        }

        clear();
        game_camera_ = loaded_camera;
        directional_light_ = loaded_light;
        render_objects_ = std::move(loaded_objects);
        pending_model_instances_ = std::move(loaded_model_instances);

        NEXUS_INFO("Scene loaded: {}", path.string());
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
    if (found == missing_model_instances_.end())
        missing_model_instances_.push_back(std::move(instance));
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
    for (RenderObject& object : render_objects_) {
        const std::string referenced_uuid = object.material_ref.handle.uuid;
        if (referenced_uuid.empty() || referenced_uuid == default_material->handle.uuid) {
            object.material_ref.asset = default_material;
            object.material_ref.handle = default_material->handle;
            object.material = default_material->material;
            continue;
        }

        std::shared_ptr<MaterialAsset> resolved =
            asset_manager_.loaded_material_asset(referenced_uuid);
        if (resolved) {
            object.material_ref.asset = std::move(resolved);
            object.material = object.material_ref.asset->material;
            continue;
        }

        object.material_ref.asset = default_material;
        object.material = default_material->material;
        NEXUS_ERROR(
            "Missing Asset: type=Material uuid='{}' object='{}' fallback='material:default'",
            referenced_uuid,
            object.name);
    }
}

void Scene::clear() {
    if ((!render_objects_.empty() || !model_instances_.empty()) &&
        device_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
    }

    model_instances_.clear();
    pending_model_instances_.clear();
    missing_model_instances_.clear();

    for (RenderObject& object : render_objects_) {
        destroy_render_object(object);
    }

    render_objects_.clear();
}

void Scene::reserve_render_objects(size_t count) {
    render_objects_.reserve(count);
}

void Scene::add_render_object(RenderObject object) {
    render_objects_.push_back(std::move(object));
}

RenderObject Scene::create_render_object(
    PrimitiveMeshType type,
    const std::string& name) {
    if (physical_device_ == VK_NULL_HANDLE || device_ == VK_NULL_HANDLE) {
        throw std::runtime_error("Scene cannot create render object before Vulkan device is set");
    }

    RenderObject object{};
    object.name = name;
    object.mesh.asset = asset_manager_.get_or_create_primitive_mesh(type);
    object.mesh.handle = object.mesh.asset->handle();
    object.material_ref.asset = asset_manager_.default_material_asset();
    object.material_ref.handle = object.material_ref.asset->handle;
    object.material = object.material_ref.asset->material;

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
    camera.far_plane = 100.0f;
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
        for (const RenderObject& object : render_objects_) {
            if (object.name == candidate) {
                exists = true;
                candidate = base_name + " " + std::to_string(suffix++);

                break;
            }
        }
    }

    return candidate;
}

void Scene::destroy_render_object(RenderObject& object) const {
    if (object.mesh.asset) {
        object.mesh.asset.reset();
    }
    object.mesh.handle = AssetHandle{};
    object.material_ref.asset.reset();
    object.material_ref.handle = AssetHandle{};
}
