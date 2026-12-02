#include "assets/AssetManager.h"
#include "assets/AssetUuid.h"
#include "assets/MaterialAssetSerializer.h"
#include "assets/RegistryVerificationJob.h"
#include "assets/artifact/ModelArtifact.h"
#include "assets/registry/ArtifactRegistryScanner.h"
#include "core/Log.h"
#include "core/Utf8Path.h"
#include "BuildVersion.h"
#include "scene/Scene.h"
#include <fstream>
#include <iostream>
#include <thread>
#include <nlohmann/json.hpp>
#ifdef _MSC_VER
#include <crtdbg.h>
#endif
using namespace sentwin;
using namespace sentwin::assets;
namespace {
void check(bool value,const std::string& message){if(!value)throw std::runtime_error(message);}
std::string read(const std::filesystem::path& p){std::ifstream f(p,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
void write(const std::filesystem::path& p,const std::string& data){std::ofstream f(p,std::ios::binary|std::ios::trunc);f<<data;check(bool(f),"fixture write");}
std::filesystem::path meta(std::filesystem::path p){p+=".meta";return p;}
struct Fixture {
    core::ProjectContext context;
    std::string source_id=generate_asset_uuid(),artifact_id=generate_asset_uuid();
    std::filesystem::path source;
    Fixture(unsigned count=1) {
        context=core::ProjectContext::legacy_development(std::filesystem::temp_directory_path()/
            core::path_from_utf8("SenTwin Registry 中文 space "+generate_asset_uuid()),"Registry",generate_asset_uuid());
        check(context.ensure_writable_directories(),"fixture directories");
        std::filesystem::create_directories(context.artifact_root());
        source=context.assets_root/core::path_from_utf8("材质 one.mat");
        ::MaterialAsset material;material.handle.uuid=source_id;material.name="Shared";
        check(MaterialAssetSerializer::save(material,source),"source material");
        for(unsigned i=0;i<count;++i) {
            assets::MaterialAsset artifact;artifact.handle.uuid=i?generate_asset_uuid():artifact_id;artifact.name="Artifact";
            // The existing binary writer still requires its legacy suffix;
            // expose the fixture under the canonical final extension.
            const auto staging=context.temp_root/"fixture.material";std::string error;
            check(ModelArtifactWriter::write(artifact,staging,&error),"artifact material: "+error);
            std::filesystem::rename(staging,context.artifact_root()/(std::to_string(i)+".mat"));
        }
    }
};
void finish(AssetManager& manager,uint64_t token=0) {
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(20);
    bool started=false;
    do {
        manager.pump_registry_maintenance(token);
        const auto& s=manager.registry_maintenance_status();
        started|=s.checking;
        check(s.committed_last_frame<=32,"main-thread commit budget");
        if(started && !s.checking && !s.saving) {manager.pump_registry_maintenance(token);return;}
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }while(std::chrono::steady_clock::now()<deadline);
    throw std::runtime_error("Registry verification did not finish");
}
uint64_t work(const diagnostics::Report& r,diagnostics::Work field) {
    uint64_t n=0;for(const auto& p:r.phases)n+=p.work[size_t(field)];return n;
}
void fast_and_changes() {
    Fixture f(64);AssetManager recovery;recovery.init(f.context);
    check(recovery.registry_maintenance_status().recovery,"missing index recovery");
    check(recovery.registry_maintenance_status().verification.identity_parsed==64,"single Artifact discovery pass");
    const auto registry=f.context.artifact_registry_path();const auto bytes=read(registry);const auto stamp=std::filesystem::last_write_time(registry);
    AssetManager manager;manager.init(f.context);const auto& status=manager.registry_maintenance_status();
    check(status.fast_start && !status.recovery,"valid Registry fast startup");
    check(work(manager.last_registry_diagnostics(),diagnostics::Work::FileOpenAttempts)==1 &&
        work(manager.last_registry_diagnostics(),diagnostics::Work::IdentityRequests)==0 &&
        work(manager.last_registry_diagnostics(),diagnostics::Work::FileWriteOpenAttempts)==0,"fast startup reads only Registry, no identity parsing/save");
    const auto generation=manager.asset_registry().generation(),artifact_generation=manager.artifact_registry_generation();
    manager.set_registry_operation_token(42);manager.mark_first_interactive_frame();
    // Demand load remains usable while verification owns a private snapshot.
    manager.pump_registry_maintenance(42);
    check(manager.material_asset(f.source_id)->handle.uuid==f.source_id,"request while checking");
    finish(manager,42);
    check(manager.registry_maintenance_status().verification.identity_parsed==0 &&
        manager.registry_maintenance_status().verification.source_parsed==0,"unchanged check reparsed identities");
    check(read(registry)==bytes && std::filesystem::last_write_time(registry)==stamp,"unchanged check rewrote Registry");
    check(manager.asset_registry().generation()==generation && manager.artifact_registry_generation()==artifact_generation,"unchanged generation churn");
    manager.request_registry_verification();
    for(int frame=0;frame<3;++frame)manager.pump_registry_maintenance(42);
    ::MaterialAsset edited;check(MaterialAssetSerializer::load(f.source,edited),"load mutation fixture");edited.name="Newer command value";
    check(MaterialAssetSerializer::save(edited,f.source) && manager.apply_project_asset_created_or_modified(f.source),"mutation while verifying");
    finish(manager,42);
    check(manager.material_asset(f.source_id)->name==edited.name && manager.asset_registry().generation()>generation,"stale verification overwrote command generation");
    const auto moved=f.context.assets_root/"Moved.mat";std::filesystem::rename(f.source,moved);
    ::MaterialAsset added;added.handle.uuid=generate_asset_uuid();added.name="New";
    check(MaterialAssetSerializer::save(added,f.context.assets_root/"New.mat"),"new source");
    std::filesystem::remove(f.context.artifact_root()/"0.mat");
    assets::MaterialAsset invalid_request;std::string request_error;
    check(!ModelArtifactReader::read(f.context.artifact_root()/"0.mat",invalid_request,&request_error),"cached identity incorrectly proved deleted file valid");
    manager.request_registry_verification();finish(manager,42);
    check(manager.asset_registry().find_by_uuid(f.source_id)->relative_path=="Moved.mat","external move retains UUID");
    check(manager.asset_registry().contains_uuid(added.handle.uuid),"external add");
    check(manager.artifact_registry().find_by_uuid(f.artifact_id)->missing,"external Artifact delete retains missing identity");
    std::filesystem::remove(moved);manager.request_registry_verification();finish(manager,42);
    check(!manager.asset_registry().contains_uuid(f.source_id),"external source delete");
    std::cout<<"FAST_INDEX sources=1 artifacts=64 identity_parse=0 no_rewrite=1 load_ms="<<status.load_ms<<'\n';
}
void recovery_atomic_and_audit() {
    Fixture f;AssetManager initial;initial.init(f.context);
    const auto path=f.context.artifact_registry_path();const auto original=read(path);
    auto json=nlohmann::json::parse(original);json["version"]=1;json.erase("startup_index");write(path,json.dump());
    {AssetManager legacy;legacy.init(f.context);check(legacy.registry_maintenance_status().recovery,"v1 migration");}
    {AssetManager upgraded;upgraded.init(f.context);check(upgraded.registry_maintenance_status().fast_start,"upgraded index");}
    write(path,"{broken");{AssetManager broken;broken.init(f.context);check(broken.registry_maintenance_status().recovery,"corrupt Registry recovery");}
    PersistentArtifactRegistry registry;std::string error;check(registry.load(path,&error),error);
    const auto good=read(path);int publication_checks=0;
    check(!registry.save(path,&error,[&]{return ++publication_checks<2;}),"cancel immediately before atomic publish");
    check(read(path)==good,"cancel destroyed previous valid Registry");
    const auto writes=std::filesystem::perms::owner_write|std::filesystem::perms::group_write|std::filesystem::perms::others_write;
    std::filesystem::permissions(path,writes,std::filesystem::perm_options::remove);
    check(!registry.save(path,&error) && read(path)==good,"readonly save preserves previous valid Registry");
    std::filesystem::permissions(path,writes,std::filesystem::perm_options::add);
    // Same-size/time corruption: periodic bounded audit parses cached identities.
    const auto old_time=std::filesystem::last_write_time(f.source);auto damaged=read(f.source);damaged[0]='!';write(f.source,damaged);std::filesystem::last_write_time(f.source,old_time);
    auto control=std::make_shared<RegistryVerificationControl>();control->audit_limit=32;RegistryVerificationReport report;
    check(registry.verify_index(f.context,false,false,control,report),"audit");
    check(!report.issues.empty() && registry.indexed_sources().find_by_uuid(f.source_id) && !report.source_content_changes.empty(),"same stamp corruption not found or UUID lost");
    check(read(f.source)==damaged,"corrupt user file overwritten");
    // An incomplete Artifact and leftover temp are not treated as successful imports.
    write(f.context.artifact_root()/"0.mat","broken");write(f.context.artifact_root()/"partial.tmp","interrupted");
    report={};check(registry.verify_index(f.context,false,false,control,report),"interrupted import check");
    check(registry.indexed_artifacts().find_by_uuid(f.artifact_id)->missing && std::filesystem::exists(f.context.artifact_root()/"partial.tmp"),"interrupted import safety");
    json=nlohmann::json::parse(good);json["startup_index"]["files"][0]["key"]="s/..\\outside.mat";write(path,json.dump());
    PersistentArtifactRegistry invalid;check(!invalid.load(path,&error),"Windows traversal accepted");
}
void recent_material_failure_identity() {
    using State=MaterialResourceState;
    Fixture f;AssetManager manager;manager.init(f.context);manager.mark_first_interactive_frame();
    ::MaterialAsset material;material.handle.uuid=generate_asset_uuid();material.name="Recent material";
    const auto original=f.context.assets_root/"Recent.mat",moved=f.context.assets_root/core::path_from_utf8("移动 Recent.mat");
    std::string error;
    check(MaterialAssetSerializer::save(material,original,&error)&&manager.apply_project_asset_created_or_modified(original,&error),"register recent material");
    check(!manager.persistent_artifact_registry().indexed_sources().contains_uuid(material.handle.uuid),"fixture must precede persistent publication");
    std::filesystem::rename(original,moved);check(manager.apply_project_asset_moved(original,moved,&error),"move live material");
    write(moved,"{ damaged recent material");
    // No file event for the damage: a real worker must detect it using its
    // immutable live-identity snapshot, without touching the live Registry.
    check(manager.request_registry_verification(),"request recent source check");finish(manager);
    check(manager.asset_registry().contains_uuid(material.handle.uuid)&&manager.material_status(material.handle.uuid).state==State::ParseFailed&&
        manager.material_status(material.handle.uuid).last_good_available,"worker lost live identity/last good material");
    check(manager.asset_registry().find_by_uuid(material.handle.uuid)->relative_path==moved.filename(),"worker restored old material path");
    manager.reload_material_assets();
    check(manager.material_status(material.handle.uuid).state==State::ParseFailed&&read(moved)=="{ damaged recent material","Refresh erased error or overwrote damaged source");
    check(manager.material_asset(material.handle.uuid)&&manager.material_asset(material.handle.uuid)->handle==material.handle,"last good material not usable");
    check(MaterialAssetSerializer::save(material,moved,&error)&&manager.apply_project_asset_created_or_modified(moved,&error),"repair same UUID");
    check(manager.material_status(material.handle.uuid).state==State::Resolved,"repair did not clear parse failure");
    check(manager.persistent_artifact_registry().indexed_sources().contains_uuid(material.handle.uuid),"stale disk identity fixture");
    std::filesystem::remove(moved);check(manager.apply_project_asset_deleted(moved),"delete current live material identity");
    write(moved,"{ unknown replacement after delete");manager.request_registry_verification();finish(manager);
    check(!manager.asset_registry().contains_uuid(material.handle.uuid)&&!manager.asset_registry().find_by_path(moved.filename()),"stale disk index resurrected deleted identity for an invalid replacement");
    std::filesystem::remove(moved);manager.reload_material_assets();
    check(!manager.asset_registry().contains_uuid(material.handle.uuid)&&manager.material_status(material.handle.uuid).state==State::MaterialMissing,"known identity incorrectly preserved a truly deleted source");
    const auto unknown=f.context.assets_root/"NeverValid.mat";write(unknown,"{ damaged unknown material");manager.reload_material_assets();
    check(!manager.asset_registry().find_by_path(unknown.filename()),"invented an identity for never-valid material");
    std::cout<<"Recent material: live/moved identity survives worker and explicit Refresh failure, last good retained, repair/delete/unknown safety passed\n";
}
void cancellation_sidecars_and_player() {
    Fixture a(128),b;AssetManager manager;manager.init(a.context);manager.mark_first_interactive_frame();
    // Worker must not generate .meta. Only a token-checked main-thread slice may.
    const auto pending=a.context.assets_root/core::path_from_utf8("新建.cs");write(pending,"class NewScript {} ");
    // Advance the bounded baseline-copy phase so a real worker, not just a
    // queued request, is cancelled. It cannot create metadata on its own.
    for(size_t frame=0;frame<(manager.asset_registry().size()+manager.artifact_registry().size())/32+1;++frame)manager.pump_registry_maintenance();
    manager.cancel_registry_maintenance();manager.cleanup();
    check(!std::filesystem::exists(meta(pending)),"cancelled worker wrote sidecar");
    manager.init(b.context);manager.set_registry_operation_token(800);manager.mark_first_interactive_frame();finish(manager,800);
    check(!manager.asset_registry().contains_uuid(a.source_id) && manager.asset_registry().contains_uuid(b.source_id),"old Project publication leaked");
    const auto script=b.context.assets_root/"New.cs";write(script,"class New {} ");manager.request_registry_verification();finish(manager,800);
    check(std::filesystem::exists(meta(script)) && manager.asset_registry().find_by_path("New.cs"),"main-thread missing metadata resolution");
    const auto original_uuid=manager.asset_registry().find_by_path("New.cs")->handle.uuid;
    std::filesystem::remove(meta(script));manager.request_registry_verification();finish(manager,800);
    check(manager.asset_registry().find_by_path("New.cs")->handle.uuid==original_uuid && std::filesystem::exists(meta(script)),"lost sidecar changed stable UUID");
    std::vector<std::filesystem::path> scripts;
    for(int i=0;i<9;++i){auto p=b.context.assets_root/("Budget"+std::to_string(i)+".cs");write(p,"class Budget {} ");scripts.push_back(p);}
    manager.request_registry_verification();bool checking=false;
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
    size_t previous=0;
    do {
        manager.pump_registry_maintenance(800);size_t present=0;for(const auto& p:scripts)present+=std::filesystem::exists(meta(p));
        check(present-previous<=4,"metadata publication exceeded four per frame");previous=present;
        checking|=manager.registry_maintenance_status().checking;
        if(checking && !manager.registry_maintenance_status().checking && !manager.registry_maintenance_status().saving)break;
        check(std::chrono::steady_clock::now()<deadline,"metadata budget did not converge");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }while(true);
    check(previous==9,"metadata budget starved files");
    const auto assembly=b.context.library_root/"ScriptAssemblies/ProjectScripts.dll";
    std::filesystem::create_directories(assembly.parent_path());write(assembly,"fixture assembly identity only");
    check(manager.apply_script_compilation_completed(b.context.project_uuid,1,assembly),"register session assembly");
    manager.request_registry_verification();finish(manager,800);
    check(manager.artifact_registry().contains_uuid("script-assembly:"+b.context.project_uuid),"Artifact verification removed compiler-owned Library row");
    const auto registry_bytes=read(b.context.artifact_registry_path());
    auto readonly=b.context;readonly.runtime_read_only=true;
    readonly.packaged_artifact_root=b.context.artifact_root();
    readonly.logs_root=b.context.project_root.parent_path()/(b.context.project_uuid+"-PlayerLogs");
    readonly.temp_root=b.context.project_root.parent_path()/(b.context.project_uuid+"-PlayerTemp");
    RuntimeAssetRegistrySnapshot snapshot;snapshot.project_uuid=readonly.project_uuid;
    snapshot.assets=manager.asset_registry();snapshot.artifacts=manager.artifact_registry();snapshot.dependencies=manager.persistent_artifact_registry();
    AssetManager player;std::string error;check(player.install_runtime_registry_snapshot(readonly,std::move(snapshot),&error),error);
    const auto player_source=b.context.assets_root/"PlayerOnly.cs";write(player_source,"no metadata");
    player.initialize_asset_registry();player.initialize_artifact_registry();player.mark_first_interactive_frame();
    check(!player.request_registry_verification(true),"Player accepted repair");player.pump_registry_maintenance();player.reload_material_assets(true);
    check(!player.apply_project_asset_created_or_modified(player_source) && !std::filesystem::exists(meta(player_source)) &&
        read(b.context.artifact_registry_path())==registry_bytes,"Player wrote project files");
}
void measure() {
    Fixture f(512);std::string error;
    Scene empty;empty.set_project_context(f.context);check(empty.save_to_file(f.context.assets_root/"Empty.scene"),"benchmark empty Scene");
    write(f.context.project_root/"Measure.project",nlohmann::json{{"format_version",1},{"engine_version",build::EngineVersion},
        {"project_name","Registry Startup Measurement"},{"project_uuid",f.context.project_uuid},{"assets_directory","assets"},
        {"library_directory","Library"},{"logs_directory","logs"},{"temp_directory","Temp"},{"project_settings_directory","ProjectSettings"}}.dump(2));
    AssetManager seed;seed.init(f.context);
    write(f.context.project_root/"after-registry.json",read(f.context.artifact_registry_path()));
    auto v1=nlohmann::json::parse(read(f.context.artifact_registry_path()));v1["version"]=1;v1.erase("startup_index");
    write(f.context.project_root/"before-registry.json",v1.dump(2));
    write(f.context.artifact_registry_path(),v1.dump(2));
    diagnostics::Session before(true);before.phase(diagnostics::Phase::Scan);
    const auto scan=scan_artifact_registry(f.context.artifact_root());
    before.phase(diagnostics::Phase::Load);PersistentArtifactRegistry legacy;check(legacy.load(f.context.artifact_registry_path(),&error),error);
    before.phase(diagnostics::Phase::Repair);check(legacy.repair_from_disk(f.context.assets_root,f.context.artifact_root(),&error,std::filesystem::last_write_time(f.context.artifact_registry_path())),error);
    before.phase(diagnostics::Phase::Save);check(legacy.save(f.context.artifact_registry_path(),&error),error);
    const auto baseline=before.finish();
    write(f.context.artifact_registry_path(),read(f.context.project_root/"after-registry.json"));
    AssetManager after;after.init(f.context);after.mark_first_interactive_frame();finish(after);
    const auto& s=after.registry_maintenance_status();
    std::cout<<"REGISTRY_MEASURE fixture="<<core::path_to_utf8(f.context.project_root)<<" artifacts="<<scan.registered_asset_count<<'\n';
    for(size_t i=0;i<diagnostics::phase_names.size();++i)std::cout<<"BEFORE "<<diagnostics::phase_names[i]<<" ms="<<baseline.phases[i].milliseconds<<"\n";
    std::cout<<"BEFORE identity_requests="<<work(baseline,diagnostics::Work::IdentityRequests)<<" opens="<<work(baseline,diagnostics::Work::FileOpenAttempts)<<" writes="<<work(baseline,diagnostics::Work::FileWriteOpenAttempts)<<'\n';
    std::cout<<"AFTER load_ms="<<s.load_ms<<" startup_opens="<<work(after.last_registry_diagnostics(),diagnostics::Work::FileOpenAttempts)
        <<" checked="<<s.verification.checked<<" parsed="<<s.parsed<<" identities="<<s.verification.identity_parsed<<" dependencies="<<s.verification.dependencies_rebuilt
        <<" snapshot_copy_ms="<<s.snapshot_copy_ms<<" scan_ms="<<s.verification.phases.phases[size_t(diagnostics::Phase::Scan)].milliseconds
        <<" repair_ms="<<s.verification.phases.phases[size_t(diagnostics::Phase::Repair)].milliseconds<<"\n";
    std::cout<<"Interactive frame not measured by headless fixture; OS cold cache not controlled\n";
}
}
int main() try {
#ifdef _MSC_VER
    _set_error_mode(_OUT_TO_STDERR);_set_abort_behavior(0,_WRITE_ABORT_MSG|_CALL_REPORTFAULT);
    _CrtSetReportHook(+[](int type,char* message,int*)->int {if(type==_CRT_ERROR || type==_CRT_ASSERT){std::cerr<<message;std::_Exit(3);}return 0;});
#endif
    Log::init(std::filesystem::temp_directory_path()/"SenTwinRegistryStartupLogs");
    fast_and_changes();recovery_atomic_and_audit();recent_material_failure_identity();cancellation_sidecars_and_player();measure();
    Log::shutdown();return 0;
} catch(const std::exception& e){std::cerr<<e.what()<<'\n';Log::shutdown();return 1;}
