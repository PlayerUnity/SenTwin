#include "editor/InspectorEditController.h"
#include "editor/TransformComponentDrawer.h"
#include "editor/TransformCommand.h"
#include "HierarchyTestTarget.h"
#include "editor/EditorI18n.h"
#include "editor/EditorTheme.h"
#include "core/ProjectContext.h"
#include "scene/MeshRendererComponent.h"
#include "scene/ModelComponent.h"
#include <imgui_internal.h>
#include <limits>
#include <cmath>

namespace {
using namespace sentwin::editor;
void check(bool ok,const char* why) {if(!ok)throw std::runtime_error(why);}
bool matrix_near(const glm::mat4& a,const glm::mat4& b) {
    for(int c=0;c<4;++c)for(int r=0;r<4;++r)if(std::abs(a[c][r]-b[c][r])>.001f)return false;return true;
}
bool vector_near(glm::vec3 a,glm::vec3 b) {return glm::all(glm::lessThanEqual(glm::abs(a-b),glm::vec3(.001f)));}
struct Target : sentwin::tests::HierarchyTestTarget,ITransformCommandTargetResolver {
    EditorCommandResult apply_transform(const GameObjectId& id,const Transform& value) override {
        auto* object=scene.game_object(id);auto* component=object?object->component<TransformComponent>():nullptr;
        if(!component)return EditorCommandResult::failed("Missing Transform",EditorCommandError::ComponentMissing);
        component->local_transform()=value;scene.notify_game_object_changed(id);return EditorCommandResult::ok();
    }
};
struct Fixture {
    Target target;
    EditorCommandStack stack;
    EditorEditSession session;
    EditorCommandContext context{"transform-project","transform-scene",1,&target};
    GameObjectId id,parent;
    Fixture() {
        const auto root=std::filesystem::temp_directory_path()/"sentwin_transform_tests"/
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        std::filesystem::create_directories(root/"assets");
        target.scene.set_project_context(sentwin::core::ProjectContext::legacy_development(root,"Transform fixture",context.project_id));
        target.scene.initialize_asset_manager();
        parent=target.scene.create_game_object("Parent").id();id=target.scene.create_game_object("Child").id();
        target.scene.game_object(parent)->add_component<TransformComponent>();
        target.scene.game_object(id)->add_component<TransformComponent>();
        check(target.scene.set_game_object_parent(id,parent),"fixture parent");
        target.selection.select(id);target.revision_enabled=true;target.revision.initialize_clean();stack.set_scope(context.command_scope());
    }
    InspectorTransformTarget identity() const {return {context.command_scope(),id};}
    Transform local() const {
        const auto value=InspectorEditController::read_local(target.scene,identity(),context.command_scope());
        check(value.has_value(),"fixture must contain a valid scoped Transform");
        return *value;
    }
    EditorCommandResult apply(TransformCommandOperation op,int axis,Transform value,InspectorTransformItemEvent event) {
        return InspectorEditController::apply(target.scene,stack,session,context,{identity(),op,axis,value,event},true).command;
    }
    EditorCommandResult finish() {return InspectorEditController::finish_active(&target.scene,stack,session,context).command;}
};
void coordination_tests() {
    Fixture f;const Transform initial=f.local();
    for(auto op:{TransformCommandOperation::Position,TransformCommandOperation::Rotation,TransformCommandOperation::Scale}) {
        const auto revision=f.target.revision.current_state_id(),count=f.stack.undo_count();Transform after=initial;
        if(op==TransformCommandOperation::Position)after.position={1.125f,-2.75f,3.333f};
        else if(op==TransformCommandOperation::Rotation)after.set_euler_degrees({20.f,35.f,-70.f});
        else after.scale={-2.f,3.f,.5f};
        check(f.apply(op,0,initial,{true}).success,"begin Transform");
        check(f.apply(op,0,after,{false,false,false,false,true}).success,"preview Transform");
        check(equal_transform_snapshot(f.local(),after)&&f.stack.undo_count()==count&&
            f.target.revision.current_state_id()==revision,"preview uses unique session, no history/Revision");
        check(f.apply(op,0,after,{false,true}).success&&!f.session.active()&&f.stack.undo_count()==count+1,"release one history");
        check(f.stack.undo(f.context).success&&equal_transform_snapshot(f.local(),initial),"Transform Undo");
        check(f.stack.redo(f.context).success&&equal_transform_snapshot(f.local(),after),"Transform Redo");
        check(f.stack.undo(f.context).success,"restore fixture");
    }
    check(f.apply(TransformCommandOperation::Position,0,initial,{true}).success,"activate unchanged");
    check(f.apply(TransformCommandOperation::Position,0,initial,{false,true}).success&&f.stack.undo_count()==0,"no-change no history");
    Transform after=initial;after.position.x=10.f;
    check(f.apply(TransformCommandOperation::Position,0,after,{true,false,false,false,true}).success,"begin multi-preview");
    after.position.x=20.f;check(f.apply(TransformCommandOperation::Position,0,after,{false,false,false,false,true}).success,"second preview");
    check(f.apply(TransformCommandOperation::Position,0,after,{false,false,false,true}).success&&
        equal_transform_snapshot(f.local(),initial)&&f.stack.undo_count()==0,"Escape rolls back entire gesture");
    check(f.apply(TransformCommandOperation::Position,0,after,{true,false,false,false,true}).success,"begin invalid preview");
    after.position.x=std::numeric_limits<float>::quiet_NaN();
    check(!f.apply(TransformCommandOperation::Position,0,after,{false,false,false,false,true}).success&&
        !f.session.active()&&equal_transform_snapshot(f.local(),initial),"non-finite cancels and restores Before");
    check(!InspectorEditController::begin(f.target.scene,f.stack,f.session,f.context,f.identity(),EditorEditSource::Inspector,
        static_cast<TransformCommandOperation>(99)).command.success,"invalid property rejected");
    auto stale=f.identity();++stale.scope.scene_generation;
    check(!InspectorEditController::begin(f.target.scene,f.stack,f.session,f.context,stale,EditorEditSource::Inspector,
        TransformCommandOperation::Position).command.success,"stale Scope rejected");
    check(!InspectorEditController::apply(f.target.scene,f.stack,f.session,f.context,
        {f.identity(),TransformCommandOperation::Position,0,initial,{true}},false).command.success,"read-only rejected");
    // New X activation precedes an old Y deactivation in actual row order.
    check(f.apply(TransformCommandOperation::Position,1,initial,{true}).success,"begin Y");
    const InspectorTransformTarget missing{f.context.command_scope(),GameObjectId::from_string("missing-transform-target")};
    check(!InspectorEditController::begin(f.target.scene,f.stack,f.session,f.context,missing,EditorEditSource::Gizmo,
        TransformCommandOperation::Position).command.success&&f.session.active(),"invalid new target cannot steal existing session");
    check(f.apply(TransformCommandOperation::Position,0,initial,{true}).success,"handoff to X");
    check(f.apply(TransformCommandOperation::Position,1,initial,{false,true}).success&&
        InspectorEditController::owns(f.session,f.context,f.identity(),EditorEditSource::Inspector,TransformCommandOperation::Position,0),
        "old axis deactivation cannot finish new axis");
    check(f.finish().success,"finish unchanged axis");
    after=initial;after.position.x=1;
    check(f.apply(TransformCommandOperation::Position,0,after,{true,false,false,false,true}).success,"Inspector before Gizmo");
    check(InspectorEditController::begin(f.target.scene,f.stack,f.session,f.context,f.identity(),EditorEditSource::Gizmo,
        TransformCommandOperation::Position).command.success&&f.stack.undo_count()==1,"Gizmo commits Inspector once before begin");
    check(f.apply(TransformCommandOperation::Position,0,after,{false,true}).success&&
        f.session.descriptor().source==EditorEditSource::Gizmo,"stale Inspector event cannot finish Gizmo");
    auto world=f.target.scene.game_object(f.id)->component<TransformComponent>()->world_transform();world[3].x+=2;
    check(InspectorEditController::preview_world(f.target.scene,f.session,f.context,f.identity(),world).success,"Gizmo world preview");
    const auto gizmo_value=f.local();
    check(f.apply(TransformCommandOperation::Rotation,0,gizmo_value,{true}).success&&f.stack.undo_count()==2,"Inspector finishes Gizmo once");
    check(!InspectorEditController::preview_world(f.target.scene,f.session,f.context,f.identity(),world).success&&
        f.session.descriptor().source==EditorEditSource::Inspector,"Gizmo cannot overwrite Inspector transaction");
    check(f.finish().success&&f.stack.undo_count()==2,"unchanged handoff no extra history");
    check(f.stack.undo(f.context).success&&f.stack.undo(f.context).success&&equal_transform_snapshot(f.local(),initial),"both histories undo in order");
    // Focus, selection, modal and Play-enter finish use the same session.
    for(int reason=0;reason<4;++reason) {
        after=initial;after.position.y=reason+1.f;
        check(f.apply(TransformCommandOperation::Position,1,after,{true,false,false,false,true}).success,"begin lifecycle edit");
        const auto result=reason==3?f.finish():InspectorEditController::reconcile(&f.target.scene,f.stack,f.session,f.context,
            reason==0?f.parent:f.id,true,false,false,reason==1,reason==2);
        check(result.success&&!f.session.active()&&f.stack.undo_count()==1,"lifecycle commits once");
        check(f.stack.undo(f.context).success,"lifecycle Undo");
    }
    after=initial;after.position.z=7;
    check(f.apply(TransformCommandOperation::Position,2,after,{true,false,false,false,true}).success,"begin reset preview");
    Transform authored=initial;authored.position={3,4,5};
    f.session.cancel_edit(f.context);f.target.apply_transform(f.id,authored);
    after=authored;after.position.z=99;
    check(f.apply(TransformCommandOperation::Position,2,after,{true,false,false,false,true}).success,"preview before Reset");
    check(InspectorEditController::reset(f.target.scene,f.stack,f.session,f.context,f.identity(),true).success&&
        equal_transform_snapshot(f.local(),Transform{})&&f.stack.undo_count()==1,"Reset cancels preview then executes one command");
    check(f.stack.undo(f.context).success&&equal_transform_snapshot(f.local(),authored),"Reset Undo restores authored value, not preview");
    f.target.apply_transform(f.id,initial);
    check(f.apply(TransformCommandOperation::Position,0,after,{true,false,false,false,true}).success,"begin Scene switch");
    auto next=f.context;++next.scene_generation;const auto generation=f.target.scene.content_generation();
    InspectorEditController::reconcile(&f.target.scene,f.stack,f.session,next,f.id,true,false,false,false,false);
    check(!f.session.active()&&f.target.scene.content_generation()==generation,"new Scope never applies old result");
    f.target.apply_transform(f.id,initial);
    check(f.apply(TransformCommandOperation::Position,0,after,{true,false,false,false,true}).success,"begin component loss");
    check(f.target.scene.game_object(f.id)->remove_component(ComponentType::Transform),"controlled component removal");
    InspectorEditController::reconcile(&f.target.scene,f.stack,f.session,f.context,f.id,true,false,false,false,false);
    check(!f.session.active(),"missing component clears transaction");
    f.target.scene.game_object(f.id)->add_component<TransformComponent>();
    check(f.apply(TransformCommandOperation::Position,0,after,{true,false,false,false,true}).success,"begin deletion");
    check(f.target.scene.remove_game_object_for_command(f.id),"delete fixture target");
    InspectorEditController::reconcile(&f.target.scene,f.stack,f.session,f.context,f.id,true,false,false,false,false);
    check(!f.session.active()&&!InspectorEditController::read_local(f.target.scene,f.identity(),f.context.command_scope()),"missing target safe");
}

void world_and_proxy_tests() {
    Fixture f;
    Transform parent;parent.position={4,2,-1};parent.set_euler_degrees({0,35,0});parent.scale={-2,3,4};
    check(f.target.apply_transform(f.parent,parent).success,"parent transform fixture");
    auto model=std::make_shared<sentwin::assets::ModelAsset>();model->handle.uuid="model:transform-fixture";
    model->name="Proxy fixture";model->root_node=0;model->bounds=Aabb(glm::vec3(-1),glm::vec3(1));
    sentwin::assets::ModelNode node;node.name="Root";node.source_node_path="Root";node.local_bounds=model->bounds;node.hierarchy_bounds=model->bounds;
    model->nodes.push_back(node);
    ModelInstanceCreateInfo info;info.model=model;info.parent_id=f.id;info.transform_is_local=true;
    std::string error;auto* instance=f.target.scene.create_model_instance(std::move(info),&error);
    check(instance!=nullptr,"Scene-owned model fixture");const auto model_id=f.target.scene.game_object_for_model(instance)->id();
    auto mesh=std::make_shared<MeshAsset>("mesh:transform-fixture","Cube",PrimitiveMeshType::Cube);
    f.target.scene.game_object(f.id)->add_component<MeshRendererComponent>(MeshRef{mesh->handle(),mesh});
    f.target.scene.notify_game_object_changed(f.id);
    check(InspectorEditController::begin(f.target.scene,f.stack,f.session,f.context,f.identity(),EditorEditSource::Gizmo,
        TransformCommandOperation::Position).command.success,"begin parented Gizmo");
    auto expected=f.target.scene.game_object(f.id)->component<TransformComponent>()->world_transform();expected[3]+=glm::vec4(2,3,4,0);
    check(InspectorEditController::preview_world(f.target.scene,f.session,f.context,f.identity(),expected).success,"inverse parent keeps World semantic");
    check(matrix_near(f.target.scene.game_object(f.id)->component<TransformComponent>()->world_transform(),expected),"rotated negative nonuniform parent World match");
    const auto& data=f.target.scene.extract_render_data();
    const auto mesh_row=std::find_if(data.mesh_renderers.begin(),data.mesh_renderers.end(),[&](const auto& row){return row.game_object_id==f.id;});
    check(mesh_row!=data.mesh_renderers.end()&&matrix_near(mesh_row->world_transform,expected),"SceneRenderData World match");
    const auto bounds=mesh->local_bounds().transformed(expected);
    check(vector_near(mesh_row->world_bounds.min,bounds.min)&&vector_near(mesh_row->world_bounds.max,bounds.max),"Picking input bounds updated");
    const auto proxy=std::find_if(data.models.begin(),data.models.end(),[&](const auto& row){return row.game_object_id==model_id;});
    check(proxy!=data.models.end()&&proxy->nodes.size()==1&&matrix_near(proxy->nodes[0].transform,expected)&&
        proxy->nodes[0].selection_id.game_object_id==model_id&&proxy->nodes[0].selection_id.model_node_index==0,"RenderProxy World and stable Picking identity");
    check(vector_near(proxy->nodes[0].world_bounds.min,model->bounds.transformed(expected).min),"Model Bounds propagated");
    check(f.finish().success&&f.stack.undo_count()==1&&f.stack.undo(f.context).success,"World preview one Undo");
    parent.scale.x=0;f.target.apply_transform(f.parent,parent);
    check(InspectorEditController::begin(f.target.scene,f.stack,f.session,f.context,f.identity(),EditorEditSource::Gizmo,
        TransformCommandOperation::Position).command.success,"begin singular parent");
    check(!InspectorEditController::preview_world(f.target.scene,f.session,f.context,f.identity(),expected).success&&!f.session.active(),"singular parent safely rejects");
}

struct Control {ImVec2 min,max;ImGuiID id;};
void reference_fields(const Transform& local,std::array<Control,9>& controls) {
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(),ImGui::GetWindowContentRegionMax().x-EditorTheme::px(48)));
    ImGui::SmallButton("Reset");size_t index=0;
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding,EditorTheme::size(4,2));
    if(ImGui::BeginTable("##TransformFields",2,ImGuiTableFlags_SizingStretchProp|ImGuiTableFlags_NoSavedSettings)) {
        ImGui::TableSetupColumn("Label",ImGuiTableColumnFlags_WidthFixed,EditorTheme::px(68));
        ImGui::TableSetupColumn("Value",ImGuiTableColumnFlags_WidthStretch);
        const auto row=[&](const char* label,const char* key,glm::vec3 values,float speed) {
            ImGui::TableNextRow();ImGui::TableSetColumnIndex(0);ImGui::AlignTextToFramePadding();ImGui::TextUnformatted(i18n::text(label));
            ImGui::TableSetColumnIndex(1);ImGui::SetNextItemWidth(-1);ImGui::PushID(key);ImGui::PushMultiItemsWidths(3,ImGui::CalcItemWidth());
            for(int axis=0;axis<3;++axis) {
                if(axis)ImGui::SameLine(0,ImGui::GetStyle().ItemInnerSpacing.x);
                ImGui::DragFloat(axis==0?"##X":axis==1?"##Y":"##Z",&values[axis],speed);ImGui::PopItemWidth();
                controls[index++]={ImGui::GetItemRectMin(),ImGui::GetItemRectMax(),ImGui::GetItemID()};
            }ImGui::PopID();
        };
        row("Position","TransformPosition",local.position,.01f);row("Rotation","TransformRotation",local.euler_degrees(),.1f);row("Scale","TransformScale",local.scale,.01f);
        ImGui::EndTable();
    }ImGui::PopStyleVar();
}
void drawer_tests() {
    Fixture f;ImGui::CreateContext();auto& io=ImGui::GetIO();io.IniFilename=nullptr;io.DisplaySize={900,720};io.DeltaTime=1.f/60;
    io.BackendFlags|=ImGuiBackendFlags_RendererHasTextures;ImGui::GetPlatformIO().Renderer_TextureMaxWidth=4096;
    ImGui::GetPlatformIO().Renderer_TextureMaxHeight=4096;io.Fonts->AddFontDefault();EditorTheme::apply(1);i18n::set_locale(i18n::Locale::English);
    std::array<Control,9> controls;bool reference=true;
    const auto draw=[&] {
        ImGui::NewFrame();ImGui::SetNextWindowPos({0,0});ImGui::SetNextWindowSize({500,650});ImGui::Begin("Transform fixture");
        if(reference)reference_fields(f.local(),controls);
        else {
            const auto result=draw_transform_component_fields(f.identity(),f.local());check(result.count==9,"nine unchanged axis controls");
            if(result.reset)check(InspectorEditController::reset(f.target.scene,f.stack,f.session,f.context,f.identity(),true).success,"Reset control command");
            for(size_t i=0;i<result.count;++i)check(InspectorEditController::apply(f.target.scene,f.stack,f.session,f.context,result.edits[i],true).command.success,"native control operation");
        }ImGui::End();ImGui::Render();
    };
    const auto mouse=[&](ImVec2 p,bool down){io.AddMousePosEvent(p.x,p.y);io.AddMouseButtonEvent(0,down);draw();};
    const auto point=[&](size_t i){return ImVec2{(controls[i].min.x+controls[i].max.x)*.5f,(controls[i].min.y+controls[i].max.y)*.5f};};
    draw();draw();reference=false;draw();draw();
    for(size_t i=0;i<9;++i) {
        mouse(point(i),false);mouse(point(i),true);
        check(GImGui->ActiveId==controls[i].id,"original axis ID and geometry preserved");
        mouse(point(i),false);check(!f.session.active()&&f.stack.undo_count()==0,"passive click no history");
    }
    auto p=point(0);mouse(p,true);mouse({p.x+30,p.y},true);mouse({p.x+60,p.y},true);
    check(f.session.active()&&f.stack.undo_count()==0,"native drag preview");mouse({p.x+60,p.y},false);
    check(f.stack.undo_count()==1&&!f.session.active()&&f.local().position.x!=0,"native drag one history");
    check(f.stack.undo(f.context).success,"native drag Undo");
    const auto type=[&](size_t index,const char* text) {
        io.AddKeyEvent(ImGuiMod_Ctrl,true);mouse(point(index),false);mouse(point(index),true);mouse(point(index),false);
        io.AddKeyEvent(ImGuiMod_Ctrl,false);io.AddInputCharactersUTF8(text);draw();
        io.AddKeyEvent(ImGuiKey_Enter,true);draw();io.AddKeyEvent(ImGuiKey_Enter,false);draw();
    };
    type(4,"90");Transform expected;expected.set_euler_degrees({0,90,0});
    check(equal_transform_snapshot(f.local(),expected)&&f.stack.undo_count()==1,"Euler degrees retain quaternion representation");
    type(8,"-2");expected.scale.z=-2;
    check(equal_transform_snapshot(f.local(),expected)&&f.stack.undo_count()==2,"negative Scale typed input");
    p=point(1);mouse(p,true);mouse({p.x+40,p.y},true);io.AddKeyEvent(ImGuiKey_Escape,true);draw();
    io.AddKeyEvent(ImGuiKey_Escape,false);mouse({p.x+40,p.y},false);
    check(equal_transform_snapshot(f.local(),expected)&&f.stack.undo_count()==2&&!f.session.active(),"native Escape restores complete Before");
    ImGui::DestroyContext();
}
}
int run_inspector_transform_tests() {
    try {
        Log::init(std::filesystem::temp_directory_path()/"sentwin_inspector_transform_logs","SenTwinInspectorTransformTests");
        std::cerr<<"Transform coordination tests\n";
        coordination_tests();
        std::cerr<<"Transform World/proxy tests\n";
        world_and_proxy_tests();
        std::cerr<<"Transform ImGui control tests\n";
        drawer_tests();
        std::cout<<"Inspector Transform/controller/shared Gizmo session tests passed\n";return 0;
    }catch(const std::exception& error){if(ImGui::GetCurrentContext())ImGui::DestroyContext();std::cerr<<error.what()<<'\n';return 1;}
}
