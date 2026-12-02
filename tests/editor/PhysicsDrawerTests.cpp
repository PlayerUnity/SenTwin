#include "editor/ColliderComponentDrawer.h"
#include "editor/RigidbodyComponentDrawer.h"
#include "editor/InspectorPropertyEditCoordinator.h"
#include "editor/ComponentPropertyCommand.h"
#include "editor/EditorTheme.h"
#include "HierarchyTestTarget.h"
#include "scene/ComponentPropertyRegistry.h"
#include "scene/ColliderComponent.h"
#include "scene/RigidbodyComponent.h"
#include "physics/PhysicsSceneBridge.h" // test-only backend integration; never a Drawer dependency
#include <imgui_internal.h>
#include <limits>

namespace {
using namespace sentwin::editor;
using namespace sentwin::scene;
void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
struct Target:sentwin::tests::HierarchyTestTarget,IComponentPropertyCommandTargetResolver {
    EditorCommandResult validate_component_property(const GameObjectId& id,ComponentType type,ComponentPropertyId property,const ComponentPropertyValue& value)const override {
        const auto r=validate_property_value(scene,id,type,property,value);return r.success?EditorCommandResult::ok():EditorCommandResult::failed(r.error);
    }
    EditorCommandResult write_component_property(const GameObjectId& id,ComponentType type,ComponentPropertyId property,const ComponentPropertyValue& value)override {
        const auto r=write_property(scene,id,type,property,value);return r.success?EditorCommandResult::ok():EditorCommandResult::failed(r.error);
    }
};
struct Fixture {
    Target target;EditorCommandStack stack;EditorEditSession session;
    EditorCommandContext context{"physics-drawer-project","physics-drawer-scene",1,&target};
    GameObjectId box,sphere;std::filesystem::path root;
    Fixture(){
        root=std::filesystem::temp_directory_path()/"sentwin_physics_drawers"/std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        std::filesystem::create_directories(root/"assets");
        target.scene.set_project_context(sentwin::core::ProjectContext::legacy_development(root,"Physics Drawer fixture",context.project_id));target.scene.initialize_asset_manager();
        box=target.scene.create_game_object("Box").id();sphere=target.scene.create_game_object("Sphere").id();
        auto* b=target.scene.game_object(box);b->add_component<TransformComponent>();b->add_component<BoxColliderComponent>();b->add_component<RigidbodyComponent>();
        auto* s=target.scene.game_object(sphere);s->add_component<TransformComponent>();s->add_component<SphereColliderComponent>();
        target.revision_enabled=true;target.revision.initialize_clean();stack.set_scope(context.command_scope());
    }
    InspectorPropertyTarget identity(ComponentType type)const{return {context.command_scope(),type==ComponentType::SphereCollider?sphere:box,type};}
    ComponentPropertyValue value(ComponentType type,ComponentPropertyId property)const {
        const auto r=read_property(target.scene,identity(type).object,type,property);check(r.success&&r.value.has_value(),"read physics property");return *r.value;
    }
    EditorCommandResult apply(ComponentType type,ComponentPropertyId property,ComponentPropertyValue value,InspectorPropertyItemEvent event,bool editable=true){
        return InspectorPropertyEditCoordinator::apply(target.scene,stack,session,context,{identity(type),property,std::move(value),event},editable).command;
    }
};
void property_tests(){
    Fixture f;
    const auto body_data=InspectorPropertyEditCoordinator::read_rigidbody(f.target.scene,f.identity(ComponentType::Rigidbody),f.context.command_scope());
    const auto box_data=InspectorPropertyEditCoordinator::read_collider(f.target.scene,f.identity(ComponentType::BoxCollider),f.context.command_scope());
    check(body_data&&box_data&&body_data->has_collider&&!body_data->is_sleeping&&body_data->linear_damping==.05f&&
        body_data->max_angular_velocity==47.12389f&&box_data->size==glm::vec3(1)&&box_data->minimum_extent==ColliderComponent::kMinimumExtent,"snapshot preserves actual defaults and read-only state");
    struct Case{ComponentType type;ComponentPropertyId property;ComponentPropertyValue next;};
    const Case cases[]{
        {ComponentType::BoxCollider,ComponentPropertyId::BoxColliderEnabled,false},
        {ComponentType::BoxCollider,ComponentPropertyId::BoxColliderCenter,glm::vec3(1,2,3)},
        {ComponentType::BoxCollider,ComponentPropertyId::BoxColliderIsTrigger,true},
        {ComponentType::BoxCollider,ComponentPropertyId::BoxColliderContactEnabled,false},
        {ComponentType::BoxCollider,ComponentPropertyId::BoxColliderFriction,.7f},
        {ComponentType::BoxCollider,ComponentPropertyId::BoxColliderRestitution,.4f},
        {ComponentType::BoxCollider,ComponentPropertyId::BoxColliderSize,glm::vec3(2,3,4)},
        {ComponentType::SphereCollider,ComponentPropertyId::SphereColliderEnabled,false},
        {ComponentType::SphereCollider,ComponentPropertyId::SphereColliderCenter,glm::vec3(-1,2,-3)},
        {ComponentType::SphereCollider,ComponentPropertyId::SphereColliderIsTrigger,true},
        {ComponentType::SphereCollider,ComponentPropertyId::SphereColliderContactEnabled,false},
        {ComponentType::SphereCollider,ComponentPropertyId::SphereColliderFriction,.8f},
        {ComponentType::SphereCollider,ComponentPropertyId::SphereColliderRestitution,.5f},
        {ComponentType::SphereCollider,ComponentPropertyId::SphereColliderRadius,2.f},
        {ComponentType::Rigidbody,ComponentPropertyId::RigidbodyEnabled,false},
        {ComponentType::Rigidbody,ComponentPropertyId::RigidbodyMotionType,ComponentPropertyEnumValue{ComponentPropertyEnumType::RigidbodyMotion,1}},
        {ComponentType::Rigidbody,ComponentPropertyId::RigidbodyMass,3.f},
        {ComponentType::Rigidbody,ComponentPropertyId::RigidbodyUseGravity,false},
        {ComponentType::Rigidbody,ComponentPropertyId::RigidbodyLinearDamping,.2f},
        {ComponentType::Rigidbody,ComponentPropertyId::RigidbodyAngularDamping,.3f},
        {ComponentType::Rigidbody,ComponentPropertyId::RigidbodyInitialLinearVelocity,glm::vec3(1,2,3)},
        {ComponentType::Rigidbody,ComponentPropertyId::RigidbodyInitialAngularVelocity,glm::vec3(2,3,4)},
        {ComponentType::Rigidbody,ComponentPropertyId::RigidbodyFreezeRotation,true},
        {ComponentType::Rigidbody,ComponentPropertyId::RigidbodyAllowSleep,false},
        {ComponentType::Rigidbody,ComponentPropertyId::RigidbodyInterpolation,ComponentPropertyEnumValue{ComponentPropertyEnumType::RigidbodyInterpolation,1}},
        {ComponentType::Rigidbody,ComponentPropertyId::RigidbodyCollisionDetection,ComponentPropertyEnumValue{ComponentPropertyEnumType::RigidbodyCollisionDetection,1}},
        {ComponentType::Rigidbody,ComponentPropertyId::RigidbodyMaxLinearVelocity,20.f},
        {ComponentType::Rigidbody,ComponentPropertyId::RigidbodyMaxAngularVelocity,15.f},
    };
    for(const auto& c:cases){
        const auto before=f.value(c.type,c.property);const auto revision=f.target.revision.current_state_id(),count=f.stack.undo_count(),generation=f.target.scene.content_generation();
        check(f.apply(c.type,c.property,before,{true}).success,"activate physics field");
        check(f.apply(c.type,c.property,c.next,{false,false,false,false,true}).success,"preview validated physics value");
        check(component_property_values_equal(f.value(c.type,c.property),c.next)&&f.stack.undo_count()==count&&f.target.revision.current_state_id()==revision,"preview exact, no history/Revision");
        check(f.target.scene.content_generation()>generation,"original Scene notification");
        check(f.apply(c.type,c.property,c.next,{false,true}).success&&f.stack.undo_count()==count+1&&!f.session.active(),"one physics history");
        check(f.stack.undo(f.context).success&&component_property_values_equal(f.value(c.type,c.property),before),"physics Undo");
        check(f.stack.redo(f.context).success&&component_property_values_equal(f.value(c.type,c.property),c.next),"physics Redo");
        check(f.stack.undo(f.context).success,"restore field");
    }
    const auto body=ComponentType::Rigidbody;const auto mass=ComponentPropertyId::RigidbodyMass;const auto before=f.value(body,mass);
    check(f.apply(body,mass,before,{true}).success&&f.apply(body,mass,before,{false,true}).success&&f.stack.undo_count()==0,"unchanged field no history");
    for(float next:{2.f,3.f,4.f})check(f.apply(body,mass,next,{!f.session.active(),false,false,false,true}).success,"continuous physics preview");
    check(f.apply(body,mass,4.f,{false,false,false,true}).success&&component_property_values_equal(f.value(body,mass),before)&&f.stack.undo_count()==0,"Escape restores whole gesture");
    for(auto invalid:{ComponentPropertyValue{0.f},ComponentPropertyValue{true},ComponentPropertyValue{std::numeric_limits<float>::quiet_NaN()}}){
        check(f.apply(body,mass,2.f,{true,false,false,false,true}).success,"begin invalid sequence");
        check(!f.apply(body,mass,invalid,{false,false,false,false,true}).success&&!f.session.active()&&component_property_values_equal(f.value(body,mass),before),"invalid input rolls back preview");
    }
    check(!f.apply(body,mass,2.f,{true},false).success,"Play/read-only rejected");
    auto stale=f.identity(body);++stale.scope.scene_generation;
    check(!InspectorPropertyEditCoordinator::read_rigidbody(f.target.scene,stale,f.context.command_scope()),"stale snapshot rejected");
    check(!InspectorPropertyEditCoordinator::apply(f.target.scene,f.stack,f.session,f.context,{stale,mass,2.f,{true}},true).command.success,"stale field action rejected");
    check(!validate_property_value(f.target.scene,f.box,body,ComponentPropertyId::RigidbodyIsSleeping,true).success,"Sleeping remains read-only");
    // Selection/focus finish; invalid Scope/component/target cancel even while hidden.
    for(int reason=0;reason<2;++reason){
        check(f.apply(body,mass,2.f,{true,false,false,false,true}).success,"begin lifecycle field");
        check(InspectorPropertyEditCoordinator::reconcile(&f.target.scene,f.stack,f.session,f.context,reason?f.box:f.sphere,true,false,reason==1).success&&!f.session.active(),"selection/focus finish");
        check(f.stack.undo(f.context).success,"lifecycle Undo");
    }
    check(f.apply(body,mass,2.f,{true,false,false,false,true}).success,"begin scope loss");auto next=f.context;++next.scene_generation;
    const auto generation=f.target.scene.content_generation();InspectorPropertyEditCoordinator::reconcile(&f.target.scene,f.stack,f.session,next,f.box,true,false,false);
    check(!f.session.active()&&generation==f.target.scene.content_generation(),"expired Scope cannot write new scene");
    check(f.apply(body,mass,3.f,{true,false,false,false,true}).success,"begin component loss");
    check(f.target.scene.game_object(f.box)->remove_component(body),"controlled component loss");
    InspectorPropertyEditCoordinator::reconcile(&f.target.scene,f.stack,f.session,f.context,f.box,true,false,false);
    check(!f.session.active()&&!InspectorPropertyEditCoordinator::read_rigidbody(f.target.scene,f.identity(body),f.context.command_scope()),"missing body safe");
    check(f.target.scene.remove_game_object_for_command(f.sphere)&&!InspectorPropertyEditCoordinator::read_collider(f.target.scene,f.identity(ComponentType::SphereCollider),f.context.command_scope()),"missing target safe");
}
void persistence_tests(){
    Fixture f;check(f.apply(ComponentType::Rigidbody,ComponentPropertyId::RigidbodyMass,5.f,{true,false,true,false,true}).success,"saved mass");
    check(f.apply(ComponentType::BoxCollider,ComponentPropertyId::BoxColliderIsTrigger,true,{true,false,true,false,true}).success,"saved Trigger");
    check(f.apply(ComponentType::SphereCollider,ComponentPropertyId::SphereColliderRadius,2.f,{true,false,true,false,true}).success,"saved radius");
    auto* box=f.target.scene.game_object(f.box)->component<BoxColliderComponent>();check(box->set_layer(3)&&f.target.scene.set_game_object_layer(f.box,7),"distinct layer fixture");
    const auto path=f.root/"physics.scene";check(f.target.scene.save_to_file(path),"save isolated physics Scene");
    Scene reopened;reopened.set_project_context(f.target.scene.asset_manager().project_context());check(reopened.load_from_file(path),"reopen physics Scene");
    const auto* object=reopened.game_object(f.box);check(object&&object->component<RigidbodyComponent>()->mass()==5.f&&object->component<BoxColliderComponent>()->is_trigger()&&
        object->layer()==7&&object->component<BoxColliderComponent>()->layer()==3,"serialized physics and separate Layer preserved");
    check(reopened.game_object(f.sphere)->component<SphereColliderComponent>()->radius()==2.f,"Sphere persistence");
}
void runtime_notification_tests(){
    Fixture f;
    check(f.apply(ComponentType::Rigidbody,ComponentPropertyId::RigidbodyMass,3.f,{true,false,true,false,true}).success,"author mass through original command");
    check(f.apply(ComponentType::BoxCollider,ComponentPropertyId::BoxColliderSize,glm::vec3(2,4,6),{true,false,true,false,true}).success,"author Box dimensions");
    check(f.apply(ComponentType::BoxCollider,ComponentPropertyId::BoxColliderFriction,.6f,{true,false,true,false,true}).success,"author friction");
    check(f.apply(ComponentType::BoxCollider,ComponentPropertyId::BoxColliderIsTrigger,true,{true,false,true,false,true}).success,"author Trigger");
    check(f.target.scene.set_game_object_layer(f.box,7),"Physics Header Layer fixture");
    // Start physics only after authoring. This does not enable Inspector editing in Play.
    f.target.scene.begin_play_runtime(1,1);
    sentwin::physics::PhysicsRuntimeSession session({f.context.project_id,{f.context.scene_id},
        sentwin::runtime::PlaySessionGeneration{1},sentwin::runtime::RuntimeEpoch{1}});
    check(session.initialize().success(),"real physics test session");
    sentwin::physics::PhysicsSceneBridge bridge;check(bridge.reconcile(f.target.scene,session).success(),"original Physics bridge consumes edited components");
    const auto bodies=session.world().find_bodies(f.box);check(bodies.size()==1,"one physical body");
    const auto descriptor=session.world().descriptor(bodies.front());
    check(descriptor&&descriptor->mass==3.f&&descriptor->layer==7&&descriptor->is_trigger&&descriptor->friction==.6f&&
        descriptor->box_half_extent[0]==1.f&&descriptor->box_half_extent[1]==2.f&&descriptor->box_half_extent[2]==3.f,"mass/Layer/Trigger/material/shape reach real backend descriptor");
    const auto created=bridge.created_body_count();check(bridge.reconcile(f.target.scene,session).success()&&bridge.created_body_count()==created,"stable reconcile does not duplicate bodies");
    check(session.shutdown().success(),"Physics test shutdown");bridge.clear();f.target.scene.begin_stop_runtime(2);
}
struct Control{ImVec2 min,max;ImGuiID id;};
// Test-only original control schema. No production fallback UI implementation.
std::vector<Control> reference_fields(int kind){
    std::vector<Control> out;float f=1;bool b=true;float v[3]{1,1,1};int e=0;
    ImGui::PushID(kind==0?"Rigidbody":kind==1?"BoxCollider":"SphereCollider");
    const auto scalar=[&](const char* label,float min,float max){ImGui::DragFloat(label,&f,.01f,min,max);out.push_back({ImGui::GetItemRectMin(),ImGui::GetItemRectMax(),ImGui::GetItemID()});};
    const auto boolean=[&](const char* label){ImGui::Checkbox(label,&b);out.push_back({ImGui::GetItemRectMin(),ImGui::GetItemRectMax(),ImGui::GetItemID()});};
    const auto vector=[&](const char* label,float min=0,float max=0){ImGui::DragFloat3(label,v,.01f,min,max);out.push_back({ImGui::GetItemRectMin(),ImGui::GetItemRectMax(),ImGui::GetItemID()});};
    const auto combo=[&](const char* label,const char* choices){ImGui::Combo(label,&e,choices);out.push_back({ImGui::GetItemRectMin(),ImGui::GetItemRectMax(),ImGui::GetItemID()});};
    boolean("Enabled");
    if(kind==0){
        combo("Motion Type","Dynamic\0Kinematic\0");scalar("Mass (kg)",.001f,1000000);boolean("Use Gravity");
        scalar("Linear Damping",0,1000);scalar("Angular Damping",0,1000);vector("Initial Linear Velocity (m/s)");vector("Initial Angular Velocity (rad/s)");
        boolean("Freeze Rotation");boolean("Allow Sleep");ImGui::TextDisabled("Is Sleeping: No");
        combo("Interpolation","None\0Interpolate\0");combo("Collision Detection","Discrete\0Continuous\0");
        scalar("Max Linear Velocity (m/s)",.001f,100000);scalar("Max Angular Velocity (rad/s)",.001f,100000);
    }else{
        vector("Center (m)",-100000,100000);boolean("Is Trigger");boolean("Contact Enabled");scalar("Friction",0,1);scalar("Bounciness",0,1);
        if(kind==1)vector("Size (m)",ColliderComponent::kMinimumExtent,100000);else scalar("Radius (m)",ColliderComponent::kMinimumExtent,100000);
    }
    ImGui::PopID();return out;
}
void ui_tests(){
    Fixture f;ImGui::CreateContext();auto& io=ImGui::GetIO();io.IniFilename=nullptr;io.DisplaySize={1000,900};io.DeltaTime=1.f/60;
    io.BackendFlags|=ImGuiBackendFlags_RendererHasTextures;ImGui::GetPlatformIO().Renderer_TextureMaxWidth=4096;ImGui::GetPlatformIO().Renderer_TextureMaxHeight=4096;
    io.Fonts->AddFontDefault();EditorTheme::apply(1);
    int kind=0;bool reference=true;std::vector<Control> controls;std::string text;
    const auto draw=[&]{
        ImGui::NewFrame();ImGui::SetNextWindowPos({0,0});ImGui::SetNextWindowSize({800,850});ImGui::Begin("Physics fixture");ImGui::LogToBuffer();
        if(reference)controls=reference_fields(kind);
        else{
            const auto apply=[&](const auto& edits){check(edits.size()==(kind==0?14:7),"original property count");for(const auto& op:edits)
                check(InspectorPropertyEditCoordinator::apply(f.target.scene,f.stack,f.session,f.context,op,true).command.success,"native physics control through Coordinator");};
            if(kind==0)apply(draw_rigidbody_component_fields(f.identity(ComponentType::Rigidbody),*InspectorPropertyEditCoordinator::read_rigidbody(f.target.scene,f.identity(ComponentType::Rigidbody),f.context.command_scope())));
            else {const auto type=kind==1?ComponentType::BoxCollider:ComponentType::SphereCollider;apply(draw_collider_component_fields(f.identity(type),*InspectorPropertyEditCoordinator::read_collider(f.target.scene,f.identity(type),f.context.command_scope())));}
        }
        text=GImGui->LogBuffer.c_str();ImGui::LogFinish();ImGui::End();ImGui::Render();
    };
    const auto mouse=[&](ImVec2 p,bool down){io.AddMousePosEvent(p.x,p.y);io.AddMouseButtonEvent(0,down);draw();};
    const auto point=[&](size_t i){return ImVec2{controls[i].min.x+20,(controls[i].min.y+controls[i].max.y)*.5f};};
    draw();draw();reference=false;draw();draw();
    auto p=point(2);mouse(p,false);mouse(p,true);check(GImGui->ActiveId==controls[2].id,"Mass original ID and geometry");
    mouse({p.x+30,p.y},true);mouse({p.x+60,p.y},true);check(f.session.active()&&f.stack.undo_count()==0,"Mass continuous preview");mouse({p.x+60,p.y},false);
    check(!f.session.active()&&f.stack.undo_count()==1&&std::get<float>(f.value(ComponentType::Rigidbody,ComponentPropertyId::RigidbodyMass))>1,"Mass one history");check(f.stack.undo(f.context).success,"Mass Undo");
    p=point(1);mouse(p,false);mouse(p,true);mouse(p,false);draw();check(!GImGui->OpenPopupStack.empty(),"Motion popup actual input");
    auto* popup=GImGui->OpenPopupStack.back().Window;check(popup!=nullptr,"Motion popup geometry");
    p={popup->Pos.x+30,popup->Pos.y+ImGui::GetStyle().WindowPadding.y+ImGui::GetTextLineHeightWithSpacing()*1.5f};mouse(p,false);mouse(p,true);mouse(p,false);
    check(!f.session.active()&&f.stack.undo_count()==1&&std::get<ComponentPropertyEnumValue>(f.value(ComponentType::Rigidbody,ComponentPropertyId::RigidbodyMotionType)).value==1,"Motion Combo selection one discrete command");
    check(f.stack.undo(f.context).success,"Motion Undo");
    for(kind=1;kind<3;++kind){
        reference=true;draw();reference=false;draw();draw();const auto type=kind==1?ComponentType::BoxCollider:ComponentType::SphereCollider;
        check(text.find("1 Unit = 1 Meter")!=std::string::npos,"Collider units preserved");
        p=point(2);mouse(p,false);mouse(p,true);check(GImGui->ActiveId==controls[2].id,"Trigger original ID and geometry");mouse(p,false);
        check(f.stack.undo_count()==1&&std::get<bool>(f.value(type,kind==1?ComponentPropertyId::BoxColliderIsTrigger:ComponentPropertyId::SphereColliderIsTrigger)),"native Trigger command");
        check(f.stack.undo(f.context).success,"Trigger Undo");
    }
    kind=2;p=point(6);io.AddKeyEvent(ImGuiMod_Ctrl,true);mouse(p,false);mouse(p,true);mouse(p,false);io.AddKeyEvent(ImGuiMod_Ctrl,false);io.AddInputCharactersUTF8("2");draw();
    io.AddKeyEvent(ImGuiKey_Enter,true);draw();io.AddKeyEvent(ImGuiKey_Enter,false);draw();
    check(f.stack.undo_count()==1&&std::get<float>(f.value(ComponentType::SphereCollider,ComponentPropertyId::SphereColliderRadius))==2.f,"Radius typed Enter command");
    check(f.stack.undo(f.context).success,"Radius Undo");ImGui::DestroyContext();
}
}
int run_physics_drawer_tests(){
    try{Log::init(std::filesystem::temp_directory_path()/"sentwin_physics_drawer_logs","SenTwinPhysicsDrawerTests");property_tests();persistence_tests();runtime_notification_tests();ui_tests();
        std::cout<<"Physics Drawer/transaction tests passed\n";return 0;
    }catch(const std::exception& e){if(ImGui::GetCurrentContext())ImGui::DestroyContext();std::cerr<<e.what()<<'\n';return 1;}
}
