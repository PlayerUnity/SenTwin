#pragma once

#include "InputTypes.h"

#include <cstdint>
#include <string>
#include <vector>

namespace nexus::input {

// Numeric ids remain only for the pre-asset compatibility API. Persisted
// Action assets use UUID strings.
using InputActionId = std::uint64_t;
using InputActionMapId = std::uint64_t;
using InputActionUuid = std::string;
using InputActionMapUuid = std::string;
using InputBindingUuid = std::string;

enum class InputExpectedControlType : std::uint8_t { Button, Axis1D, Vector2 };
// The type boundary is intentional: later interactions extend this enum and
// compiler without changing persisted Action/Binding identity.
enum class InputInteractionType : std::uint8_t { Press };
enum class InputCompositeType : std::uint8_t { None, Axis1D, Vector2D };
enum class InputCompositePart : std::uint8_t {
    None, Negative, Positive, Up, Down, Left, Right
};

// Source compatibility for the first input-foundation stage.
enum class InputBindingKind : std::uint8_t {
    ControlPath, Key, MouseButton, Axis1DComposite, Axis2DComposite
};

struct InputBindingDefinition {
    InputBindingUuid uuid;
    std::string control_path;
    InputCompositeType composite_type = InputCompositeType::None;
    InputCompositePart composite_part = InputCompositePart::None;
    float scale = 1.0f;
    bool invert = false;
    bool enabled = true;

    // Legacy fields are translated by set_definition(); evaluate() never
    // parses or interprets them.
    InputBindingKind kind = InputBindingKind::ControlPath;
    NexusKey key = NexusKey::Unknown;
    NexusMouseButton mouse_button = NexusMouseButton::Left;
    NexusKey negative = NexusKey::Unknown;
    NexusKey positive = NexusKey::Unknown;
    NexusKey up = NexusKey::Unknown;
    NexusKey down = NexusKey::Unknown;
    NexusKey left = NexusKey::Unknown;
    NexusKey right = NexusKey::Unknown;
};

struct InputActionDefinition {
    InputActionUuid uuid;
    InputActionId id = 0;
    std::string name;
    InputValueType value_type = InputValueType::Button;
    InputExpectedControlType expected_control_type = InputExpectedControlType::Button;
    InputInteractionType interaction = InputInteractionType::Press;
    std::vector<InputBindingDefinition> bindings;
};

struct InputActionMapDefinition {
    InputActionMapUuid uuid;
    InputActionMapId id = 0;
    std::string name;
    bool enabled = true;
    bool enabled_by_default = true;
    std::vector<InputActionDefinition> actions;
};

struct InputActionAsset {
    std::string uuid;
    std::string name;
    std::vector<InputActionMapDefinition> maps;
};

struct InputDeviceAvailability {
    bool keyboard = true;
    bool mouse = true;
};

} // namespace nexus::input
