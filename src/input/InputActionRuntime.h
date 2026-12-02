#pragma once

#include "InputActionDefinition.h"
#include "InputDeviceState.h"

#include <cstdint>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace sentwin::input {

enum class InputActionRuntimeState : std::uint8_t {
    Disabled, Waiting, Started, Performed, Canceled
};

struct InputActionValue {
    InputValueType type = InputValueType::Button;
    InputButtonPhase phase = InputButtonPhase::Up;
    InputActionRuntimeState state = InputActionRuntimeState::Waiting;
    float axis1d = 0.0f;
    InputVector2 axis2d{};
    bool started_this_frame = false;
    bool pressed_this_frame = false;
    bool released_this_frame = false;
};

class InputActionRuntime {
public:
    struct SnapshotActionDescriptor {
        std::uint32_t runtime_index = 0;
        InputValueType value_type = InputValueType::Button;
        std::uint64_t action_uuid_hash = 0;
        std::uint64_t qualified_name_hash = 0;
    };
    bool set_asset(InputActionAsset asset,
                   InputDeviceAvailability devices = {},
                   std::string* error = nullptr);
    bool set_definition(InputActionMapDefinition definition,
                        std::string* error = nullptr);

    void set_enabled(bool enabled) noexcept { enabled_ = enabled; }
    bool set_map_enabled(std::string_view map_uuid, bool enabled) noexcept;
    bool set_map_enabled_by_name(std::string_view name, bool enabled) noexcept;
    void reset() noexcept;
    void evaluate(const InputDeviceState& state);

    [[nodiscard]] const InputActionValue* value(InputActionId id) const noexcept;
    [[nodiscard]] const InputActionValue* value(std::string_view action_uuid) const noexcept;
    [[nodiscard]] const InputActionValue* find_by_name(
        std::string_view action_name,
        std::string_view map_uuid = {}) const noexcept;
    [[nodiscard]] bool is_pressed(std::string_view action_uuid) const noexcept;
    [[nodiscard]] bool was_pressed_this_frame(std::string_view action_uuid) const noexcept;
    [[nodiscard]] bool was_released_this_frame(std::string_view action_uuid) const noexcept;
    [[nodiscard]] float read_float(std::string_view action_uuid) const noexcept;
    [[nodiscard]] InputVector2 read_vector2(std::string_view action_uuid) const noexcept;
    [[nodiscard]] std::uint64_t binding_resolution_generation() const noexcept {
        return binding_resolution_generation_;
    }
    [[nodiscard]] const InputActionAsset& asset() const noexcept { return asset_; }
    [[nodiscard]] std::size_t active_map_count() const noexcept;
    [[nodiscard]] std::size_t action_count() const noexcept { return compiled_actions_.size(); }
    [[nodiscard]] std::size_t resolved_binding_count() const noexcept;
    [[nodiscard]] const std::vector<SnapshotActionDescriptor>&
        snapshot_descriptors() const noexcept { return snapshot_descriptors_; }
    [[nodiscard]] const InputActionValue* value_at(std::size_t index) const noexcept;

private:
    enum class ResolvedControlKind : std::uint8_t {
        Key, MouseButton, MousePosition, MouseDelta, MouseScroll
    };
    struct CompiledBinding {
        InputBindingUuid uuid;
        ResolvedControlKind control = ResolvedControlKind::Key;
        SenTwinKey key = SenTwinKey::Unknown;
        SenTwinMouseButton mouse_button = SenTwinMouseButton::Left;
        InputCompositeType composite_type = InputCompositeType::None;
        InputCompositePart composite_part = InputCompositePart::None;
        float scale = 1.0f;
        bool invert = false;
        bool enabled = true;
        bool device_available = true;
    };
    struct CompiledAction {
        InputActionUuid uuid;
        InputActionMapUuid map_uuid;
        InputActionId legacy_id = 0;
        InputValueType value_type = InputValueType::Button;
        std::vector<CompiledBinding> bindings;
    };

    static std::uint64_t resolution_fingerprint(const InputActionAsset& asset) noexcept;
    bool compile_asset(const InputActionAsset& asset,
                       InputDeviceAvailability devices,
                       std::vector<CompiledAction>& compiled,
                       std::string* error) const;

    InputActionAsset asset_;
    std::vector<CompiledAction> compiled_actions_;
    std::vector<SnapshotActionDescriptor> snapshot_descriptors_;
    std::vector<InputActionValue> indexed_values_;
    std::unordered_map<InputActionUuid, InputActionValue> values_;
    std::unordered_map<InputActionId, InputActionUuid> legacy_ids_;
    std::unordered_map<InputActionMapUuid, bool> map_enabled_;
    std::uint64_t resolution_fingerprint_ = 0;
    std::uint64_t binding_resolution_generation_ = 0;
    bool has_binding_resolution_ = false;
    bool enabled_ = false;
};

} // namespace sentwin::input
