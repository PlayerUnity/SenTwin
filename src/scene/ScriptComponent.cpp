#include "ScriptComponent.h"

namespace sentwin::scene {

const char* script_runtime_state_name(ScriptRuntimeState state) noexcept {
    switch (state) {
    case ScriptRuntimeState::Unloaded: return "Unloaded";
    case ScriptRuntimeState::Ready: return "Ready";
    case ScriptRuntimeState::Missing: return "Missing Script";
    case ScriptRuntimeState::Failed: return "Failed Script";
    case ScriptRuntimeState::Expired: return "Expired";
    }
    return "Unknown";
}

ScriptComponent::ScriptComponent() : Component(ComponentType::Script) {}

ScriptComponent::ScriptComponent(
    std::string script_asset_uuid, std::string script_type_id, bool enabled,
    std::vector<SerializedBehaviorProperty> properties)
    : Component(ComponentType::Script), asset_uuid_(std::move(script_asset_uuid)),
      type_id_(std::move(script_type_id)), enabled_(enabled),
      properties_(std::move(properties)) {}

std::unique_ptr<Component> ScriptComponent::clone() const {
    return std::make_unique<ScriptComponent>(
        asset_uuid_, type_id_, enabled_, properties_);
}

} // namespace sentwin::scene
