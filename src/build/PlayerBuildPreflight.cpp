#include "PlayerBuildPreflight.h"
#include "../platform/LinuxSha256.h"
#include "../scene/ViewDisplaySettings.h"
#include "../core/BuildSettingsService.h"
#include "../core/ProjectDescriptor.h"
#include "../core/EngineVersionCompatibility.h"
#include "../assets/artifact/ArtifactHeader.h"
#include "../assets/AssetDocumentReferences.h"
#include "../assets/prefab/ModelPrefabVariantJson.h"
#include "../assets/input/InputActionAssetSerializer.h"
#include "../assets/MaterialAssetSerializer.h"
#include "../scene/UIInputFieldSerialization.h"
#include "../scene/UICanvasSerialization.h"

#include <nlohmann/json.hpp>
#include "../scene/LocalLightSerialization.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cwctype>
#include <fstream>
#include <stdexcept>
#include <map>
#include <mutex>
#include <set>
#include <thread>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#endif

namespace sentwin::build {
namespace {
using Json = nlohmann::json;
using assets::AssetType;
using Severity = PreflightSeverity;
using Code = PreflightCode;

std::filesystem::path normalized(const std::filesystem::path& path) {
    auto value = std::filesystem::weakly_canonical(path).lexically_normal();
#ifdef _WIN32
    auto key = value.native();
    std::transform(key.begin(), key.end(), key.begin(), [](wchar_t c) { return std::towlower(c); });
    value = key;
#endif
    return value;
}
bool within(const std::filesystem::path& child, const std::filesystem::path& root) {
    const auto relative = normalized(child).lexically_relative(normalized(root));
    return !relative.empty() && !relative.is_absolute() && *relative.begin() != "..";
}
Json read_json(const std::filesystem::path& file) {
    // Bounded persistent documents only. No model/texture payload decoding.
    if (std::filesystem::file_size(file) > 64 * 1024 * 1024)
        throw std::runtime_error("Persistent document exceeds the 64 MiB preflight limit.");
    std::ifstream stream(file, std::ios::binary);
    if (!stream) throw std::runtime_error("Cannot open persistent document.");
    return Json::parse(stream);
}
std::string file_sha256(const std::filesystem::path& file) {
#ifdef _WIN32
    struct Hash {
        BCRYPT_ALG_HANDLE algorithm = nullptr;
        BCRYPT_HASH_HANDLE hash = nullptr;
        ~Hash() { if (hash) BCryptDestroyHash(hash); if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0); }
    } handle;
    if (BCryptOpenAlgorithmProvider(&handle.algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0 ||
        BCryptCreateHash(handle.algorithm, &handle.hash, nullptr, 0, nullptr, 0, 0) < 0)
        throw std::runtime_error("Cannot initialize Script assembly hash validation.");
    if (std::filesystem::file_size(file) > 512 * 1024 * 1024)
        throw std::runtime_error("Script file exceeds the preflight safety limit.");
    std::ifstream stream(file, std::ios::binary);
    if (!stream) throw std::runtime_error("Cannot read Script assembly/source.");
    std::array<unsigned char, 65536> buffer;
    while (stream) {
        stream.read(reinterpret_cast<char*>(buffer.data()), buffer.size());
        if (stream.gcount() > 0 && BCryptHashData(handle.hash, buffer.data(), static_cast<ULONG>(stream.gcount()), 0) < 0)
            throw std::runtime_error("Cannot hash Script assembly/source.");
    }
    if (!stream.eof()) throw std::runtime_error("Script file read failed.");
    std::array<unsigned char, 32> digest;
    if (BCryptFinishHash(handle.hash, digest.data(), digest.size(), 0) < 0)
        throw std::runtime_error("Cannot finish Script hash validation.");
    constexpr char hex[] = "0123456789abcdef";
    std::string result;
    result.reserve(64);
    for (const auto byte : digest) { result += hex[byte >> 4]; result += hex[byte & 15]; }
    return result;
#elif defined(__linux__)
    return platform::linux_file_sha256(file);
#else
    throw std::runtime_error("Windows x64 Player preflight hashing requires the Windows backend.");
#endif
}
void finite_values(const Json& value, std::size_t depth = 0) {
    if (depth > 128) throw std::runtime_error("Document nesting exceeds the preflight safety limit.");
    if (value.is_number_float() && !std::isfinite(value.get<double>()))
        throw std::runtime_error("Non-finite numeric value.");
    if (value.is_structured()) for (const auto& child : value) finite_values(child, depth + 1);
}
void vector_field(const Json& source, const char* key, std::size_t count) {
    if (!source.contains(key)) return;
    const auto& value = source.at(key);
    if (!value.is_array() || value.size() != count)
        throw std::runtime_error(std::string("Invalid vector field: ") + key);
    for (const auto& part : value) if (!part.is_number())
        throw std::runtime_error(std::string("Non-numeric vector field: ") + key);
}
void hierarchy_valid(const Json& objects) {
    if (!objects.is_array()) throw std::runtime_error("Invalid object table.");
    std::map<std::string, std::string> parents;
    for (const auto& object : objects) {
        const auto id = object.at("id").get<std::string>();
        const auto parent = object.value("parent_id", std::string{});
        if (id.empty() || !parents.emplace(id, parent).second)
            throw std::runtime_error("Empty or duplicate stable object ID.");
        (void)object.at("name").get<std::string>();
        (void)object.value("active", true);
        const auto layer = object.value("layer", 0);
        if (layer < 0 || layer > 31) throw std::runtime_error("Invalid object Layer.");
        if (object.contains("sibling_index") &&
            (!object["sibling_index"].is_number_integer() || object["sibling_index"].get<std::int64_t>() < 0))
            throw std::runtime_error("Invalid sibling order.");
    }
    std::map<std::string, int> colors;
    for (const auto& [id, parent] : parents) {
        if (!parent.empty() && !parents.contains(parent)) throw std::runtime_error("Missing parent ID.");
        std::string current = id;
        std::vector<std::string> chain;
        while (!current.empty() && colors[current] != 2) {
            if (colors[current] == 1) throw std::runtime_error("Cyclic object hierarchy.");
            colors[current] = 1;
            chain.push_back(current);
            const auto found = parents.find(current);
            if (found == parents.end()) throw std::runtime_error("Missing parent ID.");
            current = found->second;
        }
        for (const auto& node : chain) colors[node] = 2;
    }
}

void components_valid(const Json& object, bool prefab = false) {
    const auto& components = object.at("components");
    if (!components.is_array()) throw std::runtime_error("Invalid component table.");
    std::set<std::string> types;
    for (const auto& component : components) {
        const auto type = component.at("type").get<std::string>();
        static const std::set<std::string> supported{"Transform", "Model", "MeshRenderer", "Camera",
            "DirectionalLight", "PointLight", "SpotLight", "Behavior", "Script", "BoxCollider", "SphereCollider", "Rigidbody",
            "UICanvas", "UIRect", "UIImage", "UIText", "UIButton", "UIInputField"};
        if (!supported.contains(type) || !types.insert(type).second)
            throw std::runtime_error("Unknown or duplicate Component: " + type);
        if (component.contains("enabled")) (void)component.at("enabled").get<bool>();
        for (const auto* key : {"is_trigger", "contact_enabled", "cast_shadows", "use_gravity", "freeze_rotation",
                "allow_sleep", "maintain_aspect", "raycast_target", "wrap", "clip", "interactable"})
            if (component.contains(key)) (void)component.at(key).get<bool>();
        for (const auto* key : {"field_of_view_degrees", "near_plane", "far_plane", "intensity", "shadow_strength",
                "shadow_bias", "shadow_normal_bias", "friction", "restitution", "linear_damping", "angular_damping",
                "opacity", "match_width_or_height"})
            if (component.contains(key) && !component.at(key).is_number())
                throw std::runtime_error(std::string("Invalid numeric component field: ") + key);
        for (const auto* key : {"layer", "shadow_resolution", "execution_order", "sort_order", "horizontal_align", "vertical_align"})
            if (component.contains(key) && !component.at(key).is_number_integer())
                throw std::runtime_error(std::string("Invalid integer component field: ") + key);
        for (const auto* key : {"motion_type", "interpolation", "collision_detection", "scale_mode"})
            if (component.contains(key)) (void)component.at(key).get<std::string>();
        if (type!="UIInputField" && type!="UICanvas" && type!="PointLight" && type!="SpotLight" && component.contains("data_version") && component["data_version"] != 1)
            throw std::runtime_error("Unsupported UI component data version.");
        if(type=="UICanvas") {
            if(component.contains("data_version")&&(!component["data_version"].is_number_integer()||component["data_version"]<1||component["data_version"]>UICanvasComponent::kDataVersion))
                throw std::runtime_error("Unsupported Canvas data version.");
            sentwin::runtime::ui::UiCanvasData canvas;
            if(!sentwin::scene::read_canvas_world_fields(component,component.value("data_version",1u),canvas))
                throw std::runtime_error("Invalid Canvas world settings.");
        }
        for (const auto* key : {"position", "scale", "center", "size", "initial_linear_velocity", "initial_angular_velocity"})
            vector_field(component, key, 3);
        vector_field(component, "rotation", 3);
        vector_field(component, "rotation_xyzw", 4);
        for (const auto* key : {"anchor_min", "anchor_max", "pivot", "anchored_position", "size_delta", "minimum_size", "reference_resolution"})
            vector_field(component, key, 2);
        vector_field(component, "color", (type == "DirectionalLight" || type == "PointLight" || type == "SpotLight") ? 3 : 4);
        if (type == "PointLight") (void)scene::local_light_from_json<scene::PointLightData>(component);
        if (type == "SpotLight") (void)scene::local_light_from_json<scene::SpotLightData>(component);
        for (const auto* key : {"radius", "mass", "font_size", "shadow_distance", "max_linear_velocity", "max_angular_velocity"})
            if (component.contains(key) && (!component[key].is_number() || component[key].get<double>() <= 0))
                throw std::runtime_error(std::string("Invalid positive field: ") + key);
        if (type == "Transform") {
            if (!component.contains("position") || !component.contains("scale") ||
                !component.contains(prefab ? "rotation_xyzw" : "rotation"))
                throw std::runtime_error("Incomplete Transform component.");
        }
        if (type == "UIInputField") (void)sentwin::scene::input_field_from_json(component);
        if (type == "Camera") {
            const auto near_plane = component.value("near_plane", 0.1);
            const auto far_plane = component.value("far_plane", 10000.0);
            const auto fov = component.value("field_of_view_degrees", 45.0);
            if (near_plane <= 0 || far_plane <= near_plane || fov <= 0 || fov >= 180)
                throw std::runtime_error("Invalid Camera projection.");
        }
        if (type == "BoxCollider" && component.contains("size"))
            for (const auto& part : component["size"]) if (part.get<double>() <= 0)
                throw std::runtime_error("Invalid BoxCollider size.");
        for (const auto* key : {"model_ref", "mesh_ref", "material_ref"})
            if (component.contains(key)) (void)component.at(key).at("uuid").get<std::string>();
        for (const auto* key : {"texture_uuid", "font_uuid", "model_uuid", "mesh_uuid", "material_uuid", "script_asset_uuid", "script_type_id", "behavior_type_id", "text"})
            if (component.contains(key)) (void)component.at(key).get<std::string>();
        for (const auto* key : {"serialized_properties", "properties"}) {
            if (!component.contains(key)) continue;
            if (!component[key].is_array()) throw std::runtime_error("Invalid serialized property table.");
            std::set<std::string> ids;
            for (const auto& property : component[key]) {
                const auto id = property.at("id").get<std::string>();
                if (id.empty() || !ids.insert(id).second) throw std::runtime_error("Empty or duplicate property ID.");
                const auto type = property.at(prefab ? "type" : "value_type").get<std::string>();
                const auto& value = property.at("value");
                if (type == "bool") (void)value.get<bool>();
                else if (type == "int32" || (!prefab && type == "int")) {
                    if (!value.is_number_integer() || value.get<double>() < -2147483648.0 || value.get<double>() > 2147483647.0)
                        throw std::runtime_error("Invalid int32 property.");
                } else if (type == "float") {
                    if (!value.is_number()) throw std::runtime_error("Invalid float property.");
                } else if (type == "vec2" || type == "vec3" || (!prefab && type == "vec4"))
                    vector_field(property, "value", type == "vec2" ? 2 : type == "vec3" ? 3 : 4);
                else if (type == "string" || type == "game_object_id" || type == "asset_uuid") (void)value.get<std::string>();
                else throw std::runtime_error("Unknown serialized property type: " + type);
            }
        }
    }
    if (!types.contains("Transform")) throw std::runtime_error("GameObject has no mandatory Transform.");
    if (types.contains("BoxCollider") && types.contains("SphereCollider"))
        throw std::runtime_error("Conflicting Collider components.");
    if ((types.contains("UIImage") || types.contains("UIText") || types.contains("UIButton") || types.contains("UIInputField")) && !types.contains("UIRect"))
        throw std::runtime_error("UI visual component has no required UIRect.");
    if (types.contains("UIButton") && !types.contains("UIImage"))
        throw std::runtime_error("UIButton has no required UIImage.");
}

struct Runner {
    const PlayerBuildPreflightRequest& request;
    const std::atomic_bool& cancelled;
    PlayerBuildPreflightReport report;
    std::set<std::pair<AssetType, std::string>> visited;
    std::map<std::string, assets::PersistentArtifactEntry> dependencies;
    std::map<std::string, const assets::PersistentArtifactEntry*> generated_prefabs;
    std::vector<std::pair<std::string, std::string>> scripts;

    void diagnostic(Severity severity, Code code, std::string message,
        std::filesystem::path path = {}, std::string scene = {}, std::string asset = {}, std::string object = {}) {
        auto& list = severity == Severity::Error ? report.errors : report.warnings;
        list.push_back({severity, code, std::move(message), std::move(path), std::move(scene), std::move(asset), std::move(object)});
    }
    void output_path() {
        const auto& output = request.output_directory;
        try {
            if (output.empty() || !output.is_absolute() || output == output.root_path())
                throw std::runtime_error("Output must be an absolute, non-root directory.");
            for (const auto& root : {request.editor_installation_root, request.hub_installation_root}) {
                if (root.empty() || !root.is_absolute())
                    throw std::runtime_error("Editor and Hub installation roots must be supplied explicitly.");
                if (within(output, root) || within(root, output))
                    throw std::runtime_error("Output overlaps an Editor/Hub installation directory.");
            }
            for (const auto& root : {request.project.assets_root, request.project.library_root,
                    request.project.project_settings_root, request.project.logs_root, request.project.temp_root})
                if (within(output, root) || within(root, output))
                    throw std::runtime_error("Output overlaps a protected project directory.");
            if (std::filesystem::exists(output) &&
                (!std::filesystem::is_directory(output) || !std::filesystem::is_empty(output)))
                throw std::runtime_error("Output already exists and is not an empty directory.");
            auto parent = output.parent_path();
            while (!parent.empty() && !std::filesystem::exists(parent)) parent = parent.parent_path();
            if (parent.empty() || !std::filesystem::is_directory(parent))
                throw std::runtime_error("Output parent is not a directory.");
        } catch (const std::exception& e) {
            diagnostic(Severity::Error, Code::UnsafeOutputDirectory, e.what(), output);
        }
    }
    void project_version() {
        core::ProjectDescriptor descriptor;
        const auto loaded = core::ProjectDescriptorSerializer::load_detailed(request.project.project_file, descriptor);
        if (!loaded.success() || descriptor.project_uuid != request.project.project_uuid) {
            diagnostic(Severity::Error, loaded.error == core::ProjectDescriptorLoadError::EngineVersionMismatch
                    ? Code::VersionMismatch : Code::InvalidProject,
                "Project descriptor is invalid or does not match ProjectContext: " + loaded.message + " " + loaded.detail,
                request.project.project_file);
            return;
        }
        if (request.player_build_version != core::current_engine_version()) {
            diagnostic(Severity::Error, Code::VersionMismatch,
                "Player build version must match this build's EngineVersion; no independently versioned Player exists yet.");
            return;
        }
        const auto compatibility = core::check_engine_version_compatibility(descriptor.engine_version, request.player_build_version);
        if (compatibility.compatibility != core::EngineVersionCompatibility::Compatible)
            diagnostic(compatibility.compatibility == core::EngineVersionCompatibility::Incompatible ? Severity::Error : Severity::Warning,
                compatibility.compatibility == core::EngineVersionCompatibility::Incompatible ? Code::VersionMismatch : Code::VersionWarning,
                compatibility.reason, request.project.project_file);
    }
    void references(const Json& value, const std::string& scene, const std::string& object, bool nested_fallback = false) {
        if (cancelled) return;
        if (value.is_array()) { for (const auto& child : value) references(child, scene, object, nested_fallback); return; }
        if (!value.is_object()) return;
        static const std::map<std::string, AssetType> keys{
            {"model_ref", AssetType::Model}, {"model_uuid", AssetType::Model},
            {"mesh_ref", AssetType::Mesh}, {"mesh_uuid", AssetType::Mesh},
            {"material_ref", AssetType::Material}, {"material_uuid", AssetType::Material},
            {"texture_ref", AssetType::Texture}, {"texture_uuid", AssetType::Texture},
            {"font_uuid", AssetType::Font}, {"input_action_uuid", AssetType::InputAction},
            {"environment_uuid", AssetType::Environment}};
        for (auto it = value.begin(); it != value.end(); ++it) {
            const auto found = keys.find(it.key());
            if (it.key() == "embedded_model" || it.key() == "prefab_source") {
                assets::visit_asset_document_references(Json{{it.key(), *it}},
                    [&](const auto& uuid, AssetType type) { asset(uuid, type, scene, object); },
                    [&](const sentwin::scene::EmbeddedModelMesh& binding) {
                        const auto row = generated_prefabs.find(binding.prefab.uuid);
                        if (row == generated_prefabs.end() || row->second->uuid != binding.model.uuid ||
                            row->second->model_generation != binding.generation ||
                            row->second->state != assets::ArtifactLifecycleState::Valid)
                            diagnostic(Severity::Error, Code::InvalidAsset,
                                "Generated Model Prefab owner or generation is stale; sync and save the Scene before building.",
                                {}, scene, binding.model.uuid, object);
                    }, 0, nested_fallback);
            } else if (found != keys.end()) {
                const auto uuid = it->is_object() ? it->at("uuid").get<std::string>() : it->get<std::string>();
                asset(uuid, found->second, scene, object);
            } else if (it.key() == "prefab_instance") {
                asset(it->at("asset_uuid").get<std::string>(), AssetType::Prefab, scene, object);
            } else if (it.key() == "script_asset_uuid") {
                const auto uuid = it->get<std::string>();
                asset(uuid, AssetType::CSharpScript, scene, object);
                if (!uuid.empty()) scripts.emplace_back(uuid, value.value("script_type_id", std::string{}));
            } else if (it.key() == "value" &&
                    (value.value("value_type", std::string{}) == "asset_uuid" || value.value("type", std::string{}) == "asset_uuid")) {
                asset(it->get<std::string>(), AssetType::Unknown, scene, object);
            } else if (it.key() != "prefab_overrides" && it->is_structured()) references(*it, scene, object, nested_fallback);
        }
    }
    void asset(const std::string& uuid, AssetType expected, const std::string& scene, const std::string& object) {
        if (expected == AssetType::Prefab) {
            if (const auto row = generated_prefabs.find(uuid); row != generated_prefabs.end()) {
                asset(row->second->uuid, AssetType::Model, scene, object);
                return;
            }
        }
        if (uuid.empty() || cancelled || !visited.emplace(expected, uuid).second) return;
        if (visited.size() > 20000) {
            diagnostic(Severity::Error, Code::DependencyMetadataMissing,
                "Asset dependency graph exceeds the preflight safety budget.", {}, scene, uuid, object);
            return;
        }
        // Only real built-ins bypass Registry. Unknown primitive spellings do not.
        if (uuid == "material:default" && (expected == AssetType::Material || expected == AssetType::Unknown)) return;
        if ((expected == AssetType::Texture || expected == AssetType::Unknown) &&
            (uuid == "texture:white" || uuid == "texture:default-normal" || uuid == "texture:default-metallic" ||
             uuid == "texture:default-roughness" || uuid == "texture:default-occlusion" ||
             uuid == "texture:default-emissive")) return;
        static const std::set<std::string> primitives{"triangle", "cube", "quad", "plane", "sphere", "capsule", "cylinder"};
        if ((expected == AssetType::Mesh || expected == AssetType::Unknown) && uuid.starts_with("mesh:primitive:") &&
            primitives.contains(uuid.substr(15))) return;
        const auto* entry = request.artifact_registry.find_by_uuid(uuid);
        bool artifact = entry != nullptr;
        if (!entry) entry = request.asset_registry.find_by_uuid(uuid);
        auto missing = [&](std::string message, std::filesystem::path path = {}) {
            diagnostic(Severity::Warning, Code::MissingAsset, std::move(message), std::move(path), scene, uuid, object);
        };
        if (!entry || entry->missing) { missing("Missing Asset; runtime fallback/disabled reference is required."); return; }
        if (expected != AssetType::Unknown && expected != entry->type) {
            missing("Asset UUID resolves to an unexpected type."); return;
        }
        const auto root = artifact ? request.project.library_root / "Artifacts" : request.project.assets_root;
        const auto path = root / entry->relative_path;
        try {
            if (!within(path, root) || !std::filesystem::is_regular_file(path)) {
                missing("Asset file is unavailable or outside its owning project root.", path); return;
            }
            if (artifact) {
                assets::ArtifactIdentity identity;
                std::string error;
                if (!assets::read_artifact_identity(path, identity, &error) || identity.uuid != uuid || identity.header.asset_type != entry->type) {
                    diagnostic(Severity::Warning, Code::InvalidAsset, "Invalid Artifact identity: " + error, path, scene, uuid, object);
                    return;
                }
                const auto version = identity.header.format_version;
                const bool supported = version == assets::kJsonArtifactFormatVersion ||
                    version == assets::kBinaryArtifactFormatVersion ||
                    (entry->type == AssetType::Mesh && version == assets::kMeshArtifactFormatVersion) ||
                    (entry->type == AssetType::Texture && version == assets::kTextureArtifactFormatVersion);
                if (!supported) {
                    diagnostic(Severity::Warning, Code::InvalidAsset, "Unsupported Artifact format; Missing Asset fallback required.", path, scene, uuid, object);
                    return;
                }
                const auto metadata = dependencies.find(uuid);
                if (metadata == dependencies.end() || metadata->second.type != entry->type ||
                    metadata->second.relative_path.lexically_normal() != entry->relative_path.lexically_normal()) {
                    diagnostic(Severity::Error, Code::DependencyMetadataMissing,
                        "Artifact dependency metadata is unavailable or mismatched; dependency completeness cannot be verified.", path, scene, uuid, object);
                } else {
                    if (metadata->second.state != assets::ArtifactLifecycleState::Valid)
                        missing("Artifact is not in Valid lifecycle state.", path);
                    for (const auto& dependency : metadata->second.dependencies) asset(dependency, AssetType::Unknown, scene, object);
                }
            } else if (entry->type == AssetType::InputAction) {
                input::InputActionAsset input_asset;
                const auto loaded = assets::InputActionAssetSerializer::load(request.project, path, input_asset);
                if (!loaded.success() || input_asset.uuid != uuid)
                    diagnostic(Severity::Warning, Code::InvalidAsset, "Input Action is unavailable: " + loaded.message, path, scene, uuid, object);
            } else if (entry->type == AssetType::Material) {
                ::MaterialAsset material;
                std::string error;
                if (!MaterialAssetSerializer::load(path, material, &error) || material.handle.uuid != uuid)
                    diagnostic(Severity::Warning, Code::InvalidAsset, "Material fallback required: " + error, path, scene, uuid, object);
            } else if (entry->type == AssetType::Prefab) {
                const auto prefab = read_json(path);
                if (assets::is_model_prefab_variant_document(prefab)) {
                    const auto variant = assets::read_model_prefab_variant(prefab);
                    if (variant.asset.uuid != uuid || !generated_prefabs.contains(variant.base.uuid))
                        diagnostic(Severity::Error, Code::InvalidAsset,
                            "Prefab Variant has a missing or unsupported base", path, scene, uuid, object);
                    else {
                        asset(variant.base.uuid, AssetType::Prefab, scene, object);
                        for (const auto& patch : variant.materials) asset(patch.material.uuid, AssetType::Material, scene, object);
                    }
                    return;
                }
                const bool nested = prefab.at("format_version") == 3;
                if ((prefab.at("asset_type") != "Prefab" && prefab.at("asset_type") != "SenTwin.Prefab" &&
                     prefab.at("asset_type") != "\x4e\x65\x78\x75\x73.Prefab") ||
                    (!nested && prefab.at("format_version") != 1) || prefab.at("asset_uuid") != uuid)
                    throw std::runtime_error("Invalid Prefab identity/version.");
                if (nested) {
                    for (const auto& occurrence : prefab.at("nested_models")) {
                        if (occurrence.at("source_baseline").at("format_version") != 1 ||
                            occurrence.at("source_prefab_uuid") == uuid)
                            throw std::runtime_error("Invalid nested Prefab depth or cycle.");
                        asset(occurrence.at("source_prefab_uuid").get<std::string>(), AssetType::Prefab, scene, object);
                    }
                }
                hierarchy_valid(prefab.at("nodes"));
                bool root_seen = false;
                for (const auto& node : prefab.at("nodes")) {
                    components_valid(node, true);
                    root_seen |= node.at("id") == prefab.at("root_node_id");
                    references(node, scene, object, nested);
                }
                if (!root_seen) throw std::runtime_error("Missing Prefab root node.");
            } else if (entry->type == AssetType::Model || entry->type == AssetType::Mesh || entry->type == AssetType::Texture) {
                missing("Only the source Asset is registered; a usable runtime Artifact is not available yet.", path);
            }
        } catch (const std::exception& e) {
            diagnostic(Severity::Warning, Code::InvalidAsset, std::string("Asset fallback required: ") + e.what(), path, scene, uuid, object);
        }
    }
    void assemblies() {
        bool has_sources = !scripts.empty();
        for (const auto& entry : request.asset_registry.entries()) has_sources |= entry.type == AssetType::CSharpScript && !entry.missing;
        if (request.scripts.latest_failed) {
            diagnostic(Severity::Error, Code::ScriptCompileFailed, "Latest C# compilation failed: " + request.scripts.latest_diagnostic);
            return;
        }
        if (request.script_compile_pending) {
            diagnostic(Severity::Error, Code::ScriptCompilePending, "C# compilation/reload is pending; retry after it finishes.");
            return;
        }
        if (!has_sources) return;
        const auto& scripts_state = request.scripts;
        const auto root = request.project.library_root / "ScriptAssemblies";
        try {
            if (!scripts_state.available || scripts_state.project_uuid != request.project.project_uuid ||
                scripts_state.project_generation == 0 || scripts_state.compile_generation == 0 ||
                !within(scripts_state.assembly_path, root) || !within(scripts_state.manifest_path, root) ||
                !std::filesystem::is_regular_file(scripts_state.assembly_path) || std::filesystem::file_size(scripts_state.assembly_path) == 0)
                throw std::runtime_error("No current-project published ScriptAssemblies snapshot.");
            const auto manifest = read_json(scripts_state.manifest_path);
            if (!manifest.at("formatVersion").is_number_integer() || !manifest.at("generation").is_number_integer() ||
                !manifest.at("sources").is_array() || !manifest.at("types").is_array() ||
                manifest.at("formatVersion") != 2 || manifest.at("projectUuid") != request.project.project_uuid ||
                manifest.at("generation").get<std::uint64_t>() != scripts_state.compile_generation)
                throw std::runtime_error("ScriptManifest version/Project/Generation mismatch.");
            if (file_sha256(scripts_state.assembly_path) != manifest.at("assemblySha256").get<std::string>())
                throw std::runtime_error("Published Script assembly content does not match its manifest.");
            std::set<std::string> published_sources;
            for (const auto& published : manifest.at("sources")) {
                const auto uuid = published.at("assetUuid").get<std::string>();
                const auto* source = request.asset_registry.find_by_uuid(uuid);
                if (!published_sources.insert(uuid).second || !source || source->missing || source->type != AssetType::CSharpScript)
                    throw std::runtime_error("Published Script source set is duplicated, deleted or no longer registered.");
            }
            for (const auto& entry : request.asset_registry.entries()) {
                if (entry.type != AssetType::CSharpScript || entry.missing) continue;
                bool current = false;
                const auto source = request.project.assets_root / entry.relative_path;
                if (!within(source, request.project.assets_root)) throw std::runtime_error("Script source path escapes AssetsRoot.");
                const auto hash = file_sha256(source);
                for (const auto& published : manifest.at("sources"))
                    current |= published.at("assetUuid") == entry.handle.uuid && published.at("sha256") == hash;
                if (!current) throw std::runtime_error("Script source changed after the last successful compilation.");
            }
            for (const auto& [uuid, type_id] : scripts) {
                if (!request.asset_registry.contains_uuid(uuid)) continue; // Missing script is already a warning.
                bool valid = false;
                for (const auto& type : manifest.at("types"))
                    if (type.value("typeId", std::string{}) == type_id)
                        for (const auto& owner : type.at("sourceAssetUuids")) valid |= owner == uuid;
                if (!valid) throw std::runtime_error("Script TypeId is absent from the current published manifest: " + type_id);
            }
        } catch (const std::exception& e) {
            diagnostic(Severity::Error, Code::ScriptAssemblyInvalid, e.what(), root);
        }
    }
    PlayerBuildPreflightReport run() {
        report.project_uuid = request.project.project_uuid;
        report.request_generation = request.request_generation;
        const auto valid = core::BuildSettingsService::validate(request.project, request.settings);
        if (!valid.success()) diagnostic(Severity::Error, Code::InvalidBuildSettings, valid.message);
        if (request.request_generation == 0)
            diagnostic(Severity::Error, Code::InvalidProject, "Preflight Request Generation must be nonzero.");
        output_path();
        project_version();
        for (const auto& entry : request.artifact_dependencies) {
            const auto [row, added] = dependencies.emplace(entry.uuid, entry);
            if (!added || entry.type != AssetType::Model || entry.model_prefab.uuid.empty()) continue;
            if (!generated_prefabs.emplace(entry.model_prefab.uuid, &row->second).second ||
                request.asset_registry.contains_uuid(entry.model_prefab.uuid) ||
                request.artifact_registry.contains_uuid(entry.model_prefab.uuid))
                diagnostic(Severity::Error, Code::InvalidAsset, "Generated Model Prefab UUID is not unique.",
                    {}, {}, entry.model_prefab.uuid);
        }
        if (request.settings.startup_scene_uuid.empty())
            diagnostic(Severity::Error, Code::StartupSceneMissing, "An enabled Startup Scene is required.");
        if (valid.success()) for (const auto& scene : request.settings.scenes) {
            if (cancelled) break;
            if (!scene.enabled) continue;
            const auto* entry = request.asset_registry.find_by_uuid(scene.asset_uuid);
            const auto file = entry ? request.project.assets_root / entry->relative_path : std::filesystem::path{};
            const bool startup = scene.asset_uuid == request.settings.startup_scene_uuid;
            try {
                if (!entry || entry->missing || entry->type != AssetType::Scene || !within(file, request.project.assets_root) ||
                    !std::filesystem::is_regular_file(file)) {
                    diagnostic(Severity::Error, startup ? Code::StartupSceneMissing : Code::SceneMissing,
                        "Enabled Scene UUID/file is unavailable in the current project.", file, scene.asset_uuid);
                    continue;
                }
                const auto document = read_json(file);
                auto meta_path = file; meta_path += ".meta";
                const auto metadata = read_json(meta_path);
                if (metadata.at("version") != 1 || metadata.at("assetType") != "Scene" || metadata.at("uuid") != scene.asset_uuid)
                    throw std::runtime_error("Scene resource UUID metadata is invalid or stale.");
                const auto version = document.at("version").get<int>();
                if (version != 4 && version != 5 && version != 6)
                    throw std::runtime_error("Only component Scene v4/v5/v6 is supported; open and resave legacy Scenes in Editor first.");
                finite_values(document);
                asset(sentwin::scene::read_display_settings(document).environment.environment_uuid,AssetType::Environment,scene.asset_uuid,{});
                hierarchy_valid(document.at("game_objects"));
                for (const auto& object : document.at("game_objects")) {
                    components_valid(object);
                    references(object, scene.asset_uuid, object.at("id").get<std::string>());
                }
                report.scenes.push_back({scene.asset_uuid, file.lexically_normal().lexically_relative(request.project.project_root.lexically_normal()),
                    file, static_cast<std::uint32_t>(version), startup});
            } catch (const std::exception& e) {
                diagnostic(Severity::Error, Code::InvalidScene, e.what(), file, scene.asset_uuid);
            }
        }
        asset(request.input_action_asset_uuid, AssetType::InputAction, {}, {});
        assemblies();
        if (cancelled) {
            report.cancelled = true;
            report.scenes.clear();
            diagnostic(Severity::Error, Code::Cancelled, "Player build preflight was cancelled.");
        }
        return std::move(report);
    }
};
} // namespace

struct PlayerBuildPreflight::Control {
    std::atomic_bool cancelled{false};
    std::atomic_bool ready{false};
    std::mutex mutex;
    std::optional<PlayerBuildPreflightReport> result;
};
PlayerBuildPreflight::~PlayerBuildPreflight() { cancel(); }
PlayerBuildPreflightReport PlayerBuildPreflight::evaluate(const PlayerBuildPreflightRequest& request, std::stop_token token) {
    std::atomic_bool cancelled{token.stop_requested()};
    std::stop_callback callback(token, [&] { cancelled.store(true); });
    try { return Runner{request, cancelled}.run(); }
    catch (const std::exception& e) {
        PlayerBuildPreflightReport report;
        report.project_uuid = request.project.project_uuid;
        report.request_generation = request.request_generation;
        report.errors.push_back({Severity::Error, Code::InternalError, e.what()});
        return report;
    }
}
bool PlayerBuildPreflight::start(PlayerBuildPreflightRequest request) {
    if (busy()) return false;
    auto control = std::make_shared<Control>();
    control_ = control;
    try {
        std::thread([control, request = std::move(request)]() {
            PlayerBuildPreflightReport report;
            try { report = Runner{request, control->cancelled}.run(); }
            catch (const std::exception& e) {
                report.project_uuid = request.project.project_uuid;
                report.request_generation = request.request_generation;
                report.errors.push_back({Severity::Error, Code::InternalError, e.what()});
            } catch (...) {
                report.project_uuid = request.project.project_uuid;
                report.request_generation = request.request_generation;
                report.errors.push_back({Severity::Error, Code::InternalError, "Unexpected preflight exception."});
            }
            { std::lock_guard lock(control->mutex); control->result = std::move(report); }
            control->ready.store(true, std::memory_order_release);
        }).detach();
        return true;
    } catch (...) { control_.reset(); return false; }
}
void PlayerBuildPreflight::cancel() { if (control_) control_->cancelled.store(true); }
bool PlayerBuildPreflight::busy() const { return control_ && !control_->ready.load(std::memory_order_acquire); }
std::optional<PlayerBuildPreflightReport> PlayerBuildPreflight::try_take_result(
    const std::string& project, std::uint64_t generation) {
    if (!control_ || !control_->ready.load(std::memory_order_acquire)) return {};
    std::optional<PlayerBuildPreflightReport> result;
    { std::lock_guard lock(control_->mutex); result = std::move(control_->result); }
    const bool cancelled = control_->cancelled;
    control_.reset();
    if (!result) return {};
    if (result->project_uuid != project || result->request_generation != generation || cancelled) {
        result->scenes.clear();
        result->cancelled = true;
        result->errors.push_back({Severity::Error, cancelled ? Code::Cancelled : Code::AsyncResultExpired,
            "Preflight result no longer belongs to the current project/request."});
    }
    return result;
}
} // namespace sentwin::build
