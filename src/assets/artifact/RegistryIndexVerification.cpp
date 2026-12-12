#include "PersistentArtifactRegistry.h"
#include "ArtifactHeader.h"
#include "ModelArtifact.h"
#include "ModelContainerArtifact.h"
#include "../registry/AssetRegistryScanner.h"
#include "../../core/Utf8Path.h"
#include <algorithm>
#include <chrono>
#include <iomanip>
#include <sstream>
#include <thread>
#include <fstream>

namespace sentwin::assets {
namespace {
const char* clock_tag() {
#ifdef _WIN32
    return "file_clock-windows-v1";
#else
    return "file_clock-posix-v1";
#endif
}
RegistryFileFingerprint stamp(const std::filesystem::path& path, bool sidecar) {
    diagnostics::count(diagnostics::Work::FilesystemProbes,2);
    RegistryFileFingerprint f;
    f.bytes=std::filesystem::file_size(path); f.modified=std::filesystem::last_write_time(path).time_since_epoch().count();
    if (sidecar) {
        auto meta=path;meta+=".meta"; std::error_code ec;
        diagnostics::count(diagnostics::Work::FilesystemProbes);
        if (std::filesystem::exists(meta,ec)) {
            f.meta_bytes=std::filesystem::file_size(meta);f.meta_modified=std::filesystem::last_write_time(meta).time_since_epoch().count();
        } else if(ec) throw std::filesystem::filesystem_error("Cannot inspect source metadata",meta,ec);
    }
    return f;
}
bool same_stamp(const RegistryFileFingerprint& a,const RegistryFileFingerprint& b) {
    return a.bytes==b.bytes && a.modified==b.modified && a.meta_bytes==b.meta_bytes && a.meta_modified==b.meta_modified;
}
// Change hint for identity documents, never a replacement for payload validation.
std::string identity_document_hash(std::filesystem::path path) {
    if(source_asset_needs_sidecar(path))path+=".meta";
    std::ifstream file(path,std::ios::binary);
    if(!file)throw std::runtime_error("Cannot hash source identity document");
    diagnostics::count(diagnostics::Work::FileOpenAttempts);
    uint64_t hash=14695981039346656037ull;char bytes[4096];
    while(file.read(bytes,sizeof(bytes)) || file.gcount())for(std::streamsize i=0;i<file.gcount();++i){hash^=static_cast<unsigned char>(bytes[i]);hash*=1099511628211ull;}
    if(!file.eof())throw std::runtime_error("Source identity read failed");
    return std::to_string(hash);
}
std::string hash_text(const std::array<uint8_t,32>& bytes) {
    std::ostringstream out;out<<std::hex<<std::setfill('0');for(auto b:bytes)out<<std::setw(2)<<unsigned(b);return out.str();
}
bool artifact_candidate(const std::filesystem::path& path) {
    const auto type=asset_type_from_extension(path.extension().string());
    return type==AssetType::Model || type==AssetType::Mesh || type==AssetType::Material ||
        type==AssetType::Skeleton || type==AssetType::Animation || type==AssetType::Environment ||
        (type==AssetType::Texture && (path.extension()==".texture" || path.extension()==".ntexture"));
}
bool dependencies_for(const std::filesystem::path& path,const ArtifactIdentity& identity,
    std::vector<std::string>& dependencies,std::string& error, PersistentArtifactEntry* owner = nullptr) {
    if(identity.header.asset_type==AssetType::Environment) {
        EnvironmentAsset environment;if(!ModelArtifactReader::read(path,environment,&error))return false;
        if(owner){owner->source_uuid=environment.source_uuid;owner->source_path=environment.source_path;}
        for(const auto& ref:environment.dependencies())dependencies.push_back(ref.uuid);
    } else if(identity.header.asset_type==AssetType::Model) {
        if(identity.header.format_version==kModelContainerArtifactFormatVersion) {
            ModelContainerIndex model;
            if(!ModelContainerIndexReader::read_metadata_only(path,model,kMaxModelContainerMetadataBytes,&error))return false;
            if (owner && owner->model_prefab.uuid != model.prefab.uuid) {
                error = "Model Prefab UUID differs from its source metadata";
                return false;
            }
            for(const auto& ref:model.material_refs)dependencies.push_back(ref.uuid);
            if(model.skeleton_ref.valid())dependencies.push_back(model.skeleton_ref.uuid);
            for (const auto& clip : model.animation_refs) dependencies.push_back(clip.uuid);
            for(const auto& [from,to]:model.material_remaps)if(!to.empty())dependencies.push_back(to);
        } else {
            ModelAsset model;if(!ModelArtifactReader::read(path,model,&error))return false;
            for(const auto& ref:model.mesh_refs)dependencies.push_back(ref.uuid);
            for(const auto& ref:model.material_refs)dependencies.push_back(ref.uuid);
            for(const auto& [from,to]:model.material_remaps)if(!to.empty())dependencies.push_back(to);
        }
    } else if(identity.header.asset_type==AssetType::Mesh) {
        MeshAsset mesh;if(!ModelArtifactReader::read(path,mesh,&error))return false;
        for(const auto& sub:mesh.submeshes)if(sub.material_ref.valid())dependencies.push_back(sub.material_ref.uuid);
    } else if(identity.header.asset_type==AssetType::Material) {
        MaterialAsset material;if(!ModelArtifactReader::read(path,material,&error))return false;
        for(const auto& binding:material.textures)if(binding.texture_ref.valid())dependencies.push_back(binding.texture_ref.uuid);
    }
    return true;
}
}

bool PersistentArtifactRegistry::index_imported_environment(const core::ProjectContext& context,const EnvironmentAsset& a,std::string* error) {
    try {
        AssetRegistryEntry source;
        if(!read_source_asset_entry(context.assets_root/a.source_path,context.assets_root,context.project_uuid,source,error,false)||source.handle.uuid!=a.source_uuid)return false;
        auto sf=stamp(context.assets_root/a.source_path,true);sf.uuid=a.source_uuid;sf.content_hash=identity_document_hash(context.assets_root/a.source_path);
        const auto source_result=indexed_sources_.register_asset(source,error);
        if(source_result!=AssetRegistrationResult::Added && source_result!=AssetRegistrationResult::Updated && source_result!=AssetRegistrationResult::Unchanged)return false;
        indexed_files_["s/"+core::path_to_utf8(a.source_path)]=std::move(sf);
        std::vector<std::string> ids{a.handle.uuid};for(const auto& ref:a.dependencies())ids.push_back(ref.uuid);
        for(const auto& id:ids) {
            const auto* e=find(id);if(!e)throw std::runtime_error("Imported Environment dependency missing from Registry");
            const auto path=context.artifact_root()/e->relative_path;ArtifactIdentity identity;
            if(!read_artifact_identity(path,identity,error)||identity.uuid!=id)return false;
            auto f=stamp(path,false);f.uuid=id;f.source_uuid=e->source_uuid;f.content_hash=hash_text(identity.header.content_hash);f.format_version=e->format_version;
            if(e->type==AssetType::Environment)f.content_hash+=":"+identity_document_hash(path);
            const auto result=indexed_artifacts_.register_asset({{id},e->type,e->relative_path,f.bytes,std::filesystem::file_time_type(std::filesystem::file_time_type::duration(f.modified)),false},error);
            if(result!=AssetRegistrationResult::Added && result!=AssetRegistrationResult::Updated && result!=AssetRegistrationResult::Unchanged)return false;
            indexed_files_["a/"+core::path_to_utf8(e->relative_path)]=std::move(f);
        }
        // An already complete Project index stays complete. A missing/damaged
        // index still needs the existing recovery path; six files cannot prove
        // that the rest of the Project has been indexed.
        return true;
    }catch(const std::exception& ex){if(error)*error=ex.what();return false;}
}
bool PersistentArtifactRegistry::startup_index_valid(const core::ProjectContext& context) const {
    if(!(index_complete_ && indexed_project_uuid_==context.project_uuid && indexed_clock_==clock_tag() &&
        indexed_asset_root_.lexically_normal()==context.assets_root.lexically_normal() &&
        indexed_artifact_root_.lexically_normal()==context.artifact_root().lexically_normal() &&
        indexed_sources_.validate_indices() && indexed_artifacts_.validate_indices()))return false;
    const auto complete=[&](const AssetRegistry& registry,const char* prefix) {
        for(const auto& row:registry.entries()) {
            if(row.missing)continue;
            const auto it=indexed_files_.find(std::string(prefix)+core::path_to_utf8(row.relative_path));
            if(it==indexed_files_.end() || it->second.uuid!=row.handle.uuid)return false;
        }
        return true;
    };
    return complete(indexed_sources_,"s/") && complete(indexed_artifacts_,"a/");
}

bool PersistentArtifactRegistry::resolve_missing_source_metadata(const core::ProjectContext& context,
    const std::filesystem::path& relative,std::string* error) {
    try {
    if(context.runtime_read_only)return false;
    AssetRegistryEntry entry;
    const auto* previous=indexed_sources_.find_by_path(relative);
    const auto recovered_uuid=previous?previous->handle.uuid:std::string{};
    if(!read_source_asset_entry(context.assets_root/relative,context.assets_root,context.project_uuid,entry,error,true,recovered_uuid))return false;
    auto f=stamp(context.assets_root/relative,source_asset_needs_sidecar(relative));f.uuid=entry.handle.uuid;
    f.content_hash=identity_document_hash(context.assets_root/relative);
    const auto status=indexed_sources_.register_asset(entry,error);
    if(status!=AssetRegistrationResult::Added && status!=AssetRegistrationResult::Unchanged && status!=AssetRegistrationResult::Updated)return false;
    indexed_files_["s/"+core::path_to_utf8(relative)]=std::move(f);return true;
    }catch(const std::exception& exception){if(error)*error=exception.what();return false;}
}

bool PersistentArtifactRegistry::verify_index(const core::ProjectContext& context,bool full,bool create_metadata,
    const std::shared_ptr<RegistryVerificationControl>& control,RegistryVerificationReport& report,const AssetRegistry* known_sources) {
    if(context.runtime_read_only){report.issues.push_back("Player Registry is read-only");return false;}
    diagnostics::Session session(true);
    session.phase(diagnostics::Phase::Scan);
    auto old_files=indexed_files_;
    const auto previous_sources=indexed_sources_, previous_artifacts=indexed_artifacts_;
    AssetRegistry sources,artifacts;std::map<std::string,RegistryFileFingerprint> files;
    std::map<std::string,std::pair<std::string,std::filesystem::path>> ownership;
    std::map<std::string, std::filesystem::path> selected;
    std::set<std::filesystem::path> selected_paths;
    std::map<std::string, std::pair<ModelPrefabSummary, std::string>> model_prefabs;
    std::set<std::string> model_sources, prefab_uuids;
    std::set<std::string> audit;
    if(!old_files.empty() && control->audit_limit) {
        auto it=old_files.upper_bound(control->audit_after);
        for(uint32_t n=0;n<std::min<size_t>(control->audit_limit,old_files.size());++n) {
            if(it==old_files.end())it=old_files.begin(); audit.insert(it->first); report.audit_after=it->first;++it;
        }
    }
    const bool had_index=startup_index_valid(context);
    auto slice=std::chrono::steady_clock::now();uint32_t slice_items=0;
    const auto checkpoint=[&] {
        ++report.checked;control->visited.store(report.checked);
        if(create_metadata && control->on_progress && report.checked%128==0)control->on_progress(report.checked);
        if(control->cancelled.load()){report.cancelled=true;return false;}
        if(!create_metadata && (++slice_items>=32 || std::chrono::steady_clock::now()-slice>=std::chrono::milliseconds(4))) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2)); slice=std::chrono::steady_clock::now();slice_items=0;
        }
        return true;
    };
    const auto register_entry=[&](AssetRegistry& registry,AssetRegistryEntry entry) {
        std::string error;const auto status=registry.register_asset(std::move(entry),&error);
        if(status!=AssetRegistrationResult::Added) throw std::runtime_error("Index identity collision: "+error);
    };
    try {
        const auto walk=[&](const std::filesystem::path& root,const auto& visit) {
            std::error_code ec;
            if(!std::filesystem::exists(root,ec)){if(ec)throw std::filesystem::filesystem_error("Cannot inspect root",root,ec);return true;}
            std::filesystem::recursive_directory_iterator it(root,std::filesystem::directory_options::none,ec),end;
            if(ec)throw std::filesystem::filesystem_error("Cannot enumerate index root",root,ec);
            while(it!=end) {
                if(!checkpoint())return false;
                if(it->is_symlink()){it.disable_recursion_pending();}
                else if(it->is_regular_file())visit(it->path());
                it.increment(ec);if(ec)throw std::filesystem::filesystem_error("Incomplete Registry verification",root,ec);
            }
            return true;
        };
        if(!walk(context.assets_root,[&](const std::filesystem::path& path) {
            diagnostics::count(diagnostics::Work::SourceFilesVisited);
            const auto relative=path.lexically_relative(context.assets_root);const auto name=core::path_to_utf8(relative);
            if(source_asset_candidate(path)) {
                const auto key="s/"+name;auto f=stamp(path,source_asset_needs_sidecar(path));const auto old=old_files.find(key);
                const auto* previous=previous_sources.find_by_path(relative);
                // A Project event may have registered/moved a material AFTER
                // the last persistent index publication. Keep that validated
                // live identity on parse failure, not a guessed UUID/sidecar.
                // Workers receive only the existing immutable request copy.
                if(known_sources && asset_type_from_extension(path.extension().string())==AssetType::Material) {
                    const auto* live=known_sources->find_by_path(relative);
                    // Absence in the current snapshot also matters: an old
                    // disk row must not revive an explicitly deleted UUID.
                    previous=live && live->type==AssetType::Material && !live->missing?live:nullptr;
                }
                AssetRegistryEntry entry;bool valid=false;
                if(!full && old!=old_files.end() && old->second.valid && previous && old->second.uuid==previous->handle.uuid && same_stamp(f,old->second) && !audit.contains(key)) {
                    f=old->second;entry=*previous;valid=true;
                } else {
                    ++report.source_parsed;control->parsed.fetch_add(1);diagnostics::count(diagnostics::Work::FileOpenAttempts);
                    std::string error;valid=read_source_asset_entry(path,context.assets_root,context.project_uuid,entry,&error,create_metadata,previous?previous->handle.uuid:std::string{});
                    if(!valid) {
                        auto meta=path;meta+=".meta";std::error_code ec;
                        if(source_asset_needs_sidecar(path) && !std::filesystem::exists(meta,ec) && !ec)
                            report.needs_metadata.push_back(relative);
                        else report.issues.push_back(name+": "+error);
                        if(previous) {entry=*previous;valid=true;}
                        f.valid=false;
                    } else {f=stamp(path,source_asset_needs_sidecar(path));f.uuid=entry.handle.uuid;f.content_hash=identity_document_hash(path);}
                }
                if(valid && (!f.valid || (old!=old_files.end() && old->second.content_hash!=f.content_hash)))report.source_content_changes.push_back(entry.handle.uuid);
                if(valid){f.uuid=entry.handle.uuid;entry.missing=entry.type!=AssetType::Material && !f.valid;entry.file_size=f.bytes;entry.last_write_time=std::filesystem::file_time_type(std::filesystem::file_time_type::duration(f.modified));register_entry(sources,std::move(entry));}
                files.emplace(key,std::move(f));
            } else if(path.extension()==".meta") {
                auto source=path;source.replace_extension();
                if(source_asset_candidate(source))return; // source identity already checks this sidecar
                const auto key="m/"+name;auto f=stamp(path,false);const auto old=old_files.find(key);
                if(!full && old!=old_files.end() && same_stamp(f,old->second) && !audit.contains(key)) f=old->second;
                else {
                    ModelSourceMeta meta;++report.meta_parsed;control->parsed.fetch_add(1);
                    if(load_model_source_meta(path,meta,nullptr)) {
                        f.source_uuid=meta.source_uuid;f.uuid=meta.model_artifact_uuid;f.owned_artifacts={meta.model_artifact_uuid};
                        if (!meta.skeleton_artifact_uuid.empty()) f.owned_artifacts.push_back(meta.skeleton_artifact_uuid);
                        if (const auto clips = meta.prefab_identities.find("animations"); clips != meta.prefab_identities.end())
                            for (const auto& clip : clips->second) f.owned_artifacts.push_back(clip.id);
                        f.owned_artifacts.insert(f.owned_artifacts.end(),meta.mesh_artifact_uuids.begin(),meta.mesh_artifact_uuids.end());
                        f.owned_artifacts.insert(f.owned_artifacts.end(),meta.material_artifact_uuids.begin(),meta.material_artifact_uuids.end());
                        f.owned_artifacts.insert(f.owned_artifacts.end(),meta.texture_artifact_uuids.begin(),meta.texture_artifact_uuids.end());
                        f.model_artifact_paths = meta.artifact_paths;
                        f.model_generation = meta.generation;
                        f.model_prefab = meta.prefab_summary();
                    } else {
                        f.valid=false;report.issues.push_back(name+": invalid model metadata (not overwritten)");
                        if(old!=old_files.end()){f=old->second;f.valid=false;}
                    }
                }
                for(const auto& uuid:f.owned_artifacts)if(!uuid.empty())ownership[uuid]={f.source_uuid,source};
                for (const auto& [uuid, relative] : f.model_artifact_paths) {
                    ownership[uuid] = {f.source_uuid, source};
                    if (!selected.emplace(uuid, relative).second)
                        throw std::runtime_error("Multiple model sidecars own Artifact UUID " + uuid);
                    selected_paths.insert(relative);
                }
                if (!f.uuid.empty()) {
                    if (!model_sources.insert(f.source_uuid).second ||
                        (!f.model_prefab.uuid.empty() && !prefab_uuids.insert(f.model_prefab.uuid).second) ||
                        !model_prefabs.emplace(f.uuid, std::pair{f.model_prefab, f.model_generation}).second)
                        throw std::runtime_error("Multiple sidecars own the same Model source, Artifact or Prefab UUID");
                }
                files.emplace(key,std::move(f));
            }
        })){report.phases=session.finish();return false;}
        for (const auto& [uuid, entry] : entries_)
            if (!selected.contains(uuid) && entry.type != AssetType::Model &&
                source_state(entry.source_uuid) == ArtifactLifecycleState::Deleted &&
                entry.state == ArtifactLifecycleState::Valid) {
                selected.emplace(uuid, entry.relative_path);
                selected_paths.insert(entry.relative_path);
            }
        session.phase(diagnostics::Phase::Repair);
        std::set<std::string> discovered;
        if(!walk(context.artifact_root(),[&](const std::filesystem::path& path) {
            if(!artifact_candidate(path))return;
            diagnostics::count(diagnostics::Work::ArtifactFilesVisited);
            const auto relative=path.lexically_relative(context.artifact_root());const auto key="a/"+core::path_to_utf8(relative);
            if (*relative.begin() == kModelGenerationDirectory && !selected_paths.contains(relative)) return;
            auto f=stamp(path,false);const auto old=old_files.find(key);PersistentArtifactEntry entry;
            AssetRegistryEntry identity_entry;bool reusable=!full && old!=old_files.end() && old->second.valid && same_stamp(f,old->second) && !audit.contains(key);
            if(reusable) {
                const auto* previous=find(old->second.uuid);const auto* identity=previous_artifacts.find_by_uuid(old->second.uuid);
                reusable=previous && identity && previous->relative_path==relative;
                if(reusable){entry=*previous;identity_entry=*identity;f=old->second;}
            }
            if(!reusable) {
                ArtifactIdentity identity;std::string error;++report.identity_parsed;control->parsed.fetch_add(1);
                invalidate_artifact_file_cache(path);
                if(!read_artifact_identity(path,identity,&error)) {
                    report.issues.push_back(core::path_to_utf8(relative)+": "+error);f.valid=false;
                    if(const auto* previous=previous_artifacts.find_by_path(relative)) {
                        auto missing=*previous;missing.missing=true;register_entry(artifacts,std::move(missing));
                        f.uuid=previous->handle.uuid;
                    }
                    files.emplace(key,std::move(f));return;
                }
                if(const auto* previous=find(identity.uuid))entry=*previous;
                if (auto path = selected.find(identity.uuid); path != selected.end() && path->second != relative) return;
                entry.uuid=identity.uuid;entry.type=identity.header.asset_type;entry.relative_path=relative;entry.format_version=identity.header.format_version;
                if (const auto model = model_prefabs.find(entry.uuid); model != model_prefabs.end()) {
                    entry.model_prefab = model->second.first;
                    entry.model_generation = model->second.second;
                }
                f.uuid=identity.uuid;f.content_hash=hash_text(identity.header.content_hash);f.format_version=entry.format_version;
                // Legacy JSON material artifacts can have a zero header hash.
                // Hash their small document too, so a same-stamp valid edit is
                // not lost after the periodic audit parses it successfully.
                if(entry.type==AssetType::Material || entry.type==AssetType::Environment)f.content_hash+=":"+identity_document_hash(path);
                if(old!=old_files.end() && old->second.content_hash!=f.content_hash)report.artifact_content_changes.push_back(identity.uuid);
                // Identity and dependency caches have separate validity. A new stamp/explicit audit rebuilds dependencies once.
                entry.dependencies.clear();++report.dependencies_rebuilt;diagnostics::count(diagnostics::Work::DependencyDecodes);
                if(!dependencies_for(path,identity,entry.dependencies,error,&entry)) {f.valid=false;report.issues.push_back(core::path_to_utf8(relative)+": "+error);}
                if(!same_stamp(f,stamp(path,false)))throw std::runtime_error("Artifact changed during verification");
                identity_entry={AssetHandle{identity.uuid},entry.type,relative,f.bytes,std::filesystem::file_time_type(std::filesystem::file_time_type::duration(f.modified)),!f.valid};
            }
            if (const auto model = model_prefabs.find(entry.uuid); model != model_prefabs.end()) {
                entry.model_prefab = model->second.first;
                entry.model_generation = model->second.second;
            }
            const auto previous=find(entry.uuid);
            const auto old_state=previous?previous->state:ArtifactLifecycleState::Deleted;
            if(entry.type==AssetType::Environment) {
                if(const auto* source=sources.find_by_uuid(entry.source_uuid))entry.source_path=context.assets_root/source->relative_path;
                else if(entry.source_path.is_relative())entry.source_path=context.assets_root/entry.source_path;
            }
            entry.state=f.valid?ArtifactLifecycleState::Valid:ArtifactLifecycleState::ImportFailed;
            if(const auto owner=ownership.find(entry.uuid);owner!=ownership.end()) {entry.source_uuid=owner->second.first;entry.source_path=owner->second.second;}
            if(entry.source_uuid.empty() || entry.source_uuid=="orphan") {entry.source_uuid="orphan";if(f.valid)entry.state=ArtifactLifecycleState::Orphaned;}
            else if(!(entry.source_path.empty() && entry.source_uuid==entry.uuid)) {diagnostics::count(diagnostics::Work::FilesystemProbes);if(!std::filesystem::exists(entry.source_path))entry.state=ArtifactLifecycleState::SourceMissing;}
            if(!previous || old_state!=entry.state || previous->source_path!=entry.source_path || previous->source_uuid!=entry.source_uuid ||
                previous->relative_path!=entry.relative_path || previous->dependencies!=entry.dependencies || previous->format_version!=entry.format_version || previous->type!=entry.type)report.changed=true;
            if(previous && previous->dependencies!=entry.dependencies)report.artifact_content_changes.push_back(entry.uuid);
            discovered.insert(entry.uuid);source_states_[entry.source_uuid]=entry.state;entries_[entry.uuid]=entry;
            identity_entry.file_size=f.bytes;identity_entry.last_write_time=std::filesystem::file_time_type(std::filesystem::file_time_type::duration(f.modified));
            identity_entry.missing=!f.valid;register_entry(artifacts,std::move(identity_entry));files.emplace(key,std::move(f));
        })){report.phases=session.finish();return false;}
        // Environment manifests carry their own ownership; ordinary Texture
        // .meta files deliberately do not pretend to be ModelSourceMeta.
        // Resolve by UUID so an external move with its sidecar keeps identity.
        for(auto& [uuid,entry]:entries_)if(entry.type==AssetType::Environment && discovered.contains(uuid) && entry.dependencies.size()==4 && entry.state!=ArtifactLifecycleState::ImportFailed) {
            if(const auto* source=sources.find_by_uuid(entry.source_uuid))entry.source_path=context.assets_root/source->relative_path;
            else if(entry.source_path.is_relative())entry.source_path=context.assets_root/entry.source_path;
            const auto state=std::filesystem::is_regular_file(entry.source_path)?ArtifactLifecycleState::Valid:ArtifactLifecycleState::SourceMissing;
            if(entry.state!=state)report.changed=true;entry.state=state;
            for(size_t i=0;i<4;++i)if(auto found=entries_.find(entry.dependencies[i]);found!=entries_.end() && discovered.contains(found->first) && found->second.state!=ArtifactLifecycleState::ImportFailed) {
                auto& texture=found->second;const bool lut=i==3;
                const auto source_id=lut?texture.uuid:entry.source_uuid;
                const auto source_path=lut?std::filesystem::path{}:entry.source_path;
                if(texture.source_uuid!=source_id || texture.source_path!=source_path)report.changed=true;
                texture.source_uuid=source_id;texture.source_path=source_path;texture.state=lut?ArtifactLifecycleState::Valid:state;
                source_states_[texture.source_uuid]=texture.state;
            }
            source_states_[entry.source_uuid]=state;
        }
        for(auto& [uuid,entry]:entries_)if(!discovered.contains(uuid)) {
            if(entry.state!=ArtifactLifecycleState::ArtifactMissing)report.changed=true;
            entry.state=ArtifactLifecycleState::ArtifactMissing;source_states_[entry.source_uuid]=entry.state;
            if(!artifacts.contains_uuid(uuid)) {
                AssetRegistryEntry missing{{uuid},entry.type,entry.relative_path,0,{},true};
                if(missing.validate())register_entry(artifacts,std::move(missing));
            }
        }
        if(control->cancelled.load()){report.cancelled=true;report.phases=session.finish();return false;}
        report.changed=report.changed || !had_index || files!=old_files;
        indexed_sources_=std::move(sources);indexed_artifacts_=std::move(artifacts);indexed_files_=std::move(files);
        indexed_project_uuid_=context.project_uuid;indexed_clock_=clock_tag();
        indexed_asset_root_=context.assets_root;indexed_artifact_root_=context.artifact_root();index_complete_=true;
        last_dependency_rebuild_count_=report.dependencies_rebuilt;rebuild_reverse_dependencies();
        report.phases=session.finish();return true;
    } catch(const std::exception& error) {report.issues.push_back(error.what());report.phases=session.finish();return false;}
}
} // namespace sentwin::assets
