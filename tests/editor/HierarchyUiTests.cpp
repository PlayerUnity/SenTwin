#define GLFW_INCLUDE_NONE
#include "HierarchyTestTarget.h"
#include "editor/HierarchyPanel.h"
#include "editor/HierarchyPresentation.h"
#include "editor/EditorTheme.h"
#include "editor/EditorI18n.h"
#include "editor/EditorShortcutRouting.h"
#include "core/ProjectContext.h"
#include "core/ProjectDescriptor.h"
#include <GLFW/glfw3.h>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif
#include <GL/gl.h>
#include <imgui_internal.h>
#include <imgui_impl_opengl3.h>
#include <stb_image.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>
#include <nlohmann/json.hpp>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <chrono>

namespace {
using namespace sentwin::editor;
using nlohmann::json;
namespace fs = std::filesystem;
constexpr int width=1000, height=720;
void require(bool ok, const std::string& why) { if(!ok) throw std::runtime_error(why); }
void write_json(const fs::path& path,const json& value) { std::ofstream(path)<<value.dump(2)<<'\n'; }
GameObjectId id(int n) {
    char value[64];std::snprintf(value,sizeof(value),"00000000-0000-4000-8000-%012d",n);
    return GameObjectId::from_string(value);
}
json point(ImVec2 p) { return {p.x,p.y}; }

// A narrow native-window fixture. All events enter ImGui's existing input queue;
// it never invokes Controller operations, manufactures a payload or edits a row.
class Harness {
public:
    sentwin::tests::HierarchyTestTarget target;
    HierarchyPanel panel;
    HierarchyController controller;
    EditorCommandStack stack;
    EditorEditSession edit;
    EditorCommandContext context{"20000000-0000-4000-8000-000000000001","hierarchy-ui-scene",1,&target};
    GLFWwindow* window=nullptr;
    fs::path output, golden, project;
    bool record=false, self_check=false, dock_ready=false, renderer_ready=false;
    uint64_t frame=0;
    json inputs=json::array(), checkpoints=json::array();
    std::vector<unsigned char> pixels;
    ImVec2 row_origin{}, search_position{};
    ImVec4 hierarchy_bounds{};
    std::string checkpoint="startup";
    std::string saved_scene;

    explicit Harness(const fs::path& run_output,bool recording,bool visible,bool check_diff)
        :output(run_output),record(recording),self_check(check_diff) {
        golden=fs::path(HIERARCHY_UI_SOURCE_ROOT)/"tests/editor/fixtures/hierarchy-ui";
        project=output/"project";
        fs::create_directories(project/"assets");
        fs::create_directories(project/"ProjectSettings");
        fs::create_directories(project/"Library");
        fs::create_directories(project/"logs");
        fs::create_directories(project/"Temp");
        Log::init(project/"logs","SenTwinHierarchyUiTests");
        auto project_context=sentwin::core::ProjectContext::legacy_development(project,"Hierarchy UI Fixture",context.project_id);
        project_context.project_file=project/"Fixture.project";
        project_context.editor_session_file=project/"Temp/isolated-session.json";
        sentwin::core::ProjectDescriptor descriptor;
        descriptor.project_name=project_context.project_name;descriptor.project_uuid=context.project_id;
        descriptor.assets_directory="assets";descriptor.logs_directory="logs";
        require(sentwin::core::ProjectDescriptorSerializer::save(project_context.project_file,descriptor),"fixture project save");
        target.scene.set_project_context(project_context);
        target.scene.initialize_asset_manager();
        for(int n=1;n<=7;++n) {
            const char* names[]={"","Equipment","Pump A","Valve B","Outlet","Spare A","Spare B","Tail"};
            auto snapshot=target.scene.make_game_object_snapshot(GameObjectSnapshotKind::Empty);
            snapshot.id=id(n);snapshot.name=names[n];
            snapshot.transform.position={float(n),0,0};
            require(target.scene.restore_game_object_snapshot(snapshot),"fixture restore");
        }
        require(target.scene.set_game_object_parent(id(2),id(1)),"fixture parent A");
        require(target.scene.set_game_object_parent(id(3),id(1)),"fixture parent B");
        require(target.scene.save_to_file(project/"Fixture.scene"),"fixture Scene save");
        {std::ifstream file(project/"Fixture.scene",std::ios::binary);saved_scene.assign(std::istreambuf_iterator<char>(file),{});}
        target.revision_enabled=true;target.revision.initialize_clean();
        stack.set_scope(context.command_scope());target.selection.select(id(4));
        require(glfwInit()==GLFW_TRUE,"ENV: glfwInit failed");
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR,3);glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR,3);
        glfwWindowHint(GLFW_VISIBLE,visible?GLFW_TRUE:GLFW_FALSE);
        glfwWindowHint(GLFW_RESIZABLE,GLFW_FALSE);glfwWindowHint(GLFW_SAMPLES,0);
        glfwWindowHint(GLFW_SRGB_CAPABLE,GLFW_TRUE);
        glfwWindowHint(GLFW_SCALE_TO_MONITOR,GLFW_FALSE);
        window=glfwCreateWindow(width,height,"SenTwin Hierarchy UI regression",nullptr,nullptr);
        require(window!=nullptr,"ENV: native OpenGL window unavailable");
        glfwMakeContextCurrent(window);glfwSwapInterval(0);
        int w=0,h=0;glfwGetFramebufferSize(window,&w,&h);
        require(w==width&&h==height,"ENV: framebuffer scale must be exactly 1");
        ImGui::CreateContext();
        auto& io=ImGui::GetIO();io.IniFilename=nullptr;io.LogFilename=nullptr;
        io.ConfigFlags=ImGuiConfigFlags_DockingEnable;
        io.ConfigDpiScaleFonts=false;io.ConfigDpiScaleViewports=false;
        io.ConfigInputTextCursorBlink=false;io.MouseDrawCursor=false;
        io.DisplaySize={float(width),float(height)};io.DisplayFramebufferScale={1,1};
        io.DeltaTime=1.f/60;io.MouseDoubleClickTime=0.01f;
        const auto font=fs::path(HIERARCHY_UI_SOURCE_ROOT)/"assets/editor/fonts/Inter-Regular.otf";
        require(io.Fonts->AddFontFromFileTTF(font.string().c_str(),14)!=nullptr,"fixed font unavailable");
        i18n::current_locale=i18n::Locale::English;EditorTheme::apply(1);
        ImGui::GetStyle().FontScaleDpi=1;ImGui::GetStyle().FontScaleMain=1;
        require(ImGui_ImplOpenGL3_Init("#version 330"),"ENV: ImGui OpenGL3 backend initialization failed");
        renderer_ready=true;
        json manifest={{"window",{width,height}},{"framebuffer_scale",1},{"theme","EditorTheme::apply(1)"},
            {"font","Inter-Regular.otf 14px"},{"font_bytes",fs::file_size(font)},{"imgui",IMGUI_VERSION},
            {"renderer",reinterpret_cast<const char*>(glGetString(GL_RENDERER))},
            {"gl_version",reinterpret_cast<const char*>(glGetString(GL_VERSION))},
            {"input","ImGui AddMouse/AddKey queue; no SourceExtern/payload injection"},
            {"session","IniFilename=null; no user Session load/save"},{"masks",json::array()},
            {"comparator_fault_injection",self_check},
            {"comparison",{{"channel_tolerance",12},{"global_bad_fraction",0.001},{"hierarchy_bad_fraction",0.0002}}}};
        write_json(output/"environment.json",manifest);
        settle(6);
    }
    ~Harness() {
        if(renderer_ready)ImGui_ImplOpenGL3_Shutdown();
        if(ImGui::GetCurrentContext())ImGui::DestroyContext();
        if(window)glfwDestroyWindow(window);
        glfwTerminate();
    }
    json state() const {
        json objects=json::array(), selected=json::array();
        for(const auto& object:target.scene.game_objects()) {
            const auto location=target.scene.query_hierarchy_location(object->id());
            json matrix=json::array();
            const auto* transform=object->component<TransformComponent>();
            for(int c=0;c<4;++c)for(int r=0;r<4;++r)matrix.push_back(transform->world_transform()[c][r]);
            objects.push_back({{"id",object->id().value()},{"name",object->name()},
                {"parent",object->parent_id().value()},{"sibling",location->sibling_index},{"world",matrix}});
        }
        for(const auto& selected_id:target.selection.selected_ids())selected.push_back(selected_id.value());
        // Scene container storage is not the authoritative sibling order.
        // Reparent rollback may legitimately reorder storage; compare each
        // stable ID's real parent/sibling location and full world matrix.
        std::sort(objects.begin(),objects.end(),[](const json& a,const json& b){return a.at("id")<b.at("id");});
        return {{"objects",objects},{"selection",selected},{"primary",target.selection.primary_id().value()},
            {"undo",stack.undo_count()},{"redo",stack.redo_count()},
            {"revision",target.revision.current_state_id()},{"saved_revision",target.revision.saved_state_id()},
            {"next_revision",target.revision.next_state_id()},{"revision_mutations",target.revision.mutation_generation()},
            {"dirty",target.revision.is_modified()},
            {"drawn_rows",panel.statistics().drawn_rows},{"logical_rows",panel.statistics().logical_rows}};
    }
    void draw() {
        glfwPollEvents();
        auto& io=ImGui::GetIO();io.DeltaTime=1.f/60;
        ImGui_ImplOpenGL3_NewFrame();ImGui::NewFrame();++frame;
        const auto dock=ImGui::GetID("HierarchyRegressionDock");
        if(!dock_ready) {
            ImGui::DockBuilderRemoveNode(dock);
            ImGui::DockBuilderAddNode(dock,ImGuiDockNodeFlags_DockSpace);
            ImGui::DockBuilderSetNodeSize(dock,{float(width),float(height)});
            ImGuiID left=0,right=0,bottom=0;
            ImGui::DockBuilderSplitNode(dock,ImGuiDir_Left,.42f,&left,&right);
            ImGui::DockBuilderSplitNode(right,ImGuiDir_Down,.3f,&bottom,&right);
            ImGui::DockBuilderDockWindow(i18n::window("Hierarchy"),left);
            ImGui::DockBuilderDockWindow("Fixture Scene",right);
            ImGui::DockBuilderDockWindow("Fixture Diagnostics",bottom);
            ImGui::DockBuilderFinish(dock);dock_ready=true;
        }
        ImGui::DockSpaceOverViewport(dock);
        ImGui::Begin("Fixture Scene");ImGui::TextUnformatted("Isolated Hierarchy regression project");
        ImGui::TextUnformatted("No EditorLayer / no user Session / no scene renderer");ImGui::End();
        ImGui::Begin("Fixture Diagnostics");
        ImGui::Text("Objects: %zu  Selected: %zu",target.scene.game_objects().size(),target.selection.size());
        ImGui::Text("Undo: %zu  Redo: %zu  Revision: %llu",stack.undo_count(),stack.redo_count(),
            static_cast<unsigned long long>(target.revision.current_state_id()));
        ImGui::End();
        HierarchyPanelResult result;
        HierarchyPanelFrame f{&target.scene,target.selection,controller,stack,edit,context,result,
            project/"Fixture.scene",true,target.revision.is_modified(),true,false,frame};
        panel.draw(f);
        auto* window_state=ImGui::FindWindowByName(i18n::window("Hierarchy"));
        require(window_state!=nullptr,"Hierarchy window missing");
        hierarchy_bounds={window_state->Pos.x,window_state->Pos.y,window_state->Size.x,window_state->Size.y};
        search_position={window_state->Pos.x+25,window_state->DC.CursorStartPos.y+8};
        for(auto* child:GImGui->Windows)if(child->ParentWindow==window_state &&
            std::string(child->Name).find("##HierarchyRows")!=std::string::npos)row_origin=child->DC.CursorStartPos;
        // The test host replaces only EditorLayer's global undo routing. Panel
        // interaction and every mutation still use the real existing commands.
        if(ImGui::IsWindowFocused(ImGuiFocusedFlags_AnyWindow) &&
            should_route_scene_shortcuts(io.KeyCtrl,io.WantTextInput,edit.active(),
                ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId))) {
            if(ImGui::IsKeyPressed(ImGuiKey_Z,false))require(stack.undo(context).success,"host Undo failed");
            if(ImGui::IsKeyPressed(ImGuiKey_Y,false))require(stack.redo(context).success,"host Redo failed");
        }
        ImGui::Render();
        if(frame>3)require(ImGui::GetDrawData()->TotalVtxCount>500,"actual ImGui UI draw data missing");
        glViewport(0,0,width,height);glEnable(0x8DB9); // GL_FRAMEBUFFER_SRGB
        glClearColor(.02f,.02f,.02f,1);glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glFinish();
        std::vector<unsigned char> bottom_up(width*height*4);
        glReadBuffer(GL_BACK);glPixelStorei(GL_PACK_ALIGNMENT,1);
        glReadPixels(0,0,width,height,GL_RGBA,GL_UNSIGNED_BYTE,bottom_up.data());
        pixels.resize(bottom_up.size());
        for(int y=0;y<height;++y)std::copy_n(bottom_up.data()+(height-1-y)*width*4,width*4,pixels.data()+y*width*4);
        require(glGetError()==GL_NO_ERROR,"OpenGL draw/readback failed");
        glfwSwapBuffers(window);
    }
    void settle(int n=3) { for(int i=0;i<n;++i)draw(); }
    void mouse(ImVec2 p,bool down) {
        inputs.push_back({{"frame",frame},{"mouse",point(p)},{"left",down}});
        auto& io=ImGui::GetIO();io.AddMousePosEvent(p.x,p.y);io.AddMouseButtonEvent(0,down);draw();
    }
    void move(ImVec2 p) { inputs.push_back({{"frame",frame},{"move",point(p)}});ImGui::GetIO().AddMousePosEvent(p.x,p.y);draw(); }
    void key(ImGuiKey k,bool down) {
        inputs.push_back({{"frame",frame},{"key",int(k)},{"down",down}});
        ImGui::GetIO().AddKeyEvent(k,down);draw();
    }
    void press(ImGuiKey k) { key(k,true);key(k,false);settle(); }
    void text(const char* value) {inputs.push_back({{"frame",frame},{"text",value}});ImGui::GetIO().AddInputCharactersUTF8(value);settle();}
    ImVec2 row(int index,float fraction=.5f,float x=110) const {
        const auto geometry=hierarchy_row_geometry(0);
        return {row_origin.x+x,row_origin.y+index*hierarchy_row_stride()+fraction*geometry.height};
    }
    void click(ImVec2 p) { mouse(p,false);mouse(p,true);mouse(p,false);settle(); }
    void chord(ImGuiKey modifier,ImGuiKey key_code) { key(modifier,true);press(key_code);key(modifier,false);settle(); }
    void drag(ImVec2 from,ImVec2 to,bool release=true) {
        mouse(from,false);mouse(from,true);
        move({from.x+12,from.y+2});settle(2);
        require(ImGui::GetDragDropPayload()!=nullptr,"native ImGui row drag failed to start; do not substitute a payload");
        move({(from.x+to.x)*.5f,(from.y+to.y)*.5f});move(to);settle(3);
        if(release){mouse(to,false);settle();}
    }
    json geometry() const {
        const auto row_geometry=hierarchy_row_geometry(0);
        return {{"hierarchy",{hierarchy_bounds.x,hierarchy_bounds.y,hierarchy_bounds.z,hierarchy_bounds.w}},
            {"rows_origin",point(row_origin)},{"row_stride",hierarchy_row_stride()},
            {"indent",EditorTheme::metrics().hierarchy_indent},{"search",point(search_position)}};
    }
    void png(const fs::path& path,const std::vector<unsigned char>& data) {
        require(stbi_write_png(path.string().c_str(),width,height,4,data.data(),width*4)!=0,"PNG write failed");
    }
    void evidence(const std::string& name) {
        png(output/(name+".actual.png"),pixels);
        write_json(output/(name+".state.json"),state());
        write_json(output/(name+".geometry.json"),geometry());
        write_json(output/(name+".diagnostics.json"),{{"frame",frame},{"last_error",target.last_error},
            {"dangerous_operations_blocked",stack.dangerous_operations_blocked()},
            {"edit_active",edit.active()},{"active_imgui_id",GImGui->ActiveId}});
        write_json(output/"input-sequence.json",inputs);
    }
    void capture(const std::string& name) {
        if(self_check && name=="01-initial") {
            // Comparator-only negative test: a two-pixel semantic line is
            // within the global tolerance, but must fail the protected region.
            const int y=int(row(1).y);
            for(int dy=0;dy<2;++dy)for(int x=20;x<320;++x){const auto p=((y+dy)*width+x)*4;
                pixels[p]=255;pixels[p+1]=0;pixels[p+2]=255;}
        }
        checkpoint=name;evidence(name);
        const auto expected=golden/(name+".png");
        if(record) {
            const auto candidate=output/"candidate-baseline";
            fs::create_directories(candidate);png(candidate/(name+".png"),pixels);
            write_json(candidate/(name+".json"),{{"state",state()},{"geometry",geometry()}});
        } else {
            require(fs::exists(expected),"missing reviewed baseline: "+expected.string()+" (explicit --record required)");
            int w=0,h=0,n=0;auto* image=stbi_load(expected.string().c_str(),&w,&h,&n,4);
            require(image!=nullptr&&w==width&&h==height,"baseline dimensions/load");
            std::vector<unsigned char> diff(pixels.size());size_t bad=0, protected_bad=0, protected_size=0;
            for(int y=0;y<height;++y)for(int x=0;x<width;++x) {
                const size_t p=(size_t(y)*width+x)*4;int error=0;
                for(int c=0;c<3;++c)error=std::max(error,std::abs(int(pixels[p+c])-int(image[p+c])));
                const bool different=error>12;
                const bool protected_pixel=x>=hierarchy_bounds.x&&x<hierarchy_bounds.x+hierarchy_bounds.z&&
                    y>=hierarchy_bounds.y&&y<hierarchy_bounds.y+hierarchy_bounds.w;
                bad+=different;if(protected_pixel){++protected_size;protected_bad+=different;}
                diff[p]=different?255:static_cast<unsigned char>(pixels[p]/4);diff[p+1]=0;diff[p+2]=different?255:0;diff[p+3]=255;
            }
            stbi_image_free(image);
            png(output/(name+".diff.png"),diff);
            const bool global_ok=bad<=size_t(width*height*.001);
            const bool protected_ok=protected_bad<=size_t(protected_size*.0002);
            checkpoints.push_back({{"name",name},{"bad_pixels",bad},{"hierarchy_bad_pixels",protected_bad},
                {"global_ok",global_ok},{"protected_ok",protected_ok}});
            write_json(output/"comparison.json",checkpoints);
            require(global_ok&&protected_ok,"image regression: "+name);
            json baseline;std::ifstream(golden/(name+".json"))>>baseline;
            require(baseline.at("geometry")==geometry(),"geometry regression: "+name);
            require(baseline.at("state")==state(),"Scene/Selection/history/Revision regression: "+name);
        }
    }
    void verify(const std::string& name,const std::function<void()>& check) {
        checkpoint=name;move({800,120});settle();evidence(name);check();capture(name);
    }
    void selection(std::initializer_list<int> ids,int primary) {
        require(target.selection.size()==ids.size(),"selection size");
        for(int n:ids)require(target.selection.contains(id(n)),"selection membership");
        require(target.selection.primary_id()==id(primary),"primary selection");
    }
    void history(size_t undo,size_t redo,uint64_t revision) {
        require(stack.undo_count()==undo&&stack.redo_count()==redo,"command history count");
        require(target.revision.current_state_id()==revision,"Revision state");
    }
    void run() {
        const auto pristine=state();
        verify("01-initial",[&]{selection({4},4);history(0,0,1);require(panel.statistics().logical_rows==5,"initial roots");});
        click(row(0,.5f,8));
        verify("02-expanded",[&]{history(0,0,1);selection({4},4);require(panel.statistics().logical_rows==7,"expanded children");});
        click(row(0,.5f,8));
        verify("03-collapsed",[&]{require(state()==pristine,"fold observation must not mutate any authority");});
        click(search_position);text("Pump");
        verify("04-search",[&]{history(0,0,1);selection({4},4);require(panel.statistics().logical_rows==2,"search ancestor path");});
        click(search_position);chord(ImGuiMod_Ctrl,ImGuiKey_A);press(ImGuiKey_Backspace);
        verify("05-search-cleared",[&]{require(state()==pristine,"search clear restores complete initial state");});
        click(row(0,.5f,8));click(row(1));
        verify("06-single",[&]{selection({2},2);history(0,0,1);});
        key(ImGuiMod_Ctrl,true);click(row(4));key(ImGuiMod_Ctrl,false);
        verify("07-ctrl",[&]{selection({2,5},5);history(0,0,1);});
        click(row(1));key(ImGuiMod_Shift,true);click(row(3));key(ImGuiMod_Shift,false);
        verify("08-shift",[&]{selection({2,3,4},4);history(0,0,1);});
        click(row(1));press(ImGuiKey_F2);text("Pump renamed");press(ImGuiKey_Enter);
        verify("09-rename-commit",[&]{require(target.scene.game_object(id(2))->name()=="Pump renamed","name commit");selection({2},2);history(1,0,2);});
        click(row(1));press(ImGuiKey_F2);text("Discarded");press(ImGuiKey_Escape);
        verify("10-rename-cancel",[&]{require(target.scene.game_object(id(2))->name()=="Pump renamed","name cancel");selection({2},2);history(1,0,2);});
        click(row(4));const auto before_cancel=state();drag(row(4),row(0),false);
        capture("11-drag-preview");press(ImGuiKey_Escape);mouse(row(0),false);
        verify("12-drag-cancel",[&]{require(state()==before_cancel,"drag cancel must leave full state unchanged");});
        click(row(4));drag(row(4),row(0));
        verify("13-reparent",[&]{require(target.scene.game_object(id(5))->parent_id()==id(1),"drop parent");selection({5},5);history(2,0,3);});
        // Visible order: Equipment, Pump, Valve, Spare A, Outlet, Spare B, Tail.
        click(row(6));drag(row(6),row(4,.08f),false);history(2,0,3);capture("14a-insert-above-preview");
        mouse(row(4,.08f),false);settle();
        verify("14-insert-above",[&]{require(target.scene.query_hierarchy_location(id(7))->sibling_index==1,"above root index");selection({7},7);history(3,0,4);});
        // Equipment, Pump, Valve, Spare A, Tail, Outlet, Spare B.
        click(row(4));drag(row(4),row(6,.92f),false);history(3,0,4);capture("15a-insert-below-preview");
        mouse(row(6,.92f),false);settle();
        verify("15-insert-below",[&]{require(target.scene.query_hierarchy_location(id(7))->sibling_index==3,"below root index");selection({7},7);history(4,0,5);});
        // Move parent onto its child: actual invalid-drop tooltip must be visible.
        const auto before_invalid=state();drag(row(0),row(1),false);capture("16-cycle-prohibited");
        mouse(row(1),false);
        verify("17-cycle-no-partial",[&]{require(state().at("objects")==before_invalid.at("objects"),"cycle partial mutation");history(4,0,5);});
        click(row(6));press(ImGuiKey_Delete);
        verify("18-delete",[&]{require(!target.scene.game_object(id(7)),"Delete");require(target.selection.empty(),"delete clears removed selection");history(5,0,6);});
        // Focus a neutral area inside the panel, preserving the current selection.
        click(row(4));chord(ImGuiMod_Ctrl,ImGuiKey_Z);
        verify("19-undo",[&]{require(target.scene.game_object(id(7))!=nullptr,"Undo restores stable ID");selection({7},7);history(4,1,5);});
        click(row(4));chord(ImGuiMod_Ctrl,ImGuiKey_Y);
        verify("20-redo",[&]{require(!target.scene.game_object(id(7)),"Redo deletion");require(target.selection.empty(),"Redo clears removed selection");history(5,0,6);});
        // Two roots, real row source, injected resolver failure on the second
        // move only. The input path remains a real multi-object mouse drag.
        click(row(4));key(ImGuiMod_Ctrl,true);click(row(5));key(ImGuiMod_Ctrl,false);
        const auto before_failure=state();target.reparent_calls=0;target.fail_reparent=2;
        write_json(output/"21-batch-rollback.before.json",before_failure);
        drag(row(4),row(0));
        verify("21-batch-rollback",[&]{require(state()==before_failure,"failed batch must restore hierarchy/order/world/Selection/history/Revision");
            require(stack.dangerous_operations_blocked(),"existing InternalError safety policy");});
        {std::ifstream file(project/"Fixture.scene",std::ios::binary);const std::string contents(std::istreambuf_iterator<char>(file),{});
            require(contents==saved_scene,"test operations must not auto-save the fixture Scene");}
        require(!fs::exists(project/"Temp/isolated-session.json"),"unexpected Session write");
        if(record) {
            fs::create_directories(golden);
            for(const auto& file:fs::directory_iterator(output/"candidate-baseline"))
                fs::copy_file(file.path(),golden/file.path().filename(),fs::copy_options::overwrite_existing);
        }
        write_json(output/"result.json",{{"passed",true},{"checkpoints",23},{"record_mode",record},
            {"window_input","ImGui event injection, not OS SendInput"},{"imgui_row_mouse_drag",true},{"native_os_input",false},
            {"manual",{"full Editor Vulkan/DPI/native OS input","large models and source-node UI","cross-panel focus and native file dialogs"}}});
    }
};
} // namespace

int run_hierarchy_ui_tests(int argc,char** argv) {
    bool record=false,visible=false,self_check=false;
    for(int i=2;i<argc;++i){const std::string arg=argv[i];if(arg=="--record")record=true;
        else if(arg=="--visible")visible=true;else if(arg=="--self-check-diff")self_check=true;
        else {std::cerr<<"Unknown Hierarchy UI argument: "<<arg<<'\n';return 1;}}
    if(record&&self_check){std::cerr<<"Record and comparator fault injection are mutually exclusive\n";return 1;}
    const auto output=fs::path(HIERARCHY_UI_OUTPUT_ROOT)/std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    std::unique_ptr<Harness> h;
    try {h=std::make_unique<Harness>(output,record,visible,self_check);h->run();
        require(!self_check,"Comparator self-check failed: injected line was accepted");
        std::cout<<"Hierarchy UI regression passed; artifacts: "<<h->output<<'\n';return 0;
    }catch(const std::exception& error){
        std::cerr<<error.what()<<'\n';
        if(h){try{if(!h->record&&!fs::exists(h->output/(h->checkpoint+".diff.png"))){try{h->capture(h->checkpoint);}catch(...) {}}
            h->evidence(h->checkpoint+"-failure");write_json(h->output/"failure.json",{{"error",error.what()},
            {"checkpoint",h->checkpoint},{"frame",h->frame},{"state",h->state()},{"resolver_error",h->target.last_error}});
            std::cerr<<"Failure artifacts: "<<h->output<<'\n';}catch(...) {}}
        else {fs::create_directories(output);write_json(output/"failure.json",{{"startup",true},{"error",error.what()}});}
        if(self_check && std::string(error.what())=="image regression: 01-initial" &&
            fs::exists(output/"01-initial.diff.png")&&fs::exists(output/"input-sequence.json")&&fs::exists(output/"failure.json")) {
            if(!h || h->checkpoints.empty() || !h->checkpoints.back().at("global_ok").get<bool>() ||
                h->checkpoints.back().at("protected_ok").get<bool>())return 1;
            write_json(output/"self-check.json",{{"passed",true},{"purpose","comparator and failure evidence only; not a production mouse sequence"}});
            std::cout<<"Comparator rejected protected two-pixel line; evidence verified: "<<output<<'\n';return 0;
        }
        return std::string(error.what()).starts_with("ENV:")?77:1;
    }
}
