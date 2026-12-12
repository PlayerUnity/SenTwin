#include "../../src/assets/AssetUuid.h"
#include "../../src/assets/MaterialAssetSerializer.h"
#include "../../src/assets/artifact/PersistentArtifactRegistry.h"
#include "../../src/assets/import/AssimpMeshImporter.h"
#include "../../src/assets/import/ModelImportTransaction.h"
#include "../../src/assets/model/ModelPrefabData.h"
#include "../../src/assets/model/PublishedSkinBinding.h"
#include "../../src/editor/ModelImportJob.h"
#include "../../src/editor/ProjectFileOperations.h"
#include "SkinRigFixture.h"

#include <glm/gtc/matrix_transform.hpp>
#include <nlohmann/json.hpp>

#include <chrono>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <thread>

namespace {
using namespace sentwin::assets;
using json = nlohmann::json;
namespace fs = std::filesystem;

void check(bool value, const std::string& reason) {
    if (!value) throw std::runtime_error(reason);
}

struct Fixture {
    fs::path root = fs::temp_directory_path() / ("sentwin-model-prefab-" + generate_asset_uuid());
    fs::path assets = root / "Assets";
    fs::path artifacts = root / "Library/Artifacts";
    fs::path registry = root / "Library/ArtifactRegistry.registry";
    fs::path source = assets / "Parts.gltf";
    MeshImportSettings settings;
    bool keep = false;

    Fixture() { fs::create_directories(assets); }
    Fixture(fs::path location) : root(std::move(location)), keep(true) {
        fs::create_directories(assets);
    }
    ~Fixture() { std::error_code ignored; if (!keep) fs::remove_all(root, ignored); }

    json document() const {
        return json::parse(R"({
            "asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],
            "nodes":[
                {"name":"Assembly","children":[1,3]},
                {"name":"Empty A","translation":[2,0,0],"children":[2]},
                {"name":"Bolt A","mesh":0,"translation":[0,3,0],"scale":[-1,2,1]},
                {"name":"Empty B","translation":[0,0,5],"children":[4]},
                {"name":"Bolt B","mesh":0,"translation":[0,3,0],"scale":[-1,2,1]}
            ],
            "buffers":[{"uri":"Parts.bin","byteLength":112}],
            "bufferViews":[
                {"buffer":0,"byteOffset":0,"byteLength":36,"target":34962},
                {"buffer":0,"byteOffset":36,"byteLength":36,"target":34962},
                {"buffer":0,"byteOffset":72,"byteLength":6,"target":34963},
                {"buffer":0,"byteOffset":80,"byteLength":8},
                {"buffer":0,"byteOffset":88,"byteLength":24}
            ],
            "accessors":[
                {"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},
                {"bufferView":1,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,1],"max":[2,2,1]},
                {"bufferView":2,"componentType":5123,"count":3,"type":"SCALAR"},
                {"bufferView":3,"componentType":5126,"count":2,"type":"SCALAR","min":[0],"max":[1]},
                {"bufferView":4,"componentType":5126,"count":2,"type":"VEC3"}
            ],
            "meshes":[{"name":"Bolt","primitives":[
                {"attributes":{"POSITION":0},"indices":2,"material":0},
                {"attributes":{"POSITION":1},"indices":2,"material":1}
            ]}],
            "materials":[{"name":"Steel","pbrMetallicRoughness":{"baseColorTexture":{"index":0}}},
                {"name":"Paint","pbrMetallicRoughness":{"baseColorFactor":[1,0,0,1]}}],
            "textures":[{"source":0}],"images":[{"uri":"Missing.png"}]
        })");
    }

    void write_buffer() const {
        std::ofstream out(source.parent_path() / "Parts.bin", std::ios::binary);
        const float positions[]{0,0,0, 1,0,0, 0,1,0, 0,0,1, 2,0,1, 0,2,1};
        const uint16_t indices[]{0,1,2,0};
        const float animation[]{0,1, 0,0,0, 0,1,0};
        out.write(reinterpret_cast<const char*>(positions), sizeof positions);
        out.write(reinterpret_cast<const char*>(indices), sizeof indices);
        out.write(reinterpret_cast<const char*>(animation), sizeof animation);
    }

    void write(const json& model) const { std::ofstream(source) << model.dump(); }

    ModelImportResult parse() const {
        ModelImportRequest request;
        request.asset_root = assets;
        request.source_path = source;
        request.settings = settings;
        ModelImportService service;
        auto candidate = service.import_model(request, [&](const fs::path& path) {
            return snapshot_model_import_input(path, settings, {});
        });
        if (!candidate.success())
            for (const auto& message : candidate.import_result.messages)
                std::cerr << message.code << ": " << message.message << '\n';
        check(candidate.success(), "Fixture did not parse");
        return std::move(candidate.import_result);
    }

    ModelSourceMeta publish(ModelImportResult candidate) const {
        ModelImportCommitResult result;
        ModelImportCommitOptions options;
        options.asset_root = assets;
        std::string reason;
        const bool ok = ModelImportTransaction{}.commit(source, settings, candidate, result,
            &reason, artifacts, registry, options);
        check(ok, "Fixture publication failed: " + reason);
        return result.source_meta;
    }

    ModelImportJobResult job() const {
        ModelImportRequest request;
        request.source_path = source;
        request.asset_root = assets;
        request.artifact_root = artifacts;
        request.artifact_registry_path = registry;
        request.settings = settings;
        request.use_saved_settings = false;
        for (const auto& [source, target] : settings.material_remaps)
            request.material_override_paths.emplace(target, assets / "Mapped.mat");
        ModelImportJob worker;
        std::string reason;
        check(worker.start(request, &reason), "Could not start import job: " + reason);
        const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(15);
        while (!worker.result_ready() && std::chrono::steady_clock::now() < limit)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        auto result = worker.take_result();
        check(result.has_value(), "No import job result");
        return std::move(*result);
    }
};

ModelContainerIndex read_index(
    const Fixture& fixture, const PersistentArtifactRegistry& registry, const ModelSourceMeta& meta) {
    const auto* entry = registry.find_model_prefab(meta.model_prefab_uuid);
    check(entry && entry->uuid == meta.model_artifact_uuid && entry->model_generation == meta.generation,
        "Prefab UUID did not resolve to the correct Model Artifact/generation");
    ModelContainerIndex index;
    std::string error;
    const bool ok = registry.read_model_prefab(meta.model_prefab_uuid, fixture.artifacts, index, &error);
    check(ok, "Bounded Prefab metadata read failed: " + error);
    return index;
}

void stable_import() {
    Fixture fixture;
    auto model = fixture.document();
    fixture.write_buffer();
    fixture.write(model);
    fixture.settings.source_unit_scale = 2.f;
    auto first = fixture.job();
    check(first.success && !first.skipped_unchanged, "Initial import: " + first.error);
    auto original = first.commit.source_meta;
    check(original.source_uuid != original.model_artifact_uuid &&
        original.source_uuid != original.model_prefab_uuid &&
        original.model_artifact_uuid != original.model_prefab_uuid, "Source, Artifact and Prefab UUIDs must be distinct");
    check(std::ranges::any_of(original.texture_sources, [](const auto& source) { return source.missing; }),
        "Optional missing texture was not reported");

    PersistentArtifactRegistry registry;
    check(registry.load(fixture.registry), "Could not reload Registry");
    const auto index = read_index(fixture, registry, original);
    {
        const auto model_path = fixture.artifacts / registry.find(original.model_artifact_uuid)->relative_path;
        const auto copy = fixture.root / "Corrupt.model";
        fs::copy_file(model_path, copy);
        const auto flip = [&](uint64_t offset) {
            std::fstream bytes(copy, std::ios::binary | std::ios::in | std::ios::out);
            bytes.seekg(static_cast<std::streamoff>(offset));
            const auto value = bytes.get();
            bytes.seekp(static_cast<std::streamoff>(offset));
            bytes.put(static_cast<char>(value ^ 0x20));
        };
        flip(fs::file_size(copy) - 1);
        ModelContainerIndex metadata;
        ModelContainerPackage package;
        std::string error;
        check(ModelContainerIndexReader::read_metadata_only(copy, metadata, kMaxModelContainerMetadataBytes, &error) &&
            !ModelContainerIndexReader::read(copy, package, &error),
            "Template index read accessed the geometry payload or full verification missed damage");
        flip(index.header.payload.offset - 5);
        check(!ModelContainerIndexReader::read_metadata_only(copy, metadata, kMaxModelContainerMetadataBytes, &error) &&
            error.find("checksum") != std::string::npos, "Damaged Prefab index passed its checksum");
    }
    ModelPrefabData decoded;
    check(decode_model_prefab_data(index, decoded, nullptr), "Could not decode PrefabData");
    check(decoded.prefab.nodes.size() == 5 && decoded.mesh_renderers.size() == 2 &&
        index.meshes.size() == 2 && index.nodes[2].mesh_indices == index.nodes[4].mesh_indices,
        "Empty pivots, multi-material primitives or shared geometry were lost");
    check(decoded.mesh_renderers[0].ranges.size() == 2 &&
        decoded.mesh_renderers[0].ranges[0].slot_id == decoded.mesh_renderers[1].ranges[0].slot_id &&
        decoded.mesh_renderers[0].ranges[0].slot_id != decoded.mesh_renderers[0].ranges[1].slot_id,
        "Mesh references must share slots, with distinct identities for different ranges");
    for (size_t i = 0; i < index.nodes.size(); ++i) {
        const auto& local = std::get<sentwin::scene::TransformSnapshot>(decoded.prefab.nodes[i].components[0]).local;
        const auto recomposed = glm::translate(glm::mat4(1), local.position) *
            glm::mat4_cast(local.rotation) * glm::scale(glm::mat4(1), local.scale);
        for (int col = 0; col < 4; ++col)
            check(glm::length(recomposed[col] - index.nodes[i].local_transform[col]) < 0.0001f,
                "Prefab and legacy matrices disagree");
    }
    check(glm::determinant(glm::mat3(index.nodes[2].local_transform)) < 0 &&
        std::abs(index.nodes[1].local_transform[3].x - 4.0f) < 0.0001f,
        "A mirror was dropped or source unit conversion was applied twice");
    check(fixture.job().skipped_unchanged, "Unchanged template was rebuilt");
    const auto full_repeat = fixture.publish(fixture.parse());
    check(full_repeat.model_prefab_uuid == original.model_prefab_uuid &&
        full_repeat.mesh_artifact_uuids == original.mesh_artifact_uuids, "Repeated import changed UUIDs");

    const auto old_source = fixture.source;
    fixture.source = fixture.assets / "Moved" / "Assembly.gltf";
    fs::create_directories(fixture.source.parent_path());
    fs::rename(old_source, fixture.source);
    fs::rename(model_meta_path(old_source), model_meta_path(fixture.source));
    fs::rename(fixture.assets / "Parts.bin", fixture.source.parent_path() / "Parts.bin");
    PersistentArtifactRegistry rebuilt;
    check(rebuilt.repair_from_disk(fixture.assets, fixture.artifacts), "Registry rebuild failed");
    check(rebuilt.find_model_prefab(original.model_prefab_uuid) &&
        rebuilt.find_model_prefab(original.model_prefab_uuid)->source_path == fixture.source,
        "Moved source and meta did not rebuild the same Prefab identity");
    const auto before_edit = read_index(fixture, rebuilt, full_repeat);
    {
        auto context = sentwin::core::ProjectContext::legacy_development(fixture.root);
        context.assets_root = fixture.assets;
        context.library_root = fixture.root / "Library";
        PersistentArtifactRegistry startup;
        auto control = std::make_shared<RegistryVerificationControl>();
        RegistryVerificationReport report;
        check(startup.verify_index(context, true, false, control, report),
            report.issues.empty() ? "Startup Registry rebuild failed" : report.issues.front());
        read_index(fixture, startup, full_repeat);
        check(startup.indexed_artifacts().find_by_uuid(original.model_artifact_uuid) &&
            !startup.indexed_artifacts().find_by_uuid(original.model_prefab_uuid),
            "A generated template became a separate Project asset");
        const auto cache = fixture.root / "Library" / "Rebuilt.registry";
        check(startup.save(cache) && startup.load(cache) && startup.startup_index_valid(context),
            "Model generation did not survive the startup index cache");
        read_index(fixture, startup, full_repeat);
    }

    model["nodes"][0]["children"] = {3,1};
    model["nodes"][2]["name"] = "Renamed Bolt A";
    // Reorder primitives as well as nodes. Slot IDs follow their geometry and Mesh.
    std::swap(model["meshes"][0]["primitives"][0], model["meshes"][0]["primitives"][1]);
    fixture.write(model);
    const auto remapped = fixture.publish(fixture.parse());
    check(registry.load(fixture.registry), "Could not reload model after rematch");
    const auto changed = read_index(fixture, registry, remapped);
    check(changed.prefab.uuid == before_edit.prefab.uuid &&
        changed.prefab.node_ids[1] == before_edit.prefab.node_ids[3] &&
        changed.prefab.node_ids[4] == before_edit.prefab.node_ids[2] &&
        changed.nodes[4].name == "Renamed Bolt A" &&
        changed.meshes[0].mesh_ref == before_edit.meshes[1].mesh_ref &&
        changed.prefab.mesh_slots[0] == before_edit.prefab.mesh_slots[1] &&
        remapped.source_uuid == original.source_uuid &&
        remapped.model_artifact_uuid == original.model_artifact_uuid,
        "Unique geometry and hierarchy evidence failed to follow rename/reorder");

    check(registry.find(remapped.model_artifact_uuid)->relative_path !=
        rebuilt.find(full_repeat.model_artifact_uuid)->relative_path &&
        read_index(fixture, rebuilt, full_repeat).prefab.node_ids == before_edit.prefab.node_ids,
        "A previous Registry snapshot no longer opens its original data");

    model["nodes"][0]["children"].push_back(5);
    model["nodes"].push_back({{"name","New Pivot"},{"translation",{0,9,0}}});
    fixture.write(model);
    const auto added = fixture.publish(fixture.parse());
    check(registry.load(fixture.registry), "Could not reload added node");
    const auto node_id = read_index(fixture, registry, added).prefab.node_ids.back();
    model["nodes"][0]["children"].erase(2);
    model["nodes"].erase(5);
    fixture.write(model);
    fixture.publish(fixture.parse());
    model["nodes"][0]["children"].push_back(5);
    model["nodes"].push_back({{"name","New Pivot"},{"translation",{0,9,0}}});
    fixture.write(model);
    const auto readded = fixture.publish(fixture.parse());
    check(registry.load(fixture.registry) &&
        read_index(fixture, registry, readded).prefab.node_ids.back() != node_id,
        "A removed template node's identity was recycled");
}

void durable_source_node_keys() {
    Fixture fixture;
    auto model = fixture.document();
    fixture.write_buffer();
    fixture.write(model);
    auto candidate = fixture.parse();
    candidate.persistent_node_keys[2] = "dcc:bolt-part-a";
    const auto original = fixture.publish(std::move(candidate));
    model["nodes"][2]["name"] = "DCC renamed";
    model["nodes"][2]["translation"] = {0,7,0};
    fixture.write(model);
    auto edited = fixture.parse();
    edited.persistent_node_keys[2] = "dcc:bolt-part-a";
    const auto current = fixture.publish(std::move(edited));
    check(original.prefab_identities.at("nodes")[2].id == current.prefab_identities.at("nodes")[2].id,
        "A known persistent source-side node key lost its template identity");
}

void rejected_candidates() {
    Fixture fixture;
    auto model = fixture.document();
    model["nodes"][0]["children"] = {1,2};
    model["nodes"][1] = {{"name","Duplicate"},{"mesh",0}};
    model["nodes"][2] = model["nodes"][1];
    fixture.write_buffer();
    fixture.write(model);
    const auto baseline = fixture.publish(fixture.parse());
    check(fixture.job().skipped_unchanged, "An unchanged ambiguous source should remain readable");
    model["nodes"][1]["name"] = "Duplicate renamed";
    fixture.write(model);
    const auto rejected = fixture.job();
    check(!rejected.success && rejected.error.find("identity conflict") != std::string::npos,
        "Indistinguishable duplicate nodes were rebound: " + rejected.error);

    const auto meta_path = model_meta_path(fixture.source);
    const auto meta_hash = calculate_model_file_hash(meta_path);
    const auto registry_hash = calculate_model_file_hash(fixture.registry);
    const auto previous_is_readable = [&] {
        PersistentArtifactRegistry previous;
        check(previous.load(fixture.registry), "Previous Registry became unreadable");
        const auto index = read_index(fixture, previous, baseline);
        check(index.nodes.size() == 3 && index.nodes[1].name == "Duplicate",
            "A reader saw the new candidate before the metadata selector switched");
    };
    previous_is_readable();

    model["nodes"][1]["name"] = "Duplicate";
    fixture.write(model);
    using Stage = ModelImportCommitOptions::Stage;
    for (const auto phase : {Stage::Artifacts, Stage::Registry, Stage::SourceMeta}) {
        auto candidate = fixture.parse();
        ModelImportCommitOptions options;
        options.allow_publication = [&](Stage stage) {
            previous_is_readable();
            PersistentArtifactRegistry rebuilt;
            check(rebuilt.repair_from_disk(fixture.assets, fixture.artifacts), "Repair during publication failed");
            read_index(fixture, rebuilt, baseline);
            return stage != phase;
        };
        ModelImportCommitResult result;
        std::string error;
        check(!ModelImportTransaction{}.commit(fixture.source, fixture.settings, candidate,
            result, &error, fixture.artifacts, fixture.registry, options) &&
            calculate_model_file_hash(meta_path) == meta_hash &&
            calculate_model_file_hash(fixture.registry) == registry_hash,
            "Injected publication failure changed the committed generation: " + error);
        previous_is_readable();
    }

    for (const auto change : {"source", "dependency", "scope", "read-only"}) {
        auto candidate = fixture.parse();
        ModelImportCommitOptions options;
        bool current = true;
        options.scope_current = [&] { return current; };
        options.allow_publication = [&](Stage stage) {
            if (stage == Stage::SourceMeta) {
                if (std::string_view(change) == "source") std::ofstream(fixture.source, std::ios::app) << " ";
                if (std::string_view(change) == "dependency")
                    std::ofstream(fixture.assets / "Parts.bin", std::ios::binary | std::ios::app).put('x');
                if (std::string_view(change) == "scope") current = false;
                if (std::string_view(change) == "read-only")
                    fs::permissions(meta_path, fs::perms::owner_read, fs::perm_options::replace);
            }
            return true;
        };
        ModelImportCommitResult result;
        std::string error;
        const bool accepted = ModelImportTransaction{}.commit(fixture.source, fixture.settings, candidate,
            result, &error, fixture.artifacts, fixture.registry, options);
        fs::permissions(meta_path, fs::perms::owner_all, fs::perm_options::replace);
        fixture.write(model);
        fixture.write_buffer();
        check(!accepted && calculate_model_file_hash(meta_path) == meta_hash &&
            calculate_model_file_hash(fixture.registry) == registry_hash,
            std::string("Commit accepted an obsolete or unwritable candidate: ") + change);
        previous_is_readable();
    }
}

void migrate_legacy_and_exclude_animation() {
    Fixture fixture;
    auto model = fixture.document();
    fixture.write_buffer();
    fixture.write(model);
    const auto first = fixture.parse();
    ModelSourceMeta meta;
    auto legacy_import = first;
    std::string error;
    check(prepare_model_source_meta(fixture.source, fixture.settings, legacy_import, meta, &error),
        "Could not prepare legacy metadata: " + error);
    meta.version = 4;
    meta.model_artifact_version = kModelContainerArtifactFormatVersion;
    meta.mesh_artifact_version = kModelContainerArtifactFormatVersion;
    check(save_model_source_meta(meta, model_meta_path(fixture.source), &error), "Could not save legacy meta");
    ModelContainerPackage package;
    check(pack_model_container(*legacy_import.model, legacy_import.meshes, package, &error), "Could not pack legacy model");
    package.index.header.index_version = 2;
    const auto legacy_path = fixture.artifacts / "models" / (meta.model_artifact_uuid + ".model");
    check(ModelContainerIndexWriter::write(package, legacy_path, &error), "Could not write legacy container");
    PersistentArtifactRegistry legacy_registry;
    legacy_registry.update_model_import(meta, legacy_import);
    check(legacy_registry.save(fixture.registry, &error), "Could not save legacy Registry");
    ModelContainerIndex old;
    check(ModelContainerIndexReader::read_metadata_only(legacy_path, old, kMaxModelContainerMetadataBytes, &error) &&
        old.prefab.uuid.empty(), "Legacy metadata reader required a generated template");
    const auto upgraded = fixture.job();
    check(upgraded.success && !upgraded.skipped_unchanged && !upgraded.commit.source_meta.model_prefab_uuid.empty() &&
        upgraded.commit.source_meta.model_artifact_uuid == meta.model_artifact_uuid &&
        upgraded.commit.source_meta.mesh_artifact_uuids == meta.mesh_artifact_uuids &&
        upgraded.commit.source_meta.material_artifact_uuids == meta.material_artifact_uuids,
        "Legacy model remained stuck in the fast path or changed UUIDs: " + upgraded.error);
    check(ModelContainerIndexReader::read_metadata_only(legacy_path, old, kMaxModelContainerMetadataBytes, &error) &&
        old.header.index_version == 2, "Migration overwrote the old Artifact");

    fixture.settings.import_animations = false;
    model["animations"] = json::parse(R"([{"samplers":[{"input":3,"output":4}],
        "channels":[{"sampler":0,"target":{"node":2,"path":"translation"}}]}])");
    fixture.write(model);
    const auto animated = fixture.job();
    check(animated.success && animated.import.import_result.has_deformation &&
        !animated.commit.source_meta.model_prefab_diagnostic.empty(), "Animation was published as a static template");
    PersistentArtifactRegistry registry;
    check(registry.load(fixture.registry) && !registry.find_model_prefab(upgraded.commit.source_meta.model_prefab_uuid) &&
        registry.find(meta.model_artifact_uuid), "Exclusion removed the legacy Model path or exposed a static template");
}

void import_after_project_delete() {
    using namespace sentwin::editor;
    Fixture fixture;
    const auto model = fixture.document();
    fixture.write_buffer();
    fixture.write(model);
    auto parsed = fixture.parse();
    const auto old_importer_material_id = parsed.materials.front()->handle.uuid;
    const auto original = fixture.publish(std::move(parsed));
    ProjectFileOperationRequest removal;
    removal.project = sentwin::core::ProjectContext::legacy_development(fixture.root, "Model deletion fixture");
    removal.project.assets_root = fixture.assets;
    removal.project.library_root = fixture.artifacts.parent_path();
    removal.source = fixture.source;
    removal.operation = ProjectFileOperation::Remove;
    const auto deleted = perform_project_file_operation(removal);
    check(deleted.success && !fs::exists(fixture.source) && !fs::exists(model_meta_path(fixture.source)) &&
        fs::exists(deleted.recovery_path) && fs::exists(model_meta_path(deleted.recovery_path)),
        "Project deletion did not remove the live source and sidecar together: " + deleted.error);

    PersistentArtifactRegistry registry;
    std::string error;
    check(registry.load(fixture.registry, &error), error);
    check(registry.entries_for_source(original.source_uuid).empty() &&
        registry.source_state(original.source_uuid) == ArtifactLifecycleState::Deleted,
        "Project deletion kept exclusive resources registered");
    for (const auto& [uuid, path] : original.artifact_paths) {
        (void)uuid;
        check(!fs::exists(fixture.artifacts / path) &&
            fs::exists(deleted.recovery_path.parent_path() / "artifacts" / path),
            "An exclusive Artifact remained live or was lost from recovery");
    }

    // A Registry left by the old deletion path may still contain material
    // entries keyed by the importer-derived ID, even after their files vanished.
    PersistentArtifactEntry stale;
    stale.uuid = old_importer_material_id;
    stale.type = AssetType::Material;
    stale.relative_path = fs::path("materials") / (stale.uuid + ".material");
    stale.source_uuid = original.source_uuid;
    stale.source_path = fixture.source;
    stale.state = ArtifactLifecycleState::ArtifactMissing;
    registry.upsert(stale);
    check(registry.save(fixture.registry, &error), error);

    fixture.write(model);
    const auto imported = fixture.job();
    check(imported.success, "Import after deletion failed: " + imported.error);
    const auto& replacement = imported.commit.source_meta;
    check(replacement.source_uuid != original.source_uuid &&
        replacement.model_artifact_uuid != original.model_artifact_uuid &&
        replacement.model_prefab_uuid != original.model_prefab_uuid &&
        !replacement.artifact_paths.contains(old_importer_material_id),
        "A same-path new import reused an identity from the deleted model");
    check(registry.load(fixture.registry, &error) &&
        registry.find(replacement.model_artifact_uuid) && !registry.find(original.model_artifact_uuid), error);
    read_index(fixture, registry, replacement);

    const auto reimport = fixture.job();
    ModelSourceMeta persisted;
    check(reimport.success && reimport.skipped_unchanged &&
        load_model_source_meta(model_meta_path(fixture.source), persisted, &error) &&
        persisted.model_artifact_uuid == replacement.model_artifact_uuid &&
        persisted.generation == replacement.generation,
        "Reimport of the current model changed its published identity");
}

void migrate_flat_artifact_without_sidecar() {
    Fixture fixture;
    fixture.write_buffer();
    fixture.write(fixture.document());
    const auto imported = fixture.parse();
    const auto legacy_id = imported.model->handle.uuid;
    const auto legacy_path = fixture.artifacts / "models" / (legacy_id + ".model");
    std::string error;
    check(ModelArtifactWriter::write(*imported.model, legacy_path, &error), error);
    const auto migrated = fixture.job();
    check(migrated.success && migrated.commit.source_meta.model_artifact_uuid == legacy_id &&
        fs::exists(legacy_path), "Migration lost the verified pre-sidecar Artifact identity: " + migrated.error);
}

void multi_range_and_unrepresentable_transform() {
    Fixture fixture;
    fixture.write_buffer();
    fixture.write(fixture.document());
    auto candidate = fixture.parse();
    auto& model = *candidate.model;
    auto& mesh = *candidate.meshes.front();
    // The converter currently splits glTF primitives. Synthesize the other
    // supported container shape: two material ranges in one Mesh.
    mesh.geometry = {};
    mesh.lod_indices.clear();
    mesh.chunks.clear();
    mesh.geometry.vertices.positions = {{0,0,0},{1,0,0},{0,1,0},{0,0,1},{2,0,1},{0,2,1}};
    mesh.geometry.indices = {0,1,2,3,4,5};
    mesh.submeshes = {{0,3,0,candidate.materials[0]->handle}, {3,3,0,candidate.materials[1]->handle}};
    mesh.recalculate_bounds();
    for (auto& range : mesh.submeshes) range.bounds = mesh.bounds;
    candidate.meshes.resize(1);
    model.mesh_refs.resize(1);
    for (auto& node : model.nodes)
        if (!node.mesh_refs.empty()) {node.mesh_refs = {mesh.handle}; node.local_bounds = mesh.bounds;}
    model.recalculate_hierarchy_bounds();
    auto& stats = candidate.statistics;
    stats.mesh_count = 1; stats.vertex_count = 6; stats.index_count = 6; stats.submesh_count = 2;
    stats.chunk_count = 0; stats.lod_count = 0; stats.meshlet_count = 0;
    const auto meta = fixture.publish(candidate);
    PersistentArtifactRegistry registry;
    check(registry.load(fixture.registry), "Could not read multi-range Registry");
    const auto index = read_index(fixture, registry, meta);
    ModelPrefabData data;
    check(decode_model_prefab_data(index, data, nullptr) && data.mesh_renderers.size() == 2 &&
        data.mesh_renderers[0].ranges[0].mesh == data.mesh_renderers[0].ranges[1].mesh &&
        data.mesh_renderers[0].ranges[0].range.first_index == 0 &&
        data.mesh_renderers[0].ranges[1].range.first_index == 3 &&
        data.mesh_renderers[0].ranges[0].slot_id != data.mesh_renderers[0].ranges[1].slot_id,
        "One Mesh with multiple ranges lost a range or slot");

    candidate.input = snapshot_model_import_input(fixture.source, fixture.settings, {});
    candidate.model->nodes[0].local_transform[1].x = .25f; // Shear on the model root.
    candidate.model->recalculate_hierarchy_bounds();
    ModelImportCommitResult result;
    std::string error;
    check(!ModelImportTransaction{}.commit(fixture.source, fixture.settings, candidate,
        result, &error, fixture.artifacts, fixture.registry) &&
        error.find("local transform") != std::string::npos, "Shear was silently lost: " + error);
    check(registry.load(fixture.registry), "Shear damaged Registry");
    read_index(fixture, registry, meta);
}
} // namespace

int model_prefab_import_tests() {
    try {
        stable_import();
        durable_source_node_keys();
        rejected_candidates();
        migrate_legacy_and_exclude_animation();
        migrate_flat_artifact_without_sidecar();
        import_after_project_delete();
        multi_range_and_unrepresentable_transform();
        std::cout << "Model Prefab import, identity and publication tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

int prepare_model_prefab_placement_fixture(const std::filesystem::path& path) {
    try {
        const auto root = fs::absolute(path).lexically_normal();
        check(root.filename().string() == "resource-acceptance-model-prefab-placement" &&
            root.parent_path().filename() == "Testing", "Invalid placement fixture directory");
        Fixture fixture(root);
        fixture.write_buffer();
        auto document = fixture.document();
        document["nodes"][0]["translation"] = {.25, .5, 0};
        // Two independently drawn parts, each with two materials. Sharing
        // across instances is tested with identical per-instance geometry.
        auto second_mesh = document["meshes"].at(0);
        second_mesh["name"] = "Bracket";
        document["meshes"].push_back(std::move(second_mesh));
        document["nodes"][4]["mesh"] = 1;
        for (auto& material : document["materials"]) material["doubleSided"] = true;
        fixture.write(document);
        const auto imported = fixture.job();
        check(imported.success, "Placement fixture import failed: " + imported.error);
        ModelSourceMeta meta;
        check(load_model_source_meta(model_meta_path(fixture.source), meta) && !meta.model_prefab_uuid.empty(),
            "Placement fixture has no published Prefab");
        ::MaterialAsset mapped;
        mapped.handle.uuid = "740abfba-3201-4340-a52b-8bcc17a9bdab";
        mapped.name = "Mapped";
        mapped.double_sided = true;
        mapped.material.base_color = {.2f, .3f, .6f};
        ::MaterialAsset override = mapped;
        override.handle.uuid = "740abfba-3201-4340-a52b-8bcc17a9bdac";
        override.name = "Override";
        override.material.base_color = {.8f, .3f, .1f};
        std::string material_error;
        check(MaterialAssetSerializer::save(mapped, fixture.assets / "Mapped.mat", &material_error) &&
            MaterialAssetSerializer::save(override, fixture.assets / "Override.mat", &material_error),
            "Could not prepare placement materials: " + material_error);
        check(!meta.material_artifact_uuids.empty(), "Placement fixture has no imported materials");
        fixture.settings.material_remaps[meta.material_artifact_uuids.front()] = mapped.handle.uuid;
        const auto remapped = fixture.job();
        check(remapped.success && load_model_source_meta(model_meta_path(fixture.source), meta),
            "Placement fixture material mapping failed: " + remapped.error);
        const std::string project_id = "740abfba-3201-4340-a52b-8bcc17a9bdaa";
        std::ofstream(root / "Placement.project") << json{
            {"format_version", 1}, {"engine_version", "0.1.0"},
            {"project_name", "Model Prefab placement validation"}, {"project_uuid", project_id},
            {"assets_directory", "Assets"}, {"library_directory", "Library"},
            {"logs_directory", "Logs"}, {"temp_directory", "Temp"},
            {"project_settings_directory", "ProjectSettings"}}.dump(2);
        const json row{{"relative_source", "Parts.gltf"}, {"source_uuid", meta.source_uuid},
            {"model_uuid", meta.model_artifact_uuid}};
        std::ofstream(root / "ResourceAcceptance.json") << json{
            {"format_version", 1}, {"allow_scene_mutation", true}, {"project_uuid", project_id},
            {"override_material_uuid", override.handle.uuid},
            {"models", json::array({row})}}.dump(2);
        std::ofstream(fixture.assets / "Empty.scene") << json{
            {"version", 6}, {"name", "Placement validation"}, {"game_objects", json::array()}}.dump(2);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

int prepare_model_prefab_reimport_fixture(const std::filesystem::path& path) {
    try {
        const auto root = fs::absolute(path).lexically_normal();
        check((root.filename() == "model-prefab-reimport" || root.filename() == "model-prefab-variant" ||
            root.filename() == "model-prefab-nesting") &&
            root.parent_path().filename() == "Testing",
            "Invalid reimport fixture directory");
        Fixture fixture(root);
        fs::remove(model_meta_path(fixture.source));
        fs::remove(fixture.registry);
        fixture.write_buffer();
        auto model = fixture.document();
        const std::vector<std::string> extra{"Pure Gone", "Referenced Gone", "Authored Gone", "Suppressed", "Same Name"};
        for (const auto& name : extra) {
            model["nodes"][0]["children"].push_back(model["nodes"].size());
            model["nodes"].push_back({{"name", name}});
        }
        auto old_geometry = model["meshes"][0]["primitives"][0];
        old_geometry["material"] = model["materials"].size();
        model["materials"].push_back({{"name", "Retired Material"}});
        model["nodes"][7]["mesh"] = 1;
        model["meshes"].push_back({{"name", "Retired Mesh"}, {"primitives", json::array({old_geometry})}});
        const auto parse = [&](bool replacement) {
            auto parsed = fixture.parse();
            for (std::size_t i = 0; i < parsed.model->nodes.size(); ++i) {
                const auto& name = parsed.model->nodes[i].name;
                parsed.persistent_node_keys[i] = name == "Same Name" && replacement ? "replacement" : name;
            }
            return parsed;
        };
        fixture.write(model);
        const auto baseline = fixture.publish(parse(false));
        ::MaterialAsset custom;
        custom.handle.uuid = "9a15123c-c47f-565b-b833-7dd35c25e794";
        custom.name = "Override";
        check(MaterialAssetSerializer::save(custom, fixture.assets / "Override.mat"), "Cannot save fixture Material");
        custom.handle.uuid = "9a15123d-c47f-565b-b833-7dd35c25e794";
        custom.name = "Mapped";
        check(MaterialAssetSerializer::save(custom, fixture.assets / "Mapped.mat"), "Cannot save mapped fixture Material");
        const auto meta_file = model_meta_path(fixture.source);
        const auto copy = [](const auto& from, const auto& to) {
            fs::copy_file(from, to, fs::copy_options::overwrite_existing);
        };
        copy(fixture.registry, root / "Baseline.registry");
        copy(meta_file, root / "Baseline.meta");

        model["nodes"][0]["children"] = {3, 1, 8, 9, 10};
        model["nodes"][1]["children"] = json::array();
        model["nodes"][3]["children"] = {2, 4};
        model["nodes"][2]["translation"] = {1, 6, 0};
        model["nodes"][2]["rotation"] = {0, 0, .38268343f, .92387953f};
        model["nodes"].push_back({{"name", "New Pivot"}});
        model["nodes"][7].erase("mesh");
        model["meshes"].erase(1);
        model["materials"].erase(2);
        model["meshes"][0]["primitives"].erase(1);
        fixture.settings.material_remaps[baseline.material_artifact_uuids.front()] = custom.handle.uuid;
        fixture.write(model);
        {
            auto rejected = parse(true);
            ModelImportCommitOptions options;
            options.asset_root = fixture.assets;
            options.allow_publication = [](auto stage) { return stage != ModelImportCommitOptions::Stage::Registry; };
            ModelImportCommitResult ignored;
            std::string error;
            check(!ModelImportTransaction{}.commit(fixture.source, fixture.settings, rejected,
                ignored, &error, fixture.artifacts, fixture.registry, options) &&
                calculate_model_file_hash(fixture.registry) == calculate_model_file_hash(root / "Baseline.registry") &&
                calculate_model_file_hash(meta_file) == calculate_model_file_hash(root / "Baseline.meta"),
                "Rejected asset candidate advanced the baseline: " + error);
        }
        const auto generation = fixture.publish(parse(true));
        check(generation.generation != baseline.generation && generation.model_prefab_uuid == baseline.model_prefab_uuid,
            "Reimport fixture did not publish another generation of the same Prefab");
        copy(fixture.registry, root / "Next.registry");
        copy(meta_file, root / "Next.meta");
        copy(root / "Baseline.registry", fixture.registry);
        copy(root / "Baseline.meta", meta_file);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

int model_skin_import_tests() {
    using namespace sentwin::assets;
    try {
        Fixture fixture;
        fixture.source = fixture.assets / "Rig.gltf";
        const auto source_meta_path = model_meta_path(fixture.source);
        sentwin::test::write_skin_rig(fixture.source);
        const auto legacy = fixture.publish(fixture.parse());
        fixture.settings.enable_skinning = true;
        const auto first = fixture.publish(fixture.parse());
        check(legacy.source_uuid == first.source_uuid && legacy.model_artifact_uuid == first.model_artifact_uuid &&
            legacy.mesh_artifact_uuids == first.mesh_artifact_uuids &&
            legacy.material_artifact_uuids == first.material_artifact_uuids,
            "Opting an existing model into Rig replaced published asset identities");
        auto document = json::parse(std::ifstream(fixture.source));
        document["asset"]["generator"] = "Repeated rig fixture";
        fixture.write(document);
        const auto second = fixture.publish(fixture.parse());
        check(first.skeleton_artifact_uuid == second.skeleton_artifact_uuid &&
            first.model_prefab_uuid == second.model_prefab_uuid &&
            first.mesh_artifact_uuids == second.mesh_artifact_uuids && first.generation != second.generation,
            "Compatible rig reimport changed persistent identities");
        const auto model_path = fixture.artifacts /
            model_owned_artifact_path(second, second.model_artifact_uuid, "models", ".model");
        const auto skeleton_path = fixture.artifacts /
            model_owned_artifact_path(second, second.skeleton_artifact_uuid, "skeletons", ".skeleton");
        ModelContainerPackage package;
        SkeletonAsset skeleton;
        std::string error;
        check(ModelContainerIndexReader::read(model_path, package, &error) &&
            ModelArtifactReader::read(skeleton_path, skeleton, &error) &&
            validate_skeleton_container(skeleton, package.index, &error), error);
        check(package.index.header.index_version == 4 && skeleton.bones.size() == 2 && skeleton.meshes.size() == 1 &&
            skeleton.bones[1].parent == skeleton.bones[0].node, "Missing versioned skeleton hierarchy");
        auto absent_joint = skeleton;
        absent_joint.bones.pop_back();
        check(!absent_joint.validate(&error), "A missing palette bone was accepted");
        std::vector<std::shared_ptr<MeshAsset>> meshes;
        check(unpack_model_container_meshes(package, meshes, &error) && meshes.size() == 1 &&
            meshes.front()->skin_enabled, error);
        const auto& vertices = meshes.front()->geometry.vertices;
        check(valid_skin_weights(vertices, 2), "Invalid packaged weights");
        auto nonfinite_weights = vertices;
        nonfinite_weights.bone_weights[0].x = std::numeric_limits<float>::infinity();
        check(!valid_skin_weights(nonfinite_weights, 2), "Non-finite weight was accepted");
        std::vector<glm::mat4> pose(2, glm::mat4(1.f));
        const auto joint = std::ranges::find(skeleton.meshes[0].joints, skeleton.bones[1].node, &SkinJoint::bone);
        check(joint != skeleton.meshes[0].joints.end(), "Tip joint missing from the stable mesh palette");
        const auto tip = static_cast<std::size_t>(joint - skeleton.meshes[0].joints.begin());
        Aabb posed = Aabb::invalid();
        for (std::size_t i = 0; i < vertices.positions.size(); ++i)
            check(glm::distance(skin_position(vertices, i, pose), vertices.positions[i]) < 1e-5f, "Bind pose differs from the imported vertex");
        pose[tip][3].x = 1.f;
        for (std::size_t i = 0; i < vertices.positions.size(); ++i) {
            const auto original = vertices.positions[i];
            const auto expected = original + glm::vec3(original.x > 0.f ? 1.f : 0.f, 0, 0);
            const auto actual = skin_position(vertices, i, pose);
            check(glm::distance(actual, expected) < 1e-5f, "Non-bind position differs from the known deformation");
            posed.expand(actual);
        }
        check(std::abs(posed.max.x - 1.6f) < 1e-5f && std::abs(posed.min.x + .6f) < 1e-5f,
            "Posed AABB does not contain the exact deformed vertices");

        const auto baseline = calculate_model_file_hash(source_meta_path);
        const auto registry = calculate_model_file_hash(fixture.registry);
        const auto bytes = calculate_model_file_hash(model_path);
        for (int defect = 0; defect < 4; ++defect) {
            sentwin::test::write_skin_rig(fixture.source, defect == 0, defect == 1, defect == 2, defect == 3);
            ModelImportRequest request;
            request.source_path = fixture.source;
            request.asset_root = fixture.assets;
            request.settings = fixture.settings;
            auto candidate = ModelImportService{}.import_model(request, [&](const auto& path) {
                return snapshot_model_import_input(path, fixture.settings, {});
            });
            ModelImportCommitOptions options;
            options.asset_root = fixture.assets;
            ModelImportCommitResult rejected;
            check(!candidate.success() || !ModelImportTransaction{}.commit(fixture.source, fixture.settings,
                candidate.import_result, rejected, &error, fixture.artifacts, fixture.registry, options),
                "Invalid rig publication unexpectedly succeeded for defect " + std::to_string(defect));
            check(baseline == calculate_model_file_hash(source_meta_path) &&
                registry == calculate_model_file_hash(fixture.registry) && bytes == calculate_model_file_hash(model_path),
                "Rejected rig changed an existing publication");
        }
        std::cout << "Two-bone import, stable reimport, bind and posed vertices/Bounds, rejected candidate rollback passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

int model_animation_import_tests() {
    try {
        Fixture fixture;
        fixture.source = fixture.assets / "Rig.gltf";
        fixture.settings.enable_skinning = true;
        fixture.settings.enable_model_animation = true;
        sentwin::test::write_animated_rig(fixture.source);
        const auto first = fixture.publish(fixture.parse());
        const auto read_clips = [&](const ModelSourceMeta& meta) {
            std::vector<AnimationAsset> clips;
            std::string error;
            for (const auto& evidence : meta.prefab_identities.at("animations")) {
                auto& clip = clips.emplace_back();
                check(ModelArtifactReader::read(fixture.artifacts / model_owned_artifact_path(meta,
                    evidence.id, "animations", ".animation"), clip, &error), error);
            }
            return clips;
        };
        const auto clips = read_clips(first);
        const auto stretch = std::ranges::find(clips, "Stretch", &AnimationAsset::name);
        const auto bend = std::ranges::find(clips, "Bend", &AnimationAsset::name);
        check(clips.size() == 2 && stretch != clips.end() && bend != clips.end() &&
            stretch->tracks[0].bone == bend->tracks[0].bone && stretch->tracks[0].rotations.empty(),
            "Missing stable joint ID or fabricated channels");
        const auto mix = [](const auto& a, const auto& b, float fraction) { return glm::mix(a, b, fraction); };
        const double sample = stretch->sample_time(1.4, true);
        check(std::abs(sample - .4) < 1e-6 && stretch->sample_time(2, false) == 1. &&
            std::abs(sample_animation_keys(stretch->tracks[0].translations, sample, glm::vec3{}, mix).x - .5f) < 1e-4 &&
            std::abs(sample_animation_keys(bend->tracks[0].scales, sample, glm::vec3{}, mix).x - 1.5f) < 1e-4,
            "Clip interpolation, clamp or loop is wrong");
        const auto rotation = sample_animation_keys(bend->tracks[0].rotations, sample, glm::quat(1, 0, 0, 0),
            [](auto a, auto b, float t) { return glm::slerp(a, b, t); });
        check(glm::distance(rotation * glm::vec3(1,0,0), glm::vec3(.70710678f,.70710678f,0)) < 1e-4f,
            "Known quaternion sample is wrong");
        auto invalid = *stretch;
        invalid.tracks[0].translations[1].seconds = invalid.tracks[0].translations[0].seconds;
        check(!invalid.validate(), "Duplicate key times were accepted");
        invalid = *bend;
        invalid.tracks[0].rotations[0].value = glm::quat(0,0,0,0);
        check(!invalid.validate(), "Invalid rotation was accepted");

        sentwin::test::write_animated_rig(fixture.source, 1.25f);
        auto edited = json::parse(std::ifstream(fixture.source));
        edited["animations"][0]["name"] = "Retimed Stretch";
        std::swap(edited["animations"][0], edited["animations"][1]);
        fixture.write(edited);
        const auto next = fixture.publish(fixture.parse());
        const auto updated = read_clips(next);
        const auto retimed = std::ranges::find(updated, "Retimed Stretch", &AnimationAsset::name);
        const auto reordered = std::ranges::find(updated, "Bend", &AnimationAsset::name);
        check(updated.size() == 2 && retimed != updated.end() && reordered != updated.end() &&
            retimed->handle == stretch->handle && reordered->handle == bend->handle &&
            std::abs(retimed->tracks[0].translations.back().value.x - 1.25f) < 1e-5f,
            "Clip UUID changed after source rename, reorder or key edit");
        const auto saved_meta = calculate_model_file_hash(model_meta_path(fixture.source));
        for (int defect = 0; defect < 4; ++defect) {
            sentwin::test::write_animated_rig(fixture.source, 1.f, defect == 0, defect == 1, defect == 2);
            if (defect == 3) {
                auto lost_track = json::parse(std::ifstream(fixture.source));
                lost_track["animations"][1]["channels"].erase(1);
                fixture.write(lost_track);
            }
            ModelImportRequest request;
            request.source_path = fixture.source;
            request.asset_root = fixture.assets;
            request.settings = fixture.settings;
            auto candidate = ModelImportService{}.import_model(request, [&](const auto& path) {
                return snapshot_model_import_input(path, fixture.settings, {});
            });
            ModelImportCommitOptions options;
            options.asset_root = fixture.assets;
            ModelImportCommitResult ignored;
            std::string error;
            check(!candidate.success() || !ModelImportTransaction{}.commit(fixture.source, fixture.settings,
                candidate.import_result, ignored, &error, fixture.artifacts, fixture.registry, options),
                "Unsupported, wrong-target or ambiguous Clip was published");
            check(saved_meta == calculate_model_file_hash(model_meta_path(fixture.source)),
                "Rejected Clip changed the available publication");
        }
        Fixture binary;
        binary.source = binary.assets / "Rig.gltf";
        binary.settings = fixture.settings;
        binary.settings.source_unit_scale = 2.f;
        sentwin::test::write_animated_rig(binary.source);
        auto glb_document = json::parse(std::ifstream(binary.source));
        glb_document["buffers"][0].erase("uri");
        auto json_bytes = glb_document.dump();
        while (json_bytes.size() % 4) json_bytes.push_back(' ');
        std::ifstream payload(binary.assets / "Rig.bin", std::ios::binary);
        const std::string bin_bytes{std::istreambuf_iterator<char>(payload), std::istreambuf_iterator<char>()};
        binary.source.replace_extension(".glb");
        std::ofstream glb(binary.source, std::ios::binary);
        const auto emit = [&](std::initializer_list<uint32_t> values) {
            for (auto value : values) glb.write(reinterpret_cast<const char*>(&value), sizeof value);
        };
        emit({0x46546c67, 2, uint32_t(28 + json_bytes.size() + bin_bytes.size())});
        emit({uint32_t(json_bytes.size()), 0x4e4f534a});
        glb.write(json_bytes.data(), json_bytes.size());
        emit({uint32_t(bin_bytes.size()), 0x004e4942});
        glb.write(bin_bytes.data(), bin_bytes.size());
        glb.close();
        check(bool(glb), "Could not write binary animation fixture");
        const auto imported = binary.parse();
        check(imported.animations.size() == 2 &&
            std::abs(imported.animations[0].clip->tracks[0].translations.back().value.x - 2.f) < 1e-5f,
            "GLB translation import did not apply the selected source unit exactly once");
        (void)binary.publish(imported);
        std::cout << "glTF/GLB Clip import, stable Clip and joint IDs, TRS interpolation, loop/clamp and rejected publication passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
