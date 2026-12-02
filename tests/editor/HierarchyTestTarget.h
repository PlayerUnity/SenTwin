#pragma once
#include "editor/HierarchyController.h"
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
#include "core/Log.h"
#include <iostream>
#include <stdexcept>
#include "editor/SceneRevisionState.h"

namespace sentwin::tests {
using namespace sentwin::editor;
using namespace sentwin::scene;
class HierarchyTestTarget : public ICreateGameObjectCommandTargetResolver,
    public IDeleteGameObjectCommandTargetResolver, public IDuplicateGameObjectCommandTargetResolver,
    public IReparentGameObjectCommandTargetResolver, public IGameObjectPropertyCommandTargetResolver,
    public IInstantiatePrefabCommandTargetResolver {
public:
    Scene scene;
    bool revision_enabled = false;
    SceneRevisionState revision;
    bool supports_scene_revision() const override { return revision_enabled; }
    uint64_t current_scene_revision_state_id() const override { return revision.current_state_id(); }
    uint64_t record_scene_command_mutation() override { return revision.record_command_mutation(); }
    bool restore_scene_command_state(uint64_t state) override { revision.restore_state(state); return true; }
    std::string last_error;
    void report_editor_command_result(const char*, const EditorCommandResult& result) const override {
        if (!result.success) const_cast<HierarchyTestTarget*>(this)->last_error = result.error;
    }
    EditorSelection selection;
    int reparent_calls = 0, fail_reparent = -1;
    EditorCommandResult restore_game_object(const GameObjectSnapshot& value) override {
        std::string error; return scene.restore_game_object_snapshot(value,&error)?EditorCommandResult::ok():EditorCommandResult::failed(error);
    }
    EditorCommandResult remove_created_game_object(const GameObjectId& id, GameObjectSnapshot& value) override {
        auto snapshot=scene.capture_game_object_subtree(id);
        if(!snapshot) return EditorCommandResult::failed("missing");
        value=std::move(*snapshot);return delete_scene_subtree(id);
    }
    bool game_object_exists(const GameObjectId& id) const override {return scene.game_object(id)!=nullptr;}
    void select_game_object_after_command(const GameObjectId& id) override {if(id.valid()) selection.select(id);else selection.clear();}
    std::optional<GameObjectSubtreeSnapshot> capture_delete_subtree(const GameObjectId& id,std::string* error) const override {return capture_subtree(scene,id,error);}
    EditorCommandResult delete_scene_subtree(const GameObjectId& id) override {return scene.remove_game_object_for_command(id)?EditorCommandResult::ok():EditorCommandResult::failed("missing");}
    EditorCommandResult restore_delete_subtree(const GameObjectSubtreeSnapshot& snapshot,const GameObjectId& parent,size_t index) override {
        const auto result=restore_subtree(scene,snapshot,parent,index);return result.success?EditorCommandResult::ok():EditorCommandResult::failed(result.error);
    }
    bool scene_game_object_exists(const GameObjectId& id) const override {return game_object_exists(id);}
    DeleteGameObjectSelectionSnapshot capture_delete_selection() const override {return {selection.selected_ids(),selection.primary_id()};}
    void apply_delete_selection(const DeleteGameObjectSelectionSnapshot& snapshot,bool restore) override {
        selection.clear();for(const auto& id:snapshot.selected_ids)if(restore || game_object_exists(id))selection.select(id,true);
    }
    void mark_delete_scene_modified() override {}
    std::optional<GameObjectSubtreeSnapshot> capture_duplicate_source(const GameObjectId& id,std::string* error) const override {return capture_subtree(scene,id,error);}
    std::optional<ClonedGameObjectSubtreeSnapshot> clone_duplicate_source(const GameObjectSubtreeSnapshot& snapshot,std::string* error) const override {return clone_subtree_snapshot(scene,snapshot,error);}
    EditorCommandResult restore_duplicate_subtree(const GameObjectSubtreeSnapshot& snapshot,const GameObjectId& parent,size_t index) override {return restore_delete_subtree(snapshot,parent,index);}
    EditorCommandResult delete_duplicate_subtree(const GameObjectId& id) override {return delete_scene_subtree(id);}
    bool duplicate_game_object_exists(const GameObjectId& id) const override {return game_object_exists(id);}
    DuplicateGameObjectSelectionSnapshot capture_duplicate_selection() const override {return {selection.selected_ids(),selection.primary_id()};}
    void apply_duplicate_selection(const DuplicateGameObjectSelectionSnapshot& snapshot,const GameObjectId& root,bool restore) override {
        if(!restore){selection.select(root);return;}selection.clear();for(const auto& id:snapshot.selected_ids)if(game_object_exists(id))selection.select(id,true);
    }
    void mark_duplicate_scene_modified() override {}
    std::optional<GameObjectHierarchyLocation> query_reparent_location(const GameObjectId& id) const override {return scene.query_hierarchy_location(id);}
    std::optional<ReparentGameObjectTransformState> query_reparent_transform(const GameObjectId& id) const override {
        const auto* object=scene.game_object(id);if(!object)return {};
        ReparentGameObjectTransformState state;
        if(const auto* transform=object->component<TransformComponent>()){state.local=transform->local_transform();state.world=transform->world_transform();}
        return state;
    }
    std::optional<GameObjectReparentPlan> can_reparent_game_object(const GameObjectReparentRequest& request) override {return scene.can_reparent(request);}
    EditorCommandResult reparent_game_object_for_command(const GameObjectReparentRequest& request) override {
        if(++reparent_calls==fail_reparent)return EditorCommandResult::failed("injected");
        auto result=scene.reparent_game_object(request);if(!result)return EditorCommandResult::failed("invalid");scene.notify_game_object_reparented(*result);return EditorCommandResult::ok();
    }
    EditorCommandResult restore_reparent_state_for_command(const GameObjectId& id,const GameObjectHierarchyLocation& location,const std::optional<Transform>& transform) override {
        auto result=scene.reparent_game_object({id,location.parent_id,location.sibling_index,false});
        if(!result)return EditorCommandResult::failed("restore failed");
        if(transform)scene.game_object(id)->component<TransformComponent>()->local_transform()=*transform;
        scene.notify_game_object_reparented(*result);return EditorCommandResult::ok();
    }
    EditorCommandResult rename_game_object(const GameObjectId& id,const std::string& name) override {
        auto* object=scene.game_object(id);if(!object)return EditorCommandResult::failed("missing");object->set_name(name);return EditorCommandResult::ok();
    }
    EditorCommandResult set_game_object_active(const GameObjectId& id,bool active) override {
        auto* object=scene.game_object(id);if(!object)return EditorCommandResult::failed("missing");object->set_active(active);return EditorCommandResult::ok();
    }
    EditorCommandResult set_game_object_layer(const GameObjectId&,uint8_t) override {return EditorCommandResult::ok();}
    EditorCommandResult restore_prefab_instance(const PreparedPrefabInstance& value) override {
        auto result=restore_subtree(scene,value.snapshot,value.snapshot.original_parent_id,value.snapshot.original_sibling_index);
        if(!result.success)return EditorCommandResult::failed(result.error);
        if(!scene.attach_prefab_instance(value.identity,false,std::make_shared<PrefabData>(value.source_prefab),value.source_generation))
            return EditorCommandResult::failed("attach failed");
        return EditorCommandResult::ok();
    }
    EditorCommandResult remove_prefab_instance(const GameObjectId& id) override {scene.detach_prefab_instance(id);return delete_scene_subtree(id);}
    bool prefab_game_object_exists(const GameObjectId& id) const override {return game_object_exists(id);}
    void select_prefab_instance(const GameObjectId& id) override {selection.select(id);}
};
} // namespace sentwin::tests
