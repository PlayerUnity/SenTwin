#pragma once
#include "RuntimeBehavior.h"

class Scene;
namespace sentwin::runtime {
// Immediate application at the BehaviorWorld MutationQueue safe boundary.
// No retained Scene/Component pointer and no Editor commands/revisions.
RuntimeBehaviorResult apply_scene_runtime_mutation(Scene& scene,
    const RuntimeMutationRequest& request, bool callbacks_allowed,ui::IRuntimeTextAccess* text=nullptr);
std::optional<ui::RuntimeTextRead> read_runtime_input_field(const Scene&,const ui::IRuntimeTextAccess&,
    const GameObjectId&,std::uint64_t);
std::optional<RuntimeLocalLightState> read_scene_runtime_light(const Scene&,const RuntimeLocalLightIdentity&);
} // namespace sentwin::runtime
