#include "editor/MaterialAssetCreationService.h"
#include "editor/MaterialAssetEditCoordinator.h"
#include "assets/registry/AssetRegistryScanner.h"
#include "core/Utf8Path.h"
#include "assets/AssetUuid.h"
#include <fstream>
#include <iostream>
#include <limits>
#include <nlohmann/json.hpp>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

namespace fs=std::filesystem;
namespace {
void require(bool value,const char* message) { if(!value)throw std::runtime_error(message); }
std::string bytes(const fs::path& path) {
    std::ifstream file(path,std::ios::binary);return {std::istreambuf_iterator<char>(file),{}};
}
struct Fixture {
    fs::path root=fs::temp_directory_path()/ ("SenTwinMaterialWorkflow-"+generate_asset_uuid());
    sentwin::core::ProjectContext project=sentwin::core::ProjectContext::legacy_development(root,"Material Tests","material-tests");
    Fixture(){fs::create_directories(project.assets_root);}
    ~Fixture(){std::error_code ec;fs::remove_all(root,ec);}
};
void verified_history(const Fixture& f) {
    using namespace sentwin::editor;
    using namespace MaterialAssetSerializer;
    ::MaterialAsset value;value.handle.uuid="conditional-history";value.name="Guarded";
    const auto path=f.project.assets_root/"Guarded.mat";
    require(save_atomic(value,path).success(),"guarded fixture file");
    MaterialAssetEditCoordinator edits;
    std::string anchor,error;
    require(load_edit_source(path,value,anchor,&error)&&edits.remember_source(value.handle.uuid,anchor),"validated exact edit baseline");
    const auto save=[&](bool,std::string& diagnostic){
        std::string updated="must remain unchanged on failure";
        const auto result=save_edit_source(value,path,*edits.source_version(value.handle.uuid),edits.source_version_limit(value.handle.uuid),updated);
        diagnostic=result.diagnostic;
        if(result.success()) {
            edits.note_saved_value(value);
            if(updated!=*edits.source_version(value.handle.uuid))require(edits.remember_source(value.handle.uuid,updated),"remember saved bytes");
        }
        else {
            require(updated=="must remain unchanged on failure","failed guarded save moved anchor");
            if(result.status==SaveStatus::ExternalConflict)edits.source_conflict(value.handle.uuid,diagnostic);
        }
        return result.success();
    };
    AssetInspectorMaterialEdit edit;edit.value=value;edit.value.material.roughness=.2f;edit.changed=edit.commit=true;
    edit.activated_control=edit.changed_control=edit.commit_control=4;
    require(edits.apply(edit,value,save,error)&&bytes(path)!=anchor,"first guarded write");
    const auto persisted=bytes(path);const auto original_time=fs::last_write_time(path);
    const auto replay=[&](MaterialHistoryAction action){
        AssetInspectorMaterialEdit e;e.value=value;e.history_revision=edits.history(value.handle.uuid).revision;e.history_action=action;
        return edits.apply(e,value,save,error);
    };
    const auto perms=fs::status(path).permissions();fs::permissions(path,fs::perms::owner_read);
    const bool undo=replay(MaterialHistoryAction::Undo);
    fs::permissions(path,perms);
    require(!undo&&value.material.roughness==.5f&&bytes(path)==persisted&&edits.find(value.handle.uuid),"failed Undo must keep draft/cursor and disk bytes");
    require(replay(MaterialHistoryAction::Redo)&&value.material.roughness==.2f&&!edits.find(value.handle.uuid)&&bytes(path)==persisted&&
        fs::last_write_time(path)==original_time,"return to last saved value must not write");
    require(replay(MaterialHistoryAction::Undo)&&value.material.roughness==.5f&&load(path,value)&&value.material.roughness==.5f,"undo writes restored value and UUID");
    const auto same_stamp=fs::last_write_time(path);auto external_bytes=bytes(path);
    const auto position=external_bytes.find("\"roughness\": 0.5");require(position!=std::string::npos,"known external fixture bytes");
    external_bytes[position+std::string_view("\"roughness\": 0.").size()]='9';
    {std::ofstream out(path,std::ios::binary|std::ios::trunc);out<<external_bytes;}
    fs::last_write_time(path,same_stamp);
    std::string updated;require(save_edit_source(value,path,*edits.source_version(value.handle.uuid),kEditSourceLimit,updated).status==SaveStatus::ExternalConflict&&
        bytes(path)==external_bytes,"same-size/time external edit must not be overwritten, even on no-op path");
    auto missing=path;missing+=".missing";
    require(save_edit_source(value,missing,*edits.source_version(value.handle.uuid),kEditSourceLimit,updated).status==SaveStatus::ExternalConflict&&
        !fs::exists(missing),"guarded save must not create missing asset");
    require(load_edit_source(path,value,anchor)&&value.material.roughness==.9f,"external fixture retained author value");
    auto different=value;different.handle.uuid="different-identity";
    require(save_edit_source(different,path,anchor,kEditSourceLimit,updated).status==SaveStatus::ExternalConflict&&bytes(path)==external_bytes,
        "guarded save must reject a different UUID at same path");
    require(!replay(MaterialHistoryAction::Redo)&&edits.find(value.handle.uuid)->source_conflict&&
        !edits.history(value.handle.uuid).redo&&bytes(path)==external_bytes,"observed external edit freezes the confirmed replay draft");
    AssetInspectorMaterialEdit retry;retry.value=value;retry.commit=retry.explicit_save=true;
    require(!edits.apply(retry,value,save,error)&&bytes(path)==external_bytes,"retry must not overwrite a frozen conflict");
    require(edits.has_pending()&&edits.find(value.handle.uuid)->value.material.roughness==.2f,"keeping conflict preserves the draft, not the externally displayed value");
    const auto old_scope=edits.history(value.handle.uuid).revision;
    ::MaterialAsset external;
    require(load_edit_source(path,external,anchor)&&edits.reload_source(external.handle.uuid,anchor),"explicit reload must install same-UUID disk baseline");
    value=external;
    require(bytes(path)==external_bytes&&!edits.has_pending()&&!edits.history(value.handle.uuid).undo&&!edits.history(value.handle.uuid).redo,
        "explicit reload wrote disk or retained old history");
    AssetInspectorMaterialEdit stale=retry;stale.value=external;stale.history_revision=old_scope;stale.history_action=MaterialHistoryAction::Undo;
    require(!edits.apply(stale,value,save,error),"old history replay survived explicit reload");

    fs::permissions(path,fs::perms::owner_read);
    edit.value=value;edit.value.material.roughness=.4f;
    const bool first_failed=!edits.apply(edit,value,save,error);
    const auto earlier=value;
    edit.value=value;edit.value.material.roughness=.7f;
    const bool second_failed=!edits.apply(edit,value,save,error);
    fs::permissions(path,perms);
    require(first_failed&&second_failed&&edits.has_pending()&&bytes(path)==external_bytes,"two failed saves must keep the disk baseline");
    auto expired_deactivation=edit;expired_deactivation.changed=false;expired_deactivation.activated_control=0;
    require(edits.apply(expired_deactivation,value,save,error)&&edits.has_pending()&&bytes(path)==external_bytes,
        "old control deactivation implicitly retried a failed save");
    retry.value=earlier;
    require(edits.apply(retry,value,save,error)&&value.material.roughness==.7f&&!edits.has_pending(),"retry wrote an older intent instead of the current confirmed value");
    require(replay(MaterialHistoryAction::Undo)&&value.material.roughness==.4f,"retry added a duplicate history record");
    require(replay(MaterialHistoryAction::Undo)&&value.material.roughness==.9f&&!edits.history(value.handle.uuid).undo,"one undo per gesture after reload");
    require(replay(MaterialHistoryAction::Redo)&&replay(MaterialHistoryAction::Redo)&&value.material.roughness==.7f,"rapid redo must publish newest value");
    const auto saved=bytes(path);
    AssetInspectorMaterialEdit before_delete;before_delete.value=value;before_delete.history_action=MaterialHistoryAction::Undo;
    before_delete.history_revision=edits.history(value.handle.uuid).revision;
    fs::remove(path);edits.source_conflict(value.handle.uuid,"observed delete");edits.forget_history(value.handle.uuid);
    {std::ofstream out(path,std::ios::binary);out<<saved;} // identical UUID and bytes, but a new observed incarnation
    require(edits.remember_source(value.handle.uuid,saved)&&!edits.apply(before_delete,value,save,error)&&bytes(path)==saved,
        "delete/recreate inherited old history even with identical source bytes");
    edits.clear();
    require(edits.remember_source(value.handle.uuid,saved)&&!edits.apply(before_delete,value,save,error),"reopened project accepted old history intent");
}
}
int main() {
    using namespace sentwin::editor;
    using namespace sentwin::assets;
    using namespace MaterialAssetSerializer;
    try {
        Fixture f;
        const auto directory=f.project.assets_root/sentwin::core::path_from_utf8("中文 文件夹");
        fs::create_directories(directory);
        std::atomic_bool cancelled{true};
        auto result=create_material_asset_file(f.project,directory,&cancelled);
        require(result.status==MaterialCreationStatus::Cancelled && scan_asset_registry(f.project.assets_root).registry.size()==0,
            "Cancellation published a file/Registry identity");
        result=create_material_asset_file(f.project,f.root);
        require(result.status==MaterialCreationStatus::InvalidDirectory && scan_asset_registry(f.project.assets_root).registry.size()==0,
            "Out-of-Assets creation must fail without registration");
        auto readonly=f.project;readonly.runtime_read_only=true;
        require(!create_material_asset_file(readonly,directory).success(),"Read-only Project created an asset");
        auto first=create_material_asset_file(f.project,directory);
        require(first.success() && first.asset && first.path.filename()=="Material.mat" && first.asset->name=="Material",
            "Material default path/name creation failed");
        auto second=create_material_asset_file(f.project,directory);
        require(second.success() && second.path.filename()=="Material 1.mat" && first.asset->handle.uuid!=second.asset->handle.uuid,
            "Name collision overwrote a Material or reused identity");
        auto sidecar=directory/"Material 2.mat.meta";
        {std::ofstream file(sidecar);file<<"existing metadata";}
        auto third=create_material_asset_file(f.project,directory);
        require(third.success() && third.path.filename()=="Material 3.mat" && bytes(sidecar)=="existing metadata",
            "Name allocation overwrote a sidecar-only collision");
        auto first_meta=first.path;first_meta+=".meta";
        require(!fs::exists(first_meta),"Independent .mat invented a second UUID sidecar");
        auto registry=scan_asset_registry(f.project.assets_root);
        require(!registry.has_issues() && registry.registry.size()==3 && registry.registry.find_by_uuid(first.asset->handle.uuid),
            "Verified file did not register by its JSON UUID");
        ::MaterialAsset loaded;
        require(load(first.path,loaded) && loaded.material.base_color==glm::vec3(1) && loaded.material.roughness==.5f &&
            loaded.material.metallic==0 && loaded.material.texture_slot.empty(),"Shader-compatible default did not roundtrip");
        const auto id=loaded.handle.uuid;
        loaded.name="中文 材质";loaded.material.base_color={.3f,.5f,.7f};loaded.material.roughness=.25f;
        loaded.material.texture_slot="保留 槽";
        require(save_atomic(loaded,first.path).success(),"UTF-8 Material replacement failed");
        const auto valid_bytes=bytes(first.path);
        require(valid_bytes.find(loaded.name)!=std::string::npos && load(first.path,*first.asset) && same_content(loaded,*first.asset),
            "UTF-8 bytes/content/UUID were not preserved");
        auto rich=loaded;rich.opacity=.35f;rich.alpha_mode=AlphaMode::Mask;rich.alpha_cutoff=.4f;rich.double_sided=true;
        rich.emissive_color={1,.25f,.125f};rich.emissive_intensity=8;
        rich.normal_scale=2.25f;rich.occlusion_strength=.4f;
        for(auto semantic:{MaterialTextureSemantic::BaseColor,MaterialTextureSemantic::Normal,MaterialTextureSemantic::MetallicRoughness,
            MaterialTextureSemantic::Occlusion,MaterialTextureSemantic::Emissive}) {
            MaterialTextureBinding binding;binding.semantic=semantic;binding.texture_ref.uuid="texture-uuid";
            binding.texcoord_set=1;binding.uv_transform[0][1]=.3f;binding.uv_transform[2][0]=.7f;rich.textures.push_back(binding);
        }
        const auto rich_path=directory/"Rich.mat";::MaterialAsset rich_loaded;
        require(save_atomic(rich,rich_path).success()&&load(rich_path,rich_loaded)&&same_content(rich,rich_loaded),"v2 texture/UV/alpha roundtrip failed");
        const auto rich_json=nlohmann::json::parse(bytes(rich_path));
        const auto surface=material_surface_data(rich_loaded);
        require(rich_json["format_version"]==4&&surface.emissive==glm::vec3(8,2,1)&&surface.normal_scale==2.25f&&surface.occlusion_strength==.4f,
            "v4 surface factors lost during roundtrip");
        auto legacy3=rich_json;legacy3["format_version"]=3;legacy3["material"].erase("normal_scale");legacy3["material"].erase("occlusion_strength");
        {std::ofstream f(rich_path);f<<legacy3.dump();}::MaterialAsset old3;
        require(load(rich_path,old3)&&old3.handle==rich.handle&&old3.normal_scale==1&&old3.occlusion_strength==1&&old3.emissive_intensity==8,
            "v3 material must preserve appearance and UUID");
        auto bad_strength=rich;bad_strength.normal_scale=-1;require(!validate(bad_strength),"Negative Normal Strength accepted");
        bad_strength=rich;bad_strength.occlusion_strength=1.1f;require(!validate(bad_strength),"Out-of-range AO Strength accepted");
        bad_strength=rich;bad_strength.normal_scale=std::numeric_limits<float>::infinity();require(!validate(bad_strength),"Infinite Normal Strength accepted");
        for(float invalid:{-1.f,std::numeric_limits<float>::infinity(),65505.f}) {
            auto bad=rich;bad.emissive_intensity=invalid;const auto old=bytes(rich_path);
            require(!save_atomic(bad,rich_path).success()&&old==bytes(rich_path),"Invalid emissive overwrote valid material");
        }
        auto legacy2=rich_json;legacy2["format_version"]=2;legacy2["material"].erase("emissive_color");legacy2["material"].erase("emissive_intensity");
        {std::ofstream f(rich_path);f<<legacy2.dump();}::MaterialAsset old2;
        require(load(rich_path,old2)&&old2.handle==rich.handle&&material_surface_data(old2).emissive==glm::vec3(1),"v2 map emission compatibility failed");
        for(int bad=0;bad<4;++bad){auto invalid=rich_json;
            if(bad==0)invalid["material"]["alpha_mode"]=1.5;
            if(bad==1)invalid["material"]["textures"][0]["semantic"]=uint64_t{4294967296};
            if(bad==2)invalid["material"]["textures"][0]["uv_set"]=-1;
            if(bad==3)invalid["format_version"]=uint64_t{4294967298};
            {std::ofstream file(rich_path,std::ios::binary);file<<invalid.dump();}
            require(!load(rich_path,rich_loaded)&&same_content(rich,rich_loaded),"invalid v2 enum/version accepted or output modified");
        }
        fs::remove(rich_path);
        require(save_atomic(loaded,first.path,SaveMode::CreateNew).status==SaveStatus::AlreadyExists && bytes(first.path)==valid_bytes,
            "CreateNew must not overwrite an existing valid Material");
        for(int bad=0;bad<5;++bad) {
            auto invalid=loaded;
            if(bad==0)invalid.material.roughness=std::numeric_limits<float>::infinity();
            if(bad==1)invalid.material.base_color.x=std::numeric_limits<float>::quiet_NaN();
            if(bad==2)invalid.material.metallic=-1;
            if(bad==3)invalid.name.clear();
            if(bad==4)invalid.name=std::string(1,static_cast<char>(0xff));
            require(save_atomic(invalid,first.path).status==SaveStatus::InvalidData && bytes(first.path)==valid_bytes,
                "Invalid Material damaged the previously valid file");
        }
        const auto denied=directory/"Read Only";fs::create_directory(denied);
        const auto permissions=fs::status(denied).permissions();
        fs::permissions(denied,fs::perms::owner_read|fs::perms::owner_exec);
        const auto denied_result=create_material_asset_file(f.project,denied);
        fs::permissions(denied,permissions);
        require(!denied_result.success() && denied_result.file_status==SaveStatus::ReadOnly && fs::is_empty(denied) &&
            scan_asset_registry(f.project.assets_root).registry.size()==3,
            "Read-only creation left a file, temporary file or Registry identity");
        const auto file_permissions=fs::status(first.path).permissions();
        fs::permissions(first.path,fs::perms::owner_read);
        auto pending=loaded;pending.material.metallic=.75f;
        const auto failed=save_atomic(pending,first.path);
        fs::permissions(first.path,file_permissions);
        require(failed.status==SaveStatus::ReadOnly && bytes(first.path)==valid_bytes && pending.material.metallic==.75f,
            "Save failure lost the pending value or changed the old valid file");
#ifdef _WIN32
        HANDLE locked=CreateFileW(first.path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
        require(locked!=INVALID_HANDLE_VALUE,"Cannot inject publication sharing failure");
        const auto publication=save_atomic(pending,first.path);
        CloseHandle(locked);
        require(publication.status==SaveStatus::PublishFailed && bytes(first.path)==valid_bytes,
            "Atomic publication failure damaged the old valid Material");
#else
        const auto blocked=directory/"blocked.mat";fs::create_directory(blocked);
        require(!save_atomic(pending,blocked).success() && fs::is_directory(blocked),"Invalid publication target was replaced");
#endif
        require(save_atomic(pending,first.path).success() && load(first.path,loaded) && same_content(pending,loaded),
            "Explicit retry did not save the retained pending value");
        const auto renamed=directory/sentwin::core::path_from_utf8("重命名 材质.mat");
        fs::rename(first.path,renamed);
        const auto moved_dir=f.project.assets_root/"Moved";fs::create_directory(moved_dir);
        const auto moved=moved_dir/renamed.filename();fs::rename(renamed,moved);
        require(load(moved,loaded) && loaded.handle.uuid==id && scan_asset_registry(f.project.assets_root).registry.find_by_uuid(id)->relative_path==
            moved.lexically_relative(f.project.assets_root),"Rename/move changed the UUID or path resolution");
        auto legacy=nlohmann::json::parse(bytes(moved));legacy["asset_type"]=kLegacyAssetType;
        legacy["format_version"]=1;
        legacy["material"]["base_color"]={.18f,.5f,2.f};
        for(const auto* field:{"opacity","alpha_mode","alpha_cutoff","double_sided","use_vertex_colors","textures"})legacy["material"].erase(field);
        const auto legacy_path=f.root/"Legacy.nmat";
        {std::ofstream file(legacy_path,std::ios::binary);file<<legacy.dump();}
        require(load(legacy_path,loaded) && loaded.handle.uuid==id && loaded.opacity==1 && loaded.alpha_mode==AlphaMode::Opaque && loaded.textures.empty(),"Legacy tag/extension/v1 compatibility failed");
        require(loaded.material.base_color==glm::vec3(.18f,.5f,2.f),"Legacy linear RGB was decoded or clamped on load");
        const auto color_roundtrip=f.root/"Linear.mat";
        require(save_atomic(loaded,color_roundtrip).success() && load(color_roundtrip,loaded) &&
            loaded.material.base_color==glm::vec3(.18f,.5f,2.f) && loaded.handle.uuid==id,
            "v1 to v2 save changed linear color or UUID");
        legacy["format_version"]=999;
        {std::ofstream file(legacy_path,std::ios::binary);file<<legacy.dump();}
        require(!load(legacy_path,loaded),"Unknown format version accepted");
        legacy["format_version"]=1;legacy["material"]["roughness"]="invalid";
        {std::ofstream file(legacy_path,std::ios::binary);file<<legacy.dump();}
        require(!load(legacy_path,loaded),"Invalid old-format field accepted");
        for(const auto& entry:fs::recursive_directory_iterator(f.root))
            require(entry.path().extension()!=".tmp","Save/create failure left a temporary file");
        sentwin::assets::MaterialAsset imported;imported.handle.uuid="imported-source";imported.name="Imported";
        imported.base_color={.2f,.3f,.4f,.6f};imported.alpha_mode=AlphaMode::Mask;imported.double_sided=true;
        ::MaterialAsset copy;std::string copy_error;
        require(make_editable_material_copy(imported,copy,&copy_error),"Representable source copy rejected");
        auto created_copy=create_material_asset_file(f.project,directory,nullptr,&copy);
        require(created_copy.success()&&created_copy.asset->handle.uuid!=imported.handle.uuid&&
            created_copy.asset->material.base_color==glm::vec3(imported.base_color)&&created_copy.asset->opacity==.6f&&
            created_copy.asset->alpha_mode==AlphaMode::Mask&&created_copy.asset->double_sided,"Explicit copy lost values or reused imported UUID");
        imported.normal_scale=.5f;imported.occlusion_strength=.25f;
        MaterialTextureBinding normal;normal.semantic=MaterialTextureSemantic::Normal;normal.texture_ref={"texture:normal"};normal.strength=.5f;
        imported.textures={normal};
        require(make_editable_material_copy(imported,copy,&copy_error)&&copy.normal_scale==.5f&&copy.occlusion_strength==.25f&&copy.textures[0].strength==1,
            "Editable copy lost imported strengths or applied Normal twice");
        MaterialTextureBinding bad_uv;bad_uv.texture_ref={"texture:source"};bad_uv.texcoord_set=2;imported.textures={bad_uv};
        require(!make_editable_material_copy(imported,copy,&copy_error),"Unrepresentable source UV silently lost");
        // Real save failure, draft switching/close guard data and recovery use
        // the original serializer, not a fake save result or second format.
        MaterialAssetEditCoordinator edits;auto current=*created_copy.asset;const auto committed=current;
        const auto old_file=bytes(created_copy.path);const auto old_permissions=fs::status(created_copy.path).permissions();
        fs::permissions(created_copy.path,fs::perms::owner_read);
        AssetInspectorMaterialEdit change;change.value=current;change.value.opacity=.25f;change.changed=true;
        change.changed_control=change.activated_control=change.commit_control=2;change.commit=true;
        const auto save=[&](bool,std::string& diagnostic){return MaterialAssetSerializer::save(current,created_copy.path,&diagnostic);};
        std::string save_error;
        require(!edits.apply(change,current,save,save_error)&&edits.pending_values().size()==1&&bytes(created_copy.path)==old_file,
            "Failed real save discarded draft or overwrote last valid disk data");
        require(!edits.cancel_active()&&edits.pending_values().front().opacity==.25f,"close/switch erased failed commit");
        fs::permissions(created_copy.path,old_permissions);
        fs::path recovery;std::string recovery_error;
        require(save_material_draft_recovery(f.project,edits.pending_values(),recovery,recovery_error),"forced close recovery failed");
        ::MaterialAsset recovered;
        require(load(recovery/"Material 0.mat",recovered)&&recovered.handle==current.handle&&recovered.opacity==.25f&&bytes(created_copy.path)==old_file,
            "Recovery changed UUID, source bytes, or format");
        change={};change.value=current;change.commit=true;change.explicit_save=true;
        require(edits.apply(change,current,save,save_error)&&edits.pending_values().empty()&&load(created_copy.path,recovered)&&recovered.opacity==.25f,
            "Explicit retry did not resolve failed draft");
        change.value=current;change.value.opacity=.75f;change.changed=true;change.explicit_save=false;
        change.activated_control=change.changed_control=change.commit_control=2;
        const auto failed_save=[](bool,std::string& diagnostic){diagnostic="file closed";return false;};
        require(!edits.apply(change,current,failed_save,save_error),"discard fixture");
        const auto discarded=edits.discard_pending();
        require(discarded.size()==1&&discarded.front().opacity==.25f&&edits.pending_values().empty(),"explicit discard did not restore committed baseline");
        verified_history(f);
        std::cout<<"Material files, failure drafts, explicit retry/discard and close recovery passed\n";
        return 0;
    } catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
}
