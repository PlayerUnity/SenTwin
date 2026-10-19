#include "AssetManager.h"

#include "AssetUuid.h"
#include "MaterialAssetSerializer.h"
#include "prefab/PrefabAssetIdentity.h"
#include "input/InputActionAssetIdentity.h"
#include "registry/AssetRegistryScanner.h"
#include "registry/ArtifactRegistryScanner.h"
#include "../core/Log.h"
#include "../PrimitiveMeshFactory.h"
#include "../scene/MeshAsset.h"

#include <stdexcept>
#include <set>
#include <array>

namespace {

constexpr const char* kDefaultMaterialUuid = "material:default";
constexpr std::array kPrimitiveTypes{
    PrimitiveMeshType::Triangle, PrimitiveMeshType::Quad,
    PrimitiveMeshType::Cube, PrimitiveMeshType::Sphere,
    PrimitiveMeshType::Capsule, PrimitiveMeshType::Cylinder,
    PrimitiveMeshType::Plane};

std::filesystem::path relative_to_assets(
    const nexus::core::ProjectContext& context,
    const std::filesystem::path& path) {
    if (path.is_absolute())
        return path.lexically_relative(context.assets_root);
    const std::filesystem::path normalized = path.lexically_normal();
    auto iterator = normalized.begin();
    if (iterator != normalized.end() &&
        *iterator == context.assets_root.filename()) {
        std::filesystem::path relative;
        for (++iterator; iterator != normalized.end(); ++iterator)
            relative /= *iterator;
        return relative;
    }
    return normalized;
}

} // namespace

void AssetManager::init(const nexus::core::ProjectContext& project_context) {
    begin_init(project_context);
    initialize_asset_registry();
    initialize_artifact_registry();
}

void AssetManager::begin_init(
    const nexus::core::ProjectContext& project_context) {
    runtime_registry_read_only_ = false;
    project_context_ = project_context;
    default_material_asset();
}

bool AssetManager::install_runtime_registry_snapshot(
    const nexus::core::ProjectContext& project_context,
    nexus::assets::RuntimeAssetRegistrySnapshot snapshot,
    std::string* error) {
    auto fail = [&](const std::string& message) { if (error) *error = message; return false; };
    std::string context_error;
    if (!project_context.valid(&context_error) || snapshot.project_uuid != project_context.project_uuid)
        return fail("Runtime Asset registry belongs to another/invalid Project. " + context_error);
    if (!project_context_.project_root.empty())
        return fail("Runtime Asset snapshot must be installed on a cold AssetManager.");
    const auto valid_path = [](const std::filesystem::path& path) {
        if (path.empty() || path.is_absolute() || path.has_root_name()) return false;
        const auto normalized = path.lexically_normal();
        return normalized != "." && *normalized.begin() != "..";
    };
    for (const auto* registry : {&snapshot.assets, &snapshot.artifacts})
        for (const auto& entry : registry->entries())
            if (!valid_path(entry.relative_path)) return fail("Runtime Asset path escapes its package root.");
    for (const auto& [uuid, entry] : snapshot.dependencies.entries())
        if (!valid_path(entry.relative_path)) return fail("Runtime Artifact dependency path escapes its package root.");
    project_context_ = project_context;
    asset_registry_ = std::move(snapshot.assets);
    runtime_registry_read_only_ = true;
    artifact_registry_ = std::move(snapshot.artifacts);
    persistent_artifact_registry_ = std::move(snapshot.dependencies);
    default_material_asset();
    artifact_registry_generation_.fetch_add(1);
    // Read only already-indexed source materials; no scan/import or registry
    // write. Artifact payloads remain demand-loaded by existing CPU readers.
    load_registered_material_assets(project_context_.assets_root);
    return true;
}

void AssetManager::initialize_asset_registry() {
    std::shared_ptr<MaterialAsset> default_asset = default_material_asset();
    material_assets_.clear();
    material_assets_[default_asset->handle.uuid] = std::move(default_asset);
    refresh_asset_registry(project_context_.assets_root);
    load_registered_material_assets(project_context_.assets_root);
}

void AssetManager::initialize_artifact_registry() {
    refresh_artifact_registry(project_context_.artifact_root(), true);
}

void AssetManager::cleanup() {
    primitive_meshes_.clear();
    material_assets_.clear();
    asset_registry_.clear();
    artifact_registry_.clear();
    persistent_artifact_registry_ = {};
    cpu_asset_cache_.clear();
    last_asset_registry_changes_.clear();
}

std::shared_ptr<MeshAsset> AssetManager::get_or_create_primitive_mesh(PrimitiveMeshType type) {
    auto found = primitive_meshes_.find(type);
    if (found != primitive_meshes_.end()) {
        return found->second;
    }

    auto mesh = std::make_shared<MeshAsset>(
        primitive_mesh_id(type),
        primitive_mesh_name(type),
        type);
    primitive_meshes_[type] = mesh;
    NEXUS_INFO("MeshAsset created: {}", mesh->name());
    return mesh;
}

std::shared_ptr<MeshAsset> AssetManager::mesh_asset(const std::string& id) {
    for (PrimitiveMeshType type : kPrimitiveTypes) {
        if (primitive_mesh_id(type) == id) {
            return get_or_create_primitive_mesh(type);
        }
    }

    NEXUS_WARN("MeshAsset not found: {}", id);
    return nullptr;
}

bool AssetManager::is_builtin_primitive_mesh_id(
    const std::string& id) const {
    for (PrimitiveMeshType type : kPrimitiveTypes)
        if (primitive_mesh_id(type) == id) return true;
    return false;
}

std::shared_ptr<MaterialAsset> AssetManager::create_material_asset(
    const std::string& name,
    const Material& material) {
    const std::string id = generate_asset_uuid();

    auto asset = std::make_shared<MaterialAsset>();
    asset->handle.uuid = id;
    asset->name = name;
    asset->material = material;

    material_assets_[id] = asset;
    NEXUS_INFO("MaterialAsset created: {}", asset->name);
    return asset;
}

std::shared_ptr<MaterialAsset> AssetManager::register_material_asset(
    const MaterialAsset& asset) {
    if (asset.handle.uuid.empty()) {
        NEXUS_ERROR("Cannot register MaterialAsset with an empty uuid");
        return nullptr;
    }
    if (asset.handle.uuid == kDefaultMaterialUuid) {
        NEXUS_WARN("Material uuid '{}' is reserved for the built-in Default Material",
            kDefaultMaterialUuid);
        return default_material_asset();
    }

    auto found = material_assets_.find(asset.handle.uuid);
    if (found != material_assets_.end() && found->second) {
        *found->second = asset;
        return found->second;
    }

    auto registered_asset = std::make_shared<MaterialAsset>(asset);
    material_assets_[asset.handle.uuid] = registered_asset;
    return registered_asset;
}

std::shared_ptr<MaterialAsset> AssetManager::material_asset(const std::string& id) {
    auto found = material_assets_.find(id);
    if (found != material_assets_.end()) {
        return found->second;
    }

    reload_material_assets();
    found = material_assets_.find(id);
    if (found != material_assets_.end()) {
        return found->second;
    }

    NEXUS_WARN("MaterialAsset not found: {}", id);
    return nullptr;
}

std::shared_ptr<MaterialAsset> AssetManager::loaded_material_asset(
    const std::string& id) const {
    const auto found = material_assets_.find(id);
    return found == material_assets_.end() ? nullptr : found->second;
}

std::shared_ptr<MaterialAsset> AssetManager::default_material_asset() {
    auto found = material_assets_.find(kDefaultMaterialUuid);
    if (found != material_assets_.end() && found->second) {
        return found->second;
    }

    auto asset = std::make_shared<MaterialAsset>();
    asset->handle.uuid = kDefaultMaterialUuid;
    asset->name = "Default Material";
    asset->material = Material{};
    material_assets_[asset->handle.uuid] = asset;
    return asset;
}

void AssetManager::reload_material_assets(bool refresh_registries) {
    std::shared_ptr<MaterialAsset> default_asset = default_material_asset();
    material_assets_.clear();
    material_assets_[default_asset->handle.uuid] = std::move(default_asset);
    const std::filesystem::path asset_root = project_context_.assets_root;
    if (refresh_registries || artifact_registry_generation_.load() == 0) {
        refresh_asset_registry(asset_root);
        refresh_artifact_registry(project_context_.artifact_root());
    }
    load_registered_material_assets(asset_root);
}

const nexus::assets::AssetRegistry& AssetManager::asset_registry() const {
    return asset_registry_;
}

const nexus::assets::AssetRegistry& AssetManager::artifact_registry() const {
    return artifact_registry_;
}

const nexus::assets::PersistentArtifactRegistry&
AssetManager::persistent_artifact_registry() const {
    return persistent_artifact_registry_;
}

const std::vector<nexus::assets::AssetRegistryChange>&
AssetManager::last_asset_registry_changes() const {
    return last_asset_registry_changes_;
}

const std::vector<nexus::assets::AssetRegistryChange>&
AssetManager::last_artifact_registry_changes() const {
    return last_artifact_registry_changes_;
}

std::shared_ptr<nexus::assets::ModelAsset>
AssetManager::load_cpu_model_asset(
    const std::filesystem::path& artifact_path,
    nexus::assets::ArtifactLoadStatistics* statistics,
    bool* cache_hit,
    std::string* error) {
    return cpu_asset_cache_.load_model(
        artifact_path, statistics, cache_hit, error);
}

std::shared_ptr<nexus::assets::MeshAsset>
AssetManager::load_cpu_mesh_asset(
    const std::filesystem::path& artifact_path,
    nexus::assets::ArtifactLoadStatistics* statistics,
    bool* cache_hit,
    std::string* error) {
    return cpu_asset_cache_.load_mesh(
        artifact_path, statistics, cache_hit, error);
}

void AssetManager::invalidate_cpu_asset(const std::string& asset_uuid) {
    cpu_asset_cache_.invalidate(asset_uuid);
}

void AssetManager::apply_model_delete_result(
    const std::filesystem::path& source_path,
    const nexus::assets::ModelAssetDeletionResult& result) {
    last_asset_registry_changes_.clear();
    last_artifact_registry_changes_.clear();

    const std::filesystem::path relative_source_path =
        source_path.is_absolute()
            ? source_path.lexically_relative(project_context_.assets_root)
            : source_path.lexically_normal();
    if (!relative_source_path.empty()) {
        if (const nexus::assets::AssetRegistryEntry* previous =
                asset_registry_.find_by_path(relative_source_path)) {
            nexus::assets::AssetRegistryChange change;
            change.type = nexus::assets::AssetRegistryChangeType::Removed;
            change.previous = *previous;
            last_asset_registry_changes_.push_back(change);
        }
        asset_registry_.remove_path(relative_source_path);
    }

    std::set<std::string> removed_artifacts(
        result.deleted_artifact_uuids.begin(),
        result.deleted_artifact_uuids.end());
    if (!result.model_artifact_uuid.empty())
        removed_artifacts.insert(result.model_artifact_uuid);

    for (const std::string& uuid : removed_artifacts) {
        if (const nexus::assets::AssetRegistryEntry* previous =
                artifact_registry_.find_by_uuid(uuid)) {
            nexus::assets::AssetRegistryChange change;
            change.type = nexus::assets::AssetRegistryChangeType::Removed;
            change.previous = *previous;
            last_artifact_registry_changes_.push_back(change);
        }
        artifact_registry_.remove_uuid(uuid);
        cpu_asset_cache_.invalidate(uuid);
    }
    persistent_artifact_registry_.apply_delete_result(result);
    if (!removed_artifacts.empty())
        artifact_registry_generation_.fetch_add(1);

    NEXUS_INFO(
        "Model delete applied incrementally: source='{}' source_uuid='{}' "
        "model_uuid='{}' artifacts_removed={}",
        source_path.string(),
        result.source_uuid,
        result.model_artifact_uuid,
        removed_artifacts.size());
}

bool AssetManager::apply_project_asset_created_or_modified(
    const std::filesystem::path& path,
    std::string* error) {
    const auto source_type = nexus::assets::asset_type_from_extension(
        path.extension().string());
    const bool texture_source =
        source_type == nexus::assets::AssetType::Texture &&
        path.extension() != ".texture" && path.extension() != ".ntexture";
    const bool csharp_source =
        source_type == nexus::assets::AssetType::CSharpScript;
    const bool font_source = source_type == nexus::assets::AssetType::Font;
    const bool scene_source = source_type == nexus::assets::AssetType::Scene;
    if (texture_source || csharp_source || font_source || scene_source) {
        nexus::assets::AssetRegistryEntry entry;
        const bool read = texture_source
            ? nexus::assets::read_texture_source_entry(
                path, project_context_.assets_root, entry, error)
            : csharp_source
                ? nexus::assets::read_csharp_script_source_entry(
                    path, project_context_.assets_root, entry, error)
                : scene_source
                    ? nexus::assets::read_scene_source_entry(
                        path, project_context_.assets_root, entry, error)
                    : nexus::assets::read_font_source_entry(
                        path, project_context_.assets_root, entry, error);
        if (!read) return false;
        nexus::assets::AssetRegistryChange change;
        change.current = entry;
        if(const auto* old=asset_registry_.find_by_uuid(entry.handle.uuid)) {
            change.previous = *old;
            change.type = old->relative_path == entry.relative_path
                ? nexus::assets::AssetRegistryChangeType::Modified
                : nexus::assets::AssetRegistryChangeType::Moved;
        } else change.type=nexus::assets::AssetRegistryChangeType::Added;
        const auto result = change.type == nexus::assets::AssetRegistryChangeType::Moved
            ? asset_registry_.apply_moved(entry, error)
            : asset_registry_.register_asset(entry, error);
        if(result!=nexus::assets::AssetRegistrationResult::Added &&
           result!=nexus::assets::AssetRegistrationResult::Updated &&
           result!=nexus::assets::AssetRegistrationResult::Unchanged)return false;
        last_asset_registry_changes_={std::move(change)};return true;
    }
    if (path.extension() == ".prefab" || path.extension() == ".nprefab") {
        std::string uuid;
        if (!nexus::assets::read_prefab_asset_identity(path, uuid, error)) return false;
        nexus::assets::AssetRegistryEntry entry;
        entry.handle.uuid = uuid;
        entry.type = nexus::assets::AssetType::Prefab;
        entry.relative_path = relative_to_assets(project_context_, path);
        std::error_code ec;
        entry.file_size = std::filesystem::file_size(path, ec);
        if (!ec) entry.last_write_time = std::filesystem::last_write_time(path, ec);
        if (ec) { if (error) *error = ec.message(); return false; }
        nexus::assets::AssetRegistryChange change;
        change.current = entry;
        if (const auto* old = asset_registry_.find_by_uuid(uuid)) {
            change.previous = *old;
            change.type = old->relative_path == entry.relative_path
                ? nexus::assets::AssetRegistryChangeType::Modified
                : nexus::assets::AssetRegistryChangeType::Moved;
        } else change.type = nexus::assets::AssetRegistryChangeType::Added;
        const auto registration = change.type == nexus::assets::AssetRegistryChangeType::Added
            ? asset_registry_.apply_created(entry, error)
            : change.type == nexus::assets::AssetRegistryChangeType::Moved
                ? asset_registry_.apply_moved(entry, error)
                : asset_registry_.apply_modified(entry, error);
        if (registration != nexus::assets::AssetRegistrationResult::Added &&
            registration != nexus::assets::AssetRegistrationResult::Updated &&
            registration != nexus::assets::AssetRegistrationResult::Unchanged) return false;
        last_asset_registry_changes_ = {std::move(change)};
        return true;
    }
    if (path.extension() == ".input" || path.extension() == ".ninput") {
        std::string uuid;
        if (!nexus::assets::read_input_action_asset_identity(
                path, project_context_.project_uuid, uuid, error))
            return false;
        nexus::assets::AssetRegistryEntry entry;
        entry.handle.uuid = uuid;
        entry.type = nexus::assets::AssetType::InputAction;
        entry.relative_path = relative_to_assets(project_context_, path);
        std::error_code filesystem_error;
        entry.file_size = std::filesystem::file_size(path, filesystem_error);
        if (!filesystem_error)
            entry.last_write_time =
                std::filesystem::last_write_time(path, filesystem_error);
        if (filesystem_error) {
            if (error) *error = filesystem_error.message();
            return false;
        }
        nexus::assets::AssetRegistryChange change;
        change.current = entry;
        if (const auto* old = asset_registry_.find_by_uuid(uuid)) {
            change.previous = *old;
            change.type = old->relative_path == entry.relative_path
                ? nexus::assets::AssetRegistryChangeType::Modified
                : nexus::assets::AssetRegistryChangeType::Moved;
        } else {
            change.type = nexus::assets::AssetRegistryChangeType::Added;
        }
        const auto registration =
            change.type == nexus::assets::AssetRegistryChangeType::Added
            ? asset_registry_.apply_created(entry, error)
            : change.type == nexus::assets::AssetRegistryChangeType::Moved
                ? asset_registry_.apply_moved(entry, error)
                : asset_registry_.apply_modified(entry, error);
        if (registration != nexus::assets::AssetRegistrationResult::Added &&
            registration != nexus::assets::AssetRegistrationResult::Updated &&
            registration != nexus::assets::AssetRegistrationResult::Unchanged)
            return false;
        last_asset_registry_changes_ = {std::move(change)};
        return true;
    }
    if (path.extension() != MaterialAssetSerializer::kFileExtension &&
        path.extension() != ".nmat" && path.extension() != ".nmaterial")
        return true;
    MaterialAsset material;
    if (!MaterialAssetSerializer::load(path, material, error))
        return false;
    std::error_code filesystem_error;
    nexus::assets::AssetRegistryEntry entry;
    entry.handle = material.handle;
    entry.type = nexus::assets::AssetType::Material;
    entry.relative_path = relative_to_assets(project_context_, path);
    entry.file_size = std::filesystem::file_size(path, filesystem_error);
    if (filesystem_error) {
        if (error) *error = filesystem_error.message();
        return false;
    }
    entry.last_write_time =
        std::filesystem::last_write_time(path, filesystem_error);
    if (filesystem_error) {
        if (error) *error = filesystem_error.message();
        return false;
    }

    last_asset_registry_changes_.clear();
    nexus::assets::AssetRegistryChange change;
    if (const auto* previous =
            asset_registry_.find_by_uuid(material.handle.uuid)) {
        change.previous = *previous;
        change.type = previous->relative_path == entry.relative_path
            ? nexus::assets::AssetRegistryChangeType::Modified
            : nexus::assets::AssetRegistryChangeType::Moved;
    } else {
        change.type = nexus::assets::AssetRegistryChangeType::Added;
    }
    change.current = entry;
    nexus::assets::AssetRegistrationResult registration;
    if (change.type == nexus::assets::AssetRegistryChangeType::Added)
        registration = asset_registry_.apply_created(entry, error);
    else if (change.type ==
             nexus::assets::AssetRegistryChangeType::Moved)
        registration = asset_registry_.apply_moved(entry, error);
    else
        registration = asset_registry_.apply_modified(entry, error);
    if (registration ==
            nexus::assets::AssetRegistrationResult::InvalidEntry ||
        registration ==
            nexus::assets::AssetRegistrationResult::ReservedUuid ||
        registration ==
            nexus::assets::AssetRegistrationResult::DuplicateUuid ||
        registration ==
            nexus::assets::AssetRegistrationResult::DuplicatePath)
        return false;
    last_asset_registry_changes_.push_back(std::move(change));
    register_material_asset(material);
    return true;
}

bool AssetManager::apply_project_asset_deleted(
    const std::filesystem::path& path) {
    const std::filesystem::path relative =
        relative_to_assets(project_context_, path);
    const auto* previous = asset_registry_.find_by_path(relative);
    if (!previous) {
        bool source_state_changed = false;
        for (const auto& [uuid, entry] :
             persistent_artifact_registry_.entries()) {
            (void)uuid;
            if (entry.source_path.lexically_normal() !=
                path.lexically_normal())
                continue;
            if (const auto state = persistent_artifact_registry_.source_state(entry.source_uuid);
                state == nexus::assets::ArtifactLifecycleState::Deleted ||
                state == nexus::assets::ArtifactLifecycleState::Deleting) return true;
            persistent_artifact_registry_.mark_source_missing(
                entry.source_uuid);
            source_state_changed = true;
            break;
        }
        if (source_state_changed) {
            persistent_artifact_registry_.save(
                project_context_.artifact_registry_path());
            artifact_registry_generation_.fetch_add(1);
        }
        return true;
    }
    const nexus::assets::AssetRegistryEntry removed = *previous;
    last_asset_registry_changes_.clear();
    nexus::assets::AssetRegistryChange change;
    change.type = nexus::assets::AssetRegistryChangeType::Removed;
    change.previous = removed;
    last_asset_registry_changes_.push_back(std::move(change));
    asset_registry_.remove_uuid(removed.handle.uuid);
    material_assets_.erase(removed.handle.uuid);
    return true;
}

bool AssetManager::apply_project_asset_moved(
    const std::filesystem::path& source,
    const std::filesystem::path& destination,
    std::string* error) {
    const std::filesystem::path relative_source =
        relative_to_assets(project_context_, source);
    if (const auto* previous =
            asset_registry_.find_by_path(relative_source)) {
        const nexus::assets::AssetRegistryEntry previous_entry = *previous;
        nexus::assets::AssetRegistryEntry moved = previous_entry;
        if (moved.type == nexus::assets::AssetType::Prefab) {
            std::string destination_uuid;
            if (!nexus::assets::read_prefab_asset_identity(destination, destination_uuid, error)) return false;
            if (destination_uuid != moved.handle.uuid) {
                if (error) *error = "Prefab move would change its AssetUuid.";
                return false;
            }
        }
        if (moved.type == nexus::assets::AssetType::InputAction) {
            std::string destination_uuid;
            if (!nexus::assets::read_input_action_asset_identity(
                    destination, project_context_.project_uuid,
                    destination_uuid, error))
                return false;
            if (destination_uuid != moved.handle.uuid) {
                if (error)
                    *error = "Input Action move would change its AssetUuid.";
                return false;
            }
        }
        const bool sidecar_source =
            (moved.type == nexus::assets::AssetType::Texture &&
             source.extension() != ".texture" && source.extension() != ".ntexture") ||
            moved.type == nexus::assets::AssetType::CSharpScript ||
            moved.type == nexus::assets::AssetType::Font ||
            moved.type == nexus::assets::AssetType::Scene;
        if (sidecar_source) {
            auto before_meta = source;
            before_meta += ".meta";
            auto after_meta = destination;
            after_meta += ".meta";
            std::error_code meta_error;
            if(std::filesystem::exists(before_meta) && !std::filesystem::exists(after_meta)) {
                std::filesystem::rename(before_meta,after_meta,meta_error);
                if(meta_error) {if(error)*error=meta_error.message();return false;}
            }
            nexus::assets::AssetRegistryEntry identity;
            const bool read = moved.type == nexus::assets::AssetType::CSharpScript
                ? nexus::assets::read_csharp_script_source_entry(
                    destination, project_context_.assets_root, identity, error)
                : moved.type == nexus::assets::AssetType::Font
                    ? nexus::assets::read_font_source_entry(
                        destination, project_context_.assets_root, identity, error)
                    : moved.type == nexus::assets::AssetType::Scene
                        ? nexus::assets::read_scene_source_entry(
                            destination, project_context_.assets_root, identity, error)
                        : nexus::assets::read_texture_source_entry(
                            destination, project_context_.assets_root, identity, error);
            if(!read ||
               identity.handle.uuid!=moved.handle.uuid) {
                if(error && error->empty())*error="Source Asset move would change its UUID.";return false;
            }
        }
        moved.relative_path =
            relative_to_assets(project_context_, destination);
        std::error_code filesystem_error;
        moved.file_size =
            std::filesystem::file_size(destination, filesystem_error);
        moved.last_write_time =
            std::filesystem::last_write_time(
                destination, filesystem_error);
        if (filesystem_error) {
            if (error) *error = filesystem_error.message();
            return false;
        }
        if (asset_registry_.apply_moved(moved, error) !=
            nexus::assets::AssetRegistrationResult::Updated)
            return false;
        if (moved.type == nexus::assets::AssetType::Prefab ||
            moved.type == nexus::assets::AssetType::InputAction) {
            nexus::assets::AssetRegistryChange change;
            change.type = nexus::assets::AssetRegistryChangeType::Moved;
            change.previous = previous_entry;
            change.current = moved;
            last_asset_registry_changes_ = {std::move(change)};
            return true;
        }
        return apply_project_asset_created_or_modified(
            destination, error);
    }

    for (const auto& [uuid, entry] :
         persistent_artifact_registry_.entries()) {
        (void)uuid;
        if (entry.source_path.lexically_normal() !=
            source.lexically_normal())
            continue;
        persistent_artifact_registry_.update_source_path(
            entry.source_uuid, destination);
        persistent_artifact_registry_.save(
            project_context_.artifact_registry_path(), error);
        artifact_registry_generation_.fetch_add(1);
        break;
    }
    apply_project_asset_deleted(source);
    return apply_project_asset_created_or_modified(destination, error);
}

bool AssetManager::apply_model_import_completed(
    const nexus::assets::ModelSourceMeta& source_meta,
    std::string* error) {
    nexus::assets::PersistentArtifactRegistry updated;
    if (!updated.load(project_context_.artifact_registry_path(), error))
        return false;
    const auto previous =
        persistent_artifact_registry_.entries_for_source(
            source_meta.source_uuid);
    const auto current =
        updated.entries_for_source(source_meta.source_uuid);
    std::set<std::string> current_uuids;
    for (const auto& entry : current)
        current_uuids.insert(entry.uuid);

    last_artifact_registry_changes_.clear();
    for (const auto& entry : previous) {
        if (current_uuids.contains(entry.uuid)) continue;
        if (const auto* old = artifact_registry_.find_by_uuid(entry.uuid)) {
            nexus::assets::AssetRegistryChange change;
            change.type =
                nexus::assets::AssetRegistryChangeType::Removed;
            change.previous = *old;
            last_artifact_registry_changes_.push_back(std::move(change));
        }
        artifact_registry_.remove_uuid(entry.uuid);
        cpu_asset_cache_.invalidate(entry.uuid);
    }
    for (const auto& persistent : current) {
        nexus::assets::AssetRegistryEntry entry;
        entry.handle.uuid = persistent.uuid;
        entry.type = persistent.type;
        entry.relative_path = persistent.relative_path;
        const std::filesystem::path artifact_path =
            project_context_.artifact_root() /
            persistent.relative_path;
        std::error_code filesystem_error;
        entry.file_size =
            std::filesystem::file_size(artifact_path, filesystem_error);
        if (filesystem_error) {
            if (error) *error = filesystem_error.message();
            return false;
        }
        entry.last_write_time =
            std::filesystem::last_write_time(
                artifact_path, filesystem_error);
        if (filesystem_error) {
            if (error) *error = filesystem_error.message();
            return false;
        }
        nexus::assets::AssetRegistryChange change;
        if (const auto* old =
                artifact_registry_.find_by_uuid(persistent.uuid)) {
            change.previous = *old;
            change.type = old->relative_path == entry.relative_path
                ? nexus::assets::AssetRegistryChangeType::Modified
                : nexus::assets::AssetRegistryChangeType::Moved;
        } else {
            change.type = nexus::assets::AssetRegistryChangeType::Added;
        }
        change.current = entry;
        nexus::assets::AssetRegistrationResult mutation;
        if (change.type ==
            nexus::assets::AssetRegistryChangeType::Added)
            mutation = artifact_registry_.apply_created(entry, error);
        else if (change.type ==
                 nexus::assets::AssetRegistryChangeType::Moved)
            mutation = artifact_registry_.apply_moved(entry, error);
        else
            mutation = artifact_registry_.apply_modified(entry, error);
        if (mutation ==
                nexus::assets::AssetRegistrationResult::InvalidEntry ||
            mutation ==
                nexus::assets::AssetRegistrationResult::DuplicatePath ||
            mutation ==
                nexus::assets::AssetRegistrationResult::DuplicateUuid ||
            mutation ==
                nexus::assets::AssetRegistrationResult::NotFound)
            return false;
        last_artifact_registry_changes_.push_back(std::move(change));
        cpu_asset_cache_.invalidate(persistent.uuid);
    }
    persistent_artifact_registry_ = std::move(updated);
    artifact_registry_generation_.fetch_add(1);
    return true;
}

bool AssetManager::apply_script_compilation_completed(
    const std::string& project_uuid,
    std::uint64_t compile_generation,
    const std::filesystem::path& assembly_path,
    std::string* error) {
    if (project_uuid.empty() || project_uuid != project_context_.project_uuid) {
        if (error) *error = "Script assembly belongs to another Project";
        return false;
    }
    const auto output_root = (project_context_.library_root / "ScriptAssemblies").lexically_normal();
    const auto expected = assembly_path.lexically_normal();
    const auto relative = expected.lexically_relative(output_root);
    if (!assembly_path.is_absolute() ||
        relative.empty() || relative.is_absolute() || *relative.begin() == ".." ||
        expected.filename() != "ProjectScripts.dll" ||
        (expected.parent_path() != output_root && expected.parent_path().parent_path() != output_root / "Generations")) {
        if (error) *error = "Script assembly path is outside the Project ScriptAssemblies output";
        return false;
    }
    std::error_code filesystem_error;
    nexus::assets::AssetRegistryEntry entry;
    entry.handle.uuid = "script-assembly:" + project_uuid;
    entry.type = nexus::assets::AssetType::ScriptAssembly;
    // ScriptAssembly paths are rooted at Library; other artifact types remain
    // rooted at Library/Artifacts.
    entry.relative_path = expected.lexically_relative(project_context_.library_root);
    entry.file_size = std::filesystem::file_size(expected, filesystem_error);
    if (!filesystem_error)
        entry.last_write_time =
            std::filesystem::last_write_time(expected, filesystem_error);
    if (filesystem_error) {
        if (error) *error = filesystem_error.message();
        return false;
    }
    last_artifact_registry_changes_.clear();
    nexus::assets::AssetRegistryChange change;
    if (const auto* previous =
            artifact_registry_.find_by_uuid(entry.handle.uuid)) {
        change.previous = *previous;
        change.type = nexus::assets::AssetRegistryChangeType::Modified;
    } else {
        change.type = nexus::assets::AssetRegistryChangeType::Added;
    }
    change.current = entry;
    const auto* existing_script = artifact_registry_.find_by_uuid(entry.handle.uuid);
    const auto registration = existing_script && existing_script->relative_path != entry.relative_path
        ? artifact_registry_.apply_moved(entry, error)
        : artifact_registry_.register_asset(entry, error);
    if (registration != nexus::assets::AssetRegistrationResult::Added &&
        registration != nexus::assets::AssetRegistrationResult::Updated &&
        registration != nexus::assets::AssetRegistrationResult::Unchanged)
        return false;
    last_artifact_registry_changes_.push_back(std::move(change));
    artifact_registry_generation_.fetch_add(1);
    NEXUS_TRACE(
        "Script assembly ArtifactRegistry updated incrementally: ProjectUuid='{}' CompileGeneration={} Path='{}' Bytes={}",
        project_uuid, compile_generation, expected.string(), entry.file_size);
    return true;
}

nexus::assets::CpuAssetCacheStatistics
AssetManager::cpu_asset_cache_statistics() const {
    return cpu_asset_cache_.statistics();
}

bool AssetManager::cpu_artifact_key(
    const std::filesystem::path& artifact_path,
    nexus::assets::AssetType expected_type,
    nexus::assets::CpuAssetCacheKey& key,
    std::string* error) {
    return cpu_asset_cache_.artifact_key(
        artifact_path, expected_type, key, error);
}

uint64_t AssetManager::artifact_registry_generation() const {
    return artifact_registry_generation_.load();
}

std::optional<std::filesystem::path> AssetManager::reference_source_path(
    const std::string& asset_uuid) const {
    if (asset_uuid.empty()) return std::nullopt;
    if (const auto* source = asset_registry_.find_by_uuid(asset_uuid);
        source != nullptr && !source->missing) {
        return project_context_.assets_root / source->relative_path;
    }
    const auto persistent = persistent_artifact_registry_.entries().find(
        asset_uuid);
    if (persistent == persistent_artifact_registry_.entries().end() ||
        persistent->second.state ==
            nexus::assets::ArtifactLifecycleState::SourceMissing ||
        persistent->second.state ==
            nexus::assets::ArtifactLifecycleState::Deleting ||
        persistent->second.state ==
            nexus::assets::ArtifactLifecycleState::Deleted ||
        persistent->second.source_path.empty()) {
        return std::nullopt;
    }
    return persistent->second.source_path.is_absolute()
        ? persistent->second.source_path
        : project_context_.assets_root / persistent->second.source_path;
}

std::optional<std::string> AssetManager::model_artifact_uuid_for_source(
    const std::filesystem::path& source_path) const {
    if (source_path.empty()) return std::nullopt;
    const auto normalized = source_path.lexically_normal();
    for (const auto& [uuid, entry] : persistent_artifact_registry_.entries()) {
        if (entry.type != nexus::assets::AssetType::Model ||
            entry.state == nexus::assets::ArtifactLifecycleState::Deleting ||
            entry.state == nexus::assets::ArtifactLifecycleState::Deleted ||
            entry.state == nexus::assets::ArtifactLifecycleState::SourceMissing)
            continue;
        const auto candidate = entry.source_path.is_absolute()
            ? entry.source_path.lexically_normal()
            : (project_context_.assets_root / entry.source_path).lexically_normal();
        if (candidate == normalized) return uuid;
    }
    return std::nullopt;
}

nexus::assets::CpuAssetCache& AssetManager::cpu_asset_cache() {
    return cpu_asset_cache_;
}

void AssetManager::refresh_asset_registry(const std::filesystem::path& asset_root) {
    // Scene loading/material fallback also call refresh. Published runtime
    // indices must never fall through to Editor disk discovery or .meta writes.
    if (runtime_registry_read_only_) return;
    nexus::assets::AssetRegistryScanResult scan =
        nexus::assets::scan_asset_registry(
            asset_root, project_context_.project_uuid);
    for (const nexus::assets::AssetRegistryScanIssue& issue : scan.issues) {
        NEXUS_WARN("{} '{}': {}", issue.code, issue.path.string(), issue.message);
    }
    last_asset_registry_changes_ =
        nexus::assets::diff_asset_registries(asset_registry_, scan.registry);
    for (const nexus::assets::AssetRegistryChange& change : last_asset_registry_changes_) {
        const std::string previous_path = change.previous
            ? change.previous->relative_path.generic_string()
            : std::string{};
        const std::string current_path = change.current
            ? change.current->relative_path.generic_string()
            : std::string{};
        NEXUS_INFO(
            "Asset Registry {}: uuid='{}', previous='{}', current='{}'{}",
            nexus::assets::asset_registry_change_type_name(change.type),
            change.uuid(),
            previous_path,
            current_path,
            change.type == nexus::assets::AssetRegistryChangeType::Moved &&
                    change.content_modified
                ? ", content modified"
                : "");
    }
    asset_registry_ = std::move(scan.registry);
    NEXUS_INFO(
        "Asset Registry scanned '{}': {} files, {} asset candidates, {} registered, {} issues",
        asset_root.string(),
        scan.visited_file_count,
        scan.candidate_asset_count,
        scan.registered_asset_count,
        scan.issues.size());
}

void AssetManager::refresh_artifact_registry(
    const std::filesystem::path& artifact_root, bool allow_cached_dependencies) {
    if (runtime_registry_read_only_) return;
    nexus::assets::AssetRegistryScanResult scan =
        nexus::assets::scan_artifact_registry(artifact_root);
    for (const nexus::assets::AssetRegistryScanIssue& issue : scan.issues) {
        NEXUS_WARN("{} '{}': {}", issue.code, issue.path.string(), issue.message);
    }
    last_artifact_registry_changes_ =
        nexus::assets::diff_asset_registries(
            artifact_registry_, scan.registry);
    for (const auto& change : last_artifact_registry_changes_) {
        if (change.type == nexus::assets::AssetRegistryChangeType::Removed ||
            change.type == nexus::assets::AssetRegistryChangeType::Modified ||
            change.content_modified) {
            cpu_asset_cache_.invalidate(change.uuid());
            NEXUS_INFO(
                "CPU Asset Cache invalidated: uuid='{}' reason='Artifact {}'",
                change.uuid(),
                nexus::assets::asset_registry_change_type_name(change.type));
        }
    }
    artifact_registry_ = std::move(scan.registry);
    artifact_registry_generation_.fetch_add(1);
    std::string persistent_error;
    const std::filesystem::path persistent_path =
        artifact_root.parent_path() / "ArtifactRegistry.registry";
    const bool persistent_loaded =
        persistent_artifact_registry_.load(
            persistent_path, &persistent_error);
    if (!persistent_loaded) {
        NEXUS_WARN(
            "Persistent Artifact Registry '{}' is invalid: {}",
            persistent_path.string(),
            persistent_error);
        persistent_error.clear();
    }
    std::optional<std::filesystem::file_time_type> dependency_cache_cutoff;
    if (persistent_loaded && allow_cached_dependencies) {
        std::error_code time_error;
        const auto written = std::filesystem::last_write_time(persistent_path, time_error);
        if (!time_error) dependency_cache_cutoff = written;
    }
    if (!persistent_artifact_registry_.repair_from_disk(
            project_context_.assets_root, artifact_root, &persistent_error, dependency_cache_cutoff)) {
        NEXUS_WARN(
            "Persistent Artifact Registry repair failed: {}",
            persistent_error);
    } else if (!persistent_artifact_registry_.save(
                   persistent_path, &persistent_error)) {
        NEXUS_WARN(
            "Persistent Artifact Registry state update failed: {}",
            persistent_error);
    }
    NEXUS_INFO(
        "Artifact Registry scanned '{}': {} files, {} candidates, {} registered, {} issues",
        artifact_root.string(),
        scan.visited_file_count,
        scan.candidate_asset_count,
        scan.registered_asset_count,
        scan.issues.size());
    NEXUS_INFO(
        "Persistent Artifact Registry loaded '{}': {} entries",
        persistent_path.string(),
        persistent_artifact_registry_.entries().size());
    NEXUS_TRACE("Artifact dependency repair: CacheAllowed={} Rebuilt={}",
        allow_cached_dependencies, persistent_artifact_registry_.last_dependency_rebuild_count());
    std::set<std::string> missing_sources;
    size_t missing_artifacts = 0;
    size_t orphaned_artifacts = 0;
    for (const auto& [uuid, entry] :
         persistent_artifact_registry_.entries()) {
        (void)uuid;
        if (entry.state ==
            nexus::assets::ArtifactLifecycleState::SourceMissing)
            missing_sources.insert(entry.source_uuid);
        else if (entry.state ==
                 nexus::assets::ArtifactLifecycleState::ArtifactMissing)
            ++missing_artifacts;
        else if (entry.state ==
                 nexus::assets::ArtifactLifecycleState::Orphaned)
            ++orphaned_artifacts;
    }
    for (const std::string& source_uuid : missing_sources) {
        NEXUS_WARN(
            "Model SourceMissing: source_uuid='{}'; runtime Artifacts "
            "are preserved",
            source_uuid);
    }
    if (missing_artifacts || orphaned_artifacts) {
        NEXUS_WARN(
            "Artifact lifecycle issues: {} missing, {} orphaned",
            missing_artifacts,
            orphaned_artifacts);
    }
}

void AssetManager::load_registered_material_assets(
    const std::filesystem::path& asset_root) {
    for (const nexus::assets::AssetRegistryEntry& entry : asset_registry_.entries()) {
        if (entry.type != nexus::assets::AssetType::Material) {
            continue;
        }
        const std::filesystem::path path = asset_root / entry.relative_path;
        MaterialAsset loaded_asset{};
        std::string load_error;
        if (!MaterialAssetSerializer::load(path, loaded_asset, &load_error)) {
            NEXUS_WARN("Skipped invalid Material asset '{}': {}",
                path.string(), load_error);
            continue;
        }
        register_material_asset(loaded_asset);
    }
}

std::string AssetManager::primitive_mesh_name(PrimitiveMeshType type) const {
    switch (type) {
    case PrimitiveMeshType::Triangle:
        return "Primitive Triangle Mesh";
    case PrimitiveMeshType::Quad:
        return "Primitive Quad Mesh";
    case PrimitiveMeshType::Cube:
        return "Primitive Cube Mesh";
    case PrimitiveMeshType::Sphere:
        return "Primitive Sphere Mesh";
    case PrimitiveMeshType::Capsule:
        return "Primitive Capsule Mesh";
    case PrimitiveMeshType::Cylinder:
        return "Primitive Cylinder Mesh";
    case PrimitiveMeshType::Plane:
        return "Primitive Plane Mesh";
    }

    return "Primitive Mesh";
}

std::string AssetManager::primitive_mesh_id(PrimitiveMeshType type) const {
    switch (type) {
    case PrimitiveMeshType::Triangle:
        return "mesh:primitive:triangle";
    case PrimitiveMeshType::Quad:
        return "mesh:primitive:quad";
    case PrimitiveMeshType::Cube:
        return "mesh:primitive:cube";
    case PrimitiveMeshType::Sphere:
        return "mesh:primitive:sphere";
    case PrimitiveMeshType::Capsule:
        return "mesh:primitive:capsule";
    case PrimitiveMeshType::Cylinder:
        return "mesh:primitive:cylinder";
    case PrimitiveMeshType::Plane:
        return "mesh:primitive:plane";
    }

    return "mesh:primitive:unknown";
}
