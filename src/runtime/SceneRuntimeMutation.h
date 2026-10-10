#pragma once
#include "RuntimeBehavior.h"

class Scene;
namespace nexus::runtime {
// Immediate application at the BehaviorWorld MutationQueue safe boundary.
// No retained Scene/Component pointer and no Editor commands/revisions.
RuntimeBehaviorResult apply_scene_runtime_mutation(Scene& scene,
    const RuntimeMutationRequest& request, bool callbacks_allowed);
} // namespace nexus::runtime
