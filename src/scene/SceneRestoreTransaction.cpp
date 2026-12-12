#include "SceneRestoreTransaction.h"

#include "CameraComponent.h"
#include "DirectionalLightComponent.h"
#include "MeshRendererComponent.h"
#include "ModelComponent.h"
#include "Scene.h"

#include <exception>
#include <utility>

namespace sentwin::scene {

namespace {

SceneRestoreResult failure(SceneRestoreStatus status, std::string text) {
    return {status, std::move(text)};
}

} // namespace

struct SceneRestoreTransaction::Impl {
    CandidateSceneState candidate;
    bool has_candidate = false;

    GameObjectContainer old_game_objects;
    PrefabInstanceLinks old_prefab_links;
    CameraObject old_camera;
    LightObject old_light;
    ViewDisplaySettings old_display;
    std::vector<std::unique_ptr<ModelInstance>> old_model_instances;
    std::vector<Scene::PendingModelInstance> old_pending_models;
    std::vector<Scene::MissingModelInstance> old_missing_models;
    std::unordered_map<GameObjectId, std::uint64_t> old_model_generations;
    std::unordered_map<GameObjectId, std::uint64_t> old_mesh_generations;
    std::unordered_map<GameObjectId, std::uint64_t> old_material_generations;
    std::unordered_map<GameObjectId, std::string> old_mesh_refs;
    std::unordered_map<GameObjectId, std::string> old_material_refs;
    std::unordered_map<std::string, std::uint32_t> old_mesh_ref_counts;
    std::unordered_map<std::string, std::uint32_t> old_material_ref_counts;
    std::vector<Scene::PendingParentBinding> old_parent_bindings;
    SceneRenderData old_render_data;
    std::uint64_t old_content_generation = 0;
    std::uint64_t old_camera_generation = 0;
    std::uint64_t old_lighting_generation = 0;
    std::uint64_t old_local_lighting_generation = 0;
    std::uint64_t old_mesh_renderer_generation = 0;
    std::uint64_t old_material_binding_generation = 0;
    std::uint64_t old_lifetime_generation = 0;
    bool old_render_dirty = false;
    bool old_requires_migration = false;
    std::uint64_t old_runtime_epoch = 0;
    std::uint64_t old_play_session_generation = 0;
    bool old_runtime_updates_enabled = false;
    bool old_runtime_requests_allowed = true;
    bool old_runtime_stop_requested = false;
    bool old_runtime_paused = false;
    std::uint64_t old_runtime_tick_count = 0;
    double old_runtime_elapsed_seconds = 0.0;
    bool has_old_state = false;
};

SceneRestoreTransaction::SceneRestoreTransaction(
    Scene& scene,
    sentwin::editor::PlayIdentityModel& identities,
    SceneRestoreCallbacks callbacks)
    : impl_(std::make_unique<Impl>()),
      scene_(scene),
      identities_(identities),
      callbacks_(std::move(callbacks)) {}

SceneRestoreTransaction::~SceneRestoreTransaction() {
    if (phase_ == SceneRestorePhase::Committed) (void)rollback();
}

const CandidateSceneState* SceneRestoreTransaction::candidate() const noexcept {
    return impl_->has_candidate ? &impl_->candidate : nullptr;
}

SceneRestoreResult SceneRestoreTransaction::prepare(
    const SceneAuthoringSnapshot& snapshot,
    const CandidateAssetResolver& resolver) {
    if (phase_ != SceneRestorePhase::Idle)
        return failure(SceneRestoreStatus::InvalidPhase,
            "Scene restore prepare requires Idle phase");
    CandidateSceneState candidate;
    const CandidateSceneStateResult result =
        build_candidate_scene_state(snapshot, candidate, resolver);
    if (!result.success()) {
        phase_ = SceneRestorePhase::Failed;
        return failure(
            result.status == CandidateSceneStateStatus::InvalidSnapshot
                ? SceneRestoreStatus::InvalidSnapshot
                : SceneRestoreStatus::CandidateBuildFailed,
            result.diagnostic);
    }
    impl_->candidate = std::move(candidate);
    impl_->has_candidate = true;
    phase_ = SceneRestorePhase::Prepared;
    return {};
}

SceneRestoreResult SceneRestoreTransaction::commit() {
    if (phase_ != SceneRestorePhase::Prepared || !impl_->has_candidate)
        return failure(SceneRestoreStatus::InvalidPhase,
            "Scene restore commit requires Prepared phase");
    if (!identities_.exit_started())
        return failure(SceneRestoreStatus::IdentityMismatch,
            "Play exit must begin before restoring the authoring Scene");

    try {
        using std::swap;
        swap(scene_.game_objects_, impl_->old_game_objects);
        swap(scene_.prefab_instance_links_, impl_->old_prefab_links);
        swap(scene_.model_instances_, impl_->old_model_instances);
        swap(scene_.pending_model_instances_, impl_->old_pending_models);
        swap(scene_.missing_model_instances_, impl_->old_missing_models);
        swap(scene_.model_runtime_generations_, impl_->old_model_generations);
        swap(scene_.mesh_reference_generations_, impl_->old_mesh_generations);
        swap(scene_.material_reference_generations_, impl_->old_material_generations);
        swap(scene_.mesh_renderer_mesh_runtime_refs_, impl_->old_mesh_refs);
        swap(scene_.mesh_renderer_material_runtime_refs_, impl_->old_material_refs);
        swap(scene_.mesh_runtime_reference_counts_, impl_->old_mesh_ref_counts);
        swap(scene_.material_runtime_reference_counts_, impl_->old_material_ref_counts);
        swap(scene_.pending_parent_bindings_, impl_->old_parent_bindings);
        swap(scene_.game_camera_, impl_->old_camera);
        swap(scene_.directional_light_, impl_->old_light);
        swap(scene_.display_settings_, impl_->old_display);
        swap(scene_.render_data_cache_, impl_->old_render_data);
        impl_->old_content_generation = scene_.content_generation_;
        impl_->old_camera_generation = scene_.camera_generation_;
        impl_->old_lighting_generation = scene_.lighting_generation_;
        impl_->old_local_lighting_generation = scene_.local_lighting_generation_;
        impl_->old_mesh_renderer_generation = scene_.mesh_renderer_generation_;
        impl_->old_material_binding_generation = scene_.material_binding_generation_;
        impl_->old_lifetime_generation = scene_.lifetime_generation_;
        impl_->old_render_dirty = scene_.render_data_cache_dirty_;
        impl_->old_requires_migration = scene_.requires_save_migration_;
        impl_->old_runtime_epoch = scene_.runtime_epoch_;
        impl_->old_play_session_generation = scene_.play_session_generation_;
        impl_->old_runtime_updates_enabled = scene_.runtime_updates_enabled_;
        impl_->old_runtime_requests_allowed = scene_.runtime_requests_allowed_;
        impl_->old_runtime_stop_requested = scene_.runtime_stop_requested_;
        impl_->old_runtime_paused = scene_.runtime_paused_;
        impl_->old_runtime_tick_count = scene_.runtime_tick_count_;
        impl_->old_runtime_elapsed_seconds = scene_.runtime_elapsed_seconds_;
        impl_->has_old_state = true;

        swap(scene_.game_objects_, impl_->candidate.game_objects);
        swap(scene_.prefab_instance_links_, impl_->candidate.prefab_links);
        scene_.game_camera_ = scene_.create_default_game_camera();
        scene_.directional_light_ = {};
        scene_.display_settings_ = impl_->candidate.configuration.display_settings;
        scene_.game_camera_.game_object_id =
            impl_->candidate.configuration.active_camera_id;
        scene_.directional_light_.game_object_id =
            impl_->candidate.configuration.directional_light_id;

        scene_.game_objects_.update_world_transforms();
        scene_.reconcile_camera_selection();
        scene_.reconcile_directional_light_selection();
        scene_.sync_camera_from_game_object();
        scene_.sync_directional_light_from_game_object();

        ++scene_.lifetime_generation_;
        ++scene_.content_generation_;
        ++scene_.camera_generation_;
        ++scene_.lighting_generation_;
        ++scene_.local_lighting_generation_;
        ++scene_.mesh_renderer_generation_;
        ++scene_.material_binding_generation_;
        scene_.render_data_cache_dirty_ = true;
        scene_.requires_save_migration_ = false;
        scene_.runtime_updates_enabled_ = false;
        scene_.runtime_requests_allowed_ = true;
        scene_.runtime_stop_requested_ = false;

        (void)scene_.extract_render_data();
        phase_ = SceneRestorePhase::Committed;
        return {};
    } catch (const std::exception& error) {
        if (impl_->has_old_state) (void)rollback();
        phase_ = SceneRestorePhase::Failed;
        return failure(SceneRestoreStatus::CommitFailed, error.what());
    } catch (...) {
        if (impl_->has_old_state) (void)rollback();
        phase_ = SceneRestorePhase::Failed;
        return failure(SceneRestoreStatus::InternalError,
            "Unknown exception while committing Scene restore");
    }
}

SceneRestoreResult SceneRestoreTransaction::rollback() noexcept {
    if (phase_ == SceneRestorePhase::Prepared) {
        impl_->candidate = {};
        impl_->has_candidate = false;
        phase_ = SceneRestorePhase::RolledBack;
        return {};
    }
    if (phase_ != SceneRestorePhase::Committed || !impl_->has_old_state)
        return failure(SceneRestoreStatus::InvalidPhase,
            "Scene restore rollback requires Prepared or Committed phase");

    using std::swap;
    swap(scene_.game_objects_, impl_->old_game_objects);
    swap(scene_.prefab_instance_links_, impl_->old_prefab_links);
    swap(scene_.model_instances_, impl_->old_model_instances);
    swap(scene_.pending_model_instances_, impl_->old_pending_models);
    swap(scene_.missing_model_instances_, impl_->old_missing_models);
    swap(scene_.model_runtime_generations_, impl_->old_model_generations);
    swap(scene_.mesh_reference_generations_, impl_->old_mesh_generations);
    swap(scene_.material_reference_generations_, impl_->old_material_generations);
    swap(scene_.mesh_renderer_mesh_runtime_refs_, impl_->old_mesh_refs);
    swap(scene_.mesh_renderer_material_runtime_refs_, impl_->old_material_refs);
    swap(scene_.mesh_runtime_reference_counts_, impl_->old_mesh_ref_counts);
    swap(scene_.material_runtime_reference_counts_, impl_->old_material_ref_counts);
    swap(scene_.pending_parent_bindings_, impl_->old_parent_bindings);
    swap(scene_.game_camera_, impl_->old_camera);
    swap(scene_.directional_light_, impl_->old_light);
    swap(scene_.display_settings_, impl_->old_display);
    swap(scene_.render_data_cache_, impl_->old_render_data);
    scene_.content_generation_ = impl_->old_content_generation;
    scene_.camera_generation_ = impl_->old_camera_generation;
    scene_.lighting_generation_ = impl_->old_lighting_generation;
    scene_.local_lighting_generation_ = impl_->old_local_lighting_generation;
    scene_.mesh_renderer_generation_ = impl_->old_mesh_renderer_generation;
    scene_.material_binding_generation_ = impl_->old_material_binding_generation;
    scene_.lifetime_generation_ = impl_->old_lifetime_generation;
    scene_.render_data_cache_dirty_ = impl_->old_render_dirty;
    scene_.requires_save_migration_ = impl_->old_requires_migration;
    scene_.runtime_epoch_ = impl_->old_runtime_epoch;
    scene_.play_session_generation_ = impl_->old_play_session_generation;
    scene_.runtime_updates_enabled_ = impl_->old_runtime_updates_enabled;
    scene_.runtime_requests_allowed_ = impl_->old_runtime_requests_allowed;
    scene_.runtime_stop_requested_ = impl_->old_runtime_stop_requested;
    scene_.runtime_paused_ = impl_->old_runtime_paused;
    scene_.runtime_tick_count_ = impl_->old_runtime_tick_count;
    scene_.runtime_elapsed_seconds_ = impl_->old_runtime_elapsed_seconds;
    impl_->has_old_state = false;
    phase_ = SceneRestorePhase::RolledBack;
    return {};
}

SceneRestoreResult SceneRestoreTransaction::finalize() {
    if (phase_ != SceneRestorePhase::Committed)
        return failure(SceneRestoreStatus::InvalidPhase,
            "Scene restore finalize requires Committed phase");
    const auto identity_result = identities_.complete_authoring_restore();
    if (!identity_result.success())
        return failure(SceneRestoreStatus::IdentityMismatch,
            "Play identity rejected completed authoring restore");

    notification_.scene_identity = identities_.scene_identity();
    notification_.runtime_epoch = identities_.runtime_epoch();
    notification_.render_generation = identities_.render_generation();
    notification_.transform_generation = scene_.content_generation();
    notification_.material_generation = scene_.material_binding_generation();
    notification_.residency_generation = scene_.lifetime_generation();
    scene_.runtime_epoch_ = identities_.runtime_epoch().value();
    scene_.play_session_generation_ = 0;
    scene_.runtime_updates_enabled_ = false;
    scene_.runtime_requests_allowed_ = true;
    scene_.runtime_stop_requested_ = false;
    scene_.runtime_paused_ = false;

    // Rebind persistent UUIDs only after the restored Runtime identity has
    // been published. Requests created before this point would carry the
    // exiting PlaySessionGeneration and immediately expire.
    for (const auto& object : scene_.game_objects_.objects()) {
        const auto location = scene_.game_objects_.location_of(object->id());
        // Resolve from every root, including empty grouping objects. The
        // recursive resolver walks descendant MeshRenderers; gating this on
        // the root's own MeshRenderer leaves all grouped children unbound.
        if (location && !location->parent_id.valid())
            scene_.resolve_restored_asset_references(object->id());
        if (const auto* model = object->component<ModelComponent>();
            model && model->model_ref().valid())
            scene_.queue_model_reference_runtime(object->id());
    }
    (void)scene_.extract_render_data();

    if (callbacks_.scene_data_rebuilt)
        callbacks_.scene_data_rebuilt(notification_);
    if (callbacks_.runtime_resources_requested)
        callbacks_.runtime_resources_requested(notification_);
    if (callbacks_.previous_runtime_retired)
        callbacks_.previous_runtime_retired(notification_);

    impl_->old_model_instances.clear();
    impl_->old_pending_models.clear();
    impl_->old_missing_models.clear();
    impl_->old_game_objects.clear();
    impl_->has_old_state = false;
    impl_->has_candidate = false;
    phase_ = SceneRestorePhase::Finalized;
    return {};
}

} // namespace sentwin::scene
