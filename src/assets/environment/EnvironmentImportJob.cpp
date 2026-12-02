#include "EnvironmentImportJob.h"
#include "../artifact/ModelArtifact.h"
#include "../registry/AssetRegistryScanner.h"
#include "../AssetUuid.h"
#include "../../core/Utf8Path.h"
#include <fstream>
#include <iomanip>
#include <sstream>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace sentwin::assets {
namespace {
bool fail(std::string* e,const std::string& text) {if(e)*e=text;return false;}
std::string settings_key(const EnvironmentSettings& s) {
    return "v"+std::to_string(kEnvironmentAlgorithmVersion)+"-p"+std::to_string(kEnvironmentParameterVersion)+
        "-c"+std::to_string(s.cube_size)+"-d"+std::to_string(s.diffuse_size)+"-l"+std::to_string(s.lut_size)+"-s"+std::to_string(s.samples);
}
// The original source pipeline uses FNV-1a-64; this is a change detector, not
// an authenticity claim. Preserve the original UUID when content changes.
std::string text_hash(const std::string& s) {
    uint64_t h=14695981039346656037ull;for(unsigned char c:s){h^=c;h*=1099511628211ull;}
    std::ostringstream out;out<<std::hex<<std::setfill('0')<<std::setw(16)<<h;return out.str();
}
bool within(const std::filesystem::path& p,const std::filesystem::path& root) {
    const auto r=std::filesystem::weakly_canonical(p).lexically_relative(std::filesystem::weakly_canonical(root));
    return !r.empty()&&!r.is_absolute()&&*r.begin()!="..";
}
bool valid_texture(const std::filesystem::path& root,const EnvironmentAsset& a,const AssetHandle& id) {
    TextureAsset t;std::string error;const auto path=root/environment_texture_path(id);
    std::error_code ec;if(std::filesystem::file_size(path,ec)>8ull*1024*1024||ec)return false;
    return ModelArtifactVerifier::verify(path,AssetType::Texture,&error)&&ModelArtifactReader::read(path,t,&error)&&t.handle==id&&validate_environment_texture(a,t,&error);
}
bool source_valid(const EnvironmentImportRequest& r,std::string* error) {
    if(r.project.runtime_read_only||!r.project.valid(error)||!r.source.validate(error)||r.source.type!=AssetType::Texture||
       r.source.relative_path.extension()!=".hdr"||!r.operation_token||!r.generation)
        return fail(error,"InvalidRequest: writable Project, HDR source and nonzero operation/generation required");
    const auto path=r.project.assets_root/r.source.relative_path;
    if(!within(path,r.project.assets_root))return fail(error,"UnsafePath: environment source escapes AssetsRoot");
    AssetRegistryEntry current;
    // Never create/repair source metadata on this worker. The normal import
    // entry point must register its source first.
    if(!read_source_asset_entry(path,r.project.assets_root,r.project.project_uuid,current,error,false))return false;
    if(current.file_size>64ull*1024*1024)return fail(error,"BudgetExceeded: HDR source exceeds 64 MiB");
    return current.handle==r.source.handle || fail(error,"SourceChanged: source .meta UUID changed");
}
bool atomic_replace(const std::filesystem::path& staged,const std::filesystem::path& target,std::string* error) {
#ifdef _WIN32
    HANDLE file=CreateFileW(staged.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE)return fail(error,"PublishFailed: cannot open staged Artifact");
    const bool flushed=FlushFileBuffers(file)!=0;CloseHandle(file);
    if(!flushed||!MoveFileExW(staged.c_str(),target.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
        return fail(error,"PublishFailed: atomic Artifact replacement failed ("+std::to_string(GetLastError())+")");
#else
    const int fd=::open(staged.c_str(),O_WRONLY);if(fd<0)return fail(error,"PublishFailed: staged open failed");
    const bool flushed=::fsync(fd)==0;::close(fd);if(!flushed)return fail(error,"PublishFailed: flush failed");
    std::error_code ec;std::filesystem::rename(staged,target,ec);if(ec)return fail(error,"PublishFailed: "+ec.message());
#endif
    invalidate_artifact_file_cache(target);return true;
}
struct Stage {
    std::filesystem::path directory;
    bool preserve=false;
    ~Stage(){if(!directory.empty()&&!preserve){std::error_code ec;std::filesystem::remove_all(directory,ec);}}
};
}
std::filesystem::path environment_artifact_path(const EnvironmentAsset& a) {
    return std::filesystem::path("Environments")/(text_hash(a.handle.uuid)+".environment");
}
std::filesystem::path environment_texture_path(const AssetHandle& id) {
    return std::filesystem::path("Environments")/(text_hash(id.uuid)+".texture");
}
EnvironmentImportJob::~EnvironmentImportJob(){cancel();if(future_.valid())future_.wait();}
void EnvironmentImportJob::cancel(){if(ticket_)ticket_->cancel();}
bool EnvironmentImportJob::ready() const{return future_.valid()&&future_.wait_for(std::chrono::seconds(0))==std::future_status::ready;}
std::shared_ptr<const EnvironmentImportResult> EnvironmentImportJob::take(){return ready()?future_.get():nullptr;}
bool EnvironmentImportJob::start(EnvironmentImportRequest request,std::string* error) {
    if(future_.valid()||ticket_)return fail(error,"Busy: use a new job for a new request generation");
    if(!request.settings.validate(error))return false;
    ticket_=std::make_shared<AssetLoadTicket>();ticket_->asset_uuid_="environment-"+request.source.handle.uuid;
    ticket_->diagnostics.queue(core::diagnostics::TaskType::EnvironmentPrepare,
        {core::diagnostics::diagnostic_identity(request.project.project_uuid.c_str()),0,request.operation_token,request.generation});
    const auto ticket=ticket_;
    future_=std::async(std::launch::async,[r=std::move(request),ticket]()->std::shared_ptr<const EnvironmentImportResult> {
        core::diagnostics::TaskExecution diagnostic_execution(ticket->diagnostics);
        auto result=std::make_shared<EnvironmentImportResult>();result->request=r;
        const auto cancel=[&]{return ticket->cancel_requested_.load();};
        ticket->state_.store(AssetLoadState::Loading);
        try {
            if(cancel())throw std::runtime_error("Cancelled: before environment preparation");
            if(!source_valid(r,&result->error))throw std::runtime_error(result->error);
            EnvironmentAsset a;a.handle.uuid="environment-"+r.source.handle.uuid;a.name=core::path_to_utf8(r.source.relative_path.stem());
            a.source_uuid=r.source.handle.uuid;a.source_path=r.source.relative_path;a.settings=r.settings;
            const auto path=r.project.assets_root/r.source.relative_path;
            a.source_hash=calculate_model_file_hash(path,&result->error);if(a.source_hash.empty())throw std::runtime_error(result->error);
            const std::string key=text_hash(a.source_uuid+":"+a.source_hash+":"+settings_key(a.settings));
            a.radiance.uuid="environment-radiance-"+key;a.diffuse.uuid="environment-diffuse-"+key;a.specular.uuid="environment-specular-"+key;
            a.brdf_lut.uuid="ggx-lut-v"+std::to_string(kEnvironmentAlgorithmVersion)+"-p"+std::to_string(kEnvironmentParameterVersion)+
                "-l"+std::to_string(a.settings.lut_size)+"-s"+std::to_string(a.settings.samples);
            if(!a.validate(&result->error))throw std::runtime_error(result->error);
            const auto root=r.project.artifact_root();EnvironmentAsset cached;
            if(ModelArtifactReader::read(root/environment_artifact_path(a),cached,nullptr)&&cached.source_hash==a.source_hash&&
               cached.handle==a.handle&&cached.settings==a.settings&&cached.source_uuid==a.source_uuid&&
               cached.radiance==a.radiance&&cached.diffuse==a.diffuse&&cached.specular==a.specular&&cached.brdf_lut==a.brdf_lut) {
                bool valid=true;for(const auto& id:cached.dependencies())valid=valid&&valid_texture(root,a,id);
                if(valid){result->prepared.asset=std::move(a);result->cache_hit=true;result->shared_lut_hit=true;result->success=true;}
            }
            if(!result->success) {
                result->shared_lut_hit=valid_texture(root,a,a.brdf_lut);
                LinearPanorama p;
                if(!decode_environment_hdr(path,p,&result->error,cancel))throw std::runtime_error(result->error);
                result->clamped_channels=p.clamped_channels;
                ticket->progress_.store(.1f);
                if(!precompute_environment(p,std::move(a),!result->shared_lut_hit,result->prepared,&result->error,cancel))throw std::runtime_error(result->error);
                result->success=true;
            }
            if(cancel())throw std::runtime_error("Cancelled: after environment preparation");
            if(calculate_model_file_hash(path,&result->error)!=result->prepared.asset.source_hash)
                throw std::runtime_error("SourceChanged: environment changed during preparation");
            ticket->progress_.store(1);
            auto expected=AssetLoadState::Loading;
            if(!ticket->state_.compare_exchange_strong(expected,AssetLoadState::ReadyToCommit))
                throw std::runtime_error("Cancelled: environment preparation lost publication permission");
            ticket->diagnostics.awaiting_commit();
        } catch(const std::exception& ex){result->success=false;result->prepared={};result->error=ex.what();ticket->state_.store(cancel()?AssetLoadState::Cancelled:AssetLoadState::Failed);}
        return result;
    });return true;
}
bool EnvironmentImportJob::publish(const EnvironmentImportResult& result,const core::ProjectContext& current,
    uint64_t operation,uint64_t generation,PersistentArtifactRegistry& registry,std::string* error) {
    auto guard=[&]{return ticket_&&ticket_->state()==AssetLoadState::ReadyToCommit&&!ticket_->cancel_requested_.load()&&!current.runtime_read_only&&
        ticket_->asset_uuid_==result.prepared.asset.handle.uuid&&
        result.request.project.project_uuid==current.project_uuid&&result.request.project.project_root==current.project_root&&
        result.request.project.assets_root==current.assets_root&&result.request.project.artifact_root()==current.artifact_root()&&
        result.request.operation_token==operation&&result.request.generation==generation;};
    if(!result.success||!guard())return fail(error,"ExpiredOrCancelled: environment publication rejected");
    core::diagnostics::TaskCommit diagnostic_commit(ticket_->diagnostics);
    try {
        if(!source_valid(result.request,error))return false;
        const auto& a=result.prepared.asset;
        if(!a.validate(error)||calculate_model_file_hash(current.assets_root/a.source_path,error)!=a.source_hash)
            return fail(error,"SourceChanged: environment source changed while preparing");
        const auto root=current.artifact_root();const auto target=root/environment_artifact_path(a);
        std::filesystem::create_directories(target.parent_path());
        // Unique staging directory in the SAME directory/filesystem. It is
        // strictly job-owned; never recursively remove a Project/Library root.
        Stage stage{target.parent_path()/(".environment-stage-"+generate_asset_uuid())};
        if(!std::filesystem::create_directory(stage.directory))return fail(error,"PublishFailed: cannot create staging directory");
        auto candidate=registry;
        std::set<std::string> supplied;
        for(const auto& t:result.prepared.textures) {
            bool required=false;for(const auto& id:a.dependencies())required=required||id==t.handle;
            if(!required||!supplied.insert(t.handle.uuid).second)return fail(error,"InvalidResult: unexpected derived texture");
            if(!validate_environment_texture(a,t,error))return false;
            const auto relative=environment_texture_path(t.handle),staged=stage.directory/relative.filename();
            if(!ModelArtifactWriter::write(t,staged,error)||!ModelArtifactVerifier::verify(staged,AssetType::Texture,error))return false;
            if(!guard())return fail(error,"Cancelled: before texture publication");
            if(std::filesystem::exists(root/relative)){ArtifactIdentity old;if(!read_artifact_identity(root/relative,old,error)||old.uuid!=t.handle.uuid)return fail(error,"IdentityCollision: derived Artifact path already belongs to another identity");}
            if(!atomic_replace(staged,root/relative,error))return false;
        }
        for(const auto& id:a.dependencies()) {
            if(!valid_texture(root,a,id))return fail(error,"MissingDependency: no complete valid environment texture");
            const bool lut=id==a.brdf_lut;
            candidate.upsert({id.uuid,AssetType::Texture,environment_texture_path(id),lut?id.uuid:a.source_uuid,
                lut?std::filesystem::path{}:current.assets_root/a.source_path,{},kTextureArtifactFormatVersion,ArtifactLifecycleState::Valid});
        }
        const auto staged=stage.directory/target.filename();
        if(!ModelArtifactWriter::write(a,staged,error)||!ModelArtifactVerifier::verify(staged,AssetType::Environment,error))return false;
        std::vector<std::string> deps;for(const auto& id:a.dependencies())deps.push_back(id.uuid);
        candidate.upsert({a.handle.uuid,AssetType::Environment,environment_artifact_path(a),a.source_uuid,current.assets_root/a.source_path,deps,1,ArtifactLifecycleState::Valid});
        // Commit point: root manifest last, only after ALL immutable textures.
        // Keep the old manifest for Registry-save rollback. A crash between
        // manifest and Registry is recovered by existing disk repair.
        const auto backup=stage.directory/"previous.environment";const bool previous=std::filesystem::exists(target);
        if(previous){ArtifactIdentity old;if(!read_artifact_identity(target,old,error)||old.uuid!=a.handle.uuid)return fail(error,"IdentityCollision: Environment path belongs to another identity");std::filesystem::copy_file(target,backup);}
        if(!guard())return fail(error,"Cancelled: before Environment commit point");
        if(!source_valid(result.request,error)||calculate_model_file_hash(current.assets_root/a.source_path,error)!=a.source_hash)
            return fail(error,"SourceChanged: source changed during Artifact staging");
        if(!guard()||!atomic_replace(staged,target,error))return false;
        if(!candidate.index_imported_environment(current,a,error)||!candidate.save(current.artifact_registry_path(),error,guard)) {
            if(previous){std::string recovery;if(!atomic_replace(backup,target,&recovery)){stage.preserve=true;return fail(error,"RollbackFailed: previous valid manifest retained in "+backup.string()+": "+recovery);}}
            else {std::filesystem::remove(target);invalidate_artifact_file_cache(target);}
            return false;
        }
        registry=std::move(candidate);ticket_->state_.store(AssetLoadState::Completed);
        ticket_->diagnostics.finish(core::diagnostics::TaskState::Completed);return true;
    } catch(const std::exception& ex){return fail(error,std::string("EnvironmentPublication: ")+ex.what());}
}
} // namespace sentwin::assets
