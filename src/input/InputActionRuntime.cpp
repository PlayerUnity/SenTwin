#include "InputActionRuntime.h"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <sstream>
#include <unordered_set>

namespace sentwin::input {
namespace {

constexpr float kActiveEpsilon = 0.0001f;

std::uint64_t stable_hash(std::string_view value) noexcept {
    std::uint64_t hash = 14695981039346656037ull;
    for (const unsigned char byte : value) { hash ^= byte; hash *= 1099511628211ull; }
    return hash == 0 ? 1 : hash;
}

std::string lower(std::string_view value) {
    std::string result(value);
    std::transform(result.begin(), result.end(), result.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return result;
}

std::string key_path(SenTwinKey key) {
    if (key >= SenTwinKey::A && key <= SenTwinKey::Z) {
        const char letter = static_cast<char>('a' +
            (static_cast<int>(key) - static_cast<int>(SenTwinKey::A)));
        return std::string("<Keyboard>/") + letter;
    }
    switch (key) {
    case SenTwinKey::Space: return "<Keyboard>/space";
    case SenTwinKey::Enter: return "<Keyboard>/enter";
    case SenTwinKey::Escape: return "<Keyboard>/escape";
    case SenTwinKey::LeftShift: return "<Keyboard>/leftShift";
    case SenTwinKey::RightShift: return "<Keyboard>/rightShift";
    case SenTwinKey::LeftControl: return "<Keyboard>/leftControl";
    case SenTwinKey::RightControl: return "<Keyboard>/rightControl";
    case SenTwinKey::Left: return "<Keyboard>/leftArrow";
    case SenTwinKey::Right: return "<Keyboard>/rightArrow";
    case SenTwinKey::Up: return "<Keyboard>/upArrow";
    case SenTwinKey::Down: return "<Keyboard>/downArrow";
    default: return {};
    }
}

std::string mouse_button_path(SenTwinMouseButton button) {
    switch (button) {
    case SenTwinMouseButton::Left: return "<Mouse>/leftButton";
    case SenTwinMouseButton::Right: return "<Mouse>/rightButton";
    case SenTwinMouseButton::Middle: return "<Mouse>/middleButton";
    case SenTwinMouseButton::Button4: return "<Mouse>/button4";
    case SenTwinMouseButton::Button5: return "<Mouse>/button5";
    default: return {};
    }
}

bool active(float value) noexcept { return std::abs(value) > kActiveEpsilon; }
bool active(InputVector2 value) noexcept {
    return active(value.x) || active(value.y);
}

void hash_bytes(std::uint64_t& hash, const void* data, std::size_t size) noexcept {
    constexpr std::uint64_t prime = 1099511628211ull;
    const auto* bytes = static_cast<const unsigned char*>(data);
    for (std::size_t index = 0; index < size; ++index) {
        hash ^= bytes[index];
        hash *= prime;
    }
}

template <typename T>
void hash_value(std::uint64_t& hash, const T& value) noexcept {
    hash_bytes(hash, &value, sizeof(value));
}

void hash_string(std::uint64_t& hash, std::string_view value) noexcept {
    hash_bytes(hash, value.data(), value.size());
    const unsigned char separator = 0xff;
    hash_bytes(hash, &separator, 1);
}

InputExpectedControlType expected_for(InputValueType value) noexcept {
    switch (value) {
    case InputValueType::Button: return InputExpectedControlType::Button;
    case InputValueType::Axis1D: return InputExpectedControlType::Axis1D;
    case InputValueType::Axis2D: return InputExpectedControlType::Vector2;
    }
    return InputExpectedControlType::Button;
}

} // namespace

std::uint64_t InputActionRuntime::resolution_fingerprint(
    const InputActionAsset& asset) noexcept {
    std::uint64_t hash = 1469598103934665603ull;
    hash_string(hash, asset.uuid);
    for (const auto& map : asset.maps) {
        hash_string(hash, map.uuid);
        for (const auto& action : map.actions) {
            hash_string(hash, action.uuid);
            hash_value(hash, action.value_type);
            hash_value(hash, action.expected_control_type);
            hash_value(hash, action.interaction);
            for (const auto& binding : action.bindings) {
                hash_string(hash, binding.uuid);
                hash_string(hash, lower(binding.control_path));
                hash_value(hash, binding.composite_type);
                hash_value(hash, binding.composite_part);
                hash_value(hash, std::bit_cast<std::uint32_t>(binding.scale));
                hash_value(hash, binding.invert);
                hash_value(hash, binding.enabled);
            }
        }
    }
    return hash;
}

bool InputActionRuntime::compile_asset(
    const InputActionAsset& asset,
    InputDeviceAvailability devices,
    std::vector<CompiledAction>& compiled,
    std::string* error) const {
    const auto fail = [error](std::string message) {
        if (error) *error = std::move(message);
        return false;
    };
    if (asset.uuid.empty()) return fail("Input Action Asset requires a stable UUID");

    std::unordered_set<std::string> map_ids;
    std::unordered_set<std::string> action_ids;
    std::unordered_set<std::string> binding_ids;
    compiled.clear();

    for (const auto& map : asset.maps) {
        if (map.uuid.empty() || !map_ids.insert(map.uuid).second)
            return fail("Action Map UUIDs must be non-empty and unique");
        if (map.name.empty()) return fail("Action Map requires a display name");
        for (const auto& action : map.actions) {
            if (action.uuid.empty() || !action_ids.insert(action.uuid).second)
                return fail("Action UUIDs must be non-empty and globally unique");
            if (action.name.empty()) return fail("Input Action requires a display name");
            if (action.expected_control_type != expected_for(action.value_type))
                return fail("Action expected control type does not match its value type: " + action.name);

            CompiledAction output;
            output.uuid = action.uuid;
            output.map_uuid = map.uuid;
            output.legacy_id = action.id;
            output.value_type = action.value_type;
            for (const auto& binding : action.bindings) {
                if (binding.uuid.empty() || !binding_ids.insert(binding.uuid).second)
                    return fail("Binding UUIDs must be non-empty and globally unique");
                if (!std::isfinite(binding.scale))
                    return fail("Binding scale must be finite: " + binding.uuid);
                if (binding.control_path.empty())
                    return fail("Binding control path is empty: " + binding.uuid);

                CompiledBinding resolved;
                resolved.uuid = binding.uuid;
                resolved.composite_type = binding.composite_type;
                resolved.composite_part = binding.composite_part;
                resolved.scale = binding.scale;
                resolved.invert = binding.invert;
                resolved.enabled = binding.enabled;
                const std::string path = lower(binding.control_path);
                if (path.starts_with("<keyboard>/")) {
                    const std::string key_name = path.substr(11);
                    if (key_name.size() == 1 && key_name[0] >= 'a' && key_name[0] <= 'z')
                        resolved.key = static_cast<SenTwinKey>(
                            static_cast<int>(SenTwinKey::A) + key_name[0] - 'a');
                    else if (key_name == "space") resolved.key = SenTwinKey::Space;
                    else if (key_name == "enter") resolved.key = SenTwinKey::Enter;
                    else if (key_name == "escape") resolved.key = SenTwinKey::Escape;
                    else if (key_name == "leftshift") resolved.key = SenTwinKey::LeftShift;
                    else if (key_name == "rightshift") resolved.key = SenTwinKey::RightShift;
                    else if (key_name == "leftcontrol") resolved.key = SenTwinKey::LeftControl;
                    else if (key_name == "rightcontrol") resolved.key = SenTwinKey::RightControl;
                    else if (key_name == "leftarrow") resolved.key = SenTwinKey::Left;
                    else if (key_name == "rightarrow") resolved.key = SenTwinKey::Right;
                    else if (key_name == "uparrow") resolved.key = SenTwinKey::Up;
                    else if (key_name == "downarrow") resolved.key = SenTwinKey::Down;
                    else return fail("Unsupported keyboard control path: " + binding.control_path);
                    resolved.control = ResolvedControlKind::Key;
                    resolved.device_available = devices.keyboard;
                } else if (path.starts_with("<mouse>/")) {
                    const std::string control = path.substr(8);
                    if (control == "leftbutton") {
                        resolved.control = ResolvedControlKind::MouseButton;
                        resolved.mouse_button = SenTwinMouseButton::Left;
                    } else if (control == "rightbutton") {
                        resolved.control = ResolvedControlKind::MouseButton;
                        resolved.mouse_button = SenTwinMouseButton::Right;
                    } else if (control == "middlebutton") {
                        resolved.control = ResolvedControlKind::MouseButton;
                        resolved.mouse_button = SenTwinMouseButton::Middle;
                    } else if (control == "position")
                        resolved.control = ResolvedControlKind::MousePosition;
                    else if (control == "delta")
                        resolved.control = ResolvedControlKind::MouseDelta;
                    else if (control == "scroll")
                        resolved.control = ResolvedControlKind::MouseScroll;
                    else return fail("Unsupported mouse control path: " + binding.control_path);
                    resolved.device_available = devices.mouse;
                } else {
                    return fail("Unsupported input device path: " + binding.control_path);
                }

                const bool button_control =
                    resolved.control == ResolvedControlKind::Key ||
                    resolved.control == ResolvedControlKind::MouseButton;
                if (binding.composite_type == InputCompositeType::None) {
                    if (binding.composite_part != InputCompositePart::None)
                        return fail("Composite part requires a composite type: " + binding.uuid);
                    if (action.value_type == InputValueType::Button && !button_control)
                        return fail("Button Action requires a button control: " + binding.uuid);
                    if (action.value_type == InputValueType::Axis2D && button_control)
                        return fail("Vector2 button controls require a 2D composite: " + binding.uuid);
                    if (action.value_type == InputValueType::Axis1D && !button_control)
                        return fail("Axis1D currently supports button controls or a 1D composite");
                } else {
                    if (!button_control)
                        return fail("Composite parts require button controls: " + binding.uuid);
                    if (binding.composite_type == InputCompositeType::Axis1D) {
                        if (action.value_type != InputValueType::Axis1D ||
                            (binding.composite_part != InputCompositePart::Negative &&
                             binding.composite_part != InputCompositePart::Positive))
                            return fail("Invalid 1D Axis composite part: " + binding.uuid);
                    } else if (binding.composite_type == InputCompositeType::Vector2D) {
                        const auto part = binding.composite_part;
                        if (action.value_type != InputValueType::Axis2D ||
                            (part != InputCompositePart::Up &&
                             part != InputCompositePart::Down &&
                             part != InputCompositePart::Left &&
                             part != InputCompositePart::Right))
                            return fail("Invalid 2D Vector composite part: " + binding.uuid);
                    }
                }
                output.bindings.push_back(std::move(resolved));
            }
            compiled.push_back(std::move(output));
        }
    }
    return true;
}

bool InputActionRuntime::set_asset(
    InputActionAsset asset,
    InputDeviceAvailability devices,
    std::string* error) {
    if (error) error->clear();
    std::vector<CompiledAction> candidate;
    if (!compile_asset(asset, devices, candidate, error)) return false;
    const std::uint64_t fingerprint = resolution_fingerprint(asset);
    const std::uint64_t device_fingerprint = fingerprint ^
        (devices.keyboard ? 0x4b4559424f415244ull : 0ull) ^
        (devices.mouse ? 0x4d4f555345000001ull : 0ull);
    const bool reuse_resolution = has_binding_resolution_ &&
        device_fingerprint == resolution_fingerprint_;
    if (!reuse_resolution) {
        compiled_actions_ = std::move(candidate);
        resolution_fingerprint_ = device_fingerprint;
        has_binding_resolution_ = true;
        ++binding_resolution_generation_;
        if (binding_resolution_generation_ == 0) ++binding_resolution_generation_;
    }
    asset_ = std::move(asset);
    map_enabled_.clear();
    legacy_ids_.clear();
    for (const auto& map : asset_.maps) map_enabled_[map.uuid] = map.enabled;
    for (const auto& action : compiled_actions_)
        if (action.legacy_id != 0) legacy_ids_[action.legacy_id] = action.uuid;
    values_.clear();
    values_.reserve(compiled_actions_.size());
    for (const auto& action : compiled_actions_)
        values_.emplace(action.uuid, InputActionValue{});
    snapshot_descriptors_.clear();
    snapshot_descriptors_.reserve(compiled_actions_.size());
    indexed_values_.assign(compiled_actions_.size(), InputActionValue{});
    std::uint32_t runtime_index = 0;
    for (const auto& map : asset_.maps) {
        for (const auto& action : map.actions) {
            std::string qualified;
            qualified.reserve(map.name.size() + action.name.size() + 1);
            qualified.append(map.name).push_back('/'); qualified.append(action.name);
            snapshot_descriptors_.push_back({runtime_index++, action.value_type,
                stable_hash(action.uuid), stable_hash(qualified)});
        }
    }
    enabled_ = true;
    return true;
}

bool InputActionRuntime::set_definition(
    InputActionMapDefinition definition, std::string* error) {
    if (error) error->clear();
    if (definition.id == 0 || definition.name.empty()) {
        if (error) *error = "Action Map requires a stable id and name";
        return false;
    }
    definition.uuid = "legacy-map:" + std::to_string(definition.id);
    definition.enabled = definition.enabled_by_default;
    for (auto& action : definition.actions) {
        if (action.id == 0 || action.name.empty()) {
            if (error) *error = "Action ids must be non-zero and unique";
            return false;
        }
        action.uuid = "legacy-action:" + std::to_string(action.id);
        action.expected_control_type = expected_for(action.value_type);
        std::vector<InputBindingDefinition> translated;
        std::size_t sequence = 0;
        const auto append = [&](std::vector<InputBindingDefinition>& output,
                                const InputBindingDefinition& source,
                                std::string path,
                                InputCompositeType composite,
                                InputCompositePart part,
                                std::size_t& index) {
            InputBindingDefinition binding;
            binding.uuid = action.uuid + ":binding:" + std::to_string(index++);
            binding.control_path = std::move(path);
            binding.composite_type = composite;
            binding.composite_part = part;
            binding.scale = source.scale;
            binding.invert = source.invert;
            binding.enabled = source.enabled;
            output.push_back(std::move(binding));
        };
        for (const auto& binding : action.bindings) {
            switch (binding.kind) {
            case InputBindingKind::ControlPath: {
                InputBindingDefinition copy = binding;
                if (copy.uuid.empty())
                    copy.uuid = action.uuid + ":binding:" + std::to_string(sequence++);
                translated.push_back(std::move(copy));
                break;
            }
            case InputBindingKind::Key:
                append(translated, binding, key_path(binding.key),
                    InputCompositeType::None, InputCompositePart::None, sequence);
                break;
            case InputBindingKind::MouseButton:
                append(translated, binding, mouse_button_path(binding.mouse_button),
                    InputCompositeType::None, InputCompositePart::None, sequence);
                break;
            case InputBindingKind::Axis1DComposite:
                append(translated, binding, key_path(binding.negative),
                    InputCompositeType::Axis1D, InputCompositePart::Negative, sequence);
                append(translated, binding, key_path(binding.positive),
                    InputCompositeType::Axis1D, InputCompositePart::Positive, sequence);
                break;
            case InputBindingKind::Axis2DComposite:
                append(translated, binding, key_path(binding.up),
                    InputCompositeType::Vector2D, InputCompositePart::Up, sequence);
                append(translated, binding, key_path(binding.down),
                    InputCompositeType::Vector2D, InputCompositePart::Down, sequence);
                append(translated, binding, key_path(binding.left),
                    InputCompositeType::Vector2D, InputCompositePart::Left, sequence);
                append(translated, binding, key_path(binding.right),
                    InputCompositeType::Vector2D, InputCompositePart::Right, sequence);
                break;
            }
        }
        action.bindings = std::move(translated);
    }
    InputActionAsset asset;
    asset.uuid = "legacy-asset";
    asset.name = "Legacy Input Actions";
    asset.maps.push_back(std::move(definition));
    return set_asset(std::move(asset), {}, error);
}

bool InputActionRuntime::set_map_enabled(
    std::string_view map_uuid, bool enabled) noexcept {
    const auto found = map_enabled_.find(std::string(map_uuid));
    if (found == map_enabled_.end()) return false;
    found->second = enabled;
    return true;
}

bool InputActionRuntime::set_map_enabled_by_name(
    std::string_view name, bool enabled) noexcept {
    for (const auto& map : asset_.maps) {
        if (map.name == name) return set_map_enabled(map.uuid, enabled);
    }
    return false;
}

void InputActionRuntime::reset() noexcept {
    values_.clear();
    for (auto& value : indexed_values_) {
        value = {};
    }
}

void InputActionRuntime::evaluate(const InputDeviceState& state) {
    std::size_t action_index = 0;
    for (const auto& action : compiled_actions_) {
        const auto found_output = values_.find(action.uuid);
        const InputActionValue previous = found_output == values_.end()
            ? InputActionValue{} : found_output->second;
        InputActionValue output;
        output.type = action.value_type;
        const auto map = map_enabled_.find(action.map_uuid);
        const bool map_enabled = enabled_ && map != map_enabled_.end() && map->second;
        if (!map_enabled) {
            output.state = InputActionRuntimeState::Disabled;
            if (found_output == values_.end())
                values_.emplace(action.uuid, output);
            else
                found_output->second = output;
            if (action_index < indexed_values_.size()) indexed_values_[action_index] = output;
            ++action_index;
            continue;
        }

        bool button_current = false;
        bool button_previous = false;
        bool has_direct_vector_control = false;
        for (const auto& binding : action.bindings) {
            if (!binding.enabled || !binding.device_available) continue;
            bool current_button = false;
            bool previous_button = false;
            InputVector2 vector{};
            switch (binding.control) {
            case ResolvedControlKind::Key: {
                const auto phase = state.key_phase(binding.key);
                current_button = phase == InputButtonPhase::Pressed || phase == InputButtonPhase::Held;
                previous_button = phase == InputButtonPhase::Held || phase == InputButtonPhase::Released;
                break;
            }
            case ResolvedControlKind::MouseButton: {
                const auto phase = state.mouse_button_phase(binding.mouse_button);
                current_button = phase == InputButtonPhase::Pressed || phase == InputButtonPhase::Held;
                previous_button = phase == InputButtonPhase::Held || phase == InputButtonPhase::Released;
                break;
            }
            case ResolvedControlKind::MousePosition: vector = state.mouse_window_position(); break;
            case ResolvedControlKind::MouseDelta: vector = state.mouse_delta(); break;
            case ResolvedControlKind::MouseScroll: vector = state.scroll_delta(); break;
            }
            const float multiplier = binding.scale * (binding.invert ? -1.0f : 1.0f);
            if (action.value_type == InputValueType::Button) {
                button_current |= current_button;
                button_previous |= previous_button;
            } else if (action.value_type == InputValueType::Axis1D) {
                float sign = 1.0f;
                if (binding.composite_part == InputCompositePart::Negative) sign = -1.0f;
                output.axis1d += (current_button ? 1.0f : 0.0f) * sign * multiplier;
            } else if (action.value_type == InputValueType::Axis2D) {
                if (binding.composite_type == InputCompositeType::Vector2D) {
                    const float amount = current_button ? multiplier : 0.0f;
                    switch (binding.composite_part) {
                    case InputCompositePart::Up: output.axis2d.y += amount; break;
                    case InputCompositePart::Down: output.axis2d.y -= amount; break;
                    case InputCompositePart::Left: output.axis2d.x -= amount; break;
                    case InputCompositePart::Right: output.axis2d.x += amount; break;
                    default: break;
                    }
                } else {
                    has_direct_vector_control = true;
                    output.axis2d.x += vector.x * multiplier;
                    output.axis2d.y += vector.y * multiplier;
                }
            }
        }
        output.axis1d = std::clamp(output.axis1d, -1.0f, 1.0f);
        if (!has_direct_vector_control) {
            output.axis2d.x = std::clamp(output.axis2d.x, -1.0f, 1.0f);
            output.axis2d.y = std::clamp(output.axis2d.y, -1.0f, 1.0f);
        }

        bool current_active = false;
        bool previous_active = false;
        if (action.value_type == InputValueType::Button) {
            current_active = button_current;
            previous_active = button_previous;
        } else {
            current_active = action.value_type == InputValueType::Axis1D
                ? active(output.axis1d) : active(output.axis2d);
            previous_active = action.value_type == InputValueType::Axis1D
                ? active(previous.axis1d) : active(previous.axis2d);
        }
        output.started_this_frame = current_active && !previous_active;
        output.pressed_this_frame = output.started_this_frame;
        output.released_this_frame = !current_active && previous_active;
        if (current_active) {
            output.state = InputActionRuntimeState::Performed;
            output.phase = output.pressed_this_frame
                ? InputButtonPhase::Pressed : InputButtonPhase::Held;
        } else if (output.released_this_frame) {
            output.state = InputActionRuntimeState::Canceled;
            output.phase = InputButtonPhase::Released;
        } else {
            output.state = InputActionRuntimeState::Waiting;
            output.phase = InputButtonPhase::Up;
        }
        if (found_output == values_.end())
            values_.emplace(action.uuid, output);
        else
            found_output->second = output;
        if (action_index < indexed_values_.size()) indexed_values_[action_index] = output;
        ++action_index;
    }
}

std::size_t InputActionRuntime::active_map_count() const noexcept {
    std::size_t count = 0;
    for (const auto& [id, enabled] : map_enabled_) if (enabled_ && enabled) ++count;
    return count;
}

std::size_t InputActionRuntime::resolved_binding_count() const noexcept {
    std::size_t count = 0;
    for (const auto& action : compiled_actions_)
        for (const auto& binding : action.bindings)
            if (binding.enabled && binding.device_available) ++count;
    return count;
}

const InputActionValue* InputActionRuntime::value_at(std::size_t index) const noexcept {
    return index < indexed_values_.size() ? &indexed_values_[index] : nullptr;
}

const InputActionValue* InputActionRuntime::value(InputActionId id) const noexcept {
    const auto found = legacy_ids_.find(id);
    return found == legacy_ids_.end() ? nullptr : value(found->second);
}

const InputActionValue* InputActionRuntime::value(
    std::string_view action_uuid) const noexcept {
    const auto found = values_.find(std::string(action_uuid));
    return found == values_.end() ? nullptr : &found->second;
}

const InputActionValue* InputActionRuntime::find_by_name(
    std::string_view action_name, std::string_view map_uuid) const noexcept {
    for (const auto& map : asset_.maps) {
        if (!map_uuid.empty() && map.uuid != map_uuid) continue;
        for (const auto& action : map.actions)
            if (action.name == action_name) return value(action.uuid);
    }
    return nullptr;
}

bool InputActionRuntime::is_pressed(std::string_view uuid) const noexcept {
    const auto* found = value(uuid);
    return found && (found->phase == InputButtonPhase::Pressed ||
                     found->phase == InputButtonPhase::Held);
}
bool InputActionRuntime::was_pressed_this_frame(std::string_view uuid) const noexcept {
    const auto* found = value(uuid); return found && found->pressed_this_frame;
}
bool InputActionRuntime::was_released_this_frame(std::string_view uuid) const noexcept {
    const auto* found = value(uuid); return found && found->released_this_frame;
}
float InputActionRuntime::read_float(std::string_view uuid) const noexcept {
    const auto* found = value(uuid); return found ? found->axis1d : 0.0f;
}
InputVector2 InputActionRuntime::read_vector2(std::string_view uuid) const noexcept {
    const auto* found = value(uuid); return found ? found->axis2d : InputVector2{};
}

} // namespace sentwin::input
