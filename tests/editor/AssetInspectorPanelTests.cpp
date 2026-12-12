#include "editor/AssetInspectorPanel.h"
#include "editor/preview/AssetPreviewService.h"
#include "editor/preview/ModelPreviewProvider.h"
#include "editor/EditorTheme.h"
#include "editor/EditorI18n.h"
#include "HierarchyTestTarget.h"
#include "scene/MeshRendererComponent.h"
#include "assets/MaterialAssetSerializer.h"
#include <imgui_internal.h>
#include <fstream>
#include <thread>
#include <atomic>

namespace {
using namespace sentwin::editor;
using namespace sentwin::editor::preview;
void check(bool value,const char* why){if(!value)throw std::runtime_error(why);}
class Provider final:public IAssetPreviewProvider {
    AssetPreviewType type_;
public:
    explicit Provider(AssetPreviewType type):type_(type){}
    std::atomic<unsigned> calls{0};std::atomic<bool> fail_fixture{true};
    AssetPreviewType preview_type()const noexcept override{return type_;}
    std::string_view provider_name()const noexcept override{return "Asset Inspector fixture";}
    AssetPreviewCpuResult prepare_cpu(const AssetPreviewRequest& r)override {
        ++calls;
        AssetPreviewCpuResult result;result.key=r.key;result.request_generation=r.request_generation;result.state=AssetPreviewState::ReadyForGpu;
        if(r.key.asset_uuid=="failed" && fail_fixture) {result.state=AssetPreviewState::Failed;result.error={AssetPreviewErrorType::DecodeFailed,"fixture preview failure",r.key.asset_uuid,{}};}
        if(type_==AssetPreviewType::Model) {auto data=std::make_shared<ModelPreviewPayload>();data->node_count=3;data->mesh_count=2;result.render_payload=data;}
        return result;
    }
};
void identity_and_sync_tests(){
    MaterialAsset material;material.handle.uuid="asset-material";material.name="Equipment";material.material.roughness=.25f;
    AssetPreviewKey key{"asset-project",material.handle.uuid,4,AssetPreviewType::Material,1,1,InspectorPreviewSettingsGeneration,7};
    AssetInspectorMaterialEdit edit{key,2,"Assets/设备.mat",material,true,false};
    const auto valid=[&](const auto& request,bool editable=true){return asset_material_edit_current(request,"asset-project",2,edit.path,&material,key,editable);};
    check(valid(edit),"current asset edit accepted");
    auto old=edit;old.project_token++;check(!valid(old),"old project session rejected");old=edit;old.identity.dependency_generation++;check(!valid(old),"old dependency generation rejected");
    old=edit;old.identity.artifact_generation++;check(!valid(old),"old Artifact generation rejected");old=edit;old.path="different.mat";check(!valid(old),"selection move rejects stale intent");
    old=edit;old.value.handle.uuid="other";check(!valid(old),"UUID cannot be replaced by asset property edit");check(!valid(edit,false),"Play/closing permission rejected");
    auto history=edit;history.history_action=MaterialHistoryAction::Undo;history.selection_token=45;
    history.identity.content_generation=0;history.identity.artifact_generation=0;
    const auto history_current=[&](const auto& intent,uint64_t selection=45,bool enabled=true){return asset_material_history_current(intent,"asset-project",2,selection,edit.path,&material,enabled);};
    check(history_current(history)&&!history_current(history,46)&&!history_current(history,45,false),"history scope uses selection and permission, not a preview result");
    history.project_token++;check(!history_current(history),"old Project history intent accepted");
    history=edit;history.history_action=MaterialHistoryAction::ReloadDisk;history.selection_token=45;
    check(history_current(history)&&!history_current(history,46),"reload confirmation from previous selection accepted");
    const auto root=std::filesystem::temp_directory_path()/("sentwin-asset-inspector-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(root);
    sentwin::tests::HierarchyTestTarget target;
    target.scene.set_project_context(sentwin::core::ProjectContext::legacy_development(root,"Asset Inspector fixture","asset-project"));
    const auto a=target.scene.create_game_object("uses asset").id(),b=target.scene.create_game_object("different asset").id();
    auto* first=target.scene.game_object(a)->add_component<MeshRendererComponent>();auto* other=target.scene.game_object(b)->add_component<MeshRendererComponent>();
    first->material_ref().handle.uuid=material.handle.uuid;other->material_ref().handle.uuid="other";other->material().roughness=.9f;
    EditorCommandStack stack;stack.set_scope({"asset-project","scene",1});target.revision_enabled=true;target.revision.initialize_clean();
    const auto revision=target.revision.current_state_id();
    const auto fallback=first->material().roughness;
    auto shared=std::make_shared<MaterialAsset>(material);
    synchronize_asset_material_display(target.scene,material,shared);
    check(first->material().roughness==fallback&&first->material_ref().asset->material.roughness==.25f&&first->material_ref().asset==shared,"UUID shared preview must not mutate persistent Scene fallback");
    shared->material.roughness=.6f;
    check(first->material_ref().asset->material.roughness==.6f,"Project cache cancellation must reach preview users without the old Scene selection");
    check(other->material().roughness==.9f&&stack.undo_count()==0&&target.revision.current_state_id()==revision,"asset update not a Scene Undo/Revision mutation");
    auto& manager=target.scene.asset_manager();auto cached=manager.register_material_asset(material);
    target.scene.publish_material_updates();const auto content=target.scene.content_generation();
    const auto publication=manager.material_content_generation(material.handle.uuid);
    auto temporary=material;temporary.material.metallic=.85f;
    check(manager.register_material_asset(temporary)==cached,"shared edit created a hidden Material allocation");
    target.scene.publish_material_updates();
    check(first->material_ref().asset==cached&&cached->material.metallic==.85f&&first->material().roughness==fallback,"shared publication changed persistent fallback");
    check(target.scene.content_generation()==content&&target.revision.current_state_id()==revision,"preview dirtied authoring or rebuilt Scene generation");
    manager.register_material_asset(material);target.scene.publish_material_updates();
    const auto restored_generation=manager.material_content_generation(material.handle.uuid);
    check(restored_generation>publication&&cached->material.metallic==material.material.metallic,"Cancel did not advance preview generation and restore shared value");
    manager.register_material_asset(material);
    check(manager.material_content_generation(material.handle.uuid)==restored_generation,"unchanged value advanced publication generation");
    const auto path=root/L"设备.mat";std::string error;MaterialAsset loaded;
    check(MaterialAssetSerializer::save(material,path,&error)&&MaterialAssetSerializer::load(path,loaded,&error)&&loaded.handle.uuid==material.handle.uuid&&loaded.material.roughness==.25f,"original asset serializer roundtrip");
    std::filesystem::remove(path);std::filesystem::remove(root);
}
void panel_tests(){
    auto registry=std::make_shared<AssetPreviewRegistry>();
    auto material_provider=std::make_shared<Provider>(AssetPreviewType::Material);
    registry->register_provider(sentwin::assets::AssetType::Material,material_provider);
    registry->register_provider(sentwin::assets::AssetType::Model,std::make_shared<Provider>(AssetPreviewType::Model));
    registry->register_provider(sentwin::assets::AssetType::Texture,std::make_shared<Provider>(AssetPreviewType::Texture));
    AssetPreviewServiceConfig config;config.material_debounce=std::chrono::milliseconds(0);
    auto demand_now=std::chrono::steady_clock::now();config.admission_clock=[&]{return demand_now;};
    AssetPreviewService service(registry,config);service.activate_project("asset-project",2);
    AssetInspectorPanel panel;AssetInspectorFrame frame;frame.project_uuid="asset-project";frame.project_token=2;frame.previews=&service;frame.editable=true;
    MaterialAsset material;material.name="Equipment";material.handle.uuid="material";frame.material=material;frame.path="Assets/equipment.mat";
    AssetPreviewRequest seed;seed.key={frame.project_uuid,"material",1,AssetPreviewType::Material,1,1,2};seed.asset_type=sentwin::assets::AssetType::Material;seed.project_lifecycle_operation_token=2;seed.request_generation=1;frame.preview_request=seed;
    unsigned resolved=0;frame.texture_resolver=[&](AssetPreviewHandle h){check(h.valid(),"only safe service handles resolved");++resolved;return uint64_t{77};};
    ImGui::CreateContext();auto& io=ImGui::GetIO();io.IniFilename=nullptr;io.DisplaySize={1000,2000};io.DeltaTime=1.f/60;
    io.BackendFlags|=ImGuiBackendFlags_RendererHasTextures;ImGui::GetPlatformIO().Renderer_TextureMaxWidth=4096;ImGui::GetPlatformIO().Renderer_TextureMaxHeight=4096;io.Fonts->AddFontDefault();EditorTheme::apply(1);i18n::set_locale(i18n::Locale::English);
    std::optional<AssetInspectorMaterialEdit> edit;std::string text;bool open_color_popup=false;
    float panel_width=700;
    const auto draw=[&]{ImGui::NewFrame();ImGui::SetNextWindowPos({0,0});ImGui::SetNextWindowSize({panel_width,1700});ImGui::Begin(i18n::window("Inspector"));
        if(open_color_popup){ImGui::PushID("Base Color");ImGui::OpenPopup("asset-color-fixture");ImGui::PopID();open_color_popup=false;}
        ImGui::LogToBuffer();
        edit=panel.draw(frame);text=GImGui->LogBuffer.c_str();ImGui::LogFinish();ImGui::End();ImGui::Render();};
    const auto mouse=[&](ImVec2 p,bool down){io.AddMousePosEvent(p.x,p.y);io.AddMouseButtonEvent(0,down);draw();};
    const auto locate=[&](const char* label,float x=50){const auto* window=ImGui::FindWindowByName(i18n::window("Inspector"));const auto id=ImHashStr(label,0,window->ID);
        for(float y=12;y<1500;y+=4){mouse({x,y},false);if(GImGui->HoveredId==id)return ImVec2{x,y};}throw std::runtime_error(std::string("asset control missing: ")+label);};
    const auto gpu_batch=[&]{check(service.wait_for_idle(std::chrono::seconds(2)),"CPU provider completes independently");service.begin_frame();service.pump_cpu_completions();return service.take_ready_for_gpu(8);};
    uint64_t handle=100;const auto publish=[&](const AssetPreviewCpuResult& r){return service.publish_ready(r.key,r.request_generation,{++handle,1},1024,{512,256,1,1,true,false});};
    draw();draw();check(text.find("Roughness")!=std::string::npos&&text.find("Material preview:")!=std::string::npos&&!edit,"real material controls below preview");
    for(const auto& r:gpu_batch())check(publish(r),"provider publication through existing service");draw();check(resolved>0,"native ImGui image uses renderer bridge, no GPU allocation in panel");
    const auto p=locate("Roughness");mouse(p,true);check(edit&&edit->changed&&edit->value.material.roughness!=frame.material->material.roughness,"native material Slider produces value edit only");
    check(!edit->commit,"dragging a material value must not request per-frame disk saves");
    check(edit->identity.width==1&&edit->identity.height==1,"material identity independent of preview extent");mouse(p,false);
    check(edit&&edit->commit,"release commits one material edit");
    mouse(p,true);io.AddKeyEvent(ImGuiKey_Escape,true);draw();
    check(edit&&edit->cancel&&!edit->commit,"Escape must cancel active material control");
    io.AddKeyEvent(ImGuiKey_Escape,false);mouse(p,false);draw();
    frame.material_undo=true;frame.material_history_revision=33;frame.material_selection_token=78;
    draw();const auto undo=locate("Undo Material");mouse(undo,true);mouse(undo,false);
    check(edit&&edit->history_action==MaterialHistoryAction::Undo&&edit->history_revision==33&&edit->selection_token==78&&
        !edit->changed&&!edit->commit,"explicit button emits a scoped history intent, not an edit/save command");
    check(panel.material_shortcuts_blocked(),"focused material window must not route Undo/Redo to Scene");
    service.invalidate_asset(frame.project_uuid,"material",AssetPreviewInvalidationReason::Modified);draw();
    const auto obsolete=gpu_batch();check(!obsolete.empty(),"fixture has old material GPU work in flight");
    // Same-frame invalidation used by the host after replay, before scheduling a new image.
    service.invalidate_asset(frame.project_uuid,"material",AssetPreviewInvalidationReason::Modified);
    for(const auto& r:obsolete)check(!publish(r),"old image published after material history changed");
    frame.preview_request->key.content_generation++;draw();
    const auto redrawn=gpu_batch();check(!redrawn.empty(),"replacement material preview scheduled");
    for(const auto& r:redrawn)check(publish(r),"new material image can publish");
    frame.material_undo=false;frame.material_redo=true;++frame.material_history_revision;
    const auto redo=locate("Redo Material",145);mouse(redo,true);mouse(redo,false);
    check(edit&&edit->history_action==MaterialHistoryAction::Redo&&!edit->changed,"Redo emits only its own history action");
    frame.material_redo=false;draw();
    check(text.find("Base Color Texture")!=std::string::npos&&text.find("Unbound")!=std::string::npos,"texture slots and empty state visible");
    sentwin::assets::MaterialTextureBinding missing_texture;missing_texture.texture_ref.uuid="missing-texture";
    frame.material->textures.push_back(missing_texture);draw();
    check(text.find("Texture Missing · Reselect")!=std::string::npos && text.find("missing-texture")==std::string::npos,
        "missing TextureRef has a compact hint");
    const std::string diagnostic_path="Assets/纹理/设备高精度金属磨砂外壳用超长名称纹理.texture";
    frame.texture_choices.push_back({"missing-texture","设备高精度金属磨砂外壳用超长名称纹理",diagnostic_path,
        frame.project_uuid,frame.project_token,sentwin::assets::AssetType::Texture,false,true});
    draw();
    check(!edit && text.find("Loading")!=std::string::npos && text.find("Texture Missing · Reselect")==std::string::npos,
        "registered texture awaiting metadata has a neutral loading state");
    frame.texture_choices.front().runtime_artifact=false;draw();
    check(!edit && text.find("Load Failed")!=std::string::npos && text.find(diagnostic_path)==std::string::npos,
        "failed texture has a distinct status without inline diagnostics");
    const auto locate_slot=[&](const char* label,float x){const auto* window=ImGui::FindWindowByName(i18n::window("Inspector"));
        int slot=0;const auto scope=ImHashData(&slot,sizeof(slot),window->ID);const auto id=ImHashStr(label,0,scope);
        for(float y=40;y<1500;y+=4){mouse({x,y},false);if(GImGui->HoveredId==id)return ImVec2{x,y};}throw std::runtime_error(std::string("texture control missing: ")+label);};
    const auto details=locate_slot("###InspectorTextureDetails",15);mouse(details,true);mouse(details,false);draw();
    check(text.find("missing-texture")!=std::string::npos && text.find("Source image has no runtime Texture Artifact")!=std::string::npos &&
        text.find(diagnostic_path)!=std::string::npos,"texture details retain identity, full path and reason");
    frame.texture_choices.clear();
    panel_width=135;draw();draw();
    const auto clear=locate_slot("Clear Texture",30);mouse(clear,true);mouse(clear,false);
    check(edit&&edit->changed&&edit->commit&&edit->value.textures.empty(),"clearing missing texture must emit one discrete asset edit");
    frame.material->textures.clear();draw();
    const auto picker=locate_slot("Select Texture...",30);mouse(picker,true);mouse(picker,false);
    check(!GImGui->OpenPopupStack.empty()&&(!edit||!edit->changed),"opening existing picker must not modify Material");
    io.AddKeyEvent(ImGuiKey_Escape,true);draw();io.AddKeyEvent(ImGuiKey_Escape,false);draw();
    panel_width=700;
    frame.material_pending=true;frame.material_save_error="fixture save failure";draw();draw();
    check(!edit&&text.find("fixture save failure")!=std::string::npos,"failed save stays pending without automatic frame retries");
    const auto save=locate("Save Material");mouse(save,true);mouse(save,false);
    check(edit&&edit->commit&&!edit->changed,"explicit retry emits a commit intent, not a new value edit");
    frame.material_conflicted=true;draw();
    const auto* window=ImGui::FindWindowByName(i18n::window("Inspector"));
    const auto material_id=ImHashStr(frame.material->handle.uuid.c_str(),0,window->ID);
    const auto selection_id=static_cast<int>(frame.material_selection_token);
    const auto reload_id=ImHashStr("Reload Material from Disk",0,ImHashData(&selection_id,sizeof(selection_id),material_id));
    std::optional<ImVec2> reload;
    for(float y=12;y<300;y+=4){mouse({70,y},false);if(GImGui->HoveredId==reload_id){reload=ImVec2{70,y};break;}}
    check(reload.has_value(),"conflicted material exposes a reload entry");
    mouse(*reload,true);mouse(*reload,false);draw();
    check(!edit&&!GImGui->OpenPopupStack.empty()&&text.find("Reload and Discard Draft")!=std::string::npos&&
        text.find("Keep Material Draft")!=std::string::npos,"reload must present explicit keep/discard before emitting any edit");
    io.AddKeyEvent(ImGuiKey_Escape,true);draw();io.AddKeyEvent(ImGuiKey_Escape,false);draw();
    check(!edit,"dismissing conflict confirmation must keep draft without command");
    frame.material_conflicted=false;
    frame.material_pending=false;frame.material_save_error.clear();
    const auto name=locate("Name");mouse(name,true);mouse(name,false);
    io.AddKeyEvent(ImGuiMod_Ctrl,true);io.AddKeyEvent(ImGuiKey_A,true);draw();io.AddKeyEvent(ImGuiKey_A,false);io.AddKeyEvent(ImGuiMod_Ctrl,false);draw();
    io.AddInputCharactersUTF8("old input");draw();check(edit&&edit->value.name=="old input","native material text intent");
    frame.material->handle.uuid="new-material";frame.material->name="New target";frame.preview_request->key.asset_uuid="new-material";frame.path="Assets/new.mat";
    draw();check(edit&&edit->cancel&&!edit->changed&&!edit->commit&&GImGui->ActiveId==0,"switching asset cancels old active input and rename intent");
    open_color_popup=true;draw();check(!GImGui->OpenPopupStack.empty(),"controlled popup in material color ID scope");
    frame.material=material;frame.path="Assets/equipment.mat";frame.preview_request=seed;
    draw();check(GImGui->OpenPopupStack.empty(),"asset switch closes only old material color scope popup");
    frame.editable=false;draw();check(text.find("Roughness")==std::string::npos&&!edit,"asset editing locked in Play");frame.editable=true;
    frame.material.reset();frame.path="Assets/model.fbx";frame.preview_request->key.asset_uuid="model";frame.preview_request->key.preview_type=AssetPreviewType::Model;frame.preview_request->asset_type=sentwin::assets::AssetType::Model;
    frame.model_prefab=sentwin::assets::ModelPrefabSummary{"generated-prefab",{3,2,2,4},{}};
    draw();auto model=gpu_batch();check(!model.empty(),"model preview scheduled");
    for(const auto& r:model)check(publish(r),"model publication");draw();check(text.find("Model Statistics")!=std::string::npos&&text.find("Nodes: 3")!=std::string::npos,"asynchronous model metadata shown");
    check(!edit && text.find("Generated Model Prefab")!=std::string::npos &&
        text.find("Read only")!=std::string::npos && text.find("Material Slots")!=std::string::npos,
        "Project source shows a read-only template and resource summary");
    service.invalidate_asset(frame.project_uuid,"model",AssetPreviewInvalidationReason::Modified);draw();
    auto pending=gpu_batch();check(!pending.empty(),"controlled model work in flight before hide");panel.hide(&service);
    for(const auto& r:pending)check(service.gpu_request_current(r.key,r.request_generation),"hide preserves a short demand grace, not an immediate global visibility veto");
    demand_now+=config.demand_grace;service.begin_frame();
    for(const auto& r:pending)check(!service.gpu_request_current(r.key,r.request_generation),"last consumer expiry cancels identity, renderer still owns in-flight disposal");
    const auto hits=service.stats().preview_cache_hit;service.begin_frame();check(service.stats().preview_cache_hit==hits,"hidden panel schedules no requests while application pump continues");
    frame.preview_request.reset();
    frame.model_import_diagnostic="fixture ambiguous node identity";
    draw();
    const auto model_error=locate("##ModelImportDiagnostic",15);
    mouse(model_error,true);mouse(model_error,false);draw();
    check(!edit && text.find("fixture ambiguous node identity")!=std::string::npos &&
        text.find("Generated Model Prefab")!=std::string::npos,
        "The previous read-only template and import diagnostic are accessible without a preview");
    frame.model_prefab.reset();frame.model_import_diagnostic.clear();
    frame.path="Assets/missing.texture";draw();check(text.find("Preview missing")!=std::string::npos&&!edit,"missing placeholder never exposes scene properties");
    frame.path="Assets/missing.mat";frame.material=material;frame.material_pending=true;frame.material_save_error="pending source unavailable";
    frame.material_status={sentwin::assets::MaterialResourceState::MaterialMissing,"source file is missing",true};draw();
    check(!edit&&text.find("pending source unavailable")!=std::string::npos&&text.find(material.handle.uuid)!=std::string::npos,
        "missing preview must still show draft UUID and save failure without unsafe edit intent");
    frame.material.reset();frame.material_pending=false;frame.material_save_error.clear();frame.material_status={};
    frame.preview_request=seed;frame.preview_request->key.asset_uuid="failed";draw();service.wait_for_idle(std::chrono::seconds(2));service.begin_frame();service.pump_cpu_completions();draw();
    check(text.find("Preview failed")!=std::string::npos && text.find("Retry Preview")!=std::string::npos &&
        text.find("visible queries do not restart")!=std::string::npos,"localized failure class and recovery shown");
    const auto diagnostic=locate("##PreviewDiagnostic");mouse(diagnostic,true);mouse(diagnostic,false);draw();
    check(text.find("fixture preview failure")!=std::string::npos,"raw failure reason remains inspectable without translating UUID/path");
    auto failed_key=seed.key;failed_key.asset_uuid="failed";failed_key.width=failed_key.height=512;
    const auto before_retry=service.peek_cached(failed_key).generation;const auto before_calls=material_provider->calls.load();
    material_provider->fail_fixture=false;const auto retry=locate("Retry Preview###RetryAssetPreview");mouse(retry,true);mouse(retry,false);
    check(!edit && service.peek_cached(failed_key).generation>before_retry,"retry button creates a fresh request, never an asset/Scene edit");
    auto recovered=gpu_batch();check(material_provider->calls==before_calls+1,"only one preparation follows the explicit button action");
    for(const auto& result:recovered)check(publish(result),"explicit retry can publish a new valid preview");draw();
    const auto resolves=resolved;frame.project_uuid="new-project";frame.project_token=3;service.activate_project(frame.project_uuid,frame.project_token);draw();
    check(resolved==resolves&&text.find("Preview missing")!=std::string::npos,"old Project request cannot display on new Project");
    panel.hide(&service);service.begin_project_close(frame.project_uuid);service.take_retired_gpu_handles();service.shutdown();ImGui::DestroyContext();
}
}
int run_asset_inspector_panel_tests(){try{Log::init(std::filesystem::temp_directory_path()/"sentwin-asset-inspector-logs","SenTwinAssetInspectorPanelTests");identity_and_sync_tests();panel_tests();return 0;}catch(const std::exception& e){if(ImGui::GetCurrentContext())ImGui::DestroyContext();std::cerr<<e.what()<<'\n';return 1;}}
