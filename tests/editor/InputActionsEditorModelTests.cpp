#include "assets/AssetUuid.h"
#include "assets/input/InputActionAssetSerializer.h"
#include "editor/InputActionsEditorModel.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace {
bool check(bool value, const char* text) { if(!value) std::cerr<<"FAILED: "<<text<<'\n'; return value; }
sentwin::core::ProjectContext project_at(const std::filesystem::path& root,std::string uuid){auto p=sentwin::core::ProjectContext::legacy_development(root,"Input Editor",std::move(uuid));std::filesystem::create_directories(p.assets_root);return p;}
}

int main(){
    namespace fs=std::filesystem;
    using namespace sentwin;
    const auto root=fs::temp_directory_path()/std::format("sentwin-input-editor-{}",std::chrono::steady_clock::now().time_since_epoch().count());
    const auto project=project_at(root,"project-input-editor");
    const auto path=project.assets_root/"Gameplay.ninput";
    auto seed=assets::make_default_input_action_asset(generate_asset_uuid());
    bool ok=check(assets::InputActionAssetSerializer::save(project,seed,path).success(),"seed save failed");
    editor::InputActionsEditorModel model;std::string error;
    ok&=check(model.open(project,path,&error),"editor failed to open asset");
    const auto map=model.add_map("Vehicle");
    const auto action=model.add_action(map,"Throttle");
    ok&=check(model.set_action_type(map,action,input::InputValueType::Axis1D),"action type failed");
    const auto binding=model.add_binding(map,action,"<Keyboard>/w");
    ok&=check(model.set_binding(map,action,binding,"<Keyboard>/w",2.f,true),"binding edit failed");
    ok&=check(model.add_composite(map,action,input::InputCompositeType::Axis1D),"composite add failed");
    ok&=check(model.rename_map(map,"Driving")&&model.rename_action(map,action,"Accelerate"),"rename failed");
    ok&=check(model.dirty()&&model.validate().empty(),"valid edits were rejected");
    ok&=check(!model.close(editor::InputActionsCloseDecision::Cancel),"Cancel closed dirty asset");
    ok&=check(model.open()&&model.dirty(),"Cancel did not preserve editor state");
    ok&=check(model.save(&error)&&!model.dirty(),"save failed");
    input::InputActionAsset reloaded;
    ok&=check(assets::InputActionAssetSerializer::load(project,path,reloaded).success()&&reloaded.maps.back().name=="Driving","saved edits did not round-trip");
    model.rename_map(map,"Temporary");model.discard();
    ok&=check(model.asset().maps[map].name=="Driving"&&!model.dirty(),"discard failed");
    model.rename_map(map,model.asset().maps.front().name);
    ok&=check(!model.validate().empty(),"duplicate map name warning missing");
    model.discard();
    const auto moved_path = project.assets_root/"Moved.input";
    model.asset_moved(path,moved_path);
    ok&=check(model.path()==moved_path&&!model.dirty(),"asset move did not retarget the cached editor document");
    model.asset_moved(moved_path,path);
    model.asset_deleted(path);
    ok&=check(model.missing()&&!model.save(&error),"deleted asset remained saveable");
    model.project_closed();ok&=check(!model.open(),"project switch retained editor cache");
    const auto corrupt=project.assets_root/"Corrupt.ninput";{std::ofstream out(corrupt);out<<"{";}
    ok&=check(!model.open(project,corrupt,&error),"corrupt asset opened successfully");
    std::error_code ec;fs::remove_all(root,ec);
    return ok?0:1;
}
