#pragma once

#include "PrefabData.h"
#include "CandidateSceneState.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

class Scene;
class CameraComponent;
class MeshRendererComponent;
class AssetManager;

namespace sentwin::scene {
struct GameObjectSubtreeSnapshot;
enum class PrefabSyncStatus : std::uint8_t {
    Success, NoChange, AssetMissing, AsyncResultExpired, StructuralConflict, InvalidData
};
struct PrefabSyncConflict { GameObjectId instance_root_id; PrefabNodeId node_id; std::string diagnostic; };
struct PrefabSyncResult {
    PrefabSyncStatus status = PrefabSyncStatus::NoChange;
    std::size_t instances_updated = 0;
    std::size_t fields_updated = 0;
    std::vector<PrefabSyncConflict> conflicts;
    bool success() const { return status == PrefabSyncStatus::Success || status == PrefabSyncStatus::NoChange; }
};

struct PrefabCameraChange {
    GameObjectId instance_root_id;
    GameObjectId object_id;
    PrefabNodeId node_id;
    float expected_fov;
    float next_fov;
};

struct PrefabMaterialChange {
    GameObjectId instance_root_id;
    GameObjectId object_id;
    std::string expected_override;
    std::string next_override;
    bool operator==(const PrefabMaterialChange&) const = default;
};

class PreparedPrefabMaterialSync {
public:
    void commit() noexcept;
private:
    friend class PrefabInstanceSyncService;
    Scene* scene_ = nullptr;
    std::shared_ptr<const PrefabData> next_;
    std::uint64_t generation_ = 0;
    std::vector<PrefabInstanceLink*> links_;
    std::vector<std::pair<MeshRendererComponent*, EmbeddedModelMesh>> writes_;
};

// Synchronous preparation borrows existing Scene slots. Between preparation
// and commit, only source file I/O is allowed. This never enters history.
class PreparedPrefabCameraSync {
public:
    void commit() noexcept;

private:
    friend class PrefabInstanceSyncService;
    struct CameraWrite { CameraComponent* camera; float fov; bool active; };
    Scene* scene_ = nullptr;
    std::shared_ptr<const PrefabData> next_;
    std::uint64_t generation_ = 0;
    std::vector<PrefabInstanceLink*> links_;
    std::vector<CameraWrite> writes_;
};

class PreparedModelPrefabSync {
public:
    PrefabSyncResult commit(Scene&);

private:
    friend class PrefabInstanceSyncService;
    const Scene* scene_ = nullptr;
    std::string project_;
    std::string scene_identity_;
    std::uint64_t extraction_scope_ = 0;
    std::uint64_t lifetime_ = 0;
    std::uint64_t content_ = 0;
    std::uint64_t registry_ = 0;
    std::uint64_t runtime_epoch_ = 0;
    CandidateSceneState candidate_;
    PrefabInstanceLinks links_;
    std::set<GameObjectId> replaced_meshes_;
    std::set<GameObjectId> deleted_;
    PrefabSyncResult result_;
};

class PrefabInstanceSyncService {
public:
    static PrefabSyncResult synchronize(Scene& scene, const PrefabData& updated,
        std::uint64_t generation);
    static bool prepare_camera_sync(Scene&, std::string_view expected_baseline,
        std::shared_ptr<const PrefabData> next, std::span<const PrefabCameraChange>,
        PreparedPrefabCameraSync& prepared, std::string& error);
    static bool prepare_variant_material_sync(Scene&, const PrefabData& before,
        std::shared_ptr<const PrefabData> next, const PrefabNodeId&, const std::string& slot,
        std::span<const PrefabMaterialChange>, PreparedPrefabMaterialSync&, std::string& error);
    static void refresh_saved_camera_baselines(Scene&);
    static PrefabSyncResult prepare_generated_models(Scene&, PreparedModelPrefabSync&);
    static PrefabSyncResult synchronize_generated_models(Scene&);
    static bool prepare_nested_placement(GameObjectSubtreeSnapshot&, const AssetManager&, std::string& error);
    static bool nested_placement_sources_current(const GameObjectSubtreeSnapshot&, const AssetManager&, std::string& error);
    static std::uint64_t next_source_generation(const Scene&, const AssetHandle&);
};
} // namespace sentwin::scene
