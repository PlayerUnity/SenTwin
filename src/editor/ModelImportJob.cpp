#include "ModelImportJob.h"

#include "../assets/artifact/PersistentArtifactRegistry.h"
#include "../assets/artifact/ModelContainerArtifact.h"
#include "../assets/import/ModelSourceMeta.h"

#include <chrono>

namespace {

using Clock = std::chrono::steady_clock;

double milliseconds(Clock::time_point begin, Clock::time_point end) {
    return std::chrono::duration<double, std::milli>(
        end - begin).count();
}

} // namespace

const char* model_import_job_state_name(ModelImportJobState state) {
    switch (state) {
    case ModelImportJobState::Idle: return "Idle";
    case ModelImportJobState::Queued: return "Queued";
    case ModelImportJobState::Importing: return "Importing";
    case ModelImportJobState::CancelRequested: return "Cancel requested";
    case ModelImportJobState::Committing: return "Committing";
    case ModelImportJobState::Completed: return "Completed";
    case ModelImportJobState::Failed: return "Failed";
    case ModelImportJobState::Canceled: return "Canceled";
    }
    return "Unknown";
}

ModelImportJob::ModelImportJob()
    : control_(std::make_shared<Control>()) {}

ModelImportJob::~ModelImportJob() {
    request_cancel();
    if (future_.valid()) future_.wait();
}

bool ModelImportJob::start(
    sentwin::assets::ModelImportRequest request,
    std::string* error,
    sentwin::core::diagnostics::TaskOwner diagnostic_owner) {
    if (busy() || future_.valid()) {
        if (error) *error = "A Model import job is already active";
        return false;
    }
    if (request.asset_root.empty() || request.artifact_root.empty() ||
        request.artifact_registry_path.empty() ||
        !request.asset_root.is_absolute() ||
        !request.artifact_root.is_absolute() ||
        !request.artifact_registry_path.is_absolute()) {
        if (error) *error = "Model import Project paths are incomplete";
        return false;
    }
    control_->cancel_requested.store(false);
    control_->diagnostics.queue(sentwin::core::diagnostics::TaskType::ModelImport, diagnostic_owner);
    control_->state.store(ModelImportJobState::Queued);
    try {
        future_ = std::async(
            std::launch::async,
            &ModelImportJob::run,
            control_,
            std::move(request));
    } catch (const std::exception& exception) {
        control_->state.store(ModelImportJobState::Failed);
        control_->diagnostics.finish(sentwin::core::diagnostics::TaskState::Failed,sentwin::core::diagnostics::TaskReason::DataOrIoError);
        if (error) *error = exception.what();
        return false;
    }
    return true;
}

void ModelImportJob::request_cancel() {
    control_->diagnostics.cancel_requested();
    auto current = state();
    while (current == ModelImportJobState::Queued ||
           current == ModelImportJobState::Importing ||
           current == ModelImportJobState::Committing) {
        if (control_->state.compare_exchange_weak(current, ModelImportJobState::CancelRequested)) {
            control_->cancel_requested.store(true);
            return;
        }
    }
}

ModelImportJobState ModelImportJob::state() const {
    return control_->state.load();
}

bool ModelImportJob::busy() const {
    const ModelImportJobState current = state();
    return current == ModelImportJobState::Queued ||
        current == ModelImportJobState::Importing ||
        current == ModelImportJobState::CancelRequested ||
        current == ModelImportJobState::Committing;
}

bool ModelImportJob::result_ready() const {
    if (!future_.valid()) return false;
    return future_.wait_for(std::chrono::seconds(0)) ==
        std::future_status::ready;
}

std::optional<ModelImportJobResult> ModelImportJob::take_result() {
    if (!result_ready()) return std::nullopt;
    sentwin::core::diagnostics::TaskCommit diagnostic_commit(control_->diagnostics);
    ModelImportJobResult result = future_.get();
    control_->diagnostics.finish(result.success ? sentwin::core::diagnostics::TaskState::Completed :
        result.canceled ? sentwin::core::diagnostics::TaskState::Cancelled : sentwin::core::diagnostics::TaskState::Failed,
        result.success ? sentwin::core::diagnostics::TaskReason::None : sentwin::core::diagnostics::TaskReason::DataOrIoError);
    control_->state.store(ModelImportJobState::Idle);
    return result;
}

ModelImportJobResult ModelImportJob::run(
    std::shared_ptr<Control> control,
    sentwin::assets::ModelImportRequest request) {
    ModelImportJobResult result;
    sentwin::core::diagnostics::TaskAttempt diagnostic_attempt(control->diagnostics, [&]() noexcept {
        using State = sentwin::core::diagnostics::TaskState;
        const auto state = control->state.load();
        return state == ModelImportJobState::Completed ? State::AwaitingCommit :
            state == ModelImportJobState::Canceled ? State::Cancelled : State::Failed;
    });
    try {
        const std::filesystem::path& artifact_root = request.artifact_root;
        const std::filesystem::path& registry_path =
            request.artifact_registry_path;
        ModelImportJobState expected = ModelImportJobState::Queued;
        if (!control->state.compare_exchange_strong(
                expected, ModelImportJobState::Importing) ||
            control->cancel_requested.load()) {
            result.canceled = true;
            control->state.store(ModelImportJobState::Canceled);
            return result;
        }

        using namespace sentwin::assets;
        ModelReimportCheck reimport_check;
        const bool source_in_assets = model_source_is_in_assets(request.asset_root, request.source_path);
        const auto expected_meta_hash = source_in_assets
            ? calculate_model_file_hash(model_meta_path(request.source_path)) : std::string{};
        if (request.use_saved_settings && source_in_assets) {
            sentwin::assets::ModelSourceMeta saved;
            if (sentwin::assets::load_model_source_meta(sentwin::assets::model_meta_path(request.source_path), saved, nullptr)
                && saved.import_settings) request.settings = *saved.import_settings;
        }
        if (source_in_assets &&
            std::filesystem::exists(
                sentwin::assets::model_meta_path(request.source_path)) &&
            !sentwin::assets::evaluate_model_reimport(
                request.source_path,
                request.settings,
                artifact_root,
                reimport_check,
                &result.error)) {
            control->state.store(ModelImportJobState::Failed);
            return result;
        }
        if (reimport_check.decision ==
                sentwin::assets::ModelReimportDecision::Unchanged ||
            reimport_check.decision ==
                sentwin::assets::ModelReimportDecision::DependenciesOnly) {
            sentwin::assets::ModelSourceMeta meta;
            sentwin::assets::PersistentArtifactRegistry registry;
            bool valid = sentwin::assets::load_model_source_meta(
                sentwin::assets::model_meta_path(request.source_path), meta, nullptr) &&
                registry.load(registry_path, nullptr);
            const auto entry_valid = [&](const std::string& uuid, sentwin::assets::AssetType type,
                    uint32_t version, const char* directory, const char* extension) {
                const auto* entry = registry.find(uuid);
                return entry && entry->source_uuid == meta.source_uuid &&
                    entry->type == type && entry->format_version == version &&
                    entry->relative_path.lexically_normal() ==
                        model_owned_artifact_path(meta, uuid, directory, extension) &&
                    entry->state == sentwin::assets::ArtifactLifecycleState::Valid;
            };
            valid = valid && entry_valid(meta.model_artifact_uuid, sentwin::assets::AssetType::Model,
                meta.model_artifact_version, "models", ".model");
            if (valid && !meta.model_prefab_uuid.empty() && meta.model_prefab_diagnostic.empty()) {
                const auto* prefab = registry.find_model_prefab(meta.model_prefab_uuid);
                valid = prefab && prefab->uuid == meta.model_artifact_uuid && prefab->model_generation == meta.generation;
            }
            for (const auto& uuid : meta.material_artifact_uuids)
                valid &= entry_valid(uuid, sentwin::assets::AssetType::Material, meta.material_artifact_version,
                    "materials", ".material");
            for (const auto& uuid : meta.texture_artifact_uuids)
                valid &= entry_valid(uuid, sentwin::assets::AssetType::Texture, meta.texture_artifact_version,
                    "textures", ".texture");
            if (meta.model_artifact_version != sentwin::assets::kModelContainerArtifactFormatVersion)
                for (const auto& uuid : meta.mesh_artifact_uuids)
                    valid &= entry_valid(uuid, sentwin::assets::AssetType::Mesh, meta.mesh_artifact_version,
                        "meshes", ".mesh");
            if (!valid) {
                reimport_check.decision = sentwin::assets::ModelReimportDecision::FullImport;
                reimport_check.reason = "Artifact Registry entries are missing or invalid";
            }
        }
        // Cancellation during hashing/verification must not report a cache hit.
        if (control->state.load() == ModelImportJobState::CancelRequested) {
            result.canceled = true;
            control->state.store(ModelImportJobState::Canceled);
            return result;
        }
        if (reimport_check.decision ==
            sentwin::assets::ModelReimportDecision::Unchanged) {
            result.import.original_source_path = request.source_path;
            result.import.project_source_path = request.source_path;
            result.success = true;
            result.skipped_unchanged = true;
            result.error = reimport_check.reason;
            control->state.store(ModelImportJobState::Completed);
            return result;
        }
        result.dependencies_only =
            reimport_check.decision ==
                sentwin::assets::ModelReimportDecision::DependenciesOnly;

        const auto import_begin = Clock::now();
        sentwin::assets::ModelImportService service;
        std::vector<std::filesystem::path> material_override_sources;
        for (const auto& [source, target] : request.settings.material_remaps)
            if (const auto path = request.material_override_paths.find(target); path != request.material_override_paths.end())
                material_override_sources.push_back(path->second);
        result.import = service.import_model(request, [&](const std::filesystem::path& destination) {
            auto input = snapshot_model_import_input(destination, request.settings, material_override_sources);
            if (source_in_assets) input.meta_hash = expected_meta_hash;
            return input;
        });
        result.import_service_milliseconds =
            milliseconds(import_begin, Clock::now());
        if (!result.import.success()) {
            result.error = "Model import service failed";
            for (const auto& message : result.import.import_result.messages)
                if (message.severity == ImportSeverity::Error) {
                    result.error = message.message;
                    break;
                }
            control->state.store(ModelImportJobState::Failed);
            return result;
        }
        result.import.import_result.material_override_sources = std::move(material_override_sources);
        expected = ModelImportJobState::Importing;
        if (!control->state.compare_exchange_strong(
                expected, ModelImportJobState::Committing) ||
            control->cancel_requested.load()) {
            if (result.import.source_copied) {
                std::error_code cleanup_error;
                std::filesystem::remove(
                    result.import.project_source_path, cleanup_error);
            }
            result.canceled = true;
            control->state.store(ModelImportJobState::Canceled);
            return result;
        }

        sentwin::assets::ModelImportCommitOptions commit_options;
        commit_options.asset_root = request.asset_root;
        commit_options.scope_current = [control] {
            return control->state.load() == ModelImportJobState::Committing;
        };
        if (result.dependencies_only) {
            commit_options.write_model = false;
            commit_options.write_meshes = false;
        }
        sentwin::assets::ModelImportTransaction transaction;
        if (!transaction.commit(
                result.import.project_source_path,
                request.settings,
                result.import.import_result,
                result.commit,
                &result.error,
                artifact_root,
                registry_path,
                commit_options)) {
            result.canceled = control->state.load() == ModelImportJobState::CancelRequested;
            control->state.store(result.canceled ? ModelImportJobState::Canceled : ModelImportJobState::Failed);
            return result;
        }

        result.success = true;
        control->state.store(ModelImportJobState::Completed);
        return result;
    } catch (const std::exception& exception) {
        result.error = exception.what();
        control->state.store(ModelImportJobState::Failed);
        return result;
    } catch (...) {
        result.error = "Unknown exception in background Model import";
        control->state.store(ModelImportJobState::Failed);
        return result;
    }
}
