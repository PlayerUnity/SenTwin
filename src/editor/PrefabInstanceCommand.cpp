#include "PrefabInstanceCommand.h"
namespace sentwin::editor {
PrefabInstanceCommand::PrefabInstanceCommand(EditorCommandScope s,sentwin::scene::GameObjectSubtreeSnapshot b,std::optional<sentwin::scene::GameObjectSubtreeSnapshot>a,sentwin::scene::PrefabInstanceIdentity i,std::shared_ptr<const sentwin::scene::PrefabData> p,std::uint64_t g,Action action):scope_(std::move(s)),before_(std::move(b)),after_(std::move(a)),identity_(std::move(i)),baseline_(std::move(p)),generation_(g),action_(action){metadata_.name=action==Action::Unpack?"Unpack Prefab":"Revert Prefab Overrides";metadata_.target_scene_id=scope_.scene_identity;}
EditorCommandResult PrefabInstanceCommand::apply(EditorCommandContext&c,bool after){auto v=validate_command_scope(scope_,c.command_scope());if(!v.success)return v;auto*r=dynamic_cast<IPrefabInstanceCommandResolver*>(c.target_resolver);if(!r)return EditorCommandResult::failed("Prefab resolver unavailable");if(action_==Action::Unpack)return r->apply_prefab_instance_state(before_,identity_,baseline_,generation_,after);return r->apply_prefab_instance_state(after?*after_:before_,identity_,baseline_,generation_,false);}
EditorCommandResult PrefabInstanceCommand::execute(EditorCommandContext&c){return apply(c,true);}EditorCommandResult PrefabInstanceCommand::undo(EditorCommandContext&c){return apply(c,false);}EditorCommandResult PrefabInstanceCommand::redo(EditorCommandContext&c){return apply(c,true);}
std::size_t PrefabInstanceCommand::estimated_snapshot_bytes()const noexcept{
 std::size_t bytes=sizeof(*this)+sentwin::scene::estimate_memory_bytes(before_);
 if(after_)bytes+=sentwin::scene::estimate_memory_bytes(*after_);
 if(baseline_)bytes+=sentwin::scene::estimate_prefab_data_bytes(*baseline_);
 bytes+=identity_.prefab_asset_uuid.uuid.capacity()+identity_.nodes.capacity()*sizeof(sentwin::scene::PrefabInstanceNodeLink);
 for(const auto& node:identity_.nodes)bytes+=node.prefab_node_id.value.capacity()+node.game_object_id.value().capacity();
 return bytes;
}
}
