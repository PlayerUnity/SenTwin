#include "editor/HierarchyController.h"
#include "HierarchyTestTarget.h"
#include "editor/EditorCommandStack.h"
#include "editor/EditorTransaction.h"
#include "editor/CreateGameObjectCommand.h"
#include "editor/DeleteGameObjectCommand.h"
#include "editor/DuplicateGameObjectCommand.h"
#include "editor/GameObjectPropertyCommands.h"
#include "editor/ReparentGameObjectCommand.h"
#include "editor/InstantiatePrefabCommand.h"
#include "scene/PrefabDataBuilder.h"
#include "assets/prefab/PrefabAssetSerializer.h"
#include "assets/AssetUuid.h"
#include "scene/Scene.h"
#include "scene/TransformComponent.h"
#include "scene/ModelComponent.h"
#include "core/Log.h"
#include <iostream>
#include <stdexcept>

namespace {
using namespace sentwin::editor;
using namespace sentwin::scene;
void check(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
using Target = sentwin::tests::HierarchyTestTarget;

void rename_scope_cases() {
    Target target;
    auto snapshot = target.scene.make_game_object_snapshot(GameObjectSnapshotKind::Empty);
    snapshot.name = "Original";
    check(target.scene.restore_game_object_snapshot(snapshot), "rename fixture");
    target.revision_enabled = true; target.revision.initialize_clean();
    const auto id = snapshot.id;
    HierarchyController names;
    EditorCommandStack stack;
    EditorEditSession session;
    EditorCommandContext context{"rename-project", "rename-scene", 1, &target};
    stack.set_scope(context.command_scope());
    const auto edit = [&](HierarchyNameEditEvent event, const std::string& candidate = "Preview") {
        return names.edit_name(target.scene, stack, session, context, id,
            target.scene.game_object(id) ? target.scene.game_object(id)->name() : "Original", candidate, event);
    };
    const auto scope = context.command_scope();
    const auto revision = target.revision.current_state_id();
    for (int mode = 0; mode < 6; ++mode) {
        context = {scope.project_uuid, scope.scene_identity, scope.scene_generation, &target};
        stack.set_scope(scope); stack.set_accepting_commands(true);
        if (mode == 0) context.project_id.clear();
        if (mode == 1) context.project_id = "other-project";
        if (mode == 2) context.scene_id.clear();
        if (mode == 3) context.scene_generation = 0;
        if (mode == 4) ++context.scene_generation;
        if (mode == 5) stack.set_accepting_commands(false);
        Log::clear_editor_messages();
        for (int frame = 0; frame < 120; ++frame)
            check(edit({}).no_change_result(), "passive invalid Scope/disabled stack returns NoChange");
        check(Log::consume_editor_messages().empty(), "passive name processing emits no warnings");
        const auto rejected = edit({true, false, false, false, true}, "private-input-not-for-diagnostics");
        check(!rejected.success && rejected.category == (mode < 2 ? EditorCommandStatus::ProjectMismatch :
            mode == 5 ? EditorCommandStatus::Cancelled : EditorCommandStatus::SceneMismatch),
            "real edit distinguishes Project/Scene/commands-disabled rejection");
        check(rejected.diagnostic.find("current=") != std::string::npos &&
            rejected.diagnostic.find("expected=") != std::string::npos &&
            rejected.diagnostic.find("accepting_commands=") != std::string::npos &&
            rejected.target_id == id.value() &&
            rejected.diagnostic.find("private-input-not-for-diagnostics") == std::string::npos,
            "rejection carries Scope/target/acceptance but no input text");
        check(!session.active() && stack.undo_count() == 0 &&
            target.scene.game_object(id)->name() == "Original" && target.revision.current_state_id() == revision,
            "rejected rename has no preview/history/Revision mutation");
    }
    context = {scope.project_uuid, scope.scene_identity, scope.scene_generation, &target};
    stack.set_scope(scope); stack.set_accepting_commands(true);
    check(edit({true}).success && session.active(), "rename activates unique session");
    check(edit({false, false, false, false, true}, "P").success &&
        edit({false, false, false, false, true}, "Preview").success, "continuous rename preview");
    check(stack.undo_count() == 0 && edit({}).no_change_result() && session.active(),
        "idle active frame retains preview without history");
    check(edit({false, false, true}).success && !session.active() && stack.undo_count() == 1,
        "Enter commits exactly one history");
    check(stack.undo(context).success && target.scene.game_object(id)->name() == "Original", "rename Undo");
    check(stack.redo(context).success && target.scene.game_object(id)->name() == "Preview", "rename Redo");
    check(stack.undo(context).success, "restore rename fixture");
    check(edit({true}).success && edit({false, true}).success && stack.undo_count() == 0,
        "unchanged focus loss adds no history");
    check(edit({true, false, false, false, true}).success && edit({false, false, false, true}).success &&
        target.scene.game_object(id)->name() == "Original", "Escape restores original");
    check(edit({true, false, false, false, true}).success, "preview before disabling commands");
    stack.set_accepting_commands(false);
    check(!edit({}).success && !session.active() && !names.name_target().valid() &&
        target.scene.game_object(id)->name() == "Original" && stack.undo_count() == 0,
        "disabled active rename cancels same-Scope preview even without a widget event");
    stack.set_accepting_commands(true);
    check(edit({true, false, false, false, true}).success && edit({false, true}).success && stack.undo_count() == 1,
        "editing resumes after lifecycle allows commands again");
    check(stack.undo(context).success, "restore after lifecycle");

    // Scene identity, Generation, Project and a stale caller Context each need
    // protection against rollback through a resolver for a new same-ID object.
    for (int mode = 0; mode < 4; ++mode) {
        context = {scope.project_uuid, scope.scene_identity, scope.scene_generation, &target};
        stack.set_scope(scope);
        check(edit({true, false, false, false, true}).success, "preview before Scope transition");
        Target replacement;
        auto copy = snapshot; copy.name = "Replacement";
        check(replacement.scene.restore_game_object_snapshot(copy), "same-ID replacement fixture");
        auto next = scope;
        if (mode == 0) next.scene_identity = "new-scene";
        if (mode == 1 || mode == 3) ++next.scene_generation;
        if (mode == 2) next.project_uuid = "new-project";
        stack.set_scope(next);
        EditorCommandContext next_context{next.project_uuid, next.scene_identity, next.scene_generation, &replacement};
        if (mode == 3) next_context = {scope.project_uuid, scope.scene_identity, scope.scene_generation, &replacement};
        const auto rejected = names.edit_name(replacement.scene, stack, session, next_context, id,
            "Replacement", "Never applied", {});
        check(!rejected.success && rejected.category == (mode == 2 ? EditorCommandStatus::ProjectMismatch :
            EditorCommandStatus::SceneMismatch) && !session.active() && !names.name_target().valid(),
            "old rename transaction is rejected and cleared once");
        check(replacement.scene.game_object(id)->name() == "Replacement" && stack.undo_count() == 0,
            "old Scope cannot apply or restore a name onto new same-ID object");
        check(names.edit_name(replacement.scene, stack, session, next_context, id,
            "Replacement", "Never applied", {}).no_change_result(), "cleared stale rename does not repeat rejection");
        target.scene.game_object(id)->set_name("Original"); // test fixture only; old Scene is discarded in the application.
    }
    context = {scope.project_uuid, scope.scene_identity, scope.scene_generation, &target}; stack.set_scope(scope);
    check(edit({true, false, false, false, true}).success, "preview before target deletion");
    check(target.scene.remove_game_object_for_command(id), "delete rename target");
    const auto removed = edit({});
    check(!removed.success && removed.category == EditorCommandStatus::TargetMissing &&
        !session.active() && !names.name_target().valid() && stack.undo_count() == 0,
        "missing target is classified separately and active rename cleared");
    check(edit({}).no_change_result(), "deleted target does not warn on passive frames");
}
}

int run_hierarchy_controller_tests() {
    try {
        Log::init(std::filesystem::temp_directory_path()/"sentwin_controller_test_logs","SenTwinHierarchyControllerTests");
        rename_scope_cases();
        Target target; target.scene.initialize_asset_manager();
        auto& scene=target.scene;auto& selection=target.selection;
        HierarchyController controller;EditorCommandStack stack;EditorEditSession session;
        EditorCommandContext context{"project","scene",7,&target};stack.set_scope(context.command_scope());
        std::vector<GameObjectId> order;
        for(int i=0;i<100;++i){auto snapshot=scene.make_game_object_snapshot(GameObjectSnapshotKind::Empty);check(scene.restore_game_object_snapshot(snapshot),"fixture");order.push_back(snapshot.id);}
        check(controller.click(scene,selection,order,order[2],false,false),"single");
        check(controller.click(scene,selection,order,order[80],false,true)&&selection.size()==79,"cross-screen Shift");
        controller.click(scene,selection,order,order[90],true,false);check(selection.size()==80,"Ctrl");
        controller.context_select(scene,selection,order[4]);check(selection.size()==80&&selection.primary_id()==order[4],"context preserves set");
        const auto missing=GameObjectId::from_string("missing");
        check(!controller.click(scene,selection,order,missing,false,false),"missing selection rejected");
        check(!controller.select_source(scene,selection,order[0],0),"unloaded source rejected");
        std::vector<HierarchyNavigationRow> navigation{{order[0],0,0,false,true,true},
            {order[0],0,1,true,false,false},{order[1],0,0,false,false,false}};
        check(controller.navigate(navigation,0,HierarchyDirection::Down,true).selected==2,"Shift navigation skips source rows");
        check(controller.navigate(navigation,0,HierarchyDirection::Left).expanded==false,"Left requests collapse without changing selection");
        selection.select_model_node(order[0],0);
        check(!controller.erase(scene,selection,stack,context,{order[0]}).success,"source cannot delete owner");
        check(!controller.can_delete(&scene,selection)&&!controller.copy(scene,selection,context.command_scope()),
            "source does not inherit owner delete or clipboard permissions");
        check(!controller.begin_drag(scene,selection,order[0],context.command_scope())&&
            !controller.duplicate(scene,selection,stack,context,order[0]).success&&stack.undo_count()==0,
            "source does not inherit owner drag or duplicate permissions");
        controller.validate_selection(&scene,selection);check(selection.empty(),"stale source never promoted");
        selection.select(order[0]);selection.select(order[1],true);
        auto drag=controller.begin_drag(scene,selection,order[0],context.command_scope());check(drag&&drag->roots.size()==2,"drag roots");
        auto preview=controller.preview_drop(scene,*drag,context.command_scope(),order[5],HierarchyReparentDropZone::Onto);check(preview.drop.has_value(),"drop preview");
        const auto before=stack.undo_count();
        check(controller.submit_drop(scene,selection,stack,context,*preview.drop).success&&stack.undo_count()==before+1,"batch one history");
        check(scene.game_object(order[0])->parent_id()==order[5]&&scene.game_object(order[1])->parent_id()==order[5],"batch parents");
        check(stack.undo(context).success&&!scene.game_object(order[0])->parent_id().valid(),"batch Undo");
        target.reparent_calls=0;target.fail_reparent=2;
        check(!controller.submit_drop(scene,selection,stack,context,*preview.drop).success,"batch injected failure");
        check(!scene.game_object(order[0])->parent_id().valid()&&!scene.game_object(order[1])->parent_id().valid()&&stack.undo_count()==before,"rollback no history");
        check(stack.dangerous_operations_blocked(), "existing InternalError history policy retained");
        stack.clear(); stack.set_scope(context.command_scope());
        target.fail_reparent=-1;
        // Exercise the public Controller against the real hierarchy/command
        // implementation, with no EditorLayer resolver or translation unit.
        selection.select(order[20]);
        for (const auto zone : {HierarchyReparentDropZone::Above, HierarchyReparentDropZone::Below}) {
            const auto moving=controller.begin_drag(scene,selection,order[20],context.command_scope());
            const auto placement=controller.preview_drop(scene,*moving,context.command_scope(),order[10],zone);
            check(placement.drop.has_value(),"sibling edge preview");
            const auto histories=stack.undo_count();
            check(controller.submit_drop(scene,selection,stack,context,*placement.drop).success,"sibling edge submit");
            check(scene.query_hierarchy_location(order[20])->sibling_index==
                (zone==HierarchyReparentDropZone::Above?10u:11u),"exact Above/Below insertion");
            check(stack.undo_count()==histories+1,"edge move one history");
            check(stack.undo(context).success&&scene.query_hierarchy_location(order[20])->sibling_index==20,"edge Undo restores order");
            check(stack.redo(context).success,"edge Redo");
            check(stack.undo(context).success,"edge restore");
        }
        auto moving=controller.begin_drag(scene,selection,order[20],context.command_scope());
        auto placement=controller.preview_drop(scene,*moving,context.command_scope(),order[10],HierarchyReparentDropZone::Onto);
        check(placement.drop&&controller.submit_drop(scene,selection,stack,context,*placement.drop).success,"single parent submit");
        moving=controller.begin_drag(scene,selection,order[20],context.command_scope());
        placement=controller.preview_drop(scene,*moving,context.command_scope(),{},HierarchyReparentDropZone::RootEnd);
        check(placement.drop&&controller.submit_drop(scene,selection,stack,context,*placement.drop).success,"move to root submit");
        check(!scene.game_object(order[20])->parent_id().valid()&&
            scene.query_hierarchy_location(order[20])->sibling_index==99,"root end exact location");
        check(stack.undo(context).success&&scene.game_object(order[20])->parent_id()==order[10],"root Undo restores parent");
        check(stack.undo(context).success&&scene.query_hierarchy_location(order[20])->sibling_index==20,"parent Undo restores root order");
        selection.select(order[0]);selection.select(order[1],true);
        moving=controller.begin_drag(scene,selection,order[0],context.command_scope());
        placement=controller.preview_drop(scene,*moving,context.command_scope(),order[5],HierarchyReparentDropZone::Below);
        check(placement.drop&&controller.submit_drop(scene,selection,stack,context,*placement.drop).success,"multi same-parent edge");
        check(scene.query_hierarchy_location(order[0])->sibling_index==4&&
            scene.query_hierarchy_location(order[1])->sibling_index==5,"multi insertion preserves root order");
        check(stack.undo(context).success&&scene.query_hierarchy_location(order[0])->sibling_index==0&&
            scene.query_hierarchy_location(order[1])->sibling_index==1,"multi edge Undo");
        stack.clear();stack.set_scope(context.command_scope());
        auto stale=context;stale.scene_generation++;
        check(!controller.submit_drop(scene,selection,stack,stale,*preview.drop).success,"stale scope rejected");
        check(!controller.preview_drop(scene,*drag,context.command_scope(),order[0],HierarchyReparentDropZone::Onto).drop,"self rejected");
        const auto payload=encode_hierarchy_drag(*drag);
        check(!decode_hierarchy_drag(payload.c_str(),payload.size()+1,stale.command_scope()),"wire payload rejects stale Scene generation");
        auto other_project=context.command_scope();other_project.project_uuid="other";
        check(!decode_hierarchy_drag(payload.c_str(),payload.size()+1,other_project),"wire payload rejects other Project");
        check(controller.copy(scene,selection,context.command_scope()),"copy");
        const auto count=scene.game_objects().size();
        check(controller.paste(scene,selection,stack,context).success&&scene.game_objects().size()==count+2&&stack.undo_count()==before+1,"paste one history");
        check(stack.undo(context).success&&scene.game_objects().size()==count,"paste Undo");
        selection.select(order[0]);
        check(controller.erase(scene,selection,stack,context,{order[0],missing}).success==false&&scene.game_object(order[0]),"delete prevalidates all");
        check(controller.erase(scene,selection,stack,context,{order[0],order[0]}).success&&!scene.game_object(order[0]),"delete duplicate IDs normalized");
        check(stack.undo(context).success&&scene.game_object(order[0]),"delete Undo identity");
        check(stack.redo(context).success&&!scene.game_object(order[0]),"delete Redo");check(stack.undo(context).success,"restore");
        controller.click(scene,selection,order,order[0],false,false);
        const auto deleting_drag=controller.begin_drag(scene,selection,order[0],context.command_scope());
        const auto deleting_drop=controller.preview_drop(scene,*deleting_drag,context.command_scope(),order[5],HierarchyReparentDropZone::Onto);
        check(controller.erase(scene,selection,stack,context,{order[0]}).success,"delete while drag holds ID");
        const auto deletion_history=stack.undo_count();
        check(!controller.submit_drop(scene,selection,stack,context,*deleting_drop.drop).success&&
            stack.undo_count()==deletion_history,"deleted drag source cannot submit or append history");
        controller.validate_selection(&scene,selection);
        check(!controller.anchor().valid()&&selection.empty(),"deleted source clears anchor and selection");
        check(stack.undo(context).success&&scene.game_object(order[0]),"delete during drag Undo");
        stack.clear();stack.set_scope(context.command_scope());
        const auto name=scene.game_object(order[0])->name();
        check(controller.edit_name(scene,stack,session,context,order[0],name,"Renamed",{true,false,false,false,true}).success,"name preview");
        check(controller.edit_name(scene,stack,session,context,order[0],name,"Renamed",{false,true,false,false,false}).success&&stack.undo_count()==1,"name one history");
        check(stack.undo(context).success&&scene.game_object(order[0])->name()==name,"name Undo");
        check(controller.edit_name(scene,stack,session,context,order[0],name,"Cancelled",{true,false,false,false,true}).success,"name second preview");
        check(controller.edit_name(scene,stack,session,context,order[0],name,"Cancelled",{false,false,false,true,false}).success&&scene.game_object(order[0])->name()==name,"Escape rollback");
        stack.clear(); stack.set_scope(context.command_scope());
        check(controller.create_object(scene,selection,stack,context,GameObjectSnapshotKind::Empty,{context.command_scope(),order[3]}).success,
            "create through existing command");
        const auto created=selection.primary_id();
        check(scene.game_object(created)->parent_id()==order[3]&&stack.undo_count()==1,"create parent and history");
        check(stack.undo(context).success&&!scene.game_object(created),"create Undo");
        selection.select(order[2]);
        check(controller.duplicate(scene,selection,stack,context,order[2]).success&&stack.undo_count()==1,"duplicate command history");
        check(stack.undo(context).success,"duplicate Undo");
        check(scene.set_game_object_parent(order[1],order[0]),"nested fixture");
        selection.select(order[0]);selection.select(order[1],true);
        const auto nested=controller.begin_drag(scene,selection,order[0],context.command_scope());
        check(nested&&nested->roots.size()==1&&nested->roots[0]==order[0],"parent child selected roots normalized");
        check(!controller.preview_drop(scene,*nested,context.command_scope(),order[1],HierarchyReparentDropZone::Onto).drop,"descendant cycle rejected");
        check(controller.copy(scene,selection,context.command_scope()),"nested clipboard");
        auto other_scope=context.command_scope();++other_scope.scene_generation;
        check(!controller.can_paste(other_scope),"clipboard scope invalidation");
        const auto before_model=scene.game_objects().size();
        check(controller.place_model(scene,selection,stack,context,"missing-model-artifact","Missing Model",{{},0},{}).success,
            "model drop creates instance even when runtime is not loaded");
        check(scene.game_objects().size()==before_model+1&&stack.undo_count()==1,"model creates not replaces or reparents");
        const auto* placed_model = scene.game_object(selection.primary_id());
        check(placed_model && placed_model->component<ModelComponent>() &&
            !scene.prefab_instance_link(placed_model->id()),
            "Default model placement still creates a ModelComponent with no Prefab instance link");
        check(stack.undo(context).success,"model Undo");
        check(!controller.place_model(scene,selection,stack,context,"artifact","Model",{missing,0},{}).success,"missing model parent rejected");
        auto built=PrefabDataBuilder::build(scene,order[2],AssetHandle{generate_asset_uuid()});
        check(built.success(),"prefab fixture capture");
        const auto fixture=std::filesystem::temp_directory_path()/("sentwin-controller-"+generate_asset_uuid()+".prefab");
        check(sentwin::assets::PrefabAssetSerializer::save(*built.data,fixture),"prefab fixture save");
        const auto prefab_result=controller.instantiate_prefab(scene,selection,stack,context,fixture,order[3]);
        std::filesystem::remove(fixture); // Only this newly generated temporary fixture.
        check(prefab_result.success&&scene.game_object(selection.primary_id())->parent_id()==order[3]&&stack.undo_count()==1,"prefab drop creates child with one history");
        check(stack.undo(context).success,"prefab Undo");
        controller.reset();check(!controller.can_paste(context.command_scope())&&!controller.anchor().valid(),"scope reset");
        stack.set_accepting_commands(false);
        check(!controller.create_object(scene,selection,stack,context,GameObjectSnapshotKind::Empty,{context.command_scope(),{}}).success,"Play/closing gate");
        std::cout<<"Hierarchy controller tests passed\n";return 0;
    } catch(const std::exception& error) {std::cerr<<error.what()<<'\n';return 1;}
}
