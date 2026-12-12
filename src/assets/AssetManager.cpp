#include "AssetManager.h"

#include "AssetUuid.h"
#include "MaterialAssetSerializer.h"
#include "prefab/PrefabAssetIdentity.h"
#include "input/InputActionAssetIdentity.h"
#include "registry/AssetRegistryScanner.h"
#include "registry/ArtifactRegistryScanner.h"
#include "RegistryVerificationJob.h"
#include "environment/EnvironmentAsset.h"
#include "../core/Log.h"
#include "../core/FrameDiagnostics.h"
#include "../PrimitiveMeshFactory.h"
#include "../scene/MeshAsset.h"

#include <stdexcept>
#include <set>
#include <array>
#include <chrono>
#include <utility>

namespace {

constexpr const char* kDefaultMaterialUuid = "material:default";
constexpr std::array kPrimitiveTypes{
    PrimitiveMeshType::Triangle, PrimitiveMeshType::Quad,
    PrimitiveMeshType::Cube, PrimitiveMeshType::Sphere,
    PrimitiveMeshType::Capsule, PrimitiveMeshType::Cylinder,
    PrimitiveMeshType::Plane};

std::filesystem::path relative_to_assets(
    const sentwin::core::ProjectContext& context,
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

AssetManager::~AssetManager() {
    cancel_registry_maintenance();registry_job_.reset();
    if(registry_save_.valid())registry_save_.wait();
}

void AssetManager::cancel_registry_maintenance() {
    registry_build_.reset();
    if(registry_job_)registry_job_->cancel();
    if(registry_save_cancel_)registry_save_cancel_->store(true);
    registry_check_requested_=registry_full_requested_=false;
}
void AssetManager::registry_mutated() {
    if(runtime_registry_read_only_)return;
    registry_build_.reset();
    if(registry_job_)registry_job_->cancel();
    if(registry_save_cancel_)registry_save_cancel_->store(true);
    registry_check_requested_=true;
}
void AssetManager::set_registry_operation_token(uint64_t token) {
    if(token==registry_operation_token_)return;
    cancel_registry_maintenance();registry_operation_token_=token;registry_check_requested_=true;
}
void AssetManager::mark_first_interactive_frame() {
    if(registry_interactive_ || runtime_registry_read_only_)return;
    registry_interactive_=true;
    registry_status_.first_interactive_ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-registry_started_).count();
    SENTWIN_TRACE("REGISTRY_INTERACTIVE AssetManagerToInteractiveMs={} Fast={} LoadMs={}",
        registry_status_.first_interactive_ms,registry_status_.fast_start,registry_status_.load_ms);
}
bool AssetManager::request_registry_verification(bool full) {
    if(runtime_registry_read_only_)return false;
    registry_check_requested_=true;registry_full_requested_|=full;
    if(full && registry_job_)registry_job_->cancel();
    return true;
}

void AssetManager::pump_registry_maintenance(uint64_t operation_token) {
    namespace fd=sentwin::core::diagnostics;
    fd::Scope maintenance_scope(fd::Stage::RegistryMaintenance);
    using namespace sentwin::assets;
    using Clock=std::chrono::steady_clock;
    if(runtime_registry_read_only_ || !registry_initialized_)return;
    registry_status_.committed_last_frame=0;
    if(operation_token && operation_token!=registry_operation_token_) {set_registry_operation_token(operation_token);return;}
    if(!registry_interactive_)return;
    if(registry_save_.valid()) {
        if(registry_save_.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
        auto saved=registry_save_.get();registry_status_.saving=false;registry_status_.save_ms=saved.milliseconds;
        registry_save_failed_=!saved.success;
        if(!saved.success){
            if(registry_status_.error!=saved.error)SENTWIN_WARN("Registry cache save failed; previous file retained: {}",saved.error);
            registry_status_.error=saved.error;SENTWIN_TRACE("Registry save deferred/failed: {}",saved.error);
        } else if(registry_status_.verification.issues.empty())registry_status_.error.clear();
    }
    if(registry_job_) {
        registry_status_.checked=registry_job_->control->visited.load();registry_status_.parsed=registry_job_->control->parsed.load();
        if(!registry_result_) {
            if(!registry_job_->ready())return;
            try{registry_result_=registry_job_->take();}catch(const std::exception& e){registry_status_.error=e.what();}
        }
        auto result=registry_result_;
        if(!result || result->request.operation_token!=registry_operation_token_ || result->request.context.project_uuid!=project_context_.project_uuid ||
            (!registry_published_ && (registry_job_->control->cancelled.load() || result->request.source_generation!=asset_registry_.generation() ||
                result->request.artifact_generation!=artifact_registry_generation_.load()))) {
            registry_result_.reset();registry_job_.reset();registry_status_.checking=false;registry_published_=false;
            registry_check_requested_=true;return;
        }
        if(!result->success){
            registry_status_.verification=result->report;
            registry_status_.error=result->report.issues.empty()?"Registry verification failed":result->report.issues.front();
            registry_result_.reset();registry_job_.reset();registry_status_.checking=false;registry_next_check_=Clock::now()+std::chrono::seconds(30);return;
        }
        const auto diagnostic_ticket = registry_job_->ticket();
        sentwin::core::diagnostics::TaskCommit diagnostic_commit(diagnostic_ticket->diagnostics);
        if(!registry_published_) {
            std::error_code ec;const auto path=project_context_.artifact_registry_path();
            const auto written=std::filesystem::last_write_time(path,ec);const auto bytes=ec?0:std::filesystem::file_size(path,ec);
            if((!ec && (written!=registry_disk_time_ || bytes!=registry_disk_size_)) || (ec && registry_disk_size_)) {
                registry_result_.reset();registry_job_.reset();registry_check_requested_=true;registry_status_.checking=false;return;
            }
            const auto slice=Clock::now();
            while(registry_metadata_cursor_<result->report.needs_metadata.size() && registry_status_.committed_last_frame<4 &&
                Clock::now()-slice<std::chrono::milliseconds(2)) {
                std::string error;
                if(!result->request.snapshot->resolve_missing_source_metadata(project_context_,result->report.needs_metadata[registry_metadata_cursor_++],&error)) {
                    registry_status_.error=error;result->report.issues.push_back("Source metadata recovery failed: "+error);
                }
                result->report.changed=true;++registry_status_.committed_last_frame;
            }
            if(registry_metadata_cursor_<result->report.needs_metadata.size())return;
            if(!result->prepared) {
                registry_job_->prepare(result);registry_result_.reset();return;
            }
            // All expensive index/diff preparation was on the worker. Keep old
            // containers in result and destroy them on the save/retirement worker.
            if(result->report.changed || !result->source_changes.empty() || !result->artifact_changes.empty()) {
                if(!result->source_changes.empty()) {
                    result->sources.advance_generation_past(asset_registry_.generation());
                    std::swap(asset_registry_,result->sources);
                }
                if(!result->artifact_changes.empty())std::swap(artifact_registry_,result->artifacts);
                std::swap(persistent_artifact_registry_,*result->publication);
            }
            registry_published_=true;
        }
        const auto slice=Clock::now();
        const auto still_current=[](const AssetRegistryChange& change,const AssetRegistry& registry) {
            const auto* current=registry.find_by_uuid(change.uuid());
            if(!change.current)return current==nullptr;
            return current && current->relative_path==change.current->relative_path && current->type==change.current->type &&
                current->file_size==change.current->file_size && current->last_write_time==change.current->last_write_time && current->missing==change.current->missing;
        };
        if(artifact_registry_generation_.load()==registry_last_pumped_generation_)last_artifact_registry_changes_.clear();
        const auto prior_artifact_notifications=last_artifact_registry_changes_.size();
        last_asset_registry_changes_.clear();
        while(registry_source_cursor_<result->source_changes.size() && registry_status_.committed_last_frame<32 &&
            Clock::now()-slice<std::chrono::milliseconds(2)) {
            const auto& change=result->source_changes[registry_source_cursor_++];++registry_status_.committed_last_frame;
            fd::count(fd::Counter::RegistryChangeVisit);
            const auto* current=asset_registry_.find_by_uuid(change.uuid());
            if(!still_current(change,asset_registry_))continue;
            last_asset_registry_changes_.push_back(change);
            if((change.current?change.current->type:change.previous->type)==AssetType::Material) {
                if(!current || current->missing) {
                    material_assets_.erase(change.uuid());pending_material_updates_.insert(change.uuid());advance_material_generation(change.uuid());
                } else {
                    ::MaterialAsset value;std::string error;
                    if(MaterialAssetSerializer::load(project_context_.assets_root/current->relative_path,value,&error) && value.handle.uuid==change.uuid()) {
                        register_material_asset(value);clear_material_load_error(change.uuid());
                    } else material_load_failed(change.uuid(),error);
                }
            }
        }
        while(registry_artifact_cursor_<result->artifact_changes.size() && registry_status_.committed_last_frame<32 &&
            Clock::now()-slice<std::chrono::milliseconds(2)) {
            const auto& change=result->artifact_changes[registry_artifact_cursor_++];++registry_status_.committed_last_frame;
            fd::count(fd::Counter::RegistryChangeVisit);
            if(!still_current(change,artifact_registry_))continue;
            if(change.type!=AssetRegistryChangeType::Added)invalidate_cpu_asset(change.uuid());
            last_artifact_registry_changes_.push_back(change);
        }
        if(last_artifact_registry_changes_.size()>prior_artifact_notifications)artifact_registry_generation_.fetch_add(1);
        if(!last_asset_registry_changes_.empty() || last_artifact_registry_changes_.size()>prior_artifact_notifications)++registry_status_.notification_generation;
        registry_last_pumped_generation_=artifact_registry_generation_.load();
        if(registry_source_cursor_<result->source_changes.size() || registry_artifact_cursor_<result->artifact_changes.size())return;
        registry_job_->ticket()->diagnostics.finish(sentwin::core::diagnostics::TaskState::Completed);
        registry_status_.verification=result->report;registry_audit_after_=result->report.audit_after.empty()?registry_audit_after_:result->report.audit_after;
        if(!result->report.issues.empty()) {registry_status_.error=result->report.issues.front();SENTWIN_WARN("Registry verification reported {} issue(s); first: {}",result->report.issues.size(),registry_status_.error);}
        const bool save=(result->report.changed || registry_save_failed_ || result->request.full_repair) && !registry_job_->control->cancelled.load();
        SENTWIN_TRACE("REGISTRY_VERIFIED Checked={} SourceParsed={} MetaParsed={} IdentityParsed={} DependenciesRebuilt={} SnapshotCopyMs={} WorkerLoadMs={} FileCheckMs={} DependencyRepairMs={} SaveRequested={}",
            result->report.checked,result->report.source_parsed,result->report.meta_parsed,result->report.identity_parsed,result->report.dependencies_rebuilt,
            registry_status_.snapshot_copy_ms,result->report.phases.phases[size_t(diagnostics::Phase::Load)].milliseconds,
            result->report.phases.phases[size_t(diagnostics::Phase::Scan)].milliseconds,result->report.phases.phases[size_t(diagnostics::Phase::Repair)].milliseconds,save);
        registry_save_cancel_=std::make_shared<std::atomic_bool>(!save);
        auto cancelled=registry_save_cancel_;const auto path=project_context_.artifact_registry_path();
        const auto expected_time=registry_disk_time_;const auto expected_size=registry_disk_size_;
        registry_save_=std::async(std::launch::async,[result,cancelled,path,expected_time,expected_size,save]() mutable {
            RegistrySaveResult out;out.success=true;
            const auto start=Clock::now();
            if(save)out.success=result->request.snapshot->save(path,&out.error,[&] {
                if(cancelled->load())return false;
                std::error_code ec;const auto modified=std::filesystem::last_write_time(path,ec);
                if(ec)return expected_size==0;
                const auto bytes=std::filesystem::file_size(path,ec);return !ec && modified==expected_time && bytes==expected_size;
            });
            out.milliseconds=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
            result.reset(); // explicitly retire captures here, not when future::get destroys shared state
            return out;
        });
        registry_status_.saving=save;registry_status_.checking=false;registry_result_.reset();registry_job_.reset();registry_published_=false;
        registry_next_check_=Clock::now()+std::chrono::seconds(30);
        return;
    }
    if(!registry_build_) {
        if(!registry_check_requested_ && Clock::now()<registry_next_check_)return;
        const bool explicit_check=registry_check_requested_;registry_check_requested_=false;
        registry_build_=std::make_shared<RegistryVerificationRequest>();
        auto& request=*registry_build_;
        request.context=project_context_;request.operation_token=registry_operation_token_;
        request.source_generation=asset_registry_.generation();request.artifact_generation=artifact_registry_generation_.load();
        request.full_repair=std::exchange(registry_full_requested_,false);
        registry_copy_after_.clear();registry_copy_artifacts_=false;
        registry_status_.checking=true;registry_status_.snapshot_copy_ms=0;
        registry_status_.checked=registry_status_.parsed=0;
        // Explicit requests check stamps; periodic passes also audit bounded
        // identities even when size/time were externally preserved.
        if(!explicit_check)request.audit_limit=32;
        request.audit_after=registry_audit_after_;
        std::error_code ec;const auto path=project_context_.artifact_registry_path();
        const auto written=std::filesystem::last_write_time(path,ec);
        const auto bytes=ec?0:std::filesystem::file_size(path,ec);
        registry_disk_time_=ec?std::filesystem::file_time_type{}:written;registry_disk_size_=ec?0:bytes;
    }
    auto& request=*registry_build_;
    if(request.source_generation!=asset_registry_.generation() || request.artifact_generation!=artifact_registry_generation_.load()) {
        registry_build_.reset();registry_check_requested_=true;return;
    }
    const auto copy_started=Clock::now();
    size_t copied=0;
    bool complete=false;
    // Small slices bound both allocation and map traversal. Never borrow live
    // maps on a worker; no mutex around the non-thread-safe Registry is needed.
    while(copied<32 && Clock::now()-copy_started<std::chrono::milliseconds(2)) {
        const bool done=(registry_copy_artifacts_?artifact_registry_:asset_registry_).copy_slice_to(
            registry_copy_artifacts_?request.artifacts:request.sources,registry_copy_after_,std::min<size_t>(copied+1,32),copied);
        if(done) {
            if(registry_copy_artifacts_){complete=true;break;}
            registry_copy_artifacts_=true;registry_copy_after_.clear();
        }
    }
    registry_status_.committed_last_frame=copied;
    fd::count(fd::Counter::RegistrySnapshotVisit,copied);
    registry_status_.snapshot_copy_ms+=std::chrono::duration<double,std::milli>(Clock::now()-copy_started).count();
    if(!complete)return;
    auto job=std::make_shared<RegistryVerificationJob>();
    job->control->audit_after=request.audit_after;job->control->audit_limit=request.audit_limit;
    job->start(std::move(request));registry_build_.reset();registry_job_=std::move(job);
    registry_source_cursor_=registry_artifact_cursor_=registry_metadata_cursor_=0;registry_published_=false;
}

void AssetManager::init(const sentwin::core::ProjectContext& project_context) {
    begin_init(project_context);
    initialize_asset_registry();
    initialize_artifact_registry();
}

void AssetManager::begin_init(
    const sentwin::core::ProjectContext& project_context) {
    cancel_registry_maintenance();registry_job_.reset();registry_result_.reset();
    if(registry_save_.valid())registry_save_.wait();
    ++registry_operation_token_;registry_initialized_=registry_interactive_=false;registry_status_={};
    registry_save_failed_=registry_published_=false;registry_audit_after_.clear();
    registry_disk_size_=0;registry_disk_time_={};registry_last_pumped_generation_=0;
    registry_started_=std::chrono::steady_clock::now();registry_next_check_=registry_started_;
    runtime_registry_read_only_ = project_context.runtime_read_only;
    ++material_status_generation_;
    material_load_errors_.clear();missing_material_.reset();material_missing_reports_.clear();
    project_context_ = project_context;
    default_material_asset();
}

bool AssetManager::install_runtime_registry_snapshot(
    const sentwin::core::ProjectContext& project_context,
    sentwin::assets::RuntimeAssetRegistrySnapshot snapshot,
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
    if(runtime_registry_read_only_ || registry_initialized_)return;
    std::shared_ptr<MaterialAsset> default_asset = default_material_asset();
    material_assets_.clear();
    material_assets_[default_asset->handle.uuid] = std::move(default_asset);
    namespace rd=sentwin::assets::diagnostics;
    rd::Session telemetry(true);telemetry.phase(rd::Phase::Load);
    const auto started=std::chrono::steady_clock::now();std::string error;
    const bool loaded=persistent_artifact_registry_.load(project_context_.artifact_registry_path(),&error);
    registry_status_.load_ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count();
    registry_status_.fast_start=loaded && persistent_artifact_registry_.startup_index_valid(project_context_);
    if(!registry_status_.fast_start) {
        registry_status_.recovery=true;
        SENTWIN_INFO("Registry recovery required: {}",loaded?"missing/legacy/incomplete startup index":error);
        if(registry_progress_)registry_progress_("Recovering missing, legacy or damaged Registry");
        auto control=std::make_shared<sentwin::assets::RegistryVerificationControl>();
        if(registry_progress_)control->on_progress=[this](uint64_t checked){registry_progress_("Recovering Registry: "+std::to_string(checked)+" entries checked");};
        if(!persistent_artifact_registry_.verify_index(project_context_,true,true,control,registry_status_.verification)) {
            registry_status_.error=registry_status_.verification.issues.empty()?"Registry recovery failed":registry_status_.verification.issues.front();
            SENTWIN_WARN("Registry recovery incomplete: {}",registry_status_.error);
        } else {
            telemetry.phase(rd::Phase::Save);
            const auto save_started=std::chrono::steady_clock::now();
            registry_save_failed_=!persistent_artifact_registry_.save(project_context_.artifact_registry_path(),&error);
            registry_status_.save_ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-save_started).count();
            if(registry_save_failed_){registry_status_.error=error;SENTWIN_WARN("Registry cache save failed; previous file preserved: {}",error);}
        }
    }
    asset_registry_=persistent_artifact_registry_.indexed_sources();
    artifact_registry_=persistent_artifact_registry_.indexed_artifacts();
    // A completed import may have atomically updated v1 dependency rows without
    // refreshing optional discovery fingerprints. Publish its stable paths as
    // unverified hints too; actual readers still validate identity/content.
    for(const auto& [uuid,entry]:persistent_artifact_registry_.entries()) {
        const auto* old=artifact_registry_.find_by_uuid(uuid);
        if(old && old->relative_path==entry.relative_path && old->type==entry.type)continue;
        artifact_registry_.remove_uuid(uuid);
        sentwin::assets::AssetRegistryEntry row{{uuid},entry.type,entry.relative_path,0,{},
            entry.state==sentwin::assets::ArtifactLifecycleState::ArtifactMissing || entry.state==sentwin::assets::ArtifactLifecycleState::Deleted};
        artifact_registry_.register_asset(std::move(row));
    }
    artifact_registry_generation_.fetch_add(1);registry_initialized_=true;registry_check_requested_=true;
    registry_diagnostics_=telemetry.finish();
    SENTWIN_TRACE("REGISTRY_STARTUP_INDEX Fast={} LoadMs={} Sources={} Artifacts={} RecoveryIdentities={} RecoveryDependencies={} SaveMs={}",
        registry_status_.fast_start,registry_status_.load_ms,asset_registry_.size(),artifact_registry_.size(),
        registry_status_.verification.identity_parsed,registry_status_.verification.dependencies_rebuilt,registry_status_.save_ms);
}

void AssetManager::initialize_artifact_registry() {
    if(!registry_initialized_)initialize_asset_registry();
}

void AssetManager::cleanup() {
    cancel_registry_maintenance();registry_job_.reset();registry_result_.reset();
    if(registry_save_.valid())registry_save_.wait();
    ++registry_operation_token_;registry_initialized_=registry_interactive_=false;
    ++material_status_generation_;
    material_load_errors_.clear();missing_material_.reset();material_missing_reports_.clear();
    pending_material_updates_.clear();
    material_content_generations_.clear();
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
    SENTWIN_INFO("MeshAsset created: {}", mesh->name());
    return mesh;
}

std::shared_ptr<MeshAsset> AssetManager::mesh_asset(const std::string& id) {
    for (PrimitiveMeshType type : kPrimitiveTypes) {
        if (primitive_mesh_id(type) == id) {
            return get_or_create_primitive_mesh(type);
        }
    }

    SENTWIN_WARN("MeshAsset not found: {}", id);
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
    SENTWIN_INFO("MaterialAsset created: {}", asset->name);
    return asset;
}

std::shared_ptr<MaterialAsset> AssetManager::register_material_asset(
    const MaterialAsset& asset) {
    material_missing_reports_.erase(asset.handle.uuid);
    if (asset.handle.uuid.empty()) {
        SENTWIN_ERROR("Cannot register MaterialAsset with an empty uuid");
        return nullptr;
    }
    if(asset.handle.uuid=="material:missing")return missing_material_asset();
    if (asset.handle.uuid == kDefaultMaterialUuid) {
        SENTWIN_WARN("Material uuid '{}' is reserved for the built-in Default Material",
            kDefaultMaterialUuid);
        return default_material_asset();
    }

    auto found = material_assets_.find(asset.handle.uuid);
    if (found != material_assets_.end() && found->second) {
        if(MaterialAssetSerializer::same_content(*found->second,asset))return found->second;
        *found->second = asset;
        pending_material_updates_.insert(asset.handle.uuid);
        advance_material_generation(asset.handle.uuid);
        return found->second;
    }

    auto registered_asset = std::make_shared<MaterialAsset>(asset);
    pending_material_updates_.insert(asset.handle.uuid);
    advance_material_generation(asset.handle.uuid);
    material_assets_[asset.handle.uuid] = registered_asset;
    return registered_asset;
}

std::vector<std::string> AssetManager::take_material_updates() {
    std::vector<std::string> result(pending_material_updates_.begin(),pending_material_updates_.end());
    pending_material_updates_.clear();return result;
}
void AssetManager::advance_material_generation(const std::string& uuid) {
    ++material_content_generations_[uuid];
    ++material_status_generation_;
}

void AssetManager::clear_material_load_error(const std::string& uuid) {
    if (material_load_errors_.erase(uuid)) ++material_status_generation_;
}

uint64_t AssetManager::material_content_generation(const std::string& uuid) const {
    const auto i=material_content_generations_.find(uuid);return i==material_content_generations_.end()?0:i->second;
}

std::shared_ptr<MaterialAsset> AssetManager::material_asset(const std::string& id) {
    auto found = material_assets_.find(id);
    if (found != material_assets_.end()) {
        return found->second;
    }

    // No whole-project scan (or repeated failed disk read) on a draw/query.
    if(material_load_errors_.contains(id))return nullptr;
    const auto* entry=asset_registry_.find_by_uuid(id);
    if(entry&&!entry->missing&&entry->type==sentwin::assets::AssetType::Material) {
        MaterialAsset value;std::string error;
        if(MaterialAssetSerializer::load(project_context_.assets_root/entry->relative_path,value,&error)&&value.handle.uuid==id)
            return register_material_asset(value);
        material_load_failed(id,error.empty()?"Material file identity mismatch":error);
    }
    if((!entry||entry->missing)&&!id.empty()&&material_missing_reports_.insert(id).second)
        SENTWIN_WARN("Material Missing: uuid='{}'; reference retained, magenta fallback",id);
    return nullptr;
}

std::shared_ptr<MaterialAsset> AssetManager::missing_material_asset() {
    if(!missing_material_)missing_material_=std::make_shared<MaterialAsset>(make_missing_material_asset());
    return missing_material_;
}

void AssetManager::material_load_failed(const std::string& id,const std::string& diagnostic) {
    if(id.empty())return;
    using S=sentwin::assets::MaterialResourceState;
    auto state=S::ParseFailed;
    if(const auto* entry=asset_registry_.find_by_uuid(id)) {
        std::error_code ec;
        if(!std::filesystem::exists(project_context_.assets_root/entry->relative_path,ec)&&!ec)state=S::MaterialMissing;
    }
    const auto found=material_load_errors_.find(id);
    if(found!=material_load_errors_.end()&&found->second.state==state&&found->second.diagnostic==diagnostic)return;
    if(state==S::MaterialMissing) {
        material_assets_.erase(id);pending_material_updates_.insert(id);advance_material_generation(id);
    }
    material_load_errors_[id]={state,diagnostic,loaded_material_asset(id)!=nullptr};
    ++material_status_generation_;
    if(state==S::ParseFailed)SENTWIN_WARN("Material parse failed: uuid='{}'; last valid display retained when available",id);
    else SENTWIN_WARN("Material Missing: uuid='{}'; reference retained, magenta fallback",id);
    SENTWIN_TRACE("Material parse detail: uuid='{}' {}",id,diagnostic);
}

sentwin::assets::MaterialResourceStatus AssetManager::material_status(const std::string& id) const {
    using S=sentwin::assets::MaterialResourceState;
    if(id.empty())return {};
    const auto loaded=loaded_material_asset(id);
    if(const auto error=material_load_errors_.find(id);error!=material_load_errors_.end())
        return {error->second.state,error->second.diagnostic,loaded!=nullptr};
    const auto* entry=asset_registry_.find_by_uuid(id);
    if(!loaded)return entry&&!entry->missing ? sentwin::assets::MaterialResourceStatus{S::Loading,"Material data is not loaded"} :
        sentwin::assets::MaterialResourceStatus{S::MaterialMissing,"Material UUID is unavailable; reference retained"};
    for(const auto& binding:loaded->textures) {
        const auto* texture=artifact_registry_.find_by_uuid(binding.texture_ref.uuid);
        if(binding.texture_ref.valid()&&(!texture||texture->missing||texture->type!=sentwin::assets::AssetType::Texture))
            return {S::TextureMissing,"Texture slot "+std::to_string(static_cast<int>(binding.semantic))+": "+binding.texture_ref.uuid+" (semantic default)",true};
    }
    return {S::Resolved,{},true};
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
    material_assets_[default_asset->handle.uuid] = std::move(default_asset);
    if(!refresh_registries && registry_initialized_)return; // UUID-indexed materials are already demand-loaded by material_asset().
    const std::filesystem::path asset_root = project_context_.assets_root;
    if (refresh_registries || artifact_registry_generation_.load() == 0) {
        refresh_asset_registry(asset_root);
    }
    load_registered_material_assets(asset_root);
    if (std::erase_if(material_load_errors_, [&](const auto& error) {
            const auto* entry = asset_registry_.find_by_uuid(error.first);
            return !entry || entry->missing;
        }))
        ++material_status_generation_;
    for(auto i=material_assets_.begin();i!=material_assets_.end();) {
        const auto* entry=asset_registry_.find_by_uuid(i->first);
        if(i->first!=kDefaultMaterialUuid && (!entry || entry->missing)) {
            clear_material_load_error(i->first);
            pending_material_updates_.insert(i->first);advance_material_generation(i->first);i=material_assets_.erase(i);
        } else ++i;
    }
}

const sentwin::assets::AssetRegistry& AssetManager::asset_registry() const {
    return asset_registry_;
}

const sentwin::assets::AssetRegistry& AssetManager::artifact_registry() const {
    return artifact_registry_;
}

const sentwin::assets::PersistentArtifactRegistry&
AssetManager::persistent_artifact_registry() const {
    return persistent_artifact_registry_;
}

const std::vector<sentwin::assets::AssetRegistryChange>&
AssetManager::last_asset_registry_changes() const {
    return last_asset_registry_changes_;
}

const std::vector<sentwin::assets::AssetRegistryChange>&
AssetManager::last_artifact_registry_changes() const {
    return last_artifact_registry_changes_;
}

std::shared_ptr<sentwin::assets::ModelAsset>
AssetManager::load_cpu_model_asset(
    const std::filesystem::path& artifact_path,
    sentwin::assets::ArtifactLoadStatistics* statistics,
    bool* cache_hit,
    std::string* error) {
    return cpu_asset_cache_.load_model(
        artifact_path, statistics, cache_hit, error);
}

std::shared_ptr<sentwin::assets::MeshAsset>
AssetManager::load_cpu_mesh_asset(
    const std::filesystem::path& artifact_path,
    sentwin::assets::ArtifactLoadStatistics* statistics,
    bool* cache_hit,
    std::string* error) {
    return cpu_asset_cache_.load_mesh(
        artifact_path, statistics, cache_hit, error);
}

void AssetManager::invalidate_cpu_asset(const std::string& asset_uuid) {
    // Registry lifecycle events must invalidate byte snapshots too, including
    // first-load requests that have not published a decoded cache identity yet.
    if (const auto* entry = artifact_registry_.find_by_uuid(asset_uuid))
        sentwin::assets::invalidate_artifact_file_cache(project_context_.artifact_root() / entry->relative_path);
    cpu_asset_cache_.invalidate(asset_uuid);
}

void AssetManager::apply_model_delete_result(
    const std::filesystem::path& source_path,
    const sentwin::assets::ModelAssetDeletionResult& result) {
    if(runtime_registry_read_only_)return;
    registry_mutated();
    last_asset_registry_changes_.clear();
    last_artifact_registry_changes_.clear();

    const std::filesystem::path relative_source_path =
        source_path.is_absolute()
            ? source_path.lexically_relative(project_context_.assets_root)
            : source_path.lexically_normal();
    if (!relative_source_path.empty()) {
        if (const sentwin::assets::AssetRegistryEntry* previous =
                asset_registry_.find_by_path(relative_source_path)) {
            sentwin::assets::AssetRegistryChange change;
            change.type = sentwin::assets::AssetRegistryChangeType::Removed;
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
        if (const sentwin::assets::AssetRegistryEntry* previous =
                artifact_registry_.find_by_uuid(uuid)) {
            sentwin::assets::AssetRegistryChange change;
            change.type = sentwin::assets::AssetRegistryChangeType::Removed;
            change.previous = *previous;
            last_artifact_registry_changes_.push_back(change);
        }
        invalidate_cpu_asset(uuid);
        artifact_registry_.remove_uuid(uuid);
    }
    persistent_artifact_registry_.apply_delete_result(result);
    if (!removed_artifacts.empty())
        artifact_registry_generation_.fetch_add(1);

    SENTWIN_INFO(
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
    if(runtime_registry_read_only_)return false;
    registry_mutated();
    const auto source_type = sentwin::assets::asset_type_from_extension(
        path.extension().string());
    const bool texture_source =
        source_type == sentwin::assets::AssetType::Texture &&
        path.extension() != ".texture" && path.extension() != ".ntexture";
    const bool csharp_source =
        source_type == sentwin::assets::AssetType::CSharpScript;
    const bool font_source = source_type == sentwin::assets::AssetType::Font;
    const bool scene_source = source_type == sentwin::assets::AssetType::Scene;
    if (texture_source || csharp_source || font_source || scene_source) {
        sentwin::assets::AssetRegistryEntry entry;
        const bool read = texture_source
            ? sentwin::assets::read_texture_source_entry(
                path, project_context_.assets_root, entry, error)
            : csharp_source
                ? sentwin::assets::read_csharp_script_source_entry(
                    path, project_context_.assets_root, entry, error)
                : scene_source
                    ? sentwin::assets::read_scene_source_entry(
                        path, project_context_.assets_root, entry, error)
                    : sentwin::assets::read_font_source_entry(
                        path, project_context_.assets_root, entry, error);
        if (!read) return false;
        sentwin::assets::AssetRegistryChange change;
        change.current = entry;
        if(const auto* old=asset_registry_.find_by_uuid(entry.handle.uuid)) {
            change.previous = *old;
            change.type = old->relative_path == entry.relative_path
                ? sentwin::assets::AssetRegistryChangeType::Modified
                : sentwin::assets::AssetRegistryChangeType::Moved;
        } else change.type=sentwin::assets::AssetRegistryChangeType::Added;
        const auto result = change.type == sentwin::assets::AssetRegistryChangeType::Moved
            ? asset_registry_.apply_moved(entry, error)
            : asset_registry_.register_asset(entry, error);
        if(result!=sentwin::assets::AssetRegistrationResult::Added &&
           result!=sentwin::assets::AssetRegistrationResult::Updated &&
           result!=sentwin::assets::AssetRegistrationResult::Unchanged)return false;
        last_asset_registry_changes_={std::move(change)};return true;
    }
    if (path.extension() == ".prefab" || path.extension() == ".nprefab") {
        std::string uuid;
        if (!sentwin::assets::read_prefab_asset_identity(path, uuid, error)) return false;
        sentwin::assets::AssetRegistryEntry entry;
        entry.handle.uuid = uuid;
        entry.type = sentwin::assets::AssetType::Prefab;
        entry.relative_path = relative_to_assets(project_context_, path);
        std::error_code ec;
        entry.file_size = std::filesystem::file_size(path, ec);
        if (!ec) entry.last_write_time = std::filesystem::last_write_time(path, ec);
        if (ec) { if (error) *error = ec.message(); return false; }
        sentwin::assets::AssetRegistryChange change;
        change.current = entry;
        if (const auto* old = asset_registry_.find_by_uuid(uuid)) {
            change.previous = *old;
            change.type = old->relative_path == entry.relative_path
                ? sentwin::assets::AssetRegistryChangeType::Modified
                : sentwin::assets::AssetRegistryChangeType::Moved;
        } else change.type = sentwin::assets::AssetRegistryChangeType::Added;
        const auto registration = change.type == sentwin::assets::AssetRegistryChangeType::Added
            ? asset_registry_.apply_created(entry, error)
            : change.type == sentwin::assets::AssetRegistryChangeType::Moved
                ? asset_registry_.apply_moved(entry, error)
                : asset_registry_.apply_modified(entry, error);
        if (registration != sentwin::assets::AssetRegistrationResult::Added &&
            registration != sentwin::assets::AssetRegistrationResult::Updated &&
            registration != sentwin::assets::AssetRegistrationResult::Unchanged) return false;
        last_asset_registry_changes_ = {std::move(change)};
        return true;
    }
    if (path.extension() == ".input" || path.extension() == ".ninput") {
        std::string uuid;
        if (!sentwin::assets::read_input_action_asset_identity(
                path, project_context_.project_uuid, uuid, error))
            return false;
        sentwin::assets::AssetRegistryEntry entry;
        entry.handle.uuid = uuid;
        entry.type = sentwin::assets::AssetType::InputAction;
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
        sentwin::assets::AssetRegistryChange change;
        change.current = entry;
        if (const auto* old = asset_registry_.find_by_uuid(uuid)) {
            change.previous = *old;
            change.type = old->relative_path == entry.relative_path
                ? sentwin::assets::AssetRegistryChangeType::Modified
                : sentwin::assets::AssetRegistryChangeType::Moved;
        } else {
            change.type = sentwin::assets::AssetRegistryChangeType::Added;
        }
        const auto registration =
            change.type == sentwin::assets::AssetRegistryChangeType::Added
            ? asset_registry_.apply_created(entry, error)
            : change.type == sentwin::assets::AssetRegistryChangeType::Moved
                ? asset_registry_.apply_moved(entry, error)
                : asset_registry_.apply_modified(entry, error);
        if (registration != sentwin::assets::AssetRegistrationResult::Added &&
            registration != sentwin::assets::AssetRegistrationResult::Updated &&
            registration != sentwin::assets::AssetRegistrationResult::Unchanged)
            return false;
        last_asset_registry_changes_ = {std::move(change)};
        return true;
    }
    if (path.extension() != MaterialAssetSerializer::kFileExtension &&
        path.extension() != ".nmat" && path.extension() != ".nmaterial")
        return true;
    MaterialAsset material;
    if (!MaterialAssetSerializer::load(path, material, error)) {
        if(const auto* old=asset_registry_.find_by_path(relative_to_assets(project_context_,path));old&&old->type==sentwin::assets::AssetType::Material)
            material_load_failed(old->handle.uuid,error?*error:"Material parse failed");
        return false;
    }
    if(const auto* old=asset_registry_.find_by_path(relative_to_assets(project_context_,path));old&&old->handle!=material.handle) {
        if(error)*error="Material file identity changed at the registered path";
        material_load_failed(old->handle.uuid,"Material file identity changed at the registered path");return false;
    }
    std::error_code filesystem_error;
    sentwin::assets::AssetRegistryEntry entry;
    entry.handle = material.handle;
    entry.type = sentwin::assets::AssetType::Material;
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
    sentwin::assets::AssetRegistryChange change;
    if (const auto* previous =
            asset_registry_.find_by_uuid(material.handle.uuid)) {
        change.previous = *previous;
        change.type = previous->relative_path == entry.relative_path
            ? sentwin::assets::AssetRegistryChangeType::Modified
            : sentwin::assets::AssetRegistryChangeType::Moved;
    } else {
        change.type = sentwin::assets::AssetRegistryChangeType::Added;
    }
    change.current = entry;
    sentwin::assets::AssetRegistrationResult registration;
    if (change.type == sentwin::assets::AssetRegistryChangeType::Added)
        registration = asset_registry_.apply_created(entry, error);
    else if (change.type ==
             sentwin::assets::AssetRegistryChangeType::Moved)
        registration = asset_registry_.apply_moved(entry, error);
    else
        registration = asset_registry_.apply_modified(entry, error);
    if (registration ==
            sentwin::assets::AssetRegistrationResult::InvalidEntry ||
        registration ==
            sentwin::assets::AssetRegistrationResult::ReservedUuid ||
        registration ==
            sentwin::assets::AssetRegistrationResult::DuplicateUuid ||
        registration ==
            sentwin::assets::AssetRegistrationResult::DuplicatePath)
        return false;
    last_asset_registry_changes_.push_back(std::move(change));
    clear_material_load_error(material.handle.uuid);
    register_material_asset(material);
    return true;
}

bool AssetManager::apply_project_asset_deleted(
    const std::filesystem::path& path) {
    if(runtime_registry_read_only_)return false;
    registry_mutated();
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
                state == sentwin::assets::ArtifactLifecycleState::Deleted ||
                state == sentwin::assets::ArtifactLifecycleState::Deleting) return true;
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
    const sentwin::assets::AssetRegistryEntry removed = *previous;
    clear_material_load_error(removed.handle.uuid);
    last_asset_registry_changes_.clear();
    sentwin::assets::AssetRegistryChange change;
    change.type = sentwin::assets::AssetRegistryChangeType::Removed;
    change.previous = removed;
    last_asset_registry_changes_.push_back(std::move(change));
    asset_registry_.remove_uuid(removed.handle.uuid);
    material_assets_.erase(removed.handle.uuid);
    pending_material_updates_.insert(removed.handle.uuid);
    advance_material_generation(removed.handle.uuid);
    return true;
}

bool AssetManager::apply_project_asset_moved(
    const std::filesystem::path& source,
    const std::filesystem::path& destination,
    std::string* error) {
    if(runtime_registry_read_only_)return false;
    registry_mutated();
    const std::filesystem::path relative_source =
        relative_to_assets(project_context_, source);
    if (const auto* previous =
            asset_registry_.find_by_path(relative_source)) {
        const sentwin::assets::AssetRegistryEntry previous_entry = *previous;
        sentwin::assets::AssetRegistryEntry moved = previous_entry;
        if (moved.type == sentwin::assets::AssetType::Prefab) {
            std::string destination_uuid;
            if (!sentwin::assets::read_prefab_asset_identity(destination, destination_uuid, error)) return false;
            if (destination_uuid != moved.handle.uuid) {
                if (error) *error = "Prefab move would change its AssetUuid.";
                return false;
            }
        }
        if (moved.type == sentwin::assets::AssetType::InputAction) {
            std::string destination_uuid;
            if (!sentwin::assets::read_input_action_asset_identity(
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
            (moved.type == sentwin::assets::AssetType::Texture &&
             source.extension() != ".texture" && source.extension() != ".ntexture") ||
            moved.type == sentwin::assets::AssetType::CSharpScript ||
            moved.type == sentwin::assets::AssetType::Font ||
            moved.type == sentwin::assets::AssetType::Scene;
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
            sentwin::assets::AssetRegistryEntry identity;
            const bool read = moved.type == sentwin::assets::AssetType::CSharpScript
                ? sentwin::assets::read_csharp_script_source_entry(
                    destination, project_context_.assets_root, identity, error)
                : moved.type == sentwin::assets::AssetType::Font
                    ? sentwin::assets::read_font_source_entry(
                        destination, project_context_.assets_root, identity, error)
                    : moved.type == sentwin::assets::AssetType::Scene
                        ? sentwin::assets::read_scene_source_entry(
                            destination, project_context_.assets_root, identity, error)
                        : sentwin::assets::read_texture_source_entry(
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
            sentwin::assets::AssetRegistrationResult::Updated)
            return false;
        if (moved.type == sentwin::assets::AssetType::Prefab ||
            moved.type == sentwin::assets::AssetType::InputAction) {
            sentwin::assets::AssetRegistryChange change;
            change.type = sentwin::assets::AssetRegistryChangeType::Moved;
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

bool AssetManager::prepare_environment_commit() {
    if(runtime_registry_read_only_ || registry_save_.valid())return false;
    registry_mutated();
    return true; // normal pump finishes an existing save; never wait/cancel it here
}
bool AssetManager::apply_environment_import_completed(const sentwin::assets::PersistentArtifactRegistry& updated,
    const sentwin::assets::EnvironmentAsset& environment,std::string* error) {
    if(runtime_registry_read_only_ || !environment.validate(error))return false;
    auto candidate=artifact_registry_;
    std::vector<sentwin::assets::AssetRegistryChange> changes;
    std::vector<std::string> ids{environment.handle.uuid};for(const auto& id:environment.dependencies())ids.push_back(id.uuid);
    for(const auto& id:ids) {
        const auto* row=updated.find(id);if(!row){if(error)*error="Environment index is incomplete";return false;}
        sentwin::assets::AssetRegistryEntry entry{{id},row->type,row->relative_path};
        sentwin::assets::AssetRegistryChange change;change.current=entry;change.content_modified=true;
        if(const auto* previous=candidate.find_by_uuid(id)){change.previous=*previous;change.type=sentwin::assets::AssetRegistryChangeType::Modified;}
        else change.type=sentwin::assets::AssetRegistryChangeType::Added;
        const auto mutation=candidate.register_asset(entry);
        using R=sentwin::assets::AssetRegistrationResult;
        if(mutation!=R::Added&&mutation!=R::Updated&&mutation!=R::Unchanged){if(error)*error="Environment Registry identity conflict";return false;}
        changes.push_back(std::move(change));
    }
    registry_mutated();persistent_artifact_registry_=updated;artifact_registry_=std::move(candidate);
    last_artifact_registry_changes_=std::move(changes);artifact_registry_generation_.fetch_add(1);
    for(const auto& id:ids)invalidate_cpu_asset(id);
    return true;
}
bool AssetManager::apply_model_import_completed(
    const sentwin::assets::ModelSourceMeta& source_meta,
    std::string* error) {
    if(runtime_registry_read_only_)return false;
    sentwin::assets::PersistentArtifactRegistry updated;
    if (!updated.load(project_context_.artifact_registry_path(), error))
        return false;
    const auto* published_model = updated.find(source_meta.model_artifact_uuid);
    if (!published_model || published_model->source_uuid != source_meta.source_uuid ||
        (!source_meta.generation.empty() && published_model->model_generation != source_meta.generation)) {
        if (error) *error = "Model import result does not match the published generation";
        return false;
    }
    const auto previous =
        persistent_artifact_registry_.entries_for_source(
            source_meta.source_uuid);
    const auto current =
        updated.entries_for_source(source_meta.source_uuid);
    std::set<std::string> current_uuids;
    for (const auto& entry : current)
        current_uuids.insert(entry.uuid);

    auto candidate_registry = artifact_registry_;
    std::vector<sentwin::assets::AssetRegistryChange> changes;
    for (const auto& entry : previous) {
        if (current_uuids.contains(entry.uuid)) continue;
        if (const auto* old = artifact_registry_.find_by_uuid(entry.uuid)) {
            sentwin::assets::AssetRegistryChange change;
            change.type =
                sentwin::assets::AssetRegistryChangeType::Removed;
            change.previous = *old;
            changes.push_back(std::move(change));
        }
        candidate_registry.remove_uuid(entry.uuid);
    }
    for (const auto& persistent : current) {
        sentwin::assets::AssetRegistryEntry entry;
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
        sentwin::assets::AssetRegistryChange change;
        if (const auto* old =
                artifact_registry_.find_by_uuid(persistent.uuid)) {
            change.previous = *old;
            change.type = old->relative_path == entry.relative_path
                ? sentwin::assets::AssetRegistryChangeType::Modified
                : sentwin::assets::AssetRegistryChangeType::Moved;
        } else {
            change.type = sentwin::assets::AssetRegistryChangeType::Added;
        }
        change.current = entry;
        sentwin::assets::AssetRegistrationResult mutation;
        if (change.type ==
            sentwin::assets::AssetRegistryChangeType::Added)
            mutation = candidate_registry.apply_created(entry, error);
        else if (change.type ==
                 sentwin::assets::AssetRegistryChangeType::Moved)
            mutation = candidate_registry.apply_moved(entry, error);
        else
            mutation = candidate_registry.apply_modified(entry, error);
        if (mutation ==
                sentwin::assets::AssetRegistrationResult::InvalidEntry ||
            mutation ==
                sentwin::assets::AssetRegistrationResult::DuplicatePath ||
            mutation ==
                sentwin::assets::AssetRegistrationResult::DuplicateUuid ||
            mutation ==
                sentwin::assets::AssetRegistrationResult::NotFound)
            return false;
        changes.push_back(std::move(change));
    }
    registry_mutated();
    artifact_registry_ = std::move(candidate_registry);
    persistent_artifact_registry_ = std::move(updated);
    last_artifact_registry_changes_ = std::move(changes);
    for (const auto& change : last_artifact_registry_changes_) invalidate_cpu_asset(change.uuid());
    artifact_registry_generation_.fetch_add(1);
    return true;
}

bool AssetManager::apply_script_compilation_completed(
    const std::string& project_uuid,
    std::uint64_t compile_generation,
    const std::filesystem::path& assembly_path,
    std::string* error) {
    if(runtime_registry_read_only_)return false;
    registry_mutated();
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
    sentwin::assets::AssetRegistryEntry entry;
    entry.handle.uuid = "script-assembly:" + project_uuid;
    entry.type = sentwin::assets::AssetType::ScriptAssembly;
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
    sentwin::assets::AssetRegistryChange change;
    if (const auto* previous =
            artifact_registry_.find_by_uuid(entry.handle.uuid)) {
        change.previous = *previous;
        change.type = sentwin::assets::AssetRegistryChangeType::Modified;
    } else {
        change.type = sentwin::assets::AssetRegistryChangeType::Added;
    }
    change.current = entry;
    const auto* existing_script = artifact_registry_.find_by_uuid(entry.handle.uuid);
    const auto registration = existing_script && existing_script->relative_path != entry.relative_path
        ? artifact_registry_.apply_moved(entry, error)
        : artifact_registry_.register_asset(entry, error);
    if (registration != sentwin::assets::AssetRegistrationResult::Added &&
        registration != sentwin::assets::AssetRegistrationResult::Updated &&
        registration != sentwin::assets::AssetRegistrationResult::Unchanged)
        return false;
    last_artifact_registry_changes_.push_back(std::move(change));
    artifact_registry_generation_.fetch_add(1);
    SENTWIN_TRACE(
        "Script assembly ArtifactRegistry updated incrementally: ProjectUuid='{}' CompileGeneration={} Path='{}' Bytes={}",
        project_uuid, compile_generation, expected.string(), entry.file_size);
    return true;
}

sentwin::assets::CpuAssetCacheStatistics
AssetManager::cpu_asset_cache_statistics() const {
    return cpu_asset_cache_.statistics();
}

bool AssetManager::cpu_artifact_key(
    const std::filesystem::path& artifact_path,
    sentwin::assets::AssetType expected_type,
    sentwin::assets::CpuAssetCacheKey& key,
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
            sentwin::assets::ArtifactLifecycleState::SourceMissing ||
        persistent->second.state ==
            sentwin::assets::ArtifactLifecycleState::Deleting ||
        persistent->second.state ==
            sentwin::assets::ArtifactLifecycleState::Deleted ||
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
        if (entry.type != sentwin::assets::AssetType::Model ||
            entry.state == sentwin::assets::ArtifactLifecycleState::Deleting ||
            entry.state == sentwin::assets::ArtifactLifecycleState::Deleted ||
            entry.state == sentwin::assets::ArtifactLifecycleState::SourceMissing)
            continue;
        const auto candidate = entry.source_path.is_absolute()
            ? entry.source_path.lexically_normal()
            : (project_context_.assets_root / entry.source_path).lexically_normal();
        if (candidate == normalized) return uuid;
    }
    return std::nullopt;
}

sentwin::assets::CpuAssetCache& AssetManager::cpu_asset_cache() {
    return cpu_asset_cache_;
}

void AssetManager::refresh_asset_registry(const std::filesystem::path&) {
    if(runtime_registry_read_only_)return;
    registry_mutated();
    // Explicit synchronous refresh only. Startup uses initialize_asset_registry,
    // ordinary background checks use the same verifier on a private copy.
    if(registry_save_.valid()){registry_save_.wait();registry_save_.get();}
    auto updated=persistent_artifact_registry_;
    auto control=std::make_shared<sentwin::assets::RegistryVerificationControl>();
    sentwin::assets::RegistryVerificationReport report;
    if(!updated.verify_index(project_context_,true,true,control,report,&asset_registry_)) {
        SENTWIN_WARN("Explicit Registry repair failed; live indices retained");return;
    }
    last_asset_registry_changes_=sentwin::assets::diff_asset_registries(asset_registry_,updated.indexed_sources());
    auto refreshed_artifacts=updated.indexed_artifacts();
    for(const auto& row:artifact_registry_.entries())if(row.type==sentwin::assets::AssetType::ScriptAssembly)refreshed_artifacts.register_asset(row);
    last_artifact_registry_changes_=sentwin::assets::diff_asset_registries(artifact_registry_,refreshed_artifacts);
    for(const auto& change:last_artifact_registry_changes_)if(change.type!=sentwin::assets::AssetRegistryChangeType::Added)invalidate_cpu_asset(change.uuid());
    const auto generation=asset_registry_.generation();
    asset_registry_=updated.indexed_sources();asset_registry_.advance_generation_past(generation);
    artifact_registry_=std::move(refreshed_artifacts);persistent_artifact_registry_=std::move(updated);
    if(!last_artifact_registry_changes_.empty())artifact_registry_generation_.fetch_add(1);
    registry_status_.verification=report;
    if(report.changed) {
        std::string error;
        if(!persistent_artifact_registry_.save(project_context_.artifact_registry_path(),&error)) {
            registry_save_failed_=true;registry_status_.error=error;
        }
    }
}

void AssetManager::load_registered_material_assets(
    const std::filesystem::path& asset_root) {
    for (const sentwin::assets::AssetRegistryEntry& entry : asset_registry_.entries()) {
        if (entry.type != sentwin::assets::AssetType::Material) {
            continue;
        }
        const std::filesystem::path path = asset_root / entry.relative_path;
        MaterialAsset loaded_asset{};
        std::string load_error;
        if (!MaterialAssetSerializer::load(path, loaded_asset, &load_error)) {
            material_load_failed(entry.handle.uuid,load_error);
            continue;
        }
        if(loaded_asset.handle!=entry.handle){material_load_failed(entry.handle.uuid,"Material file identity mismatch");continue;}
        clear_material_load_error(entry.handle.uuid);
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
