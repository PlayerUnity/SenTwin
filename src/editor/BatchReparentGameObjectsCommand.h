#pragma once
#include "ReparentGameObjectCommand.h"
#include <vector>
#include <limits>
#include <algorithm>
#include <unordered_set>

namespace sentwin::editor {
// All roots share a destination. The destination cannot be inside any root.
// Preflight runs for ALL roots before mutation. Snapshots are ID/TRS values only.
class BatchReparentGameObjectsCommand final:public IEditorCommand {
    struct State {GameObjectId id; sentwin::scene::GameObjectHierarchyLocation location;std::optional<Transform> local;};
    EditorCommandMetadata metadata_;
    EditorCommandScope scope_;
    std::vector<sentwin::scene::GameObjectReparentRequest> requests_;
    std::vector<State> before_,after_;
    static std::optional<std::vector<State>> capture(IReparentGameObjectCommandTargetResolver& target,
        const std::vector<sentwin::scene::GameObjectReparentRequest>& requests) {
        std::vector<State> result;
        for(const auto& request:requests) {
            const auto location=target.query_reparent_location(request.object_id);
            const auto transform=target.query_reparent_transform(request.object_id);
            if(!location||!transform)return {};
            result.push_back({request.object_id,*location,transform->local});
        }
        return result;
    }
    static EditorCommandResult write_states(IReparentGameObjectCommandTargetResolver& target,const std::vector<State>& states) {
        for(const auto& state:states) {
            const auto current=target.query_reparent_transform(state.id);
            if(!current || (state.local&&!current->local) ||
                (state.location.parent_id.valid()&&!target.query_reparent_location(state.location.parent_id)))
                return EditorCommandResult::failed("Batch restore target/Parent/Transform missing");
        }
        // Stage at the end, then restore each affected parent's ascending slots.
        for(const auto& state:states) {
            auto result=target.restore_reparent_state_for_command(state.id,
                {state.location.parent_id,std::numeric_limits<std::size_t>::max()},state.local);
            if(!result.success)return result;
        }
        auto ordered=states;
        std::stable_sort(ordered.begin(),ordered.end(),[](const State& a,const State& b){
            return a.location.parent_id.value()==b.location.parent_id.value()?a.location.sibling_index<b.location.sibling_index:
                a.location.parent_id.value()<b.location.parent_id.value();});
        for(const auto& state:ordered) {
            auto result=target.restore_reparent_state_for_command(state.id,state.location,state.local);
            if(!result.success)return result;
        }
        return EditorCommandResult::ok();
    }
    EditorCommandResult restore(EditorCommandContext& context,const std::vector<State>& states) {
        if(auto valid=validate_command_scope(scope_,context.command_scope());!valid.success)return valid;
        auto* target=dynamic_cast<IReparentGameObjectCommandTargetResolver*>(context.target_resolver);
        if(!target||states.empty())return EditorCommandResult::failed("Batch Reparent snapshot unavailable");
        auto rollback=capture(*target,requests_);if(!rollback)return EditorCommandResult::failed("Batch Reparent target missing");
        auto result=write_states(*target,states);
        if(!result.success && !write_states(*target,*rollback).success)
            return EditorCommandResult::failed("Batch Reparent restore rollback failed",EditorCommandError::InternalError);
        return result;
    }
public:
    BatchReparentGameObjectsCommand(EditorCommandScope scope,std::vector<sentwin::scene::GameObjectReparentRequest> requests)
        :scope_(std::move(scope)),requests_(std::move(requests)) {
        metadata_.name="Reparent GameObjects";metadata_.target_scene_id=scope_.scene_identity;
    }
    const EditorCommandMetadata& metadata()const noexcept override{return metadata_;}
    std::size_t estimated_memory_bytes()const noexcept override {
        std::size_t bytes=sizeof(*this)+scope_.project_uuid.capacity()+scope_.scene_identity.capacity();
        for(const auto& request:requests_)bytes+=sizeof(request)+request.object_id.value().capacity()+request.target_parent_id.value().capacity();
        for(const auto* states:{&before_,&after_})for(const auto& state:*states)
            bytes+=sizeof(state)+state.id.value().capacity()+state.location.parent_id.value().capacity();
        return bytes;
    }
    EditorCommandResult execute(EditorCommandContext& context)override {
        if(auto valid=validate_command_scope(scope_,context.command_scope());!valid.success)return valid;
        auto* target=dynamic_cast<IReparentGameObjectCommandTargetResolver*>(context.target_resolver);
        if(!target||requests_.empty()||!before_.empty())return EditorCommandResult::failed("Invalid batch Reparent");
        bool changed=false;
        std::unordered_set<GameObjectId> roots;
        for(const auto& request:requests_)if(!roots.insert(request.object_id).second)
            return EditorCommandResult::failed("Duplicate batch root");
        for(const auto& request:requests_) {
            auto location=target->query_reparent_location(request.object_id);
            std::unordered_set<GameObjectId> visited;
            while(location && location->parent_id.valid()) {
                if(roots.contains(location->parent_id)||!visited.insert(location->parent_id).second)
                    return EditorCommandResult::failed("Batch contains nested roots or cycle");
                location=target->query_reparent_location(location->parent_id);
            }
        }
        for(std::size_t i=0;i<requests_.size();++i) {
            const auto& request=requests_[i];
            if(request.target_parent_id!=requests_[0].target_parent_id || request.target_sibling_index!=requests_[0].target_sibling_index+i)
                return EditorCommandResult::failed("Batch destination must be consecutive");
            for(std::size_t j=0;j<i;++j) if(request.object_id==requests_[j].object_id)
                return EditorCommandResult::failed("Duplicate batch root");
            const auto plan=target->can_reparent_game_object(request);
            if(!plan)return EditorCommandResult::failed("Batch Reparent rejected: cycle, missing target or non-representable world Transform");
            changed|=plan->source.parent_id!=request.target_parent_id || plan->source.sibling_index!=request.target_sibling_index;
        }
        if(!changed)return EditorCommandResult::no_change();
        auto before=capture(*target,requests_);if(!before)return EditorCommandResult::failed("Batch snapshot missing");
        before_=*before;
        auto fail=[&](EditorCommandResult result) {
            const auto rollback=write_states(*target,before_);before_.clear();
            return rollback.success?result:EditorCommandResult::failed("Batch Reparent rollback failed",EditorCommandError::InternalError);
        };
        for(auto request:requests_) {
            request.target_sibling_index=std::numeric_limits<std::size_t>::max();
            auto result=target->reparent_game_object_for_command(request);
            if(!result.success)return fail(result);
        }
        for(const auto& request:requests_) {
            auto result=target->reparent_game_object_for_command(request);
            if(!result.success)return fail(result);
        }
        auto after=capture(*target,requests_);if(!after)return fail(EditorCommandResult::failed("Batch result missing"));
        after_=std::move(*after);return EditorCommandResult::ok();
    }
    EditorCommandResult undo(EditorCommandContext& context)override{return restore(context,before_);}
    EditorCommandResult redo(EditorCommandContext& context)override{return restore(context,after_);}
};
}
