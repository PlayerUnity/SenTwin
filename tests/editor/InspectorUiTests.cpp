#define GLFW_INCLUDE_NONE
#include "HierarchyTestTarget.h"
#include "editor/InspectorPanel.h"
#include "editor/ComponentPropertyCommand.h"
#include "editor/TransformCommand.h"
#include "editor/AddComponentCommand.h"
#include "editor/RemoveComponentCommand.h"
#include "editor/SetMaterialReferenceCommand.h"
#include "editor/EditorTheme.h"
#include "editor/EditorI18n.h"
#include "editor/EditorShortcutRouting.h"
#include "scene/ComponentPropertyRegistry.h"
#include "scene/CameraComponent.h"
#include "scene/DirectionalLightComponent.h"
#include "scene/MeshRendererComponent.h"
#include "core/ProjectContext.h"
#include "assets/MaterialAssetSerializer.h"
#include <GLFW/glfw3.h>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif
#include <GL/gl.h>
#include <imgui_internal.h>
#include <imgui_impl_opengl3.h>
#include <stb_image.h>
#include <stb_image_write.h>
#include <nlohmann/json.hpp>
#include <fstream>
#include <chrono>

namespace {
using namespace sentwin::editor;
using namespace sentwin::scene;
using nlohmann::json;
namespace fs=std::filesystem;
constexpr int width=1000,height=1200;
void require(bool value,const std::string& why){if(!value)throw std::runtime_error(why);}
void write_json(const fs::path& path,const json& value){std::ofstream(path)<<value.dump(2)<<'\n';}
struct Target:sentwin::tests::HierarchyTestTarget,IComponentPropertyCommandTargetResolver,
    IAddComponentCommandTargetResolver,IRemoveComponentCommandTargetResolver,ISetMaterialReferenceCommandTargetResolver,ITransformCommandTargetResolver {
    bool fail_property=false;
    EditorCommandResult apply_transform(const GameObjectId& id,const Transform& value)override {
        auto* o=scene.game_object(id);auto* transform=o?o->component<TransformComponent>():nullptr;
        if(!transform)return EditorCommandResult::failed("missing Transform");
        transform->local_transform()=value;scene.notify_game_object_changed(id);return EditorCommandResult::ok();
    }
    EditorCommandResult validate_component_property(const GameObjectId& id,ComponentType type,ComponentPropertyId property,const ComponentPropertyValue& value)const override {
        const auto r=validate_property_value(scene,id,type,property,value);return r.success?EditorCommandResult::ok():EditorCommandResult::failed(r.error);
    }
    EditorCommandResult write_component_property(const GameObjectId& id,ComponentType type,ComponentPropertyId property,const ComponentPropertyValue& value)override {
        if(fail_property)return EditorCommandResult::failed("controlled property failure",EditorCommandError::InvalidProperty);
        const auto r=write_property(scene,id,type,property,value);return r.success?EditorCommandResult::ok():EditorCommandResult::failed(r.error);
    }
    EditorCommandResult capture_component_for_command(const GameObjectId& id,ComponentType type,ComponentSnapshot& value)const override {
        const auto* o=scene.game_object(id);const auto* c=o?o->component(type):nullptr;
        const auto snapshot=c?capture_component_snapshot(*c):std::nullopt;
        if(!snapshot)return EditorCommandResult::failed("missing component");value=*snapshot;return EditorCommandResult::ok();
    }
    EditorCommandResult add_component_for_command(const GameObjectId& id,ComponentType type,ComponentSnapshot& value)override {
        const auto r=scene.add_component(id,type);return r.success()?capture_component_for_command(id,type,value):EditorCommandResult::failed(r.diagnostic);
    }
    EditorCommandResult remove_component_for_command(const GameObjectId& id,ComponentType type)override {
        const auto r=scene.remove_component(id,type);return r.success()?EditorCommandResult::ok():EditorCommandResult::failed(r.diagnostic);
    }
    EditorCommandResult restore_component_for_command(const GameObjectId& id,const ComponentSnapshot& value)override {
        const auto r=scene.restore_component(id,value);return r.success()?EditorCommandResult::ok():EditorCommandResult::failed(r.diagnostic);
    }
    EditorCommandResult validate_material_reference(const GameObjectId& id,const AssetReferenceSlot& slot,const AssetReferenceValue& value)const override {
        const auto r=validate_asset_reference(scene,id,slot,value);return r.success?EditorCommandResult::ok():EditorCommandResult::failed(r.error);
    }
    EditorCommandResult write_material_reference(const GameObjectId& id,const AssetReferenceSlot& slot,const AssetReferenceValue& value)override {
        const auto r=write_asset_reference(scene,id,slot,value);
        return r.success&&scene.resolve_material_reference_binding(id,slot.slot_index)?EditorCommandResult::ok():EditorCommandResult::failed(r.error);
    }
};
class Harness {
public:
    Target target;HierarchyController names;InspectorPanel panel;EditorCommandStack stack;EditorEditSession edit;
    EditorCommandContext context{"inspector-ui-project","inspector-ui-scene",1,&target};GameObjectId id;
    GLFWwindow* window=nullptr;bool renderer=false,docked=false,record=false,self_check=false,candidates=false;
    fs::path output,golden,project;std::string checkpoint="startup",saved_scene;
    json inputs=json::array(),comparisons=json::array(),locations=json::object();uint64_t frame=0;
    std::vector<unsigned char> pixels;ImVec4 bounds{};
    Harness(bool recording,bool fault,bool capture_candidates=false):record(recording),self_check(fault),candidates(capture_candidates) {
        output=fs::path(HIERARCHY_UI_OUTPUT_ROOT).parent_path()/"InspectorUi"/std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
        golden=fs::path(HIERARCHY_UI_SOURCE_ROOT)/"tests/editor/fixtures/inspector-ui";
        // RUN_SERIAL tests own this fixture. Keep displayed resource paths stable;
        // timestamped evidence remains per-run and no user Session is consulted.
        project=fs::path(HIERARCHY_UI_OUTPUT_ROOT).parent_path()/"InspectorUi/FixtureProject";
        fs::create_directories(project/"assets");Log::init(output/"logs","SenTwinInspectorUiTests");
        auto pc=sentwin::core::ProjectContext::legacy_development(project,"Inspector UI fixture",context.project_id);
        pc.editor_session_file=project/"Temp/isolated-session.json";target.scene.set_project_context(pc);
        sentwin::assets::RuntimeAssetRegistrySnapshot registry;registry.project_uuid=context.project_id;
        sentwin::assets::AssetRegistryEntry material;material.handle.uuid="ui-material";material.type=sentwin::assets::AssetType::Material;material.relative_path="Fixture.mat";
        require(registry.assets.register_asset(material)==sentwin::assets::AssetRegistrationResult::Added,"fixture registry");
        MaterialAsset value;value.handle=material.handle;value.name="Fixture Material";
        require(MaterialAssetSerializer::save(value,pc.assets_root/"Fixture.mat"),"fixture material save");
        require(target.scene.asset_manager().install_runtime_registry_snapshot(pc,std::move(registry)),"isolated registry");
        target.scene.asset_manager().register_material_asset(value);
        auto snapshot=target.scene.make_game_object_snapshot(GameObjectSnapshotKind::Empty);
        snapshot.id=GameObjectId::from_string("10000000-0000-4000-8000-000000000001");snapshot.name="Equipment";snapshot.transform.position={1,2,3};
        id=snapshot.id;require(target.scene.restore_game_object_snapshot(snapshot),"fixture object");
        object()->add_component<CameraComponent>();object()->add_component<DirectionalLightComponent>();
        auto* mesh=object()->add_component<MeshRendererComponent>();mesh->material_ref().handle.uuid="missing-material";
        target.selection.select(id);target.revision_enabled=true;target.revision.initialize_clean();stack.set_scope(context.command_scope());
        require(target.scene.save_to_file(project/"Fixture.scene"),"fixture save");
        {std::ifstream f(project/"Fixture.scene",std::ios::binary);saved_scene.assign(std::istreambuf_iterator<char>(f),{});}
        require(glfwInit()==GLFW_TRUE,"native GLFW initialization failed");
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR,3);glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR,3);glfwWindowHint(GLFW_VISIBLE,GLFW_FALSE);
        // Equal GLFW limits below fix the extent. GLFW ignores size limits for
        // a non-resizable window, leaving Win32's desktop-sized maximum in force.
        glfwWindowHint(GLFW_RESIZABLE,GLFW_TRUE);glfwWindowHint(GLFW_SCALE_TO_MONITOR,GLFW_FALSE);glfwWindowHint(GLFW_SAMPLES,0);glfwWindowHint(GLFW_SRGB_CAPABLE,GLFW_TRUE);
        window=glfwCreateWindow(width,height,"SenTwin Inspector UI regression",nullptr,nullptr);require(window!=nullptr,"native OpenGL window unavailable");
        // Win32 may cap the initial client height to the current monitor even
        // for a hidden window. Restore this fixture's reviewed pixel extent;
        // do not resize the baseline or change system DPI/display settings.
        glfwSetWindowSizeLimits(window,width,height,width,height);
        glfwSetWindowSize(window,width,height);glfwPollEvents();
        glfwMakeContextCurrent(window);glfwSwapInterval(0);int w=0,h=0;glfwGetFramebufferSize(window,&w,&h);
        if(w!=width || h!=height) {
            int client_width=0,client_height=0,work_x=0,work_y=0,work_width=0,work_height=0;
            float scale_x=0,scale_y=0;
            glfwGetWindowSize(window,&client_width,&client_height);
            glfwGetWindowContentScale(window,&scale_x,&scale_y);
            if(auto* monitor=glfwGetPrimaryMonitor())glfwGetMonitorWorkarea(monitor,&work_x,&work_y,&work_width,&work_height);
            write_json(output/"window-geometry-failure.json",{{"requested",{width,height}},
                {"client",{client_width,client_height}},{"framebuffer",{w,h}},
                {"content_scale",{scale_x,scale_y}},{"monitor_work_area",{work_x,work_y,work_width,work_height}}});
        }
        require(w==width&&h==height,"fixed fixture framebuffer required: requested="+std::to_string(width)+"x"+
            std::to_string(height)+", actual="+std::to_string(w)+"x"+std::to_string(h));
        ImGui::CreateContext();auto& io=ImGui::GetIO();io.IniFilename=nullptr;io.LogFilename=nullptr;io.ConfigFlags=ImGuiConfigFlags_DockingEnable;
        io.ConfigDpiScaleFonts=false;io.ConfigDpiScaleViewports=false;io.ConfigInputTextCursorBlink=false;io.DisplaySize={width,height};io.DisplayFramebufferScale={1,1};io.DeltaTime=1.f/60;
        io.MouseDoubleClickTime=.01f;
        const auto font=fs::path(HIERARCHY_UI_SOURCE_ROOT)/"assets/editor/fonts/Inter-Regular.otf";
        require(io.Fonts->AddFontFromFileTTF(font.string().c_str(),14)!=nullptr,"fixed font unavailable");
        i18n::set_locale(i18n::Locale::English);EditorTheme::apply(1);ImGui::GetStyle().FontScaleDpi=1;ImGui::GetStyle().FontScaleMain=1;
        require(ImGui_ImplOpenGL3_Init("#version 330"),"OpenGL backend unavailable");renderer=true;
        write_json(output/"environment.json",{{"window",{width,height}},{"dpi",1},{"font","Inter-Regular.otf 14px"},{"font_bytes",fs::file_size(font)},
            {"theme","EditorTheme::apply(1)"},{"imgui",IMGUI_VERSION},{"renderer",reinterpret_cast<const char*>(glGetString(GL_RENDERER))},
            {"session","isolated; IniFilename=null"},{"input","ImGui AddMouse/AddKey queue, not OS SendInput"},{"masks",json::array()},
            {"channel_tolerance",12},{"protected_bad_fraction",.0002}});
        settle(6);
    }
    ~Harness(){if(renderer)ImGui_ImplOpenGL3_Shutdown();if(ImGui::GetCurrentContext())ImGui::DestroyContext();if(window)glfwDestroyWindow(window);glfwTerminate();}
    GameObject* object(){return target.scene.game_object(id);}
    float fov(){return std::get<float>(*read_property(target.scene,id,ComponentType::Camera,ComponentPropertyId::CameraFieldOfViewDegrees).value);}
    float intensity(){return std::get<float>(*read_property(target.scene,id,ComponentType::DirectionalLight,ComponentPropertyId::DirectionalLightIntensity).value);}
    json state(){
        const auto t=object()->component<TransformComponent>()->local_transform();
        return {{"id",id.value()},{"name",object()->name()},{"active",object()->active()},
            {"position",{t.position.x,t.position.y,t.position.z}},{"scale",{t.scale.x,t.scale.y,t.scale.z}},
            {"fov",fov()},{"intensity",intensity()},{"material",object()->component<MeshRendererComponent>()->material_ref().handle.uuid},
            {"box_collider",object()->has_component(ComponentType::BoxCollider)},{"selection",target.selection.primary_id().value()},
            {"undo",stack.undo_count()},{"redo",stack.redo_count()},{"revision",target.revision.current_state_id()},
            {"next_revision",target.revision.next_state_id()},{"dirty",target.revision.is_modified()},{"edit_active",edit.active()}};
    }
    void draw(bool image=false){
        ++frame;glfwPollEvents();ImGui_ImplOpenGL3_NewFrame();ImGui::GetIO().DeltaTime=1.f/60;ImGui::NewFrame();
        const auto dock=ImGui::DockSpaceOverViewport(0,ImGui::GetMainViewport());
        if(!docked){ImGui::DockBuilderRemoveNode(dock);ImGui::DockBuilderAddNode(dock,ImGuiDockNodeFlags_DockSpace);ImGui::DockBuilderSetNodeSize(dock,{width,height});
            ImGuiID right=0,left=0;ImGui::DockBuilderSplitNode(dock,ImGuiDir_Right,.68f,&right,&left);
            ImGui::DockBuilderDockWindow(i18n::window("Inspector"),right);ImGui::DockBuilderDockWindow("Fixture Scene",left);ImGui::DockBuilderFinish(dock);docked=true;}
        ImGui::Begin("Fixture Scene");ImGui::TextUnformatted("Isolated Scene / no scene renderer");ImGui::Text("Object: %s",object()->name().c_str());
        ImGui::Text("Undo: %zu  Redo: %zu",stack.undo_count(),stack.redo_count());ImGui::Text("Revision: %llu",static_cast<unsigned long long>(target.revision.current_state_id()));ImGui::End();
        InspectorPanelFrame f{&target.scene,target.selection,names,stack,edit,context,true,false,{},{}};InspectorPanelResult result;panel.draw(f,result);
        if(result.component){const auto applied=InspectorObjectController::component(target.scene,stack,edit,context,*result.component,nullptr,nullptr,true);require(applied.command.success,"component operation: "+applied.command.error);}
        auto* inspector=ImGui::FindWindowByName(i18n::window("Inspector"));require(inspector!=nullptr,"actual Inspector window missing");bounds={inspector->Pos.x,inspector->Pos.y,inspector->Size.x,inspector->Size.y};
        auto& io=ImGui::GetIO();
        if(ImGui::IsWindowFocused(ImGuiFocusedFlags_AnyWindow)&&should_route_scene_shortcuts(io.KeyCtrl,io.WantTextInput,edit.active(),ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId))) {
            if(ImGui::IsKeyPressed(ImGuiKey_Z,false))require(stack.undo(context).success,"host Undo");if(ImGui::IsKeyPressed(ImGuiKey_Y,false))require(stack.redo(context).success,"host Redo");
        }
        ImGui::Render();if(frame>3)require(ImGui::GetDrawData()->TotalVtxCount>300,"actual ImGui Inspector geometry missing");
        glViewport(0,0,width,height);glEnable(0x8DB9);glClearColor(.02f,.02f,.02f,1);glClear(GL_COLOR_BUFFER_BIT);ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        if(!image)return;
        glFinish();
        std::vector<unsigned char> bottom(width*height*4);glReadBuffer(GL_BACK);glPixelStorei(GL_PACK_ALIGNMENT,1);glReadPixels(0,0,width,height,GL_RGBA,GL_UNSIGNED_BYTE,bottom.data());pixels.resize(bottom.size());
        for(int y=0;y<height;++y)std::copy_n(bottom.data()+(height-1-y)*width*4,width*4,pixels.data()+y*width*4);require(glGetError()==GL_NO_ERROR,"Inspector screenshot readback");glfwSwapBuffers(window);
    }
    void settle(int n=3){for(int i=0;i<n;++i)draw();}
    void mouse(ImVec2 p,bool down){inputs.push_back({{"frame",frame},{"mouse",{p.x,p.y}},{"left",down}});auto& io=ImGui::GetIO();io.AddMousePosEvent(p.x,p.y);io.AddMouseButtonEvent(0,down);draw();}
    void click(ImVec2 p){mouse(p,false);mouse(p,true);mouse(p,false);settle();}
    void key(ImGuiKey k,bool down){inputs.push_back({{"frame",frame},{"key",int(k)},{"down",down}});ImGui::GetIO().AddKeyEvent(k,down);draw();}
    void press(ImGuiKey k){key(k,true);key(k,false);settle();}
    void chord(ImGuiKey modifier,ImGuiKey k){key(modifier,true);press(k);key(modifier,false);settle();}
    void text(const char* value){inputs.push_back({{"frame",frame},{"text",value}});ImGui::GetIO().AddInputCharactersUTF8(value);draw();}
    ImVec2 locate(const char* label,std::optional<ComponentType> component={}){
        const auto* w=ImGui::FindWindowByName(i18n::window("Inspector"));auto seed=w->ID;
        if(component){const int c=int(*component);seed=ImHashData(&c,sizeof(c),seed);}const auto wanted=ImHashStr(label,0,seed);
        // Resource actions can be as narrow as one icon near the right edge.
        // Find their actual ImGui IDs by hovering the rendered controls.
        std::vector<float> columns{bounds.x+16,bounds.x+130,bounds.x+bounds.z-18};
        for(float x=bounds.x+32;x<bounds.x+bounds.z-16;x+=64)columns.push_back(x);
        for(float offset=26;offset<=78;offset+=8)columns.push_back(bounds.x+bounds.z-offset);
        for(float y=bounds.y+28;y<height-15;y+=4)for(float x:columns) {
            mouse({x,y},false);if(GImGui->HoveredId==wanted){locations[label]={x,y};return {x,y};}
        }throw std::runtime_error(std::string("native Inspector item not found: ")+label);
    }
    ImVec2 position_x(){auto* w=ImGui::FindWindowByName(i18n::window("Inspector"));auto* table=ImGui::TableFindByID(w->GetID("##TransformFields"));require(table!=nullptr,"Transform table");
        ImVec2 p{table->Columns[1].WorkMinX+20,table->OuterRect.Min.y+ImGui::GetFrameHeight()*.5f+ImGui::GetStyle().CellPadding.y};locations["TransformPosition.X"]={p.x,p.y};return p;}
    void png(const fs::path& path,const std::vector<unsigned char>& data){require(stbi_write_png(path.string().c_str(),width,height,4,data.data(),width*4)!=0,"PNG write");}
    json geometry(){return {{"inspector",{bounds.x,bounds.y,bounds.z,bounds.w}},{"locations",locations}};}
    void evidence(){png(output/(checkpoint+".actual.png"),pixels);write_json(output/(checkpoint+".state.json"),state());write_json(output/(checkpoint+".geometry.json"),geometry());write_json(output/"input-sequence.json",inputs);}
    void capture(const std::string& name){checkpoint=name;mouse({80,1100},false);settle();draw(true);
        std::vector<unsigned char> clean_frame;
        if (self_check && name == "01-initial") {
            // Isolate the injected corruption from any pending baseline review.
            clean_frame = pixels;
            for(int y=80;y<82;++y)for(int x=int(bounds.x)+10;x<int(bounds.x)+250;++x){const auto p=(y*width+x)*4;pixels[p]=255;pixels[p+1]=0;pixels[p+2]=255;}
        }
        evidence();
        if(candidates){
            // Explicit review artifacts ONLY. Still compare all authoritative
            // Scene/Selection/history values to the old reviewed checkpoint.
            // Geometry/pixels remain candidates, never overwrite a baseline.
            json baseline;std::ifstream(golden/(name+".json"))>>baseline;
            require(baseline.at("state")==state(),"candidate Scene/Selection/history/Revision regression: "+name);
            fs::create_directories(output/"candidate-baseline");png(output/"candidate-baseline"/(name+".png"),pixels);
            write_json(output/"candidate-baseline"/(name+".json"),{{"state",state()},{"geometry",geometry()}});return;
        }
        if(record){fs::create_directories(output/"candidate-baseline");png(output/"candidate-baseline"/(name+".png"),pixels);write_json(output/"candidate-baseline"/(name+".json"),{{"state",state()},{"geometry",geometry()}});return;}
        int w=0,h=0,n=0;
        std::unique_ptr<unsigned char, decltype(&stbi_image_free)> expected(nullptr, stbi_image_free);
        if (clean_frame.empty()) {
            expected.reset(stbi_load((golden/(name+".png")).string().c_str(),&w,&h,&n,4));
            require(expected&&w==width&&h==height,"missing/different reviewed Inspector baseline: "+name);
        }
        const auto* clean_pixels = clean_frame.empty() ? expected.get() : clean_frame.data();
        size_t bad=0,protected_bad=0,protected_size=0;std::vector<unsigned char> diff(pixels.size());
        for(int y=0;y<height;++y)for(int x=0;x<width;++x){const auto p=(y*width+x)*4;int delta=0;for(int c=0;c<3;++c)delta=std::max(delta,std::abs(int(pixels[p+c])-int(clean_pixels[p+c])));const bool different=delta>12;
            bad+=different;if(x>=bounds.x&&x<bounds.x+bounds.z&&y>=bounds.y&&y<bounds.y+bounds.w){++protected_size;protected_bad+=different;}
            diff[p]=different?255:pixels[p]/4;diff[p+1]=0;diff[p+2]=different?255:0;diff[p+3]=255;}
        png(output/(name+".diff.png"),diff);const bool image_ok=bad<=size_t(width*height*.001)&&protected_bad<=size_t(protected_size*.0002);
        comparisons.push_back({{"name",name},{"bad_pixels",bad},{"protected_bad_pixels",protected_bad},{"global_ok",bad<=size_t(width*height*.001)},
            {"protected_ok",protected_bad<=size_t(protected_size*.0002)},{"image_ok",image_ok}});write_json(output/"comparison.json",comparisons);
        require(image_ok,"image regression: "+name);json baseline;std::ifstream(golden/(name+".json"))>>baseline;
        require(baseline.at("state")==state(),"Inspector Scene/Selection/history/Revision regression: "+name);require(baseline.at("geometry")==geometry(),"Inspector geometry regression: "+name);
    }
    void history_delta(size_t before,size_t count=1){require(stack.undo_count()==before+count&&!edit.active(),"one user operation/history entry");require(target.selection.primary_id()==id,"Inspector changed selection authority");}
    void run(){
        capture("01-initial");const auto initial=state();
        const auto n=locate("##GameObjectName");click(n);chord(ImGuiMod_Ctrl,ImGuiKey_A);text("Renamed Equipment");press(ImGuiKey_Enter);
        require(object()->name()=="Renamed Equipment","native Name submission");history_delta(0);capture("02-name");
        chord(ImGuiMod_Ctrl,ImGuiKey_Z);require(state().at("name")==initial.at("name")&&stack.undo_count()==0,"Name Undo through host key input");
        chord(ImGuiMod_Ctrl,ImGuiKey_Y);require(object()->name()=="Renamed Equipment"&&stack.undo_count()==1,"Name Redo");
        const auto active=object()->active();click(locate("##InspectorObjectActive"));require(object()->active()!=active,"native Active checkbox");history_delta(1);capture("03-active");
        const auto p=position_x();const auto position=object()->component<TransformComponent>()->local_position();mouse(p,true);mouse({p.x+40,p.y},true);mouse({p.x+40,p.y},false);settle();
        require(object()->component<TransformComponent>()->local_position()!=position,"native Transform drag");history_delta(2);capture("04-transform");
        auto f=locate("FOV");const auto before=fov();mouse(f,true);mouse({f.x+24,f.y},true);mouse({f.x+24,f.y},false);settle();require(fov()!=before,"native Camera drag");history_delta(3);capture("05-camera");
        f=locate("FOV");const auto cancel=state();mouse(f,true);mouse({f.x+20,f.y},true);key(ImGuiKey_Escape,true);key(ImGuiKey_Escape,false);mouse({f.x+20,f.y},false);settle();
        require(fov()==cancel.at("fov").get<float>()&&stack.undo_count()==4&&!edit.active(),"native continuous edit Escape restores value/history");capture("06-cancel");
        f=locate("Intensity");const auto light=intensity();mouse(f,true);mouse({f.x+24,f.y},true);mouse({f.x+24,f.y},false);settle();require(intensity()!=light,"native Light drag");history_delta(4);capture("07-light");
        click(locate("Select Material..."));require(!GImGui->OpenPopupStack.empty(),"native material picker");press(ImGuiKey_Enter);
        require(object()->component<MeshRendererComponent>()->material_ref().handle.uuid=="ui-material","resource Picker selects by UUID");history_delta(5);capture("08-resource");
        click(locate("Add Component"));require(!GImGui->OpenPopupStack.empty(),"native Add component picker");text("Box Collider");press(ImGuiKey_Enter);
        require(object()->has_component(ComponentType::BoxCollider),"native component Add");history_delta(6);capture("09-add");
        click(locate("...",ComponentType::BoxCollider));require(!GImGui->OpenPopupStack.empty(),"native component menu");settle();auto* menu=GImGui->OpenPopupStack.back().Window;require(menu!=nullptr,"component popup");
        click({menu->Pos.x+40,menu->DC.CursorStartPos.y+8});require(!object()->has_component(ComponentType::BoxCollider),"native component Remove");history_delta(7);capture("10-remove");
        chord(ImGuiMod_Ctrl,ImGuiKey_Z);require(object()->has_component(ComponentType::BoxCollider)&&stack.undo_count()==7,"Remove Undo");capture("11-undo");
        chord(ImGuiMod_Ctrl,ImGuiKey_Y);require(!object()->has_component(ComponentType::BoxCollider)&&stack.undo_count()==8,"Remove Redo");capture("12-redo");
        const auto failed=state();target.fail_property=true;f=locate("FOV");mouse(f,true);mouse({f.x+20,f.y},true);mouse({f.x+20,f.y},false);target.fail_property=false;settle();
        require(state()==failed,"failed property input partially modified Scene/history");capture("13-failed-input");
        {std::ifstream file(project/"Fixture.scene",std::ios::binary);const std::string contents(std::istreambuf_iterator<char>(file),{});require(contents==saved_scene,"fixture Scene auto-saved");}
        require(!fs::exists(project/"Temp/isolated-session.json"),"user Session side effect");
        if(record){fs::create_directories(golden);for(const auto& file:fs::directory_iterator(output/"candidate-baseline"))fs::copy_file(file.path(),golden/file.path().filename(),fs::copy_options::overwrite_existing);}
        write_json(output/"result.json",{{"passed",!candidates},{"candidate_review_only",candidates},{"checkpoints",13},{"record",record},{"native_os_input",false},{"actual_imgui",true},
            {"manual",{"Vulkan Editor","cross-panel drag","high DPI","GPU previews","lifecycle combinations"}}});
    }
};
}
int run_inspector_ui_tests(int argc,char** argv){
    bool record=false,fault=false,candidates=false;for(int i=2;i<argc;++i){const std::string arg=argv[i];if(arg=="--record")record=true;else if(arg=="--self-check-diff")fault=true;else if(arg=="--capture-candidates")candidates=true;else return 1;}
    if((record&&fault)||(candidates&&(record||fault)))return 1;std::unique_ptr<Harness> h;
    try{h=std::make_unique<Harness>(record,fault,candidates);h->run();require(!fault,"comparator accepted protected corruption");std::cout<<"Inspector UI artifacts: "<<h->output<<'\n';return 0;}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';if(h){try{
            if(!fault){h->draw(true);h->png(h->output/"failure.actual.png",h->pixels);}
            h->evidence();write_json(h->output/"failure.json",{{"error",e.what()},{"checkpoint",h->checkpoint},{"state",h->state()},{"last_error",h->target.last_error}});
            std::cerr<<"Inspector failure artifacts: "<<h->output<<'\n';}catch(...) {}}
        if(fault&&h&&std::string(e.what())=="image regression: 01-initial"&&fs::exists(h->output/"01-initial.diff.png")&&
            !h->comparisons.empty()&&h->comparisons.back().at("global_ok").get<bool>()&&!h->comparisons.back().at("protected_ok").get<bool>()){
            write_json(h->output/"self-check.json",{{"passed",true},{"purpose","protected screenshot comparator failure evidence"}});return 0;}return 1;}
}
