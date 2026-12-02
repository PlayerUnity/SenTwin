#pragma once

#include "BehaviorComponent.h"
#include "Component.h"

#include <cstdint>
#include <string>
#include <vector>

namespace sentwin::scene {

enum class ScriptRuntimeState : std::uint8_t {
    Unloaded,
    Ready,
    Missing,
    Failed,
    Expired,
};

// Persistent, language-neutral script identity. Runtime handles and VM
// objects deliberately do not live in this component.
class ScriptComponent final : public Component {
public:
    ScriptComponent();
    ScriptComponent(std::string script_asset_uuid, std::string script_type_id,
        bool enabled = true,
        std::vector<SerializedBehaviorProperty> properties = {});

    const std::string& script_asset_uuid() const noexcept { return asset_uuid_; }
    const std::string& script_type_id() const noexcept { return type_id_; }
    bool enabled() const noexcept { return enabled_; }
    void set_identity(std::string asset_uuid, std::string type_id) {
        asset_uuid_ = std::move(asset_uuid); type_id_ = std::move(type_id);
        runtime_state_ = ScriptRuntimeState::Unloaded;
        runtime_diagnostic_.clear();
    }
    void set_enabled(bool value) noexcept { enabled_ = value; }
    const std::vector<SerializedBehaviorProperty>& serialized_properties() const noexcept {
        return properties_;
    }
    std::vector<SerializedBehaviorProperty>& serialized_properties() noexcept {
        return properties_;
    }
    void set_runtime_state(ScriptRuntimeState value) noexcept { runtime_state_ = value; }
    ScriptRuntimeState runtime_state() const noexcept { return runtime_state_; }
    void set_runtime_status(ScriptRuntimeState value, std::string diagnostic = {}) {
        runtime_state_ = value;
        runtime_diagnostic_ = std::move(diagnostic);
    }
    const std::string& runtime_diagnostic() const noexcept {
        return runtime_diagnostic_;
    }
    std::unique_ptr<Component> clone() const override;

private:
    std::string asset_uuid_;
    std::string type_id_;
    bool enabled_ = true;
    std::vector<SerializedBehaviorProperty> properties_;
    ScriptRuntimeState runtime_state_ = ScriptRuntimeState::Unloaded;
    std::string runtime_diagnostic_;
};

const char* script_runtime_state_name(ScriptRuntimeState state) noexcept;

} // namespace sentwin::scene
