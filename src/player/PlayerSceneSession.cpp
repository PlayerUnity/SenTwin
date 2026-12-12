#include "PlayerSceneSession.h"
#include "../runtime/ui/InputFieldEventRouting.h"
#include "../scene/Scene.h"
#include "../scene/SceneAuthoringSnapshot.h"
#include "../scene/ScriptComponent.h"
#include "../scene/TransformComponent.h"
#include "../assets/RuntimeAssetRegistrySnapshot.h"
#include "../assets/AssetDocumentReferences.h"
#include "../assets/model/PublishedModelSlots.h"
#include "../assets/model/PublishedSkinBinding.h"
#include "../assets/model/AnimationAsset.h"
#include "../assets/artifact/ModelArtifact.h"
#include "../assets/prefab/PrefabAssetSerializer.h"
#include "../assets/prefab/ModelPrefabVariant.h"
#include "../assets/MaterialAssetSerializer.h"
#include "../core/ResourceWorkAdmission.h"
#include "../core/ResourceCommitBudget.h"
#include "../core/FrameDiagnosticsTasks.h"
#include <array>
#include <mutex>
#include <thread>
#include "../assets/input/InputActionAssetSerializer.h"
#include "../core/Utf8Path.h"
#include "../core/Log.h"
#include "../runtime/RuntimeBehaviorWorld.h"
#include "../runtime/SceneCameraQuery.h"
#include "../runtime/RotatorBehavior.h"
#include "../runtime/ValidationBehaviors.h"
#include "../runtime/SceneRuntimeMutation.h"
#include "../runtime/DotNetHost.h"
#include "../runtime/CSharpScriptRuntime.h"
#include "../runtime/ui/RuntimeUiSession.h"
#include "../runtime/ui/SceneUIInteractionCache.h"
#include "../runtime/ui/SceneUILayoutSnapshot.h"
#include "../runtime/ui/SceneUIImageVisuals.h"
#include "../runtime/ui/SceneUIButtonHitRouting.h"
#include "../runtime/ui/SceneUIInputFields.h"
#include <chrono>
#include "../runtime/ui/RuntimeUIPointerEventSystem.h"
#include "../runtime/ui/RuntimeUIKeyboardEventSystem.h"
#include "../scene/UIButtonComponent.h"
#include "../physics/PhysicsSceneBridge.h"
#include "../physics/PhysicsScriptAccess.h"
#include "../input/InputRouter.h"
#include "../input/InputActionRuntime.h"
#include "../input/InputActionSnapshot.h"
#include "../input/InputSystem.h"
#include <atomic>
#include <nlohmann/json.hpp>
#include <fstream>
#include <map>
#include <set>
#include <cmath>
#include <algorithm>
#define NOMINMAX
#include <windows.h>
#include <shlobj.h>

namespace sentwin::player {
namespace {
namespace fs = std::filesystem;
using namespace sentwin::runtime;
using namespace sentwin::assets;
bool inside(const fs::path& root, const fs::path& path) {
    const auto relative = fs::weakly_canonical(path).lexically_relative(fs::weakly_canonical(root));
    return !relative.empty() && !relative.is_absolute() && *relative.begin() != "..";
}
fs::path package_path(const fs::path& root, const std::string& relative) {
    const auto value = sentwin::core::path_from_utf8(relative);
    if (value.empty() || value.is_absolute() || !inside(root, root / value))
        throw std::runtime_error("Package path escapes Data: " + relative);
    return root / value;
}
std::string read_json_bytes(const fs::path& path, std::stop_token cancellation = {}) {
    constexpr std::size_t limit = 256ull * 1024 * 1024;
    if (!fs::is_regular_file(path) || fs::file_size(path) > limit)
        throw std::runtime_error("Missing or oversized package JSON: " + sentwin::core::path_to_utf8(path));
    std::ifstream file(path, std::ios::binary);
    std::string bytes; std::array<char, 65536> chunk;
    while (file) {
        if (cancellation.stop_requested()) throw std::runtime_error("Scene preparation cancelled");
        file.read(chunk.data(), chunk.size());
        const auto count = static_cast<std::size_t>(file.gcount());
        if (count > limit - bytes.size()) throw std::runtime_error("Package JSON grew beyond its read limit");
        bytes.append(chunk.data(), count);
    }
    if (!file.eof()) throw std::runtime_error("Cannot read package JSON");
    return bytes;
}
nlohmann::json parse_json_bytes(std::string_view bytes, std::stop_token cancellation) {
    return nlohmann::json::parse(bytes, [&](int, nlohmann::json::parse_event_t, nlohmann::json&) {
        if (cancellation.stop_requested()) throw std::runtime_error("Scene preparation cancelled");
        return true;
    });
}
nlohmann::json read_json(const fs::path& path, std::stop_token cancellation = {}) {
    return parse_json_bytes(read_json_bytes(path, cancellation), cancellation);
}
void validate_scene_document(const nlohmann::json& root) {
    const int version = root.at("version").get<int>();
    if (version != 4 && version != 5 && version != 6) throw std::runtime_error("Unsupported packaged Scene version (expected 4, 5 or 6)");
    (void)sentwin::scene::read_display_settings(root);
    if (!root.at("game_objects").is_array()) throw std::runtime_error("Scene object table must be an array");
    std::map<std::string, std::string> parents;
    const std::set<std::string> types{"Transform", "Camera", "DirectionalLight", "PointLight", "SpotLight", "MeshRenderer", "Model", "Behavior", "Script", "BoxCollider", "SphereCollider", "Rigidbody", "UICanvas", "UIRect", "UIImage", "UIText", "UIButton", "UIInputField"};
    for (const auto& object : root.at("game_objects")) {
        const auto id = object.at("id").get<std::string>();
        if (!GameObjectId::from_string(id).valid() || !parents.emplace(id, object.value("parent_id", "")).second)
            throw std::runtime_error("Scene contains invalid/duplicate GameObjectId");
        std::set<std::string> components;
        for (const auto& component : object.at("components")) {
            const auto type = component.at("type").get<std::string>();
            if (!types.contains(type) || !components.insert(type).second)
                throw std::runtime_error("Unsupported or duplicate Scene component: " + type);
        }
        if (!components.contains("Transform")) throw std::runtime_error("Scene object has no Transform");
    }
    for (const auto& [id, parent] : parents) {
        std::set<std::string> chain{id};
        auto next = parent;
        while (!next.empty()) {
            if (!parents.contains(next) || !chain.insert(next).second)
                throw std::runtime_error("Scene parent is missing or hierarchy has a cycle");
            next = parents.at(next);
        }
    }
}
RuntimeAssetRegistrySnapshot load_package_registry(const PlayerRuntimeContext& context) {
    if (!context.content_root.is_absolute() || !context.data_root.is_absolute() || !inside(context.content_root, context.data_root))
        throw std::runtime_error("Package Data must be an absolute path inside the Player output");
    auto index = nlohmann::json{};
    if (context.packaged_manifest) {
        const auto& manifest = *context.packaged_manifest;
        const auto verified = verify_player_data(manifest, context.data_root);
        if (!verified.success()) throw std::runtime_error(verified.message);
        if (manifest.project_uuid != context.project_uuid || manifest.startup_scene_uuid != context.startup_scene_uuid)
            throw std::runtime_error("Player context differs from its published manifest");
        index = {{"FormatVersion", 1}, {"ProjectUuid", manifest.project_uuid},
            {"Assets", nlohmann::json::array()}, {"Artifacts", nlohmann::json::array()}};
        for (const auto& resource : manifest.resources) {
            if (resource.storage == PlayerResourceStorage::Builtin) continue;
            const auto artifact = resource.storage == PlayerResourceStorage::Artifact;
            const auto relative = artifact ? resource.relative_path.lexically_relative("Artifacts") : resource.relative_path;
            index[artifact ? "Artifacts" : "Assets"].push_back({{"AssetUuid", resource.asset_uuid},
                {"RelativePath", sentwin::core::path_to_utf8(relative)}});
        }
    } else index = read_json(context.data_root / "AssetIndex.json");
    if (index.at("FormatVersion") != 1 || index.at("ProjectUuid") != context.project_uuid)
        throw std::runtime_error("AssetIndex version/project does not match PlayerManifest");
    RuntimeAssetRegistrySnapshot registries;
    registries.project_uuid = context.project_uuid;
    for (const bool artifact : {false, true}) {
        const auto root = artifact ? context.data_root / "Artifacts" : context.data_root;
        const auto& entries = index.at(artifact ? "Artifacts" : "Assets");
        if (!entries.is_array()) throw std::runtime_error("AssetIndex entries must be arrays");
        for (const auto& item : entries) {
            const auto relative = item.at("RelativePath").get<std::string>();
            const auto path = package_path(root, relative);
            AssetRegistryEntry entry;
            entry.handle.uuid = item.at("AssetUuid").get<std::string>();
            entry.relative_path = sentwin::core::path_from_utf8(relative);
            entry.type = asset_type_from_extension(sentwin::core::path_to_utf8(path.extension()));
            entry.missing = !fs::is_regular_file(path);
            std::string error;
            auto& registry = artifact ? registries.artifacts : registries.assets;
            if (registry.contains_uuid(entry.handle.uuid) || registry.contains_path(entry.relative_path) ||
                registry.register_asset(entry, &error) != AssetRegistrationResult::Added)
                throw std::runtime_error("Invalid/duplicate AssetIndex entry: " + error);
        }
    }
    auto dependency_path = context.data_root / "ArtifactRegistry.registry";
    if (!fs::exists(dependency_path))
        dependency_path = context.data_root / "ArtifactRegistry.nregistry";
    if (context.packaged_manifest) {
        for (const auto& resource : context.packaged_manifest->resources) {
            if (resource.storage != PlayerResourceStorage::Artifact) continue;
            sentwin::assets::PersistentArtifactEntry dependency;
            dependency.uuid = resource.asset_uuid;
            dependency.type = resource.type;
            dependency.relative_path = resource.relative_path.lexically_relative("Artifacts");
            dependency.dependencies = resource.dependencies;
            dependency.format_version = resource.format_version;
            dependency.model_prefab.uuid = resource.model_prefab_uuid;
            dependency.model_generation = resource.model_generation;
            registries.dependencies.upsert(std::move(dependency));
        }
    } else if (fs::exists(dependency_path)) {
        std::string error;
        if (!inside(context.data_root, dependency_path) || !registries.dependencies.load(dependency_path, &error))
            throw std::runtime_error("Packaged Artifact Registry is invalid: " + error);
        for (const auto& [uuid, entry] : registries.dependencies.entries()) {
            (void)package_path(context.data_root / "Artifacts", sentwin::core::path_to_utf8(entry.relative_path));
            if (!entry.source_path.empty())
                (void)package_path(context.data_root, sentwin::core::path_to_utf8(entry.source_path));
        }
    }
    return registries;
}

class PackagedModelReferences {
public:
    PackagedModelReferences(const PlayerRuntimeContext& context, const RuntimeAssetRegistrySnapshot& registries)
        : root_(context.data_root / "Artifacts"), registries_(registries) {}

    const PersistentArtifactEntry* prefab(const std::string& uuid) const {
        return registries_.dependencies.find_model_prefab(uuid);
    }

    void validate(const scene::EmbeddedModelMesh& binding) {
        auto slots = slots_.find(binding.model.uuid);
        if (slots == slots_.end()) {
            const auto* row = prefab(binding.prefab.uuid);
            if (!row || row->uuid != binding.model.uuid || row->model_generation != binding.generation)
                throw std::runtime_error("Packaged Model Prefab owner or generation mismatch: " + binding.prefab.uuid);
            ModelContainerIndex index;
            std::string error;
            if (!ModelContainerIndexReader::read_metadata_only(package_path(root_, core::path_to_utf8(row->relative_path)),
                    index, kMaxModelContainerMetadataBytes, &error) || index.prefab.uuid != binding.prefab.uuid)
                throw std::runtime_error("Cannot verify packaged Model Prefab: " + error);
            if (std::ranges::any_of(index.meshes, &ModelContainerMeshEntry::skinned)) {
                const auto* skeleton_row = registries_.artifacts.find_by_uuid(index.skeleton_ref.uuid);
                SkeletonAsset skeleton;
                if (!skeleton_row || skeleton_row->type != AssetType::Skeleton || skeleton_row->missing ||
                    !ModelArtifactReader::read(package_path(root_, core::path_to_utf8(skeleton_row->relative_path)), skeleton, &error) ||
                    !validate_skeleton_container(skeleton, index, &error))
                    throw std::runtime_error("Invalid packaged Model Skeleton: " + error);
                std::size_t keys = 0;
                for (const auto& ref : index.animation_refs) {
                    const auto* clip_row = registries_.artifacts.find_by_uuid(ref.uuid);
                    AnimationAsset clip;
                    if (!clip_row || clip_row->type != AssetType::Animation || clip_row->missing ||
                        !ModelArtifactReader::read(package_path(root_, core::path_to_utf8(clip_row->relative_path)), clip, &error) ||
                        clip.handle != ref || !validate_animation_container(clip, skeleton, index) ||
                        clip.key_count() > kModelAnimationKeyLimit - keys)
                        throw std::runtime_error("Invalid packaged animation Clip " + ref.uuid + ": " + error);
                    keys += clip.key_count();
                }
            }
            slots = slots_.try_emplace(binding.model.uuid, SlotRecord{
                row->model_generation, PublishedModelSlots(index), std::move(index.animation_refs)}).first;
        }
        if (slots->second.generation != binding.generation || !slots->second.slots.contains(binding))
            throw std::runtime_error("Invalid packaged Model mesh slot or generation: " + binding.model.uuid);
        const auto material = [&](const std::string& uuid) {
            if (uuid.empty() || uuid == "material:default") return;
            const auto* row = registries_.artifacts.find_by_uuid(uuid);
            if (!row) row = registries_.assets.find_by_uuid(uuid);
            if (!row || row->missing || row->type != AssetType::Material)
                throw std::runtime_error("Missing packaged Model material: " + uuid);
        };
        for (const auto& slot : binding.slots) material(slot.material.uuid);
        for (const auto& [slot, uuid] : binding.material_overrides) material(uuid);
    }

    void validate_animation(const nlohmann::json& object) const {
        const auto playback = object.find("model_animation");
        if (playback == object.end()) return;
        const auto settings = scene::read_model_animation_playback(*playback);
        const auto& link = object.at("prefab_instance");
        const auto* owner = prefab(link.at("asset_uuid").get<std::string>());
        if (!owner || link.at("instance_root_id") != object.at("id"))
            throw std::runtime_error("Packaged animation selection has no generated Model Prefab root.");
        const auto checked = slots_.find(owner->uuid);
        if (checked == slots_.end() || std::ranges::find(checked->second.clips, settings.clip) == checked->second.clips.end())
            throw std::runtime_error("Selected packaged Clip is missing from its Model: " + settings.clip.uuid);
    }

private:
    struct SlotRecord {
        std::string generation;
        PublishedModelSlots slots;
        std::vector<AssetHandle> clips;
    };
    fs::path root_;
    const RuntimeAssetRegistrySnapshot& registries_;
    std::map<std::string, SlotRecord> slots_;
};

void validate_prefab_template_baseline(const nlohmann::json& object,
    const std::function<const scene::PrefabData*(const std::string&)>& resolve) {
    const auto saved = object.find("prefab_source");
    if (saved == object.end() || (saved->value("format_version", 1u) != scene::kNestedPrefabDataVersion &&
        !saved->at("root_node_id").get<std::string>().starts_with("placement-"))) return;
    scene::PrefabData baseline;
    std::string before, after, error;
    if (!assets::PrefabAssetSerializer::deserialize_from_utf8(saved->dump(), baseline, &error))
        throw std::runtime_error("Invalid packaged Prefab baseline: " + error);
    const auto* binding = scene::model_prefab_binding(baseline);
    if (baseline.nested_models.empty() && (!binding || binding->prefab == baseline.asset_uuid)) return;
    const auto* effective = resolve(baseline.asset_uuid.uuid);
    if (!effective || !assets::PrefabAssetSerializer::serialize_to_utf8(baseline, before, &error) ||
        !assets::PrefabAssetSerializer::serialize_to_utf8(*effective, after, &error) || before != after)
        throw std::runtime_error("Packaged Scene Prefab baseline differs from the packaged template: " + baseline.asset_uuid.uuid);
}
PlayerStartupResult resolve_scene_path(const PlayerRuntimeContext& context,
    const RuntimeAssetRegistrySnapshot& registries, std::string_view uuid, fs::path& output) {
    // The existing Manifest Scene table is the allowlist. Registry presence alone
    // never grants permission to load a Scene (including legacy v1 packages).
    bool enabled = false;
    std::set<std::string> ids;
    const auto check = [&](const auto& scenes) {
        for (const auto& scene : scenes) {
            if (scene.asset_uuid.empty() || !ids.insert(scene.asset_uuid).second) return false;
            if (scene.asset_uuid == uuid) enabled = scene.enabled;
        }
        return true;
    };
    if (!(context.packaged_manifest ? check(context.packaged_manifest->scenes) : check(context.scenes)))
        return {PlayerStartupStatus::InvalidManifest, "Empty or duplicate Scene UUID in package Scene table"};
    const auto* entry = registries.assets.find_by_uuid(std::string(uuid));
    if (!enabled || !entry || entry->missing || entry->type != AssetType::Scene)
        return {PlayerStartupStatus::SceneUnavailable, "Scene UUID is absent, disabled or unavailable in this package: " + std::string(uuid)};
    const auto path = package_path(context.data_root, sentwin::core::path_to_utf8(entry->relative_path));
    output = path;
    return {};
}

struct ScenePreparationInputs {
    PlayerRuntimeContext context;
    RuntimeAssetRegistrySnapshot registries; // Same startup snapshot, immutable for workers.
    sentwin::core::ProjectContext readonly_project;
};
struct PreparedPlayerScene {
    nlohmann::json document;
    sentwin::scene::SceneAuthoringSnapshot snapshot;
    bool streaming_pending = false;
    std::unique_ptr<Scene> staged_scene;
    std::map<fs::path, std::pair<std::uintmax_t, fs::file_time_type>> checked_inputs;
};
struct ScenePreparationJob {
    const std::chrono::steady_clock::time_point queued_at=std::chrono::steady_clock::now();
    double queue_milliseconds=0,worker_milliseconds=0;
    bool timing_reported=false; // Main-thread mailbox observation only.
    std::mutex mutex;
    sentwin::core::diagnostics::TaskTrace diagnostics;
    std::atomic<SceneSwitchPhase> phase{SceneSwitchPhase::Queued};
    std::atomic_bool done{false};
    std::stop_source stop;
    std::shared_ptr<sentwin::core::ResourceWorkRequest> admission;
    std::shared_ptr<const ScenePreparationInputs> inputs;
    ScenePrepareObserver observer;
    SceneSwitchRequestId id;
    std::uint64_t generation = 0;
    std::string target;
    SceneSwitchCode code = SceneSwitchCode::Accepted;
    std::string message;
    std::unique_ptr<PreparedPlayerScene> prepared;
};
struct PreparationFailure { SceneSwitchCode code; std::string message; };
void clear_candidate_readiness(SceneSwitchResult& result) noexcept {
    result.required_data_ready = false;
    result.streaming_resources_pending = false;
    result.candidate_object_count = 0;
}
void check_preparation_stop(const ScenePreparationJob& job) {
    if (job.stop.stop_requested()) throw PreparationFailure{SceneSwitchCode::Cancelled, "Scene preparation cancelled"};
}
void prepare_player_scene(const std::shared_ptr<ScenePreparationJob>& job) noexcept {
    using namespace sentwin;
    std::unique_ptr<PreparedPlayerScene> prepared;
    SceneSwitchCode code = SceneSwitchCode::Accepted;
    std::string message;
    auto permit = job->admission->wait(); // Worker wait only; cancelled queued tickets wake here.
    const auto preparation_started=std::chrono::steady_clock::now();
    try {
        if (!permit) throw PreparationFailure{SceneSwitchCode::Cancelled, "Scene preparation admission cancelled"};
        core::ResourceWorkExecution execution(permit);
        check_preparation_stop(*job);
        job->diagnostics.start();
        job->phase.store(SceneSwitchPhase::Reading);
        if (job->observer) job->observer(ScenePrepareCheckpoint::BeforeRead, job->stop.get_token());
        check_preparation_stop(*job);
        const auto& context = job->inputs->context;
        const auto& registries = job->inputs->registries;
        fs::path path;
        const auto resolved = resolve_scene_path(context, registries, job->target, path);
        if (!resolved.success()) throw PreparationFailure{SceneSwitchCode::InvalidTarget, resolved.message};
        if (!fs::is_regular_file(path)) throw PreparationFailure{SceneSwitchCode::MissingResource, "Missing Scene UUID: " + job->target};
        prepared = std::make_unique<PreparedPlayerScene>();
        // Verify persistent documents, but do not read/decode every model/mesh LOD
        // or texture payload. Those stay with existing normal resource streaming.
        const auto remember_input = [&](const fs::path& file) {
            // Keep the earliest observed stamp for each input through commit.
            if (!prepared->checked_inputs.contains(file))
                prepared->checked_inputs.emplace(file, std::pair{fs::file_size(file), fs::last_write_time(file)});
        };
        const auto verify_document = [&](const fs::path& file, std::optional<std::string_view> bytes = std::nullopt) {
            check_preparation_stop(*job);
            remember_input(file);
            if (!context.packaged_manifest) return;
            const auto relative = file.lexically_relative(context.data_root);
            const auto& files = context.packaged_manifest->files;
            const auto record = std::find_if(files.begin(), files.end(), [&](const auto& row) { return row.relative_path == relative; });
            std::string digest;
            if (record == files.end() || (bytes && record->size != bytes->size()) ||
                !(bytes ? player_bytes_sha256(*bytes, digest, job->stop.get_token())
                        : player_file_sha256(file, digest, job->stop.get_token())).success() || digest != record->sha256)
                throw PreparationFailure{SceneSwitchCode::InvalidScene, "Persistent package data integrity mismatch: " + core::path_to_utf8(relative)};
        };
        {
            remember_input(path);
            const auto bytes = read_json_bytes(path, job->stop.get_token());
            if (job->observer) job->observer(ScenePrepareCheckpoint::AfterRead, job->stop.get_token());
            check_preparation_stop(*job);
            job->phase.store(SceneSwitchPhase::Validating);
            // The bytes in the candidate must be the bytes covered by the hash.
            // A second open could see a replacement and authorize stale content.
            verify_document(path, std::string_view(bytes));
            prepared->document = parse_json_bytes(bytes, job->stop.get_token());
        }
        const auto parsed = scene::parse_component_scene_snapshot(prepared->document, prepared->snapshot);
        if (!parsed.success()) throw PreparationFailure{SceneSwitchCode::InvalidScene, parsed.diagnostic};
        std::map<std::string, const PlayerResourceRecord*> resources;
        if (context.packaged_manifest) for (const auto& resource : context.packaged_manifest->resources)
            resources.emplace(resource.asset_uuid, &resource);
        std::set<std::string> visited;
        PackagedModelReferences generated(context, registries);
        std::map<std::string, scene::PrefabData> variant_templates;
        const auto validate_model = [&](const scene::EmbeddedModelMesh& binding) { generated.validate(binding); };
        std::function<void(const std::string&, AssetType)> visit;
        visit = [&](const std::string& uuid, AssetType expected) {
            check_preparation_stop(*job);
            if (uuid.empty()) return;
            if (expected == AssetType::Prefab) {
                if (const auto* owner = generated.prefab(uuid)) {
                    visit(owner->uuid, AssetType::Model);
                    return;
                }
            }
            if (expected == AssetType::CSharpScript) {
                if (context.script_assembly_path.empty() || context.script_manifest_path.empty())
                    throw PreparationFailure{SceneSwitchCode::MissingResource, "Script has no packaged runtime: " + uuid};
                for (const auto& relative : {context.script_assembly_path, context.script_manifest_path})
                    if (!fs::is_regular_file(package_path(context.data_root, relative)))
                        throw PreparationFailure{SceneSwitchCode::MissingResource, "Missing packaged ScriptRuntime: " + relative};
                const auto manifest = package_path(context.data_root, context.script_manifest_path);
                verify_document(package_path(context.data_root, context.script_assembly_path));
                verify_document(manifest);
                (void)read_json(manifest, job->stop.get_token()); // Pure catalog document; never starts a host/VM.
                return;
            }
            const auto published = resources.find(uuid);
            if (published != resources.end() && published->second->storage == PlayerResourceStorage::Builtin) {
                if (expected != AssetType::Unknown && expected != published->second->type)
                    throw PreparationFailure{SceneSwitchCode::MissingResource, "Incompatible builtin resource UUID: " + uuid};
                if (expected == AssetType::Mesh || expected == AssetType::Texture || expected == AssetType::Material) prepared->streaming_pending = true;
                return;
            }
            static const std::set<std::string> legacy_builtins{"material:default", "texture:white", "texture:default-normal",
                "texture:default-metallic", "texture:default-roughness", "texture:default-occlusion", "texture:default-emissive",
                "mesh:primitive:triangle", "mesh:primitive:cube", "mesh:primitive:quad", "mesh:primitive:plane",
                "mesh:primitive:sphere", "mesh:primitive:capsule", "mesh:primitive:cylinder"};
            if (!context.packaged_manifest && legacy_builtins.contains(uuid)) return;
            const auto* asset = registries.assets.find_by_uuid(uuid);
            const auto* artifact = registries.artifacts.find_by_uuid(uuid);
            const auto* entry = artifact ? artifact : asset;
            if (!entry || (expected != AssetType::Unknown && entry->type != expected))
                throw PreparationFailure{SceneSwitchCode::MissingResource, "Missing or incompatible resource UUID: " + uuid};
            const auto file = package_path(artifact ? context.data_root / "Artifacts" : context.data_root, core::path_to_utf8(entry->relative_path));
            if (!fs::is_regular_file(file)) throw PreparationFailure{SceneSwitchCode::MissingResource, "Missing resource UUID: " + uuid};
            if (!visited.insert(uuid).second) return;
            remember_input(file);
            if (published != resources.end()) {
                const auto& files = context.packaged_manifest->files;
                const auto record = std::find_if(files.begin(), files.end(), [&](const auto& row) { return row.relative_path == published->second->relative_path; });
                if (record == files.end() || fs::file_size(file) != record->size)
                    throw PreparationFailure{SceneSwitchCode::MissingResource, "Resource size mismatch UUID: " + uuid};
                for (const auto& dependency : published->second->dependencies) visit(dependency, AssetType::Unknown);
            } else if (const auto* dependency = registries.dependencies.find(uuid)) {
                for (const auto& id : dependency->dependencies) visit(id, AssetType::Unknown);
            }
            if (entry->type == AssetType::Prefab) {
                auto document = [&] {
                    const auto bytes = read_json_bytes(file, job->stop.get_token());
                    verify_document(file, std::string_view(bytes));
                    return parse_json_bytes(bytes, job->stop.get_token());
                }();
                scene::PrefabData prefab; std::string error;
                if (assets::is_model_prefab_variant_document(document)) {
                    const auto variant = assets::read_model_prefab_variant(document);
                    if (variant.asset.uuid != uuid ||
                        !assets::resolve_model_prefab_variant(variant, registries.dependencies,
                            context.data_root / "Artifacts", prefab, &error))
                        throw PreparationFailure{SceneSwitchCode::InvalidScene, "Invalid Prefab Variant " + uuid + ": " + error};
                    visit(variant.base.uuid, AssetType::Prefab);
                    for (const auto& patch : variant.materials) visit(patch.material.uuid, AssetType::Material);
                    variant_templates.emplace(uuid, std::move(prefab));
                } else {
                    if (!assets::PrefabAssetSerializer::deserialize_from_utf8(document.dump(), prefab, &error) || prefab.asset_uuid.uuid != uuid)
                        throw PreparationFailure{SceneSwitchCode::InvalidScene, "Invalid Prefab UUID " + uuid + ": " + error};
                    const auto owners = scene::prefab_nested_owners(prefab);
                    for (const auto& occurrence : prefab.nested_models) {
                        const auto& source = *occurrence.source;
                        const auto* binding = scene::model_prefab_binding(source);
                        visit(source.asset_uuid.uuid, AssetType::Prefab);
                        const auto* base = generated.prefab(binding->prefab.uuid);
                        if (!base || base->uuid != binding->model.uuid)
                            throw PreparationFailure{SceneSwitchCode::InvalidScene, "Packaged nested model base is mismatched"};
                        if (source.asset_uuid != binding->prefab) {
                            const auto found = variant_templates.find(source.asset_uuid.uuid);
                            const auto* variant_binding = found == variant_templates.end() ? nullptr : scene::model_prefab_binding(found->second);
                            if (!variant_binding || variant_binding->prefab != binding->prefab)
                                throw PreparationFailure{SceneSwitchCode::InvalidScene, "Packaged nested Variant base is mismatched"};
                        }
                    }
                    for (const auto& row : document.at("nodes"))
                        assets::visit_asset_document_references(row, visit, validate_model, 0,
                            owners.contains(row.at("id").get<std::string>()));
                    if (!prefab.nested_models.empty()) variant_templates.emplace(uuid, std::move(prefab));
                }
            } else if (entry->type == AssetType::Material && !artifact) {
                verify_document(file);
                ::MaterialAsset material; std::string error;
                if (!MaterialAssetSerializer::load(file, material, &error) || material.handle.uuid != uuid)
                    throw PreparationFailure{SceneSwitchCode::InvalidScene, "Invalid Material UUID " + uuid + ": " + error};
                for (const auto& binding : material.textures) visit(binding.texture_ref.uuid, AssetType::Texture);
            } else if (entry->type == AssetType::InputAction) {
                verify_document(file);
                input::InputActionAsset input;
                const auto loaded = assets::InputActionAssetSerializer::load(job->inputs->readonly_project, file, input);
                if (!loaded.success() || input.uuid != uuid) throw PreparationFailure{SceneSwitchCode::InvalidScene, "Invalid Input Action UUID: " + uuid};
            } else if (entry->type != AssetType::Scene && entry->type != AssetType::ScriptAssembly) {
                prepared->streaming_pending = true;
            }
        };
        visit(job->target, AssetType::Scene);
        visit(context.input_asset_uuid, AssetType::InputAction);
        visit(prepared->snapshot.configuration.display_settings.environment.environment_uuid, AssetType::Environment);
        for (const auto& object : prepared->document.at("game_objects")) {
            assets::visit_asset_document_references(object, visit, validate_model);
            generated.validate_animation(object);
            validate_prefab_template_baseline(object, [&](const std::string& uuid) -> const scene::PrefabData* {
                visit(uuid, AssetType::Prefab);
                const auto row = variant_templates.find(uuid);
                return row == variant_templates.end() ? nullptr : &row->second;
            });
        }
        for (const auto& object : prepared->snapshot.game_objects) for (const auto& component : object.components)
            if (const auto* script = std::get_if<scene::ScriptSnapshot>(&component)) {
                const auto identity = CSharpScriptRuntime::validate_manifest_identity(package_path(context.data_root, context.script_manifest_path),
                    context.project_uuid, script->script_asset_uuid, script->script_type_id, context.script_generation);
                if (!identity.success()) throw PreparationFailure{SceneSwitchCode::InvalidScene, identity.diagnostic};
            }
        check_preparation_stop(*job);
        if (job->observer) job->observer(ScenePrepareCheckpoint::AfterValidation, job->stop.get_token());
        check_preparation_stop(*job);
        if (job->observer) job->observer(ScenePrepareCheckpoint::BeforePublish, job->stop.get_token());
        check_preparation_stop(*job);
    } catch (const PreparationFailure& error) { code = error.code; message = error.message; }
      catch (const std::exception& error) { code = SceneSwitchCode::InvalidScene; message = error.what(); }
      catch (...) { code = SceneSwitchCode::InternalError; message = "Unexpected Scene preparation failure"; }
    if (job->stop.stop_requested()) { code = SceneSwitchCode::Cancelled; message = "Scene preparation cancelled"; }
    if (code != SceneSwitchCode::Accepted) prepared.reset();
    permit.finish();
    const auto preparation_ended=std::chrono::steady_clock::now();
    {
        std::lock_guard lock(job->mutex);
        // Serialize the terminal publication with the owner's cancellation
        // decision. No I/O, validation or admission operations under this lock.
        if (job->stop.stop_requested()) { code = SceneSwitchCode::Cancelled; message = "Scene preparation cancelled"; }
        job->queue_milliseconds=std::chrono::duration<double,std::milli>(preparation_started-job->queued_at).count();
        job->worker_milliseconds=std::chrono::duration<double,std::milli>(preparation_ended-preparation_started).count();
        job->code = code; job->message = std::move(message);
        if (code == SceneSwitchCode::Accepted) job->prepared = std::move(prepared);
        job->phase.store(code == SceneSwitchCode::Accepted ? SceneSwitchPhase::AwaitingCommit :
            code == SceneSwitchCode::Cancelled ? SceneSwitchPhase::Cancelled : SceneSwitchPhase::Failed);
    }
    if (code == SceneSwitchCode::Accepted) job->diagnostics.awaiting_commit();
    else {
        prepared.reset();
        job->diagnostics.finish(code == SceneSwitchCode::Cancelled ? core::diagnostics::TaskState::Cancelled : core::diagnostics::TaskState::Failed,
            code == SceneSwitchCode::Cancelled ? core::diagnostics::TaskReason::UserOrLifecycle : core::diagnostics::TaskReason::DataOrIoError);
        job->admission->release_retained();
    }
    job->done.store(true);
    try { if (job->observer) job->observer(ScenePrepareCheckpoint::Finished, job->stop.get_token()); }
    catch (...) { /* Observation cannot change a completed preparation result. */ }
}
}

struct PlayerSceneSession::Impl final : IRuntimeMutation, IRuntimeInputProvider {
    PlayerRuntimeContext context;
    PlayerSceneSession* owner = nullptr; // Synchronous callback gateway, never captured by workers.
    std::string active_scene_uuid;
    bool in_tick = false, committing = false, failed_after_commit = false;
    SceneCommitObserver commit_observer;
    std::function<void(std::string_view)> behavior_trace_observer;
    sentwin::input::InputDeviceState last_device;
    std::chrono::steady_clock::time_point committed_at{};
    const std::thread::id owner_thread = std::this_thread::get_id();
    std::shared_ptr<const ScenePreparationInputs> preparation_inputs;
    std::shared_ptr<ScenePreparationJob> preparation;
    std::unique_ptr<PreparedPlayerScene> prepared_scene;
    std::shared_ptr<sentwin::core::ResourceWorkAdmission> preparation_admission;
    ScenePrepareObserver preparation_observer;
    SceneSwitchResult preparation_status;
    SceneSwitchResult last_commit;
    bool awaiting_first_presentation = false;
    std::uint64_t preparation_generation = 1;
    sentwin::core::ProjectContext project;
    std::unique_ptr<Scene> scene;
    RuntimeBehaviorRegistry registry;
    RuntimeBehaviorWorld behaviors;
    RuntimeFixedStepClock clock;
    std::unique_ptr<sentwin::physics::PhysicsRuntimeSession> physics;
    sentwin::physics::PhysicsSceneBridge physics_bridge;
    sentwin::input::InputRouter router;
    sentwin::input::InputActionRuntime actions;
    sentwin::input::InputSystem* host_input = nullptr; // Synchronous host, detached before window teardown.
    sentwin::input::InputActionRuntime& action_runtime() { return host_input ? host_input->actions() : actions; }
    sentwin::input::InputRouter& input_router() { return host_input ? host_input->router() : router; }
    sentwin::input::InputActionSnapshot input;
    ui::RuntimeUiSession ui_session;
    ui::SceneUIInteractionCache ui_cache;
    ui::RuntimeUIPointerEventSystem pointer_events;
    ui::RuntimeUIKeyboardEventSystem keyboard_events;
    ui::RuntimeUIInputFieldSystem input_fields;
    DotNetHost dotnet;
    std::unique_ptr<PublishedScriptAssemblyCatalog> catalog;
    std::unique_ptr<CSharpScriptRuntime> scripts;
    bool active = false;
    glm::vec2 camera_extent{};
    bool camera_ready=false;
    bool paused = false, step_pending = false;
    std::uint64_t session = 0;
    std::uint64_t epoch = 1;
    std::uint64_t frame = 0;
    std::uint64_t contacts_received = 0;
    double dropped_time = 0;
    SceneSwitchReply scene_switch(const SceneSwitchCommand& command) override {
        SceneSwitchReply reply;
        reply.active_scene_uuid = active_scene_uuid;
        if (std::this_thread::get_id() != owner_thread) {
            reply.result.code = SceneSwitchCode::NotRunning;
            reply.result.phase = SceneSwitchPhase::Failed;
            reply.result.message = "Scene switching requires the Player owner thread";
            return reply;
        }
        if (command.operation == SceneSwitchOperation::Request) {
            reply.result = owner->request_scene_switch(command.target_scene_uuid);
            return reply;
        }
        auto status = owner->scene_switch_status();
        if (command.request_id.value && command.request_id != status.request_id) {
            if (command.request_id == last_commit.request_id) status = last_commit;
            else {
                status = {}; status.request_id = command.request_id;
                status.phase = SceneSwitchPhase::Failed; status.code = SceneSwitchCode::RequestUnavailable;
                status.message = "Request is unknown or its bounded value record has expired";
            }
        }
        if (command.operation == SceneSwitchOperation::Cancel) {
            if (command.request_id.value && owner->cancel_scene_switch(command.request_id)) status = owner->scene_switch_status();
            else { status.code = SceneSwitchCode::CancellationRejected; status.message = "Request is not cancellable before commit"; }
        }
        reply.result = std::move(status);
        return reply;
    }
    RuntimeBehaviorResult apply(const RuntimeMutationRequest& request) override {
        return apply_scene_runtime_mutation(*scene, request, active,&input_fields);
    }
    std::optional<ui::RuntimeTextRead> read_input_field(const GameObjectId& id,std::uint64_t instance) const override {
        return scene&&active ? read_runtime_input_field(*scene,input_fields,id,instance) : std::nullopt;
    }
    std::optional<RuntimeLocalLightState> read_local_light(const RuntimeLocalLightIdentity& identity) const override {
        return scene && active ? read_scene_runtime_light(*scene,identity) : std::nullopt;
    }
    std::optional<Transform> read_local_transform(const GameObjectId& id) const override {
        const auto* object = scene->game_object(id);
        const auto* transform = object ? object->component<TransformComponent>() : nullptr;
        return transform ? std::optional<Transform>(transform->local_transform()) : std::nullopt;
    }
    bool capture_runtime_input(InputActionSnapshot& output) override { output = input; return active; }
};
PlayerSceneSession::PlayerSceneSession() : PlayerSceneSession(sentwin::core::resource_work_admission()) {}
PlayerSceneSession::PlayerSceneSession(std::shared_ptr<sentwin::core::ResourceWorkAdmission> admission, ScenePrepareObserver observer)
    : impl_(std::make_unique<Impl>()) {
    impl_->owner = this;
    impl_->preparation_admission = admission ? std::move(admission) : sentwin::core::resource_work_admission();
    impl_->preparation_observer = std::move(observer);
}
PlayerSceneSession::~PlayerSceneSession() { shutdown(); }
SceneSwitchResult PlayerSceneSession::scene_switch_status() const {
    auto result = impl_->preparation_status;
    if (impl_->preparation && (result.phase == SceneSwitchPhase::Queued || result.phase == SceneSwitchPhase::Reading ||
        result.phase == SceneSwitchPhase::Validating || result.phase == SceneSwitchPhase::AwaitingCommit)) {
        result.phase = impl_->preparation->phase.load();
        if (impl_->preparation->done.load() || result.phase == SceneSwitchPhase::Failed || result.phase == SceneSwitchPhase::Cancelled) {
            std::lock_guard lock(impl_->preparation->mutex);
            result.code = impl_->preparation->code;
            result.message = impl_->preparation->message;
        }
    }
    return result;
}
SceneSwitchResult PlayerSceneSession::last_scene_commit() const { return impl_->last_commit; }
void PlayerSceneSession::pump_scene_preparation() {
    auto& p = *impl_;
    const auto job = p.preparation;
    if (!job || !job->done.load()) return; // No future::wait/get, join or GPU sync.
    std::lock_guard lock(job->mutex);
    // A detached/late worker must not touch the host logger after shutdown.
    if(!job->timing_reported) {
        job->timing_reported=true;
        if(Log::core())SENTWIN_INFO("SCENE_SWITCH_PREPARATION Request={} QueueMs={} WorkerReadValidateMs={} ResultCode={}",
            job->id.value,job->queue_milliseconds,job->worker_milliseconds,static_cast<unsigned>(job->code));
    }
    const bool stale = job->generation != p.preparation_generation || job->id != p.preparation_status.request_id;
    if (stale || job->stop.stop_requested() || job->code != SceneSwitchCode::Accepted) {
        sentwin::core::CommitStep cleanup(sentwin::core::CommitLane::Model, sentwin::core::CommitReason::Cleanup, 0, true);
        job->prepared.reset(); p.prepared_scene.reset();
        job->diagnostics.finish(job->stop.stop_requested() ? sentwin::core::diagnostics::TaskState::Cancelled : sentwin::core::diagnostics::TaskState::Failed,
            sentwin::core::diagnostics::TaskReason::UserOrLifecycle);
        job->admission->release_retained();
        if (!stale) {
            p.preparation_status.phase = job->stop.stop_requested() ? SceneSwitchPhase::Cancelled : SceneSwitchPhase::Failed;
            p.preparation_status.code = job->stop.stop_requested() ? SceneSwitchCode::Cancelled : job->code;
            p.preparation_status.message = job->stop.stop_requested() ? "Scene preparation cancelled" : job->message;
            clear_candidate_readiness(p.preparation_status);
        }
        p.preparation.reset();
        return;
    }
    if (p.prepared_scene || !sentwin::core::active_resource_commit_budget) return;
    sentwin::core::CommitStep handoff(sentwin::core::CommitLane::Model, sentwin::core::CommitReason::ModelHandoff);
    if (!handoff) return;
    p.prepared_scene = std::move(job->prepared);
    p.preparation_status.phase = SceneSwitchPhase::AwaitingCommit;
    p.preparation_status.required_data_ready = true;
    p.preparation_status.candidate_object_count = p.prepared_scene->snapshot.game_objects.size();
    p.preparation_status.streaming_resources_pending = p.prepared_scene->streaming_pending;
    // Keep the admission memory lease while the unpublished candidate is retained.
    // Nothing here commits a Scene, publishes objects or calls Runtime lifecycle.
}
bool PlayerSceneSession::cancel_scene_switch(SceneSwitchRequestId id) {
    auto& p = *impl_;
    if (p.committing || !p.preparation || id != p.preparation_status.request_id) return false;
    const auto job = p.preparation;
    {
        std::lock_guard lock(job->mutex);
        if (job->stop.stop_requested() || job->phase.load() == SceneSwitchPhase::Failed ||
            job->phase.load() == SceneSwitchPhase::Cancelled) return false;
        job->diagnostics.cancel_requested();
        job->stop.request_stop();
    }
    job->admission->cancel();
    p.preparation_status.phase = SceneSwitchPhase::Cancelled;
    p.preparation_status.code = SceneSwitchCode::Cancelled;
    p.preparation_status.message = "Scene preparation cancelled";
    clear_candidate_readiness(p.preparation_status);
    { sentwin::core::CommitStep cleanup(sentwin::core::CommitLane::Model, sentwin::core::CommitReason::Cleanup, 0, true);
      p.prepared_scene.reset(); }
    pump_scene_preparation();
    return true;
}
SceneSwitchResult PlayerSceneSession::request_scene_switch(std::string_view uuid) {
    auto& p = *impl_;
    if (p.committing) {
        auto result = p.preparation_status;
        result.code = uuid == result.target_scene_uuid ? SceneSwitchCode::Reused : SceneSwitchCode::Busy;
        if (result.code == SceneSwitchCode::Busy) result.message = "Another Scene is committing; no request was queued";
        return result;
    }
    if (!p.active || !p.preparation_inputs) return {{}, SceneSwitchPhase::Failed, SceneSwitchCode::NotRunning, std::string(uuid), "Player is not running"};
    if (uuid == p.active_scene_uuid) return {{}, SceneSwitchPhase::Idle, SceneSwitchCode::NoChange, std::string(uuid)};
    pump_scene_preparation();
    if (p.preparation) {
        auto result = scene_switch_status();
        result.code = uuid == p.preparation->target && !p.preparation->stop.stop_requested() ? SceneSwitchCode::Reused : SceneSwitchCode::Busy;
        if (result.code == SceneSwitchCode::Busy) result.message = "Another Scene preparation is active; no request was queued";
        return result;
    }
    static std::atomic_uint64_t next_request{1};
    SceneSwitchResult result;
    result.request_id = {next_request.fetch_add(1)};
    result.target_scene_uuid = uuid;
    // Existing table only. Request admission never reads disk or hashes package data.
    bool enabled = false;
    const auto check = [&](const auto& table) { for (const auto& scene : table) if (scene.asset_uuid == uuid) enabled = scene.enabled; };
    if (p.context.packaged_manifest) check(p.context.packaged_manifest->scenes); else check(p.context.scenes);
    if (!enabled) {
        result.phase = SceneSwitchPhase::Failed; result.code = SceneSwitchCode::InvalidTarget;
        result.message = "Scene UUID is absent or disabled in this package";
        p.preparation_status = result; return result;
    }
    auto job = std::make_shared<ScenePreparationJob>();
    job->id = result.request_id; job->generation = p.preparation_generation;
    job->target = uuid; job->inputs = p.preparation_inputs; job->observer = p.preparation_observer;
    sentwin::core::ResourceWorkSpec spec;
    spec.kind = sentwin::core::ResourceWorkKind::ModelRead; // Shared CPU/IO read lane; no second scheduler.
    spec.project = sentwin::core::diagnostics::diagnostic_identity(p.context.project_uuid.c_str());
    spec.operation = p.session; spec.generation = job->generation; spec.task_id = job->id.value;
    spec.descriptor_bytes = sizeof(ScenePreparationJob) + job->target.capacity();
    sentwin::core::ResourceAdmissionError rejection;
    job->admission = p.preparation_admission->request(spec, &rejection);
    if (!job->admission) {
        result.phase = SceneSwitchPhase::Failed; result.code = SceneSwitchCode::AdmissionRejected;
        result.message = sentwin::core::resource_admission_error_name(rejection);
        p.preparation_status = result; return result;
    }
    job->diagnostics.queue(sentwin::core::diagnostics::TaskType::SceneValidate, {spec.project, p.session, 0, job->generation});
    result.phase = SceneSwitchPhase::Queued;
    p.preparation = job; p.preparation_status = result;
    try { std::thread(prepare_player_scene, job).detach(); }
    catch (const std::exception& error) {
        job->admission->cancel();
        job->diagnostics.finish(sentwin::core::diagnostics::TaskState::Failed, sentwin::core::diagnostics::TaskReason::DataOrIoError);
        p.preparation.reset();
        p.preparation_status.phase = SceneSwitchPhase::Failed;
        p.preparation_status.code = SceneSwitchCode::InternalError; p.preparation_status.message = error.what();
    }
    return scene_switch_status();
}
const std::string& PlayerSceneSession::active_scene_uuid() const noexcept { return impl_->active_scene_uuid; }
PlayerRuntimeIdentitySnapshot PlayerSceneSession::runtime_identity() const {
    const auto& p = *impl_; PlayerRuntimeIdentitySnapshot result;
    result.active_scene_uuid = p.active_scene_uuid; result.play = p.session; result.epoch = p.epoch;
    if (!p.active || !p.physics) return result;
    const auto& behavior = p.behaviors.identity(); const auto& physics = p.physics->scope(); const auto& ui = p.ui_session.scope();
    result.behavior_scene_uuid = behavior.scene_identity.value;
    result.physics_scene_uuid = physics.scene_identity.value;
    result.ui_scene_uuid = ui.scene_identity.value;
    result.physics_generation = p.physics->generation().value;
    result.consistent = p.scene->runtime_scene_uuid() == p.active_scene_uuid && behavior.scene_identity.value == p.active_scene_uuid &&
        physics.scene_identity.value == p.active_scene_uuid && ui.scene_identity.value == p.active_scene_uuid &&
        behavior.play_session_generation.value() == p.session && physics.play_session_generation.value() == p.session && ui.play_session_generation.value() == p.session &&
        behavior.runtime_epoch.value() == p.epoch && physics.runtime_epoch.value() == p.epoch && ui.runtime_epoch.value() == p.epoch;
    return result;
}
bool PlayerSceneSession::scene_switch_failed_after_commit() const noexcept { return impl_->failed_after_commit; }
void PlayerSceneSession::set_scene_commit_observer(SceneCommitObserver observer) { impl_->commit_observer = std::move(observer); }
void PlayerSceneSession::set_behavior_trace_observer(std::function<void(std::string_view)> observer) { impl_->behavior_trace_observer = std::move(observer); }
void PlayerSceneSession::advance_scene_switch_at_frame_boundary(const std::function<void()>& retire_renderer) {
    auto& p = *impl_;
    if (std::this_thread::get_id() != p.owner_thread || p.in_tick || p.committing || !p.active ||
        !sentwin::core::active_resource_commit_budget) return;
    pump_scene_preparation();
    const auto job = p.preparation;
    if (!job || !p.prepared_scene || !p.preparation_status.required_data_ready || job->stop.stop_requested()) return;
    const auto fail_before_exit = [&](std::string message) {
        p.preparation_status.phase = SceneSwitchPhase::Failed;
        p.preparation_status.code = SceneSwitchCode::CommitPreparationFailed;
        p.preparation_status.message = std::move(message);
        clear_candidate_readiness(p.preparation_status);
        p.prepared_scene.reset();
        job->diagnostics.finish(sentwin::core::diagnostics::TaskState::Failed, sentwin::core::diagnostics::TaskReason::DataOrIoError);
        job->admission->release_retained(); p.preparation.reset();
    };
    const auto check_inputs = [&] {
        for (const auto& [path, stamp] : p.prepared_scene->checked_inputs)
            if (!fs::is_regular_file(path) || fs::file_size(path) != stamp.first || fs::last_write_time(path) != stamp.second)
                throw std::runtime_error("Prepared package input changed before commit: " + sentwin::core::path_to_utf8(path));
    };
    if (!p.prepared_scene->staged_scene) {
        sentwin::core::CommitStep build(sentwin::core::CommitLane::Model, sentwin::core::CommitReason::SceneCandidate);
        if (!build) return;
        const auto started = std::chrono::steady_clock::now();
        try {
            if (p.commit_observer) p.commit_observer(SceneCommitCheckpoint::BeforeCandidateBuild);
            if (!p.prepared_scene || p.preparation != job || job->stop.stop_requested()) return;
            check_inputs();
            auto candidate = std::make_unique<Scene>();
            candidate->set_project_context(p.project);
            std::string error;
            if (!candidate->asset_manager().install_runtime_registry_snapshot(p.project, p.preparation_inputs->registries, &error))
                throw std::runtime_error(error);
            if (!candidate->load_from_document(p.prepared_scene->document, job->target + ".scene"))
                throw std::runtime_error("Cannot construct prepared Scene candidate");
            sentwin::scene::SceneAuthoringSnapshot captured;
            const auto checked = sentwin::scene::capture_authoring_snapshot(*candidate, captured);
            if (!checked.success() || captured.game_objects.size() != p.prepared_scene->snapshot.game_objects.size())
                throw std::runtime_error("Candidate persistent state is incomplete: " + checked.diagnostic);
            for (const auto& expected : p.prepared_scene->snapshot.game_objects) {
                const auto* loaded = candidate->game_object(expected.id);
                if (!loaded || loaded->component_count() != expected.components.size())
                    throw std::runtime_error("Candidate loader did not preserve all components: " + expected.id.value());
            }
            p.prepared_scene->staged_scene = std::move(candidate);
            p.preparation_status.candidate_build_milliseconds = std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count();
        } catch (const std::exception& error) { fail_before_exit(error.what()); }
          catch (...) { fail_before_exit("Unknown candidate construction failure"); }
        // Preserve a cancellable frame after successful candidate construction.
        return;
    }
    sentwin::core::CommitStep commit(sentwin::core::CommitLane::Model, sentwin::core::CommitReason::SceneSwitch);
    if (!commit) return;
    try {
        check_inputs();
        if (p.commit_observer) p.commit_observer(SceneCommitCheckpoint::BeforeExit);
    }
    catch (const std::exception& error) { fail_before_exit(error.what()); return; }
    catch (...) { fail_before_exit("Unknown pre-commit failure"); return; }
    if (!p.prepared_scene || p.preparation != job || job->stop.stop_requested()) return;
    // POINT OF NO RETURN. Cancellation is now rejected, and exit callbacks
    // are never replayed or pretended undone. No Runtime callback is on the stack.
    p.committing = true; p.preparation_status.irreversible = true;
    p.preparation_status.phase = SceneSwitchPhase::Committing;
    job->diagnostics.begin_commit();
    const auto started = std::chrono::steady_clock::now();
    auto* input_host = p.host_input;
    const auto target = job->target;
    const auto fail_after_exit = [&](std::string message) {
        stop_scene_runtime();
        p.scene->clear();
        p.dotnet.shutdown();
        p.active_scene_uuid.clear(); p.failed_after_commit = true;
        p.preparation_status.phase = SceneSwitchPhase::FailedAfterCommit;
        p.preparation_status.code = SceneSwitchCode::InitializationFailed;
        clear_candidate_readiness(p.preparation_status);
        p.preparation_status.message = std::move(message);
        p.preparation_status.commit_milliseconds = std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count();
        job->diagnostics.finish(sentwin::core::diagnostics::TaskState::Failed, sentwin::core::diagnostics::TaskReason::DataOrIoError);
    };
    try {
        stop_scene_runtime();
        // Drop renderer borrows while A's CPU publication is still alive. The
        // renderer keeps other frame slots' Fence/resource leases and all caches.
        if (retire_renderer) retire_renderer();
        if (p.commit_observer) p.commit_observer(SceneCommitCheckpoint::AfterExit);
        p.scene->replace_runtime_publication(*p.prepared_scene->staged_scene);
        p.active_scene_uuid = target;
        p.scene->set_runtime_scene_uuid(target);
        if (p.commit_observer) p.commit_observer(SceneCommitCheckpoint::AfterPublication);
        p.host_input = input_host;
        p.input_router().suppress_held_controls(p.last_device);
        const auto initialized = start();
        if (!initialized.success()) throw std::runtime_error(initialized.message);
        if (p.commit_observer) p.commit_observer(SceneCommitCheckpoint::AfterRuntimeStart);
        p.committed_at = std::chrono::steady_clock::now();
        p.preparation_status.phase = SceneSwitchPhase::Committed;
        p.preparation_status.code = SceneSwitchCode::Committed;
        p.preparation_status.message.clear();
        p.preparation_status.commit_milliseconds = std::chrono::duration<double,std::milli>(p.committed_at-started).count();
        p.preparation_status.first_valid_frame_milliseconds = -1;
        job->diagnostics.finish(sentwin::core::diagnostics::TaskState::Completed);
    } catch (const std::exception& error) { fail_after_exit(error.what()); }
      catch (...) { fail_after_exit("Unknown failure after irreversible Scene exit"); }
    p.committing = false;
    ++p.preparation_generation;
    p.prepared_scene.reset(); job->admission->release_retained(); p.preparation.reset();
    p.preparation_status.commit_milliseconds = std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count();
    if (p.preparation_status.phase == SceneSwitchPhase::Committed) {
        p.committed_at = std::chrono::steady_clock::now();
        p.last_commit = p.preparation_status; p.awaiting_first_presentation = true;
    } else p.awaiting_first_presentation = false;
    if (p.preparation_status.phase == SceneSwitchPhase::Committed)
        SENTWIN_INFO("SCENE_SWITCH_COMMIT Request={} Scene={} Play={} Epoch={} CommitMs={} CandidateBuildMs={} StreamingPending={}",
            job->id.value,p.active_scene_uuid,p.session,p.epoch,p.preparation_status.commit_milliseconds,p.preparation_status.candidate_build_milliseconds,p.preparation_status.streaming_resources_pending);
    else SENTWIN_ERROR("SCENE_SWITCH_FATAL Request={} Target={} CommitMs={} Error={}",job->id.value,target,p.preparation_status.commit_milliseconds,p.preparation_status.message);
}
void PlayerSceneSession::notify_scene_frame_presented(std::uint64_t scene_scope) {
    auto& p = *impl_;
    if (!p.active || !p.scene || p.scene->runtime_scene_scope() != scene_scope || !p.awaiting_first_presentation) return;
    p.awaiting_first_presentation = false;
    p.last_commit.first_valid_frame_milliseconds = std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-p.committed_at).count();
    if (p.preparation_status.request_id == p.last_commit.request_id)
        p.preparation_status.first_valid_frame_milliseconds = p.last_commit.first_valid_frame_milliseconds;
    SENTWIN_INFO("SCENE_SWITCH_FIRST_FRAME Request={} Scene={} Play={} Epoch={} CommitMs={} FirstValidFrameAfterCommitMs={} StreamingPending={}",
        p.last_commit.request_id.value,p.active_scene_uuid,p.session,p.epoch,p.last_commit.commit_milliseconds,
        p.last_commit.first_valid_frame_milliseconds,p.last_commit.streaming_resources_pending);
}
fs::path player_user_data_root(const PlayerRuntimeContext& context) {
    std::string identity = context.scene_mode ? context.project_uuid : "ClearOnly";
    if (identity.empty() || identity.size() > 128 || identity.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") != std::string::npos)
        throw std::runtime_error("ProjectUuid is unsafe for a user-data directory");
    PWSTR directory = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &directory)))
        throw std::runtime_error("Cannot resolve Windows LocalAppData");
    const fs::path base(directory);
    CoTaskMemFree(directory);
    const auto result = base / "SenTwinPlayer" / identity;
    if (inside(context.content_root, result) || inside(result, context.content_root))
        throw std::runtime_error("User data directory overlaps the Player installation");
    return result;
}
PlayerStartupResult resolve_player_scene_path(const PlayerRuntimeContext& context,
    std::string_view scene_uuid, fs::path& output) {
    if (!context.scene_mode) return {PlayerStartupStatus::InvalidManifest, "Scene mode is required"};
    try {
        const auto registries = load_package_registry(context);
        return resolve_scene_path(context, registries, scene_uuid, output);
    } catch (const std::exception& error) {
        return {PlayerStartupStatus::InvalidAssetIndex, error.what()};
    }
}
PlayerStartupResult PlayerSceneSession::load(const PlayerRuntimeContext& context, const fs::path& user_root) {
    if (impl_->scene) return {PlayerStartupStatus::InternalError, "Scene session is already loaded"};
    auto status = PlayerStartupStatus::InvalidAssetIndex;
    try {
        if (!context.scene_mode) return {PlayerStartupStatus::InvalidManifest, "Scene mode is required"};
        if (!user_root.is_absolute() || inside(context.content_root, user_root) || inside(user_root, context.content_root))
            return {PlayerStartupStatus::UserDataUnavailable, "User data must be outside the package"};
        auto registries = load_package_registry(context);
        fs::path scene_path;
        auto resolved = resolve_scene_path(context, registries, context.startup_scene_uuid, scene_path);
        if (!resolved.success()) {
            if (resolved.status == PlayerStartupStatus::SceneUnavailable)
                resolved.status = PlayerStartupStatus::StartupSceneMissing;
            return resolved;
        }
        status = PlayerStartupStatus::InvalidScene;
        auto document = read_json(scene_path);
        validate_scene_document(document);
        PackagedModelReferences generated(context, registries);
        std::map<std::string, scene::PrefabData> variant_templates;
        for (const auto& object : document.at("game_objects")) {
            assets::visit_asset_document_references(object, [](const auto&, AssetType) {},
                [&](const scene::EmbeddedModelMesh& binding) { generated.validate(binding); });
            generated.validate_animation(object);
            validate_prefab_template_baseline(object, [&](const std::string& uuid) -> const scene::PrefabData* {
                if (const auto saved = variant_templates.find(uuid); saved != variant_templates.end()) return &saved->second;
                const auto* row = registries.assets.find_by_uuid(uuid);
                if (!row || row->missing || row->type != AssetType::Prefab) return nullptr;
                const auto file = package_path(context.data_root, core::path_to_utf8(row->relative_path));
                const auto document = read_json(file);
                scene::PrefabData effective;
                std::string diagnostic;
                if (assets::is_model_prefab_variant_document(document)) {
                    const auto variant = assets::read_model_prefab_variant(document);
                    if (variant.asset.uuid != uuid ||
                        !assets::resolve_model_prefab_variant(variant, registries.dependencies,
                            context.data_root / "Artifacts", effective, &diagnostic))
                        throw std::runtime_error("Invalid packaged Prefab Variant: " + diagnostic);
                } else if (!assets::PrefabAssetSerializer::deserialize_from_utf8(document.dump(), effective, &diagnostic) ||
                    effective.asset_uuid.uuid != uuid || effective.nested_models.empty()) {
                    throw std::runtime_error("Invalid packaged outer Prefab: " + diagnostic);
                }
                return &variant_templates.emplace(uuid, std::move(effective)).first->second;
            });
        }
        auto project = make_player_data_context(context, user_root);
        std::string error;
        if (!project.valid(&error)) throw std::runtime_error(error);
        auto candidate = std::make_unique<Scene>();
        candidate->set_project_context(project);
        auto preparation_inputs = std::make_shared<ScenePreparationInputs>();
        preparation_inputs->context = context;
        preparation_inputs->readonly_project = project;
        preparation_inputs->registries = registries;
        if (!candidate->asset_manager().install_runtime_registry_snapshot(project, std::move(registries), &error))
            throw std::runtime_error(error);
        if (!candidate->load_from_document(document, scene_path)) throw std::runtime_error("Scene loading failed");
        sentwin::scene::SceneAuthoringSnapshot snapshot;
        auto capture = sentwin::scene::capture_authoring_snapshot(*candidate, snapshot);
        if (!capture.success()) throw std::runtime_error(capture.diagnostic);
        if (snapshot.game_objects.size() != document.at("game_objects").size())
            throw std::runtime_error("Scene loader did not preserve the complete packaged object table");
        for (const auto& saved : document.at("game_objects")) {
            const auto id = GameObjectId::from_string(saved.at("id").get<std::string>());
            const auto found = std::find_if(snapshot.game_objects.begin(), snapshot.game_objects.end(),
                [&](const auto& object) { return object.id == id; });
            if (found == snapshot.game_objects.end() || found->components.size() != saved.at("components").size())
                throw std::runtime_error("Scene loader rejected one or more packaged components");
        }
        const auto valid = sentwin::scene::validate_authoring_snapshot(snapshot);
        if (!valid.success()) throw std::runtime_error(valid.diagnostic);
        impl_->preparation_inputs = std::move(preparation_inputs);
        impl_->active_scene_uuid = context.startup_scene_uuid;
        impl_->failed_after_commit = false;
        impl_->preparation_status = {};
        impl_->last_commit = {}; impl_->awaiting_first_presentation = false;
        impl_->context = context;
        impl_->project = project;
        candidate->set_runtime_scene_uuid(impl_->active_scene_uuid);
        impl_->scene = std::move(candidate);
        return {};
    } catch (const std::exception& error) { return {status, error.what()}; }
}
sentwin::core::ProjectContext make_player_data_context(const PlayerRuntimeContext& context, const fs::path& user_root) {
    if (!context.scene_mode || !context.data_root.is_absolute() || !user_root.is_absolute() ||
        inside(context.content_root, user_root) || inside(user_root, context.content_root))
        throw std::runtime_error("Player data/user context is invalid or overlaps the installation");
    sentwin::core::ProjectContext project;
    project.runtime_read_only = true;
    project.project_uuid = context.project_uuid; project.project_name = context.product_name;
    project.project_root = context.data_root; project.assets_root = context.data_root;
    project.project_file = context.data_root / "AssetIndex.json";
    project.packaged_artifact_root = context.data_root / "Artifacts";
    project.logs_root = user_root / "Logs"; project.temp_root = user_root / "Temp";
    std::string error;
    if (!project.valid(&error)) throw std::runtime_error(error);
    return project;
}
PlayerStartupResult PlayerSceneSession::start() {
    auto& p = *impl_;
    if (p.active) return {};
    if (p.failed_after_commit) return {PlayerStartupStatus::InternalError, "Player stopped after irreversible Scene switch failure"};
    if (!p.scene) return {PlayerStartupStatus::InvalidScene, "No Startup Scene loaded"};
    try {
        static std::atomic<std::uint64_t> next_session{1};
        p.session = next_session.fetch_add(1);
        p.contacts_received = 0;
        p.scene->begin_play_runtime(++p.epoch, p.session);
        p.active = true;
        // A reused window host must not retain the previous package's bindings.
        p.action_runtime() = sentwin::input::InputActionRuntime{};
        if (!p.context.input_asset_uuid.empty()) {
            const auto* entry = p.scene->asset_manager().asset_registry().find_by_uuid(p.context.input_asset_uuid);
            if (!entry || entry->type != AssetType::InputAction || entry->missing) throw std::runtime_error("Input Action UUID missing");
            sentwin::input::InputActionAsset asset;
            const auto result = InputActionAssetSerializer::load(p.project, package_path(p.context.data_root, sentwin::core::path_to_utf8(entry->relative_path)), asset);
            std::string error;
            if (!result.success() || !p.action_runtime().set_asset(asset, {}, &error)) throw std::runtime_error("Cannot load Input Actions: " + error);
        }
        p.keyboard_events.configure(p.action_runtime(), 1);
        // Publish a valid empty/current input before Awake, including headless tests.
        sentwin::input::build_input_action_snapshot_into(p.input, p.context.project_uuid, p.session, p.input_router().input_generation(), 1, 1, p.action_runtime(), false);
        sentwin::physics::PhysicsWorldScope scope{p.context.project_uuid, {p.active_scene_uuid}, PlaySessionGeneration{p.session}, RuntimeEpoch{p.epoch}};
        p.physics = std::make_unique<sentwin::physics::PhysicsRuntimeSession>(scope);
        if (!p.physics->initialize().success() || !p.physics_bridge.reconcile(*p.scene, *p.physics).success()) throw std::runtime_error("Player Physics initialization failed");
        bool needs_scripts = false;
        for (const auto& object : p.scene->game_objects()) if (object->component<sentwin::scene::ScriptComponent>()) needs_scripts = true;
        RuntimeScriptBinding binding;
        if (needs_scripts || !p.context.dotnet_runtime_version.empty()) {
            if (p.context.dotnet_runtime_version.empty()) throw std::runtime_error("Scene has scripts but no packaged ScriptRuntime");
            RuntimeResourcePaths paths;
            paths.installation_root = p.context.content_root;
            paths.dotnet_root = p.context.data_root / "DotNet";
            paths.hostfxr_path = package_path(p.context.data_root, "DotNet/host/fxr/" + p.context.dotnet_runtime_version + "/hostfxr.dll");
            paths.managed_assemblies_root = p.context.data_root / "Managed";
            paths.script_host_assembly = package_path(p.context.data_root, "Managed/SenTwin.ScriptHost.dll");
            paths.script_host_runtime_config = package_path(p.context.data_root, "Managed/SenTwin.ScriptHost.runtimeconfig.json");
            const auto host = p.dotnet.initialize(paths);
            if (!host.success()) throw std::runtime_error(host.diagnostic);
            ScriptCompilationSnapshot assembly;
            assembly.project_uuid = p.context.project_uuid; assembly.project_generation = 1;
            assembly.compile_generation = p.context.script_generation;
            assembly.assembly_path = package_path(p.context.data_root, p.context.script_assembly_path);
            assembly.manifest_path = package_path(p.context.data_root, p.context.script_manifest_path);
            assembly.available = true;
            if (!fs::is_regular_file(assembly.assembly_path) || !fs::is_regular_file(assembly.manifest_path)) throw std::runtime_error("Published Script Assembly/Manifest missing");
            p.catalog = std::make_unique<PublishedScriptAssemblyCatalog>(assembly);
            p.scripts = std::make_unique<CSharpScriptRuntime>(p.context.project_uuid, *p.catalog, p.dotnet.create_script_host());
            binding = {p.scripts.get(), p.context.script_generation};
        }
        ui::UiScope ui_scope;
        ui_scope.project_uuid = p.context.project_uuid; ui_scope.scene_identity = {p.active_scene_uuid};
        // Existing UI identity contract first establishes the loaded document
        // baseline. This creates no Editor Scene or editing services.
        ui_scope.authoring_generation = AuthoringScopeGeneration{1};
        const auto baseline = p.ui_session.begin_authoring(ui_scope);
        if (!baseline.success()) throw std::runtime_error(std::string(baseline.diagnostic));
        ui_scope.play_session_generation = PlaySessionGeneration{p.session}; ui_scope.runtime_epoch = RuntimeEpoch{p.epoch};
        if (!p.ui_session.begin_play(ui_scope).success()) throw std::runtime_error("Runtime UI session failed");
        register_builtin_runtime_behaviors(p.registry);
        register_builtin_validation_behaviors(p.registry);
        p.behaviors.set_input_provider(&p);
        sentwin::physics::PhysicsScriptAccess access(*p.scene, *p.physics);
        p.behaviors.set_physics_provider(&access);
        SceneCameraQuery camera_query(*p.scene,{p.context.project_uuid,{p.active_scene_uuid},
            PlaySessionGeneration{p.session},RuntimeEpoch{p.epoch}},p.camera_extent,p.camera_ready);
        p.behaviors.set_camera_query(&camera_query);
        struct ClearProvider { RuntimeBehaviorWorld& world; ~ClearProvider() { world.set_physics_provider(nullptr); world.set_camera_query(nullptr); } } clear{p.behaviors};
        auto result = p.behaviors.initialize(*p.scene, p.registry,
            {p.context.project_uuid, {p.active_scene_uuid}, PlaySessionGeneration{p.session}, RuntimeEpoch{p.epoch}}, p,
            [&p](std::string_view trace) {
                SENTWIN_TRACE("PlayerBehavior: {}", trace);
                if (p.behavior_trace_observer) try { p.behavior_trace_observer(trace); } catch (...) { SENTWIN_WARN("Player trace observer failed"); }
            }, binding);
        p.behaviors.set_physics_provider(nullptr);
        if (!result.success()) throw std::runtime_error(result.diagnostic);
        return {};
    } catch (const std::exception& error) {
        if (p.committing) { stop_scene_runtime(); if (p.scene) p.scene->clear(); }
        else shutdown();
        return {PlayerStartupStatus::InternalError, error.what()};
    } catch (...) {
        if (p.committing) { stop_scene_runtime(); if (p.scene) p.scene->clear(); } else shutdown();
        return {PlayerStartupStatus::InternalError, "Unknown Player initialization failure"};
    }
}
PlayerStartupResult PlayerSceneSession::start(sentwin::input::InputSystem& input) {
    if (impl_->active && impl_->host_input != &input)
        return {PlayerStartupStatus::InternalError, "Cannot replace a running Player input host"};
    impl_->host_input = &input;
    auto result = start();
    if (!result.success() && !impl_->active) impl_->host_input = nullptr;
    return result;
}
bool PlayerSceneSession::pause_runtime() noexcept {
    impl_->input_fields.blur();
    if (impl_->host_input && impl_->host_input->text_editing_platform())
        impl_->host_input->text_editing_platform()->set_text_input_session(0);
    if (impl_->scene) impl_->scene->blur_runtime_ui_input_fields();
    if (!impl_->active) return false;
    if (impl_->paused) return true;
    impl_->paused = true; impl_->step_pending = false; impl_->clock.reset(); return true;
}
bool PlayerSceneSession::resume_runtime() noexcept {
    if (!impl_->active) return false;
    if (!impl_->paused) return true;
    impl_->paused = false; impl_->step_pending = false; impl_->clock.reset(); return true;
}
bool PlayerSceneSession::step_runtime() noexcept {
    if (!impl_->active || !impl_->paused || impl_->step_pending) return false;
    impl_->step_pending = true; return true;
}
void PlayerSceneSession::publish_camera_output(unsigned width,unsigned height,bool ready) noexcept {
    impl_->camera_extent={float(width),float(height)}; impl_->camera_ready=ready;
}
void PlayerSceneSession::tick(const sentwin::input::InputDeviceState& device, float delta, unsigned width, unsigned height) {
    auto& p = *impl_;
    if (!p.active) return;
    if (p.in_tick) throw std::runtime_error("Recursive Player Tick");
    p.in_tick = true;
    struct TickGuard { bool& flag; ~TickGuard() { flag = false; } } tick_guard{p.in_tick};
    p.last_device = device;
    sentwin::input::PlayerInputRoutingContext routing;
    routing.runtime_active = true; routing.session_generation = p.session; routing.viewport_size_valid = width && height;
    routing.paused = p.paused; routing.stepping = p.step_pending;
    routing.pointer_position_pixels = device.mouse_game_view_position();
    if (p.host_input) p.host_input->publish_device_snapshot(device);
    const auto& routed = p.host_input ? p.host_input->route_player_input(routing) : p.router.route_player_frame(device, routing);
    const bool ui_active = routed.ui_pointer_allowed && width && height && (!p.paused || p.step_pending);
    const ui::UiVec2 game_size{float(width), float(height)};
    const ui::UIPointerScope ui_scope{p.context.project_uuid, p.active_scene_uuid,
        p.scene->lifetime_generation(), p.session, routed.input_generation,p.epoch};
    p.ui_cache.prepare(*p.scene,ui_scope,game_size);
    std::vector<ui::UIPointerEvent> pending_ui_events;
    std::vector<ui::UIKeyboardCandidate> button_candidates;
    std::vector<ui::UIDrawCommand> input_field_commands;
    bool consume_left = false;
    if (ui_active) {
        const CameraQueryScope scope{p.context.project_uuid,{p.active_scene_uuid},PlaySessionGeneration{p.session},RuntimeEpoch{p.epoch}};
        SceneCameraQuery camera_query(*p.scene,scope,p.camera_extent,p.camera_ready&&p.camera_extent==glm::vec2(width,height));
        const auto camera=camera_query.read(scope);const auto mouse=routed.runtime.mouse_game_view_position();
        p.ui_cache.project(*p.scene,camera?&*camera.value:nullptr,p.physics.get(),&p.physics_bridge,{mouse.x,mouse.y});
        input_field_commands=p.ui_cache.commands();button_candidates=p.ui_cache.buttons();
        const auto& projected=p.ui_cache.pointer();
        auto pointer = p.pointer_events.evaluate_resolved(ui_scope,projected.targets,projected.resolved,game_size,routed);
        pending_ui_events = std::move(pointer.events);
        consume_left = pointer.consume_left_button;
    } else { p.pointer_events.reset(); p.keyboard_events.reset(); }
    auto text_frame = routed;
    text_frame.ui_pointer_allowed &= !p.paused;
    auto fields = p.input_fields.evaluate(ui_scope, p.ui_cache.fields(),
        input_field_commands, game_size, text_frame, p.scene->runtime_ui_text_geometry(),
        p.host_input ? p.host_input->text_editing_platform() : nullptr,
        std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(),&p.ui_cache.pointer());
    ui::append_input_field_events(fields.events,pending_ui_events);
    p.scene->set_runtime_ui_input_fields(std::move(fields.presentation));
    p.scene->set_runtime_ui_text_events(std::move(fields.events));
    auto gameplay = consume_left || fields.consume_left ?
        routed.runtime.without_mouse_button(sentwin::input::SenTwinMouseButton::Left) : routed.runtime;
    if (fields.consume_keyboard) gameplay = gameplay.neutralized_keyboard();
    if (!p.paused || p.step_pending) p.action_runtime().evaluate(gameplay);
    sentwin::input::build_input_action_snapshot_into(p.input, p.context.project_uuid, p.session, routed.input_generation, ++p.frame, 1, p.action_runtime(), routed.runtime_allowed);
    const auto publish_pointer = [&] {
        const auto mouse = device.mouse_game_view_position();
        p.input.pointer_screen_extent={float(width),float(height)};
        p.input.pointer_screen_position=mouse;
        p.input.pointer_screen_valid=p.camera_ready && width>0 && height>0 &&
            p.camera_extent.x==width && p.camera_extent.y==height &&
            std::isfinite(mouse.x) && std::isfinite(mouse.y) && mouse.x>=0 && mouse.y>=0 && mouse.x<=width && mouse.y<=height;
    };
    publish_pointer();
    const auto keyboard = p.keyboard_events.evaluate(ui_scope, button_candidates, p.input, ui_active && !fields.consume_keyboard);
    if (keyboard.clicked.valid() && !std::any_of(pending_ui_events.begin(), pending_ui_events.end(),
        [&](const auto& event) { return event.type == ui::UIPointerEventType::Click && event.target == keyboard.clicked; }))
        pending_ui_events.push_back({ui::UIPointerEventType::Click, keyboard.clicked, keyboard.click_pixel, p.frame});
    if (keyboard.consume_submit || keyboard.consume_navigate)
        for (auto& action : p.input.actions)
            if ((keyboard.consume_submit && action.action_uuid_hash == p.keyboard_events.submit_action_hash()) ||
                (keyboard.consume_navigate && action.action_uuid_hash == p.keyboard_events.navigate_action_hash())) {
                action.flags = 0; action.value_x = action.value_y = 0;
            }
    std::vector<ui::UiButtonPresentation> button_visuals;
    for (const auto& id : p.ui_cache.button_ids()) {
        const auto* object=p.scene->game_object(id);
        if (!object) continue;
        const auto* button = object->component<UIButtonComponent>();
        if (!button) continue;
        button_visuals.push_back({object->id(), ui::resolve_button_visual_state(object->id(),
            button->data().enabled && button->data().interactable && p.scene->game_object_active_in_hierarchy(object->id()),
            p.pointer_events.pressed_target(), p.pointer_events.hovered_target(), keyboard.pressed, keyboard.selected)});
    }
    p.scene->set_runtime_ui_button_presentation(std::move(button_visuals));
    if (p.paused && !p.step_pending) return;
    const bool fresh_input = p.input_router().consume_runtime_frame(p.session).has_value();
    if (!fresh_input)
        for (auto& action : p.input.actions) action.flags &= static_cast<std::uint8_t>(sentwin::input::InputActionSnapshotFlag::Pressed);
    const bool stepping = p.step_pending;
    p.step_pending = false;
    delta = stepping ? p.clock.fixed_delta() : (std::isfinite(delta) && delta > 0 ? delta : 0);
    const auto play = PlaySessionGeneration{p.session}; const auto epoch = RuntimeEpoch{p.epoch};
    sentwin::physics::PhysicsScriptAccess access(*p.scene, *p.physics);
    p.behaviors.set_physics_provider(&access);
    SceneCameraQuery camera_query(*p.scene,{p.context.project_uuid,{p.active_scene_uuid},play,epoch},
        p.camera_extent,p.camera_ready);
    p.behaviors.set_camera_query(&camera_query);
    struct ClearProvider { RuntimeBehaviorWorld& world; ~ClearProvider() { world.set_physics_provider(nullptr); world.set_camera_query(nullptr); } } clear{p.behaviors};
    p.physics_bridge.restore_authoritative_render_pose(*p.scene);
    if (!p.behaviors.begin_frame(*p.scene, p.registry, play, epoch).success())
        throw std::runtime_error("Player Behavior frame scope expired");
    if (!pending_ui_events.empty()) p.behaviors.dispatch_ui_pointer_events(*p.scene, pending_ui_events);
    const auto steps = stepping ? p.clock.consume_step() : p.clock.consume_frame(delta);
    for (unsigned i = 0; i < steps; ++i) {
        if (i > 0) {
            for (auto& action : p.input.actions) action.flags &= static_cast<std::uint8_t>(sentwin::input::InputActionSnapshotFlag::Pressed);
            p.behaviors.refresh_runtime_input();
        }
        p.behaviors.fixed_update(play, epoch, p.clock.fixed_delta());
        if (!p.behaviors.commit_pending_mutations(*p.scene, p.registry).success())
            throw std::runtime_error("Player Runtime mutation commit failed");
        const auto physics_step = p.physics_bridge.advance_fixed_step(
            *p.scene, *p.physics, p.clock.fixed_delta());
        if (!physics_step.success()) {
            const char* phase = physics_step.phase == sentwin::physics::PhysicsSceneStepPhase::Reconcile
                ? "Scene sync" : physics_step.phase == sentwin::physics::PhysicsSceneStepPhase::Simulation
                    ? "fixed step" : "pose write-back";
            throw std::runtime_error(std::string("Player Physics ") + phase + " failed: " +
                physics_step.result.diagnostic);
        }
        auto contacts = p.physics->take_contact_events(p.physics->scope(), p.physics->generation());
        p.contacts_received += contacts.size();
        p.behaviors.dispatch_physics_events(*p.scene, contacts, p.physics->generation());
    }
    sentwin::input::build_input_action_snapshot_into(p.input, p.context.project_uuid, p.session,
        routed.input_generation, p.frame, 1, p.action_runtime(), routed.runtime_allowed);
    publish_pointer();
    if (keyboard.consume_submit || keyboard.consume_navigate)
        for (auto& action : p.input.actions)
            if ((keyboard.consume_submit && action.action_uuid_hash == p.keyboard_events.submit_action_hash()) ||
                (keyboard.consume_navigate && action.action_uuid_hash == p.keyboard_events.navigate_action_hash())) {
                action.flags = 0; action.value_x = action.value_y = 0;
            }
    if (!fresh_input)
        for (auto& action : p.input.actions) action.flags &= static_cast<std::uint8_t>(sentwin::input::InputActionSnapshotFlag::Pressed);
    p.behaviors.refresh_runtime_input();
    p.behaviors.update(play, epoch, delta);
    p.scene->update(delta);
    p.behaviors.late_update(play, epoch, delta);
    p.behaviors.end_frame(*p.scene, p.registry);
    p.physics_bridge.apply_render_interpolation(*p.scene,
        stepping ? 1.0f : static_cast<float>(p.clock.accumulator() / p.clock.fixed_delta()));
    p.dropped_time += p.clock.take_dropped_seconds();
    if (p.frame % 120 == 0) {
        // Aggregate only; never write per-callback or per-contact Console messages.
        SENTWIN_TRACE("PlayerRuntime session={} frame={} fixedSteps={} objects={} contacts={} droppedSeconds={}",
            p.session, p.frame, steps, p.scene->game_objects().size(), p.contacts_received, p.dropped_time);
        p.dropped_time = 0;
    }
    p.ui_cache.prepare(*p.scene,ui_scope,game_size);
}
void PlayerSceneSession::stop_runtime() noexcept {
    ++impl_->preparation_generation;
    if (impl_->preparation) {
        cancel_scene_switch(impl_->preparation_status.request_id);
        impl_->preparation.reset(); // Worker owns only its frozen inputs and mailbox; never this session.
    }
    impl_->prepared_scene.reset();
    stop_scene_runtime();
}
void PlayerSceneSession::stop_scene_runtime() noexcept {
    auto& p = *impl_;
    if (!p.active) return;
    p.active = false;
    p.behaviors.set_physics_provider(nullptr);
    if (p.scene) p.scene->begin_stop_runtime(++p.epoch);
    // Behaviors must release subscriptions/instances while Scene, VM and Physics live.
    if (p.scene && p.physics) {
        sentwin::physics::PhysicsScriptAccess access(*p.scene, *p.physics);
        p.behaviors.set_physics_provider(&access);
        p.behaviors.stop(*p.scene);
        p.behaviors.set_physics_provider(nullptr);
    } else if (p.scene) p.behaviors.stop(*p.scene);
    p.ui_session.invalidate(); p.ui_cache.invalidate();
    p.pointer_events.reset(); p.keyboard_events.reset();
    p.input_fields.reset();
    if (p.host_input && p.host_input->text_editing_platform()) p.host_input->text_editing_platform()->set_text_input_session(0);
    if (p.scene) p.scene->clear_runtime_ui_input_fields();
    if (p.scripts) { p.scripts->end_play(); p.scripts->shutdown(); p.scripts.reset(); }
    p.catalog.reset();
    if (!p.committing) p.dotnet.shutdown(); // CoreCLR/hostfxr is project-owned across Scene replacements.
    p.physics_bridge.clear();
    if (p.physics) { p.physics->shutdown(); p.physics.reset(); }
    p.input_router().invalidate_runtime(sentwin::input::RuntimeInputInvalidationReason::Stop);
    p.action_runtime().reset();
    if (p.host_input) p.host_input->release_runtime_capture();
    p.host_input = nullptr;
    p.camera_ready=false; p.camera_extent={};
    p.paused = p.step_pending = false; p.frame = 0; p.input = {}; p.clock.reset();
}
void PlayerSceneSession::shutdown() noexcept {
    stop_runtime();
    if (impl_->scene) { impl_->scene->cleanup(); impl_->scene.reset(); }
    impl_->preparation_inputs.reset();
    impl_->active_scene_uuid.clear();
}
std::size_t PlayerSceneSession::object_count() const noexcept { return impl_->scene ? impl_->scene->game_objects().size() : 0; }
bool PlayerSceneSession::running() const noexcept { return impl_->active; }
std::uint64_t PlayerSceneSession::completed_physics_steps() const noexcept { return impl_->physics ? impl_->physics->completed_steps() : 0; }
std::optional<Transform> PlayerSceneSession::local_transform(const GameObjectId& id) const {
    return impl_->scene ? impl_->read_local_transform(id) : std::nullopt;
}
std::uint64_t PlayerSceneSession::contact_event_count() const noexcept { return impl_->contacts_received; }
sentwin::runtime::RuntimeGameObjectCreateResult PlayerSceneSession::create_runtime_game_object(
    const sentwin::runtime::RuntimeGameObjectCreateRequest& request) {
    if (!impl_->active) return {RuntimeBehaviorResult::failed("Player is not running", RuntimeBehaviorStatus::InvalidContext), {}};
    return impl_->behaviors.create_runtime_game_object(request);
}
sentwin::runtime::RuntimeBehaviorResult PlayerSceneSession::submit_runtime_mutation(
    const sentwin::runtime::RuntimeMutationRequest& request) {
    if (!impl_->active) return RuntimeBehaviorResult::failed("Player is not running", RuntimeBehaviorStatus::InvalidContext);
    return impl_->behaviors.apply(request);
}
std::uint64_t PlayerSceneSession::play_session_generation() const noexcept { return impl_->active ? impl_->session : 0; }
std::uint64_t PlayerSceneSession::runtime_epoch() const noexcept { return impl_->active ? impl_->epoch : 0; }
Scene& PlayerSceneSession::render_scene() {
    if (!impl_->scene) throw std::runtime_error("Player Scene is not loaded");
    return *impl_->scene;
}
const sentwin::core::ProjectContext& PlayerSceneSession::data_context() const { return impl_->project; }
}
