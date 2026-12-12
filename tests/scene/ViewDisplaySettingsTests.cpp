#include "scene/Scene.h"
#include "scene/SceneAuthoringSnapshot.h"
#include "scene/CandidateSceneState.h"
#include "editor/SetViewDisplayCommand.h"
#include "editor/EditorTransaction.h"
#include "core/Log.h"
#include "assets/AssetUuid.h"
#include <fstream>
#include <iostream>
#include <limits>
#include <source_location>

using namespace sentwin::scene;
using namespace sentwin::editor;
namespace {
void check(bool v,std::source_location l=std::source_location::current()) {if(!v)throw std::runtime_error("Display check line "+std::to_string(l.line()));}
struct Resolver : IViewDisplayCommandResolver {
    Scene scene;
    EditorCommandResult write_view_display(const ViewDisplaySettings& v) override {
        return scene.set_display_settings(v)?EditorCommandResult::ok():EditorCommandResult::failed("Invalid");
    }
};
}
int main() try {
    const auto root=std::filesystem::temp_directory_path()/("SenTwin-display-"+generate_asset_uuid());
    std::filesystem::create_directories(root);Log::init(root/"Logs");
    check(exposure_multiplier(0)==1 && exposure_multiplier(1)==2 && exposure_multiplier(-1)==.5f);
    check(exposure_multiplier(100)==65536 && exposure_multiplier(std::numeric_limits<float>::quiet_NaN())==1);
    ViewDisplaySettings hdr{ToneMapping::FilmicFit,0};
    auto daylight = hdr;
    daylight.environment.procedural_sky_lighting = true;
    check(std::abs(display_transform(.18f,hdr)-.2669f)<.001f);
    for(float x:{0.f,.01f,.18f,1.f,2.f,8.f,16.f,65504.f}) {
        float last=-1;
        for(int ev=-16;ev<=16;++ev){auto s=hdr;s.exposure_ev=float(ev);const auto y=display_transform(x,s);check(std::isfinite(y)&&y>=last&&y>=0&&y<=1);last=y;}
    }
    check(display_transform(-1,hdr)==0 && display_transform(std::numeric_limits<float>::infinity(),hdr)==0);
    check(read_display_settings(nlohmann::json::object())==ViewDisplaySettings{});
    auto doc=nlohmann::json{{"display_settings",display_settings_json(hdr)}};
    check(read_display_settings(doc)==hdr);
    check(!doc.at("display_settings").at("environment").contains("procedural_sky_lighting"));
    check(read_display_settings({{"display_settings",display_settings_json(daylight)}})==daylight);
    auto environment=hdr;environment.environment={"environment-roundtrip",2.5f,45.f,EnvironmentBackground::Environment};
    check(read_display_settings({{"display_settings",display_settings_json(environment)}})==environment);
    check(read_display_settings({{"display_settings",{{"version",1},{"tone_mapping","FilmicFit"},{"exposure_ev",0}}}})==hdr);
    for(float invalid:{-1.f,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}){auto bad=environment;bad.environment.intensity=invalid;check(!valid_display_settings(bad));}
    {
        Resolver env;env.scene.create_empty_scene();EditorCommandContext ec{"project","environment-scene",1,&env};EditorCommandStack commands;commands.set_scope(ec.command_scope());
        const auto content=env.scene.content_generation();check(commands.execute(std::make_unique<SetViewDisplayCommand>(ec.command_scope(),daylight,environment),ec).success);
        check(env.scene.display_settings()==environment&&commands.undo_count()==1);
        check(commands.undo(ec).success&&env.scene.display_settings()==daylight);check(commands.redo(ec).success&&env.scene.display_settings()==environment);
        check(env.scene.content_generation()==content);
        const auto file=root/"environment.scene";check(env.scene.save_to_file(file));Scene reopened;check(reopened.load_from_file(file)&&reopened.display_settings()==environment);
        SceneAuthoringSnapshot snapshot;check(capture_authoring_snapshot(env.scene,snapshot).success());check(snapshot.configuration.display_settings==environment);
    }
    for(auto bad:{nlohmann::json{{"version",2}},nlohmann::json{{"version",1},{"tone_mapping","Auto"},{"exposure_ev",0}},
        nlohmann::json{{"version",1},{"tone_mapping","FilmicFit"},{"exposure_ev",17}}}) {
        bool rejected=false;try{(void)read_display_settings({{"display_settings",bad}});}catch(...){rejected=true;}check(rejected);
    }
    Resolver r;r.scene.create_empty_scene();
    check(r.scene.display_settings()==daylight);
    const auto& sun = r.scene.extract_render_data().directional_light;
    check(sun.active && sun.game_object_id.valid() && sun.cast_shadows && sun.color==glm::vec3(1) && sun.intensity==2);
    check(glm::distance(sun.transform.rotation * glm::vec3(0,0,-1), glm::vec3(-.321394f,-.766044f,-.556670f)) < .0001f);
    const auto content=r.scene.content_generation();
    EditorCommandContext context{"project","display-scene",1,&r};EditorCommandStack stack;stack.set_scope(context.command_scope());
    EditorEditSession session;auto next=daylight;next.exposure_ev=2;
    check(session.begin(std::make_unique<SetViewDisplayCommand>(context.command_scope(),daylight,daylight),context).success);
    check(session.update(std::make_unique<SetViewDisplayCommand>(context.command_scope(),daylight,next),context).success);
    next.exposure_ev=3;
    check(session.update(std::make_unique<SetViewDisplayCommand>(context.command_scope(),r.scene.display_settings(),next),context).success);
    check(session.commit(stack,context).success && stack.undo_count()==1 && r.scene.display_settings()==next);
    check(stack.undo(context).success && r.scene.display_settings()==daylight);
    check(stack.redo(context).success && r.scene.display_settings()==next);
    check(session.begin(std::make_unique<SetViewDisplayCommand>(context.command_scope(),next,hdr),context).success);
    check(session.cancel(context).success && r.scene.display_settings()==next && stack.undo_count()==1);
    check(session.begin(std::make_unique<SetViewDisplayCommand>(context.command_scope(),next,next),context).success);
    check(session.commit(stack,context).success && stack.undo_count()==1);
    check(r.scene.content_generation()==content); // no model/Hi-Z publication churn
    auto old=SetViewDisplayCommand(context.command_scope(),next,hdr);++context.scene_generation;
    check(!old.execute(context).success && r.scene.display_settings()==next);
    const auto file=root/std::filesystem::path(u8"显示 配置.scene");check(r.scene.save_to_file(file));
    Scene reopened;check(reopened.load_from_file(file) && reopened.display_settings()==next);
    check(reopened.extract_render_data().directional_light.intensity==2 &&
        reopened.extract_render_data().directional_light.color==glm::vec3(1));
    nlohmann::json saved;{std::ifstream f(file);f>>saved;}check(saved.at("version")==6);
    saved.erase("display_settings");saved["version"]=5;
    {std::ofstream f(file);f<<saved.dump();}
    check(reopened.load_from_file(file)&&reopened.display_settings()==ViewDisplaySettings{});
    saved["display_settings"]={{"version",99}};{std::ofstream f(file);f<<saved.dump();}
    check(!reopened.load_from_file(file)&&reopened.display_settings()==ViewDisplaySettings{});
    SceneAuthoringSnapshot snapshot;check(capture_authoring_snapshot(r.scene,snapshot).success());
    check(snapshot.configuration.display_settings==next);
    CandidateSceneState candidate;check(build_candidate_scene_state(snapshot,candidate).success()&&candidate.configuration.display_settings==next);
    snapshot.configuration.display_settings.exposure_ev=99;check(!validate_authoring_snapshot(snapshot).success());
    r.scene.cleanup();reopened.cleanup();
    // Isolated fixture only; leave logs for evidence.
    std::cout<<"Display EV/curve, compatibility, Scene persistence, command/edit session and snapshot checks passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
