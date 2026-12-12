#pragma once
#include "IEditorCommand.h"
#include "../scene/PrefabOverrideService.h"
namespace sentwin::editor {
class IPrefabInstanceCommandResolver:public virtual IEditorCommandTargetResolver{
public:virtual EditorCommandResult apply_prefab_instance_state(const sentwin::scene::GameObjectSubtreeSnapshot&,const sentwin::scene::PrefabInstanceIdentity&,std::shared_ptr<const sentwin::scene::PrefabData>,std::uint64_t,bool)=0;};
class PrefabInstanceCommand final:public IEditorCommand{
public:enum class Action{RevertAll,Unpack};
 PrefabInstanceCommand(EditorCommandScope,sentwin::scene::GameObjectSubtreeSnapshot before,
  std::optional<sentwin::scene::GameObjectSubtreeSnapshot> after,sentwin::scene::PrefabInstanceIdentity,
  std::shared_ptr<const sentwin::scene::PrefabData>,std::uint64_t,Action);
 const EditorCommandMetadata& metadata()const noexcept override{return metadata_;}
 std::string diagnostic_target_id()const override{return identity_.instance_root_id.value();}
 EditorCommandResult execute(EditorCommandContext&)override;EditorCommandResult undo(EditorCommandContext&)override;EditorCommandResult redo(EditorCommandContext&)override;
 std::size_t estimated_snapshot_bytes()const noexcept override;
 bool requires_reserved_history() const noexcept override {
     return baseline_ && (!baseline_->nested_models.empty() || sentwin::scene::model_prefab_binding(*baseline_));
 }
private:EditorCommandResult apply(EditorCommandContext&,bool after);EditorCommandScope scope_;sentwin::scene::GameObjectSubtreeSnapshot before_;std::optional<sentwin::scene::GameObjectSubtreeSnapshot> after_;sentwin::scene::PrefabInstanceIdentity identity_;std::shared_ptr<const sentwin::scene::PrefabData> baseline_;std::uint64_t generation_;Action action_;EditorCommandMetadata metadata_;
};}
