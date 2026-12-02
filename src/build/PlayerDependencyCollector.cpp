#include "PlayerDependencyCollector.h"
#include "../assets/AssetDocumentReferences.h"
#include "../scene/ViewDisplaySettings.h"
#include "../assets/artifact/ArtifactHeader.h"
#include "../assets/artifact/ModelArtifact.h"
#include "../assets/artifact/ModelContainerArtifact.h"
#include "../assets/prefab/PrefabAssetSerializer.h"
#include "../assets/input/InputActionAssetSerializer.h"
#include "../assets/MaterialAssetSerializer.h"
#include "../assets/registry/AssetRegistryScanner.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>
#include <set>

namespace sentwin::build {
bool PlayerDependencyReport::complete() const noexcept {
    return !cancelled && std::none_of(diagnostics.begin(), diagnostics.end(),
        [](const auto& d) { return d.severity == DependencySeverity::Error; });
}
namespace {
using assets::AssetType;
using Json = nlohmann::json;
using Edges = std::map<std::string, AssetType>;
bool within(const std::filesystem::path& path, const std::filesystem::path& root) {
    const auto relative = std::filesystem::weakly_canonical(path).lexically_relative(
        std::filesystem::weakly_canonical(root));
    return !relative.empty() && !relative.is_absolute() && *relative.begin() != "..";
}
Json document(const std::filesystem::path& path) {
    if (std::filesystem::file_size(path) > 64ull * 1024 * 1024)
        throw std::runtime_error("Persistent document exceeds 64 MiB safety budget.");
    std::ifstream stream(path, std::ios::binary);
    if (!stream) throw std::runtime_error("Cannot read persistent document.");
    return Json::parse(stream);
}
void hierarchy(const Json& objects) {
    std::map<std::string, std::string> parents;
    if (!objects.is_array()) throw std::runtime_error("Invalid Scene object table.");
    for (const auto& object : objects) {
        const auto id = object.at("id").get<std::string>();
        if (id.empty() || !parents.emplace(id, object.value("parent_id", std::string{})).second)
            throw std::runtime_error("Duplicate/empty GameObjectId.");
    }
    std::set<std::string> done;
    for (const auto& [id, parent] : parents) {
        std::set<std::string> chain;
        auto cursor = id;
        while (!cursor.empty() && !done.contains(cursor)) {
            const auto found = parents.find(cursor);
            if (found == parents.end()) throw std::runtime_error("Missing Scene parent.");
            if (!chain.insert(cursor).second) throw std::runtime_error("Cyclic Scene hierarchy.");
            cursor = found->second;
        }
        done.insert(chain.begin(), chain.end());
    }
}
AssetType builtin_type(const std::string& id) {
    static const std::set<std::string> meshes{"mesh:primitive:triangle", "mesh:primitive:cube",
        "mesh:primitive:quad", "mesh:primitive:plane", "mesh:primitive:sphere",
        "mesh:primitive:capsule", "mesh:primitive:cylinder"};
    static const std::set<std::string> textures{"texture:white", "texture:default-normal",
        "texture:default-metallic", "texture:default-roughness", "texture:default-occlusion", "texture:default-emissive"};
    if (meshes.contains(id)) return AssetType::Mesh;
    if (textures.contains(id)) return AssetType::Texture;
    if (id == "material:default") return AssetType::Material;
    return AssetType::Unknown;
}
struct Collector {
    const PlayerDependencyRequest& r;
    std::stop_token cancellation;
    PlayerDependencyReport report;
    std::map<std::string, const assets::PersistentArtifactEntry*> metadata;
    std::set<std::string> duplicate_metadata, checked_sources;
    std::set<std::string> environment_texture_ids;
    std::map<std::string, int> colors;
    std::map<std::string, PlayerDependency> nodes;
    std::vector<std::string> chain;
    void issue(DependencyCode code, const std::string& uuid, std::string text,
        DependencySeverity severity = DependencySeverity::Error) {
        report.diagnostics.push_back({severity, code, uuid, chain, std::move(text)});
    }
    bool stopped() {
        if (!cancellation.stop_requested()) return false;
        if (!report.cancelled) issue(DependencyCode::Cancelled, {}, "Dependency collection cancelled.");
        report.cancelled = true;
        return true;
    }
    void edge(Edges& edges, const std::string& uuid, AssetType type) {
        if (uuid.empty()) return;
        const auto [it, inserted] = edges.emplace(uuid, type);
        if (!inserted && type != AssetType::Unknown) {
            if (it->second != AssetType::Unknown && it->second != type)
                issue(DependencyCode::TypeMismatch, uuid, "Conflicting typed UUID references.");
            else it->second = type;
        }
    }
    void references(const Json& value, Edges& edges, std::size_t depth = 0) {
        assets::visit_asset_document_references(value, [&](const auto& uuid, AssetType type) { edge(edges, uuid, type); }, depth);
    }
    void source_readiness(const assets::PersistentArtifactEntry& entry) {
        // These are not Assimp imports. Root manifests verify HDR freshness;
        // shared LUTs have no editable source file.
        if(entry.type==AssetType::Environment || environment_texture_ids.contains(entry.uuid))return;
        if (entry.source_uuid.empty() || !checked_sources.insert(entry.source_uuid).second) return;
        if (entry.source_path.empty()) {
            issue(DependencyCode::ReadinessUnverified, entry.uuid, "Import source path unavailable.", DependencySeverity::Warning);
            return;
        }
        const auto source = r.project.assets_root / entry.source_path;
        if (!within(source, r.project.assets_root)) {
            issue(DependencyCode::UnsafePath, entry.uuid, "Import source escapes AssetsRoot."); return;
        }
        if (!std::filesystem::is_regular_file(source)) {
            issue(DependencyCode::Missing, entry.uuid, "Import source missing; existing Artifact retained.", DependencySeverity::Warning); return;
        }
        assets::ModelSourceMeta meta;
        std::string error;
        if (!assets::load_model_source_meta(assets::model_meta_path(source), meta, &error)) {
            issue(DependencyCode::ReadinessUnverified, entry.uuid, "Cannot verify import freshness: " + error, DependencySeverity::Warning); return;
        }
        if (meta.source_uuid != entry.source_uuid || meta.version != assets::kModelSourceMetaVersion ||
            meta.importer_version != assets::kAssimpMeshImporterVersion ||
            assets::calculate_model_file_hash(source, &error) != meta.source_hash) {
            issue(DependencyCode::ReimportRequired, entry.uuid, "Import source/identity/importer changed; Reimport required.");
        }
        for (const auto& dependency : meta.dependencies) {
            if (stopped()) return;
            const auto path = source.parent_path() / dependency.path;
            if (!within(path, r.project.assets_root)) {
                issue(DependencyCode::UnsafePath, entry.uuid, "Import dependency escapes AssetsRoot."); continue;
            }
            if (!std::filesystem::is_regular_file(path) ||
                assets::calculate_model_file_hash(path, &error) != dependency.hash)
                issue(DependencyCode::ReimportRequired, entry.uuid, "Import dependency missing or changed; Reimport required.");
        }
    }
    void artifact_edges(const std::string& uuid, AssetType type, const std::filesystem::path& path,
        const assets::ArtifactIdentity& identity, Edges& edges) {
        std::string error;
        if (type == AssetType::Environment) {
            assets::EnvironmentAsset environment;
            if(!assets::ModelArtifactReader::read(path,environment,&error))throw std::runtime_error(error);
            for(const auto& ref:environment.dependencies()){edge(edges,ref.uuid,AssetType::Texture);environment_texture_ids.insert(ref.uuid);}
            const auto* source_row=r.asset_registry.find_by_uuid(environment.source_uuid);
            const auto source=r.project.assets_root/(source_row?source_row->relative_path:environment.source_path);
            if(!within(source,r.project.assets_root))throw std::runtime_error("Environment source escapes AssetsRoot.");
            if(std::filesystem::is_regular_file(source)) {
                assets::AssetRegistryEntry row;
                if(!assets::read_source_asset_entry(source,r.project.assets_root,r.project.project_uuid,row,&error,false)||
                   row.handle.uuid!=environment.source_uuid||assets::calculate_model_file_hash(source,&error)!=environment.source_hash)
                    issue(DependencyCode::ReimportRequired,uuid,"Environment source changed; explicit environment precompute required.");
            } else issue(DependencyCode::Missing,uuid,"Environment source missing; complete cooked environment retained.",DependencySeverity::Warning);
        } else if (type == AssetType::Material) {
            assets::MaterialAsset material;
            if (!assets::ModelArtifactReader::read(path, material, &error)) throw std::runtime_error(error);
            for (const auto& binding : material.textures) edge(edges, binding.texture_ref.uuid, AssetType::Texture);
        } else if (type == AssetType::Model) {
            if (identity.header.format_version == assets::kModelContainerArtifactFormatVersion) {
                assets::ModelContainerIndex index;
                if (!assets::ModelContainerIndexReader::read(path, index, &error)) throw std::runtime_error(error);
                for (const auto& ref : index.material_refs) edge(edges, ref.uuid, AssetType::Material);
                for (const auto& [source, target] : index.material_remaps) edge(edges, target, AssetType::Material);
                edge(edges, index.skeleton_ref.uuid, AssetType::Skeleton);
                for (const auto& ref : index.animation_refs) edge(edges, ref.uuid, AssetType::Animation);
                // Mesh UUIDs in this format name embedded geometry, not external files.
            } else {
                assets::ModelAsset model;
                if (!assets::ModelArtifactReader::read(path, model, &error)) throw std::runtime_error(error);
                for (const auto& ref : model.mesh_refs) edge(edges, ref.uuid, AssetType::Mesh);
                for (const auto& ref : model.material_refs) edge(edges, ref.uuid, AssetType::Material);
                for (const auto& [source, target] : model.material_remaps) edge(edges, target, AssetType::Material);
                edge(edges, model.skeleton_ref.uuid, AssetType::Skeleton);
                for (const auto& ref : model.animation_refs) edge(edges, ref.uuid, AssetType::Animation);
            }
        } else if (type == AssetType::Mesh && !metadata.contains(uuid)) {
            // Do not decode all LOD/meshlet payloads or silently omit material references.
            issue(DependencyCode::ReadinessUnverified, uuid, "Mesh dependency metadata absent; rebuild Artifact Registry before packaging.");
        }
    }
    void visit(const std::string& uuid, AssetType expected) {
        if (uuid.empty() || stopped()) return;
        if (const auto found = nodes.find(uuid); found != nodes.end() && expected != AssetType::Unknown && found->second.type != expected) {
            issue(DependencyCode::TypeMismatch, uuid, "UUID resolves to a different resource type."); return;
        }
        if (colors[uuid] == 1) { issue(DependencyCode::Cycle, uuid, "Cyclic resource dependency."); return; }
        if (colors[uuid] == 2) return;
        if (chain.size() >= r.max_reference_depth || colors.size() > r.max_dependencies) {
            issue(DependencyCode::LimitExceeded, uuid, "Dependency graph exceeds collection budget."); return;
        }
        colors[uuid] = 1;
        chain.push_back(uuid);
        try {
            PlayerDependency node;
            node.asset_uuid = uuid;
            const auto* artifact = r.artifact_registry.find_by_uuid(uuid);
            const auto* asset = r.asset_registry.find_by_uuid(uuid);
            const auto builtin = builtin_type(uuid);
            if (duplicate_metadata.contains(uuid)) throw std::runtime_error("Duplicate Artifact metadata UUID.");
            if (artifact && asset && artifact->type != asset->type) {
                issue(DependencyCode::DuplicateUuid, uuid, "Asset and Artifact registries disagree on UUID type.");
            }
            if (builtin != AssetType::Unknown) {
                node.type = builtin; node.storage = DependencyStorage::Builtin;
            } else if (artifact) {
                node.type = artifact->type; node.storage = DependencyStorage::Artifact; node.relative_path = artifact->relative_path;
                if (node.type == AssetType::ScriptAssembly) {
                    node.storage = DependencyStorage::PublishedScriptAssembly;
                    node.relative_path = artifact->relative_path.lexically_relative("ScriptAssemblies");
                }
            } else if (asset) {
                node.type = asset->type; node.relative_path = asset->relative_path;
            } else if (const auto assembly = r.published_script_assemblies.find(uuid); assembly != r.published_script_assemblies.end()) {
                node.type = AssetType::ScriptAssembly;
                node.storage = DependencyStorage::PublishedScriptAssembly;
                node.relative_path = assembly->second;
            } else {
                issue(DependencyCode::Missing, uuid, "Referenced UUID not found in captured registries.");
                chain.pop_back(); colors[uuid] = 2; return;
            }
            if (expected != AssetType::Unknown && expected != node.type)
                issue(DependencyCode::TypeMismatch, uuid, "Reference type does not match registered resource.");
            Edges edges;
            if (node.storage != DependencyStorage::Builtin) {
                const auto root = node.storage == DependencyStorage::PublishedScriptAssembly
                    ? r.project.library_root / "ScriptAssemblies" : artifact ? r.project.artifact_root() : r.project.assets_root;
                const auto path = root / node.relative_path;
                if (node.relative_path.is_absolute() || !within(path, root)) {
                    issue(DependencyCode::UnsafePath, uuid, "Registered path escapes resource root.");
                } else if ((artifact ? artifact->missing : asset ? asset->missing : false) || !std::filesystem::is_regular_file(path)) {
                    issue(DependencyCode::Missing, uuid, "Registered resource file missing.");
                } else {
                    node.file_bytes = std::filesystem::file_size(path);
                    const auto timestamp = std::filesystem::last_write_time(path);
                    if (artifact && node.storage == DependencyStorage::Artifact) {
                        assets::ArtifactIdentity identity;
                        std::string error;
                        if (!assets::read_artifact_identity(path, identity, &error)) throw std::runtime_error(error);
                        node.format_version = identity.header.format_version;
                        if (identity.uuid != uuid || identity.header.asset_type != node.type)
                            issue(DependencyCode::StaleArtifact, uuid, "Artifact header identity/type disagrees with Registry.");
                        const auto required = node.type == AssetType::Texture ? assets::kTextureArtifactFormatVersion :
                            node.type == AssetType::Mesh ? assets::kMeshArtifactFormatVersion :
                            node.type == AssetType::Model ? assets::kModelContainerArtifactFormatVersion : assets::kJsonArtifactFormatVersion;
                        if (node.format_version != required && !(node.type == AssetType::Model && node.format_version == 1))
                            issue(DependencyCode::ReimportRequired, uuid, "Unsupported Artifact format; Reimport required.");
                        if ((artifact->file_size && artifact->file_size != node.file_bytes) ||
                            (artifact->last_write_time != std::filesystem::file_time_type{} && artifact->last_write_time != timestamp))
                            issue(DependencyCode::StaleArtifact, uuid, "Artifact changed after Registry snapshot.");
                        if (const auto it = metadata.find(uuid); it != metadata.end()) {
                            const auto& meta = *it->second;
                            if (meta.type != node.type || meta.relative_path.lexically_normal() != node.relative_path.lexically_normal() || meta.format_version != node.format_version)
                                issue(DependencyCode::StaleArtifact, uuid, "Persistent Artifact metadata disagrees with file/index.");
                            if (meta.state != assets::ArtifactLifecycleState::Valid && meta.state != assets::ArtifactLifecycleState::SourceMissing)
                                issue(DependencyCode::ReimportRequired, uuid, "Artifact lifecycle not ready for packaging.");
                            for (const auto& dep : meta.dependencies) edge(edges, dep, AssetType::Unknown);
                            source_readiness(meta);
                        }
                        if ((node.type == AssetType::Model && node.format_version == 1) || node.type == AssetType::Material)
                            if (node.file_bytes > 64ull * 1024 * 1024) throw std::runtime_error("JSON Artifact exceeds metadata read budget.");
                        artifact_edges(uuid, node.type, path, identity, edges);
                    } else if (node.type == AssetType::Prefab) {
                        const auto json = document(path);
                        scene::PrefabData data;
                        std::string error;
                        if (!assets::PrefabAssetSerializer::deserialize_from_utf8(json.dump(), data, &error)) throw std::runtime_error(error);
                        if (data.asset_uuid.uuid != uuid) throw std::runtime_error("Prefab UUID differs from Registry.");
                        references(json.at("nodes"), edges);
                        node.format_version = 1;
                    } else if (node.type == AssetType::Scene) {
                        const auto json = document(path);
                        node.format_version = json.value("version", 1u);
                        if (node.format_version < 4 || node.format_version > 6)
                            throw std::runtime_error("Scene must use supported component format (4/5/6); migrate legacy Scene first.");
                        edge(edges,scene::read_display_settings(json).environment.environment_uuid,AssetType::Environment);
                        const auto& objects = json.at("game_objects");
                        hierarchy(objects);
                        for (const auto& object : objects) {
                            references(object.at("components"), edges);
                            if (object.contains("prefab_instance")) references(Json{{"prefab_instance", object.at("prefab_instance")}}, edges);
                        }
                    } else if (node.type == AssetType::Material) {
                        ::MaterialAsset material;
                        std::string error;
                        if (!MaterialAssetSerializer::load(path, material, &error) || material.handle.uuid != uuid)
                            throw std::runtime_error("Invalid source Material: " + error);
                        node.format_version=material.source_version;
                        for(const auto& binding:material.textures)edge(edges,binding.texture_ref.uuid,AssetType::Texture);
                    } else if (node.type == AssetType::InputAction) {
                        input::InputActionAsset input;
                        const auto result = assets::InputActionAssetSerializer::load(r.project, path, input);
                        if (!result.success() || input.uuid != uuid) throw std::runtime_error("Invalid Input Action: " + result.message);
                    } else if (node.type == AssetType::CSharpScript) {
                        const auto it = r.script_assembly_dependencies.find(uuid);
                        const auto catalog_uuid = "script-assembly:" + r.project.project_uuid;
                        const auto* catalog = r.artifact_registry.find_by_uuid(catalog_uuid);
                        if (it != r.script_assembly_dependencies.end()) edge(edges, it->second, AssetType::ScriptAssembly);
                        else if (catalog && catalog->type == AssetType::ScriptAssembly) edge(edges, catalog_uuid, AssetType::ScriptAssembly);
                        else issue(DependencyCode::ScriptAssemblyMissing, uuid, "Script source needs a published assembly UUID from compilation catalog.");
                    } else if (node.type != AssetType::Font && node.type != AssetType::ScriptAssembly) {
                        issue(DependencyCode::ReimportRequired, uuid, "Runtime resource requires an indexed Artifact; source-only input cannot be packaged.");
                    }
                    if (std::filesystem::file_size(path) != node.file_bytes || std::filesystem::last_write_time(path) != timestamp)
                        issue(DependencyCode::StaleArtifact, uuid, "Resource changed during dependency collection; retry with fresh Registry snapshot.");
                }
            }
            for (const auto& [dep, type] : edges) node.dependencies.push_back(dep);
            nodes.emplace(uuid, std::move(node));
            for (const auto& [dep, type] : edges) visit(dep, type);
        } catch (const std::exception& error) {
            issue(duplicate_metadata.contains(uuid) ? DependencyCode::DuplicateUuid : DependencyCode::InvalidDocument, uuid, error.what());
        }
        chain.pop_back(); colors[uuid] = 2;
    }
    PlayerDependencyReport run() {
        report.project_uuid = r.project.project_uuid;
        report.request_generation = r.request_generation;
        if (stopped()) return std::move(report);
        std::string error;
        if (!r.project.valid(&error) || r.settings.project_uuid != r.project.project_uuid) {
            issue(DependencyCode::ProjectMismatch, {}, "Invalid project/scope: " + error); return std::move(report);
        }
        if (r.settings.format_version != core::BuildSettings::kFormatVersion) {
            issue(DependencyCode::InvalidDocument, {}, "Unsupported BuildSettings version."); return std::move(report);
        }
        for (const auto& meta : r.artifact_dependencies)
            if (!metadata.emplace(meta.uuid, &meta).second) duplicate_metadata.insert(meta.uuid);
        std::set<std::string> scenes;
        for (const auto& scene : r.settings.scenes) if (scene.enabled) {
            if (scene.asset_uuid.empty() || !scenes.insert(scene.asset_uuid).second) {
                issue(DependencyCode::DuplicateUuid, scene.asset_uuid, "Duplicate/empty enabled Scene UUID."); continue;
            }
            report.enabled_scene_uuids.push_back(scene.asset_uuid);
            visit(scene.asset_uuid, AssetType::Scene);
        }
        if (!scenes.contains(r.settings.startup_scene_uuid))
            issue(DependencyCode::Missing, r.settings.startup_scene_uuid, "Startup Scene not enabled.");
        for (const auto& uuid : r.input_action_asset_uuids) visit(uuid, AssetType::InputAction);
        for (const auto& uuid : r.environment_asset_uuids) visit(uuid, AssetType::Environment);
        for (auto& [uuid, node] : nodes) {
            // .cs is compilation evidence, never a runtime package file.
            if (node.type != AssetType::CSharpScript) report.by_type[node.type].push_back(std::move(node));
            else report.compilation_sources.push_back(std::move(node));
        }
        return std::move(report);
    }
};
} // namespace
PlayerDependencyReport PlayerDependencyCollector::collect(const PlayerDependencyRequest& request, std::stop_token cancellation) {
    try { return Collector{request, cancellation}.run(); }
    catch (const std::exception& e) {
        PlayerDependencyReport report;
        report.project_uuid = request.project.project_uuid;
        report.request_generation = request.request_generation;
        report.diagnostics.push_back({DependencySeverity::Error, DependencyCode::InternalError, {}, {}, e.what()});
        return report;
    }
}
} // namespace sentwin::build
