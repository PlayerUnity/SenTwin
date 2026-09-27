#pragma once
#include "IEditorCommand.h"
#include "../scene/PrefabOverrideService.h"
namespace nexus::editor {
class IPrefabInstanceCommandResolver:public virtual IEditorCommandTargetResolver{
public:virtual EditorCommandResult apply_prefab_instance_state(const nexus::scene::GameObjectSubtreeSnapshot&,const nexus::scene::PrefabInstanceIdentity&,std::shared_ptr<const nexus::scene::PrefabData>,std::uint64_t,bool)=0;};
class PrefabInstanceCommand final:public IEditorCommand{
public:enum class Action{RevertAll,Unpack};
 PrefabInstanceCommand(EditorCommandScope,nexus::scene::GameObjectSubtreeSnapshot before,
  std::optional<nexus::scene::GameObjectSubtreeSnapshot> after,nexus::scene::PrefabInstanceIdentity,
  std::shared_ptr<const nexus::scene::PrefabData>,std::uint64_t,Action);
 const EditorCommandMetadata& metadata()const noexcept override{return metadata_;}
 std::string diagnostic_target_id()const override{return identity_.instance_root_id.value();}
 EditorCommandResult execute(EditorCommandContext&)override;EditorCommandResult undo(EditorCommandContext&)override;EditorCommandResult redo(EditorCommandContext&)override;
 std::size_t estimated_snapshot_bytes()const noexcept override;
private:EditorCommandResult apply(EditorCommandContext&,bool after);EditorCommandScope scope_;nexus::scene::GameObjectSubtreeSnapshot before_;std::optional<nexus::scene::GameObjectSubtreeSnapshot> after_;nexus::scene::PrefabInstanceIdentity identity_;std::shared_ptr<const nexus::scene::PrefabData> baseline_;std::uint64_t generation_;Action action_;EditorCommandMetadata metadata_;
};}
