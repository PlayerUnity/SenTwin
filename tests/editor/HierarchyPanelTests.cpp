#include "editor/HierarchyPanel.h"
#include "editor/HierarchyPresentation.h"
#include "editor/EditorI18n.h"
#include "editor/EditorTransaction.h"
#include "editor/GameObjectPropertyCommands.h"
#include "scene/Scene.h"
#include "core/Log.h"
#include <imgui_internal.h>
#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace {
using namespace sentwin::editor;
void check(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
struct Target : IGameObjectPropertyCommandTargetResolver {
    Scene scene;
    EditorCommandResult rename_game_object(const GameObjectId& id, const std::string& text) override {
        auto* object=scene.game_object(id); if(!object)return EditorCommandResult::failed("missing");
        object->set_name(text); return EditorCommandResult::ok();
    }
    EditorCommandResult set_game_object_active(const GameObjectId&, bool) override {return EditorCommandResult::ok();}
    EditorCommandResult set_game_object_layer(const GameObjectId&, uint8_t) override {return EditorCommandResult::ok();}
};
}
int run_hierarchy_panel_tests() {
    using namespace sentwin::editor;
    try {
        Log::init(std::filesystem::temp_directory_path()/"sentwin_panel_test_logs","SenTwinHierarchyPanelTests");
        ImGui::CreateContext(); auto& io=ImGui::GetIO(); io.IniFilename=nullptr;
        io.DisplaySize={900,700};io.DeltaTime=1.0f/60;
        io.BackendFlags|=ImGuiBackendFlags_RendererHasTextures;
        ImGui::GetPlatformIO().Renderer_TextureMaxWidth=4096;
        ImGui::GetPlatformIO().Renderer_TextureMaxHeight=4096;
        io.Fonts->AddFontDefault();
        Target target;target.scene.initialize_asset_manager();
        EditorSelection selection;HierarchyController controller;HierarchyPanel panel;
        EditorCommandStack stack;EditorEditSession session;
        EditorCommandContext context{"project","scene",1,&target};stack.set_scope(context.command_scope());
        std::vector<GameObjectId> ids;
        for(int i=0;i<1000;++i) {
            auto snapshot=target.scene.make_game_object_snapshot(GameObjectSnapshotKind::Empty);
            snapshot.name="Object "+std::to_string(i);
            check(target.scene.restore_game_object_snapshot(snapshot),"fixture object");ids.push_back(snapshot.id);
        }
        check(target.scene.set_game_object_parent(ids[1],ids[0]),"fixture child");
        selection.select(ids[5]);
        ImVec2 row_start{};ImGuiID window_id=0,other_id=0;HierarchyPanelResult result;
        char other_text[32]{};bool focus_other=true;
        std::string injected_drag;bool live_drag=false;
        auto draw=[&](Scene* scene, bool other_input=false) {
            result={};ImGui::NewFrame();
            if(other_input) {
                ImGui::SetNextWindowPos({600,0});ImGui::SetNextWindowSize({250,200});
                ImGui::Begin("Other Panel");
                if(focus_other)ImGui::SetKeyboardFocusHere();
                ImGui::InputText("##OtherInput",other_text,sizeof(other_text));other_id=ImGui::GetItemID();
                ImGui::End();
            }
            ImGui::SetNextWindowPos({0,0});ImGui::SetNextWindowSize({550,430});
            if (!injected_drag.empty() && ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceExtern)) {
                ImGui::SetDragDropPayload(kHierarchyObjectDragPayload,injected_drag.c_str(),injected_drag.size()+1);
                ImGui::EndDragDropSource();
            }
            HierarchyPanelFrame frame{scene,selection,controller,stack,session,context,result,{},true,false,true,false,1};
            panel.draw(frame);
            live_drag=ImGui::GetDragDropPayload()!=nullptr;
            auto* window=ImGui::FindWindowByName(i18n::window("Hierarchy"));check(window!=nullptr,"stable Hierarchy window");window_id=window->ID;
            for(auto* child:GImGui->Windows) if(child->ParentWindow==window && std::string(child->Name).find("##HierarchyRows")!=std::string::npos)row_start=child->DC.CursorStartPos;
            ImGui::Render();
            for(auto* texture:ImGui::GetPlatformIO().Textures) {
                if(texture->Status==ImTextureStatus_WantCreate)texture->SetTexID(1);
                if(texture->Status==ImTextureStatus_WantCreate||texture->Status==ImTextureStatus_WantUpdates)texture->SetStatus(ImTextureStatus_OK);
            }
        };
        auto mouse=[&](ImVec2 position,bool down) {io.AddMousePosEvent(position.x,position.y);io.AddMouseButtonEvent(0,down);draw(&target.scene);};
        draw(&target.scene);draw(&target.scene);
        check(panel.statistics().logical_rows==999,"folded children excluded from logical order");
        check(panel.statistics().drawn_rows>0&&panel.statistics().drawn_rows<40,"full Panel uses visible-row clipping");
        const auto generation=target.scene.content_generation();
        auto geometry=hierarchy_row_geometry(0);
        ImVec2 arrow{row_start.x+geometry.arrow_x+3,row_start.y+geometry.height*.5f};
        mouse(arrow,false);mouse(arrow,true);mouse(arrow,false);draw(&target.scene);
        check(selection.primary_id()==ids[5]&&selection.size()==1,"arrow does not change selection");
        check(panel.statistics().logical_rows==1000,"arrow expands real child row");
        check(target.scene.content_generation()==generation&&stack.undo_count()==0,"presentation does not dirty Scene/history");
        const auto saved=panel.capture_session();
        check(std::find(saved.expanded_objects.begin(),saved.expanded_objects.end(),ids[0].value())!=saved.expanded_objects.end(),"Session observes expansion");
        panel.reset_scene();panel.restore_session(saved,&target.scene);draw(&target.scene);
        check(panel.statistics().logical_rows==1000,"Session restores expanded order");
        const auto previous_window=window_id;i18n::current_locale=i18n::Locale::English;draw(&target.scene);
        check(window_id==previous_window,"locale keeps window ID");
        panel.prepare_close();panel.reset_scene();
        check(panel.capture_session().expanded_objects==saved.expanded_objects,"close snapshot survives live Scene reset");
        panel.reset_project();check(panel.capture_session().expanded_objects.empty(),"project reset clears old observation");
        controller.validate_selection(nullptr,selection);draw(nullptr);
        check(selection.empty(),"no Scene selection cleared by Controller integration");
        selection.select(ids[0]);panel.reveal_selection(&target.scene,selection);draw(&target.scene);
        panel.begin_rename(*target.scene.game_object(ids[0]));draw(&target.scene);draw(&target.scene);
        check(session.active()&&controller.name_target()==ids[0],"rename input activates shared session");
        io.AddInputCharactersUTF8("Renamed");draw(&target.scene);
        check(target.scene.game_object(ids[0])->name()=="Renamed","rename text forwards preview to Controller");
        io.AddKeyEvent(ImGuiKey_Escape,true);draw(&target.scene);io.AddKeyEvent(ImGuiKey_Escape,false);draw(&target.scene);
        check(!session.active()&&target.scene.game_object(ids[0])->name()=="Object 0"&&stack.undo_count()==0,"rename Escape restores name without history");
        panel.cancel_interaction();panel.reset_scene();
        draw(&target.scene);draw(&target.scene);
        auto* window=ImGui::FindWindowByName(i18n::window("Hierarchy"));
        ImVec2 search{window->Pos.x+25,window->Pos.y+window->TitleBarHeight+ImGui::GetStyle().WindowPadding.y+8};
        mouse(search,false);mouse(search,true);mouse(search,false);
        io.AddInputCharactersUTF8("no_matching_object");draw(&target.scene);draw(&target.scene);
        check(panel.statistics().logical_rows==0,"search UI owns filtering state");
        io.AddKeyEvent(ImGuiKey_Delete,true);draw(&target.scene);io.AddKeyEvent(ImGuiKey_Delete,false);draw(&target.scene);
        check(!stack.dangerous_operations_blocked()&&target.scene.game_objects().size()==1000,"text input isolates Delete");
        panel.reset_scene();draw(&target.scene);
        if(panel.statistics().logical_rows!=999)std::cerr<<"Reset rows="<<panel.statistics().logical_rows<<" active="<<GImGui->ActiveId<<" objects="<<target.scene.game_objects().size()<<'\n';
        check(panel.statistics().logical_rows==999,"Scene reset clears search and expansion");
        draw(&target.scene,true);draw(&target.scene,true);focus_other=false;
        check(GImGui->ActiveId==other_id,"other panel input acquired focus");
        panel.reset_scene();draw(&target.scene,true);
        check(GImGui->ActiveId==other_id,"Hierarchy reset must not steal other panel input");
        io.AddInputCharactersUTF8("x");draw(&target.scene,true);
        check(std::string(other_text)=="x","other panel input remains usable after Hierarchy reset");
        panel.reset_scene();controller.reset();selection.select(ids[5]);
        draw(&target.scene);
        const auto drag=controller.begin_drag(target.scene,selection,ids[5],context.command_scope());
        injected_drag=encode_hierarchy_drag(*drag);
        io.AddMouseButtonEvent(0,true);draw(&target.scene);
        check(live_drag,"controlled drag enters actual Panel");
        io.AddKeyEvent(ImGuiKey_Escape,true);draw(&target.scene);
        check(!live_drag&&stack.undo_count()==0,"Escape clears live payload without command");
        injected_drag.clear();io.AddKeyEvent(ImGuiKey_Escape,false);io.AddMouseButtonEvent(0,false);draw(&target.scene);
        injected_drag=encode_hierarchy_drag(*drag);
        io.AddMouseButtonEvent(0,true);draw(&target.scene);
        io.AddFocusEvent(false);draw(&target.scene);
        check(!live_drag&&stack.undo_count()==0,"focus loss cancels live drag");
        injected_drag.clear();io.AddFocusEvent(true);io.AddMouseButtonEvent(0,false);draw(&target.scene);
        auto stale=*drag;++stale.scope.scene_generation;
        injected_drag=encode_hierarchy_drag(stale);
        io.AddMouseButtonEvent(0,true);draw(&target.scene);
        check(!live_drag,"Panel rejects stale Scene payload");
        injected_drag.clear();io.AddMouseButtonEvent(0,false);draw(&target.scene);
        injected_drag=encode_hierarchy_drag(*drag);
        io.AddMouseButtonEvent(0,true);draw(&target.scene);
        check(target.scene.remove_game_object_for_command(ids[5]),"delete test drag source");
        draw(&target.scene);
        check(!live_drag&&selection.empty()&&stack.undo_count()==0,"deleted source clears live drag and selection");
        injected_drag.clear();io.AddMouseButtonEvent(0,false);draw(&target.scene);
        // Reveal and Session restore borrow the same shared Selection, and
        // only change presentation state, not Scene content/history.
        selection.select(ids[1]);panel.reveal_selection(&target.scene,selection);
        const auto reveal_generation=target.scene.content_generation();
        draw(&target.scene);
        check(panel.statistics().logical_rows==999,"selection event expands ancestors after deletion");
        check(target.scene.content_generation()==reveal_generation&&stack.undo_count()==0,"reveal is observation only");
        ImGui::DestroyContext();std::cout<<"Hierarchy Panel tests passed\n";return 0;
    } catch(const std::exception& error) {
        std::cerr<<error.what()<<'\n';if(ImGui::GetCurrentContext())ImGui::DestroyContext();return 1;
    }
}
