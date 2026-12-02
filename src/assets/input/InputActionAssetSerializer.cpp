#include "InputActionAssetSerializer.h"

#include "../../input/InputActionRuntime.h"
#include "../AssetUuid.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <fstream>
#include <iterator>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#endif

namespace sentwin::assets {
namespace {
using Json = nlohmann::json;
using namespace sentwin::input;
using sentwin::core::ProjectContext;

std::filesystem::path absolute_normal(const std::filesystem::path& path) {
    std::error_code error;
    const auto canonical = std::filesystem::weakly_canonical(path, error);
    if (!error) return canonical.lexically_normal();
    error.clear();
    const auto absolute = std::filesystem::absolute(path, error);
    return (error ? path : absolute).lexically_normal();
}

bool within(const std::filesystem::path& child, const std::filesystem::path& root) {
    const auto relative = absolute_normal(child).lexically_relative(absolute_normal(root));
    if (relative.empty()) return absolute_normal(child) == absolute_normal(root);
    return *relative.begin() != ".." && !relative.is_absolute();
}

const char* value_type_name(InputValueType value) {
    switch (value) {
    case InputValueType::Button: return "Button";
    case InputValueType::Axis1D: return "Axis1D";
    case InputValueType::Axis2D: return "Vector2";
    }
    return "Button";
}
InputValueType read_value_type(std::string_view value) {
    if (value == "Button") return InputValueType::Button;
    if (value == "Axis1D") return InputValueType::Axis1D;
    if (value == "Vector2") return InputValueType::Axis2D;
    throw std::runtime_error("Unknown Input Action value type");
}
const char* expected_name(InputExpectedControlType value) {
    switch (value) {
    case InputExpectedControlType::Button: return "Button";
    case InputExpectedControlType::Axis1D: return "Axis1D";
    case InputExpectedControlType::Vector2: return "Vector2";
    }
    return "Button";
}
InputExpectedControlType read_expected(std::string_view value) {
    if (value == "Button") return InputExpectedControlType::Button;
    if (value == "Axis1D") return InputExpectedControlType::Axis1D;
    if (value == "Vector2") return InputExpectedControlType::Vector2;
    throw std::runtime_error("Unknown expected control type");
}
const char* composite_name(InputCompositeType value) {
    switch (value) {
    case InputCompositeType::None: return "None";
    case InputCompositeType::Axis1D: return "1DAxis";
    case InputCompositeType::Vector2D: return "2DVector";
    }
    return "None";
}
InputCompositeType read_composite(std::string_view value) {
    if (value == "None") return InputCompositeType::None;
    if (value == "1DAxis") return InputCompositeType::Axis1D;
    if (value == "2DVector") return InputCompositeType::Vector2D;
    throw std::runtime_error("Unknown Input Binding composite type");
}
const char* part_name(InputCompositePart value) {
    switch (value) {
    case InputCompositePart::None: return "None";
    case InputCompositePart::Negative: return "Negative";
    case InputCompositePart::Positive: return "Positive";
    case InputCompositePart::Up: return "Up";
    case InputCompositePart::Down: return "Down";
    case InputCompositePart::Left: return "Left";
    case InputCompositePart::Right: return "Right";
    }
    return "None";
}
InputCompositePart read_part(std::string_view value) {
    if (value == "None") return InputCompositePart::None;
    if (value == "Negative") return InputCompositePart::Negative;
    if (value == "Positive") return InputCompositePart::Positive;
    if (value == "Up") return InputCompositePart::Up;
    if (value == "Down") return InputCompositePart::Down;
    if (value == "Left") return InputCompositePart::Left;
    if (value == "Right") return InputCompositePart::Right;
    throw std::runtime_error("Unknown Input Binding composite part");
}

Json document(const ProjectContext& project, const InputActionAsset& asset) {
    Json root{{"asset_type", "InputAction"},
        {"format_version", InputActionAssetSerializer::kFormatVersion},
        {"project_uuid", project.project_uuid},
        {"asset_uuid", asset.uuid}, {"name", asset.name},
        {"action_maps", Json::array()}};
    for (const auto& map : asset.maps) {
        Json map_json{{"uuid", map.uuid}, {"name", map.name},
            {"enabled", map.enabled}, {"actions", Json::array()}};
        for (const auto& action : map.actions) {
            Json action_json{{"uuid", action.uuid}, {"name", action.name},
                {"value_type", value_type_name(action.value_type)},
                {"expected_control_type", expected_name(action.expected_control_type)},
                {"interaction", "Press"}, {"bindings", Json::array()}};
            for (const auto& binding : action.bindings) {
                action_json["bindings"].push_back({
                    {"uuid", binding.uuid}, {"control_path", binding.control_path},
                    {"composite", composite_name(binding.composite_type)},
                    {"composite_part", part_name(binding.composite_part)},
                    {"enabled", binding.enabled},
                    {"processors", {{"scale", binding.scale},
                                    {"invert", binding.invert}}}});
            }
            map_json["actions"].push_back(std::move(action_json));
        }
        root["action_maps"].push_back(std::move(map_json));
    }
    return root;
}

InputActionAsset read_document(const ProjectContext& project, const Json& root) {
    if (!root.is_object() || (root.value("asset_type", std::string{}) != "InputAction" &&
            root.value("asset_type", std::string{}) != "SenTwin.InputAction" &&
            root.value("asset_type", std::string{}) != "\x4e\x65\x78\x75\x73.InputAction"))
        throw std::runtime_error("Not an Input Action Asset");
    const auto version = root.at("format_version").get<std::uint32_t>();
    if (version != InputActionAssetSerializer::kFormatVersion)
        throw std::invalid_argument("Unsupported Input Action Asset format version");
    if (root.at("project_uuid").get<std::string>() != project.project_uuid)
        throw std::domain_error("Input Action Asset belongs to another Project");
    InputActionAsset result;
    result.uuid = root.at("asset_uuid").get<std::string>();
    result.name = root.at("name").get<std::string>();
    for (const auto& map_json : root.at("action_maps")) {
        InputActionMapDefinition map;
        map.uuid = map_json.at("uuid").get<std::string>();
        map.name = map_json.at("name").get<std::string>();
        map.enabled = map_json.at("enabled").get<bool>();
        map.enabled_by_default = map.enabled;
        for (const auto& action_json : map_json.at("actions")) {
            if (action_json.value("interaction", std::string{}) != "Press")
                throw std::runtime_error("Unsupported Input Action interaction");
            InputActionDefinition action;
            action.uuid = action_json.at("uuid").get<std::string>();
            action.name = action_json.at("name").get<std::string>();
            action.value_type = read_value_type(
                action_json.at("value_type").get<std::string>());
            action.expected_control_type = read_expected(
                action_json.at("expected_control_type").get<std::string>());
            for (const auto& binding_json : action_json.at("bindings")) {
                InputBindingDefinition binding;
                binding.uuid = binding_json.at("uuid").get<std::string>();
                binding.control_path = binding_json.at("control_path").get<std::string>();
                binding.composite_type = read_composite(
                    binding_json.at("composite").get<std::string>());
                binding.composite_part = read_part(
                    binding_json.at("composite_part").get<std::string>());
                binding.enabled = binding_json.at("enabled").get<bool>();
                const auto& processors = binding_json.at("processors");
                binding.scale = processors.at("scale").get<float>();
                binding.invert = processors.at("invert").get<bool>();
                action.bindings.push_back(std::move(binding));
            }
            map.actions.push_back(std::move(action));
        }
        result.maps.push_back(std::move(map));
    }
    return result;
}

InputActionAssetResult validate(const InputActionAsset& asset) {
    InputActionRuntime runtime;
    std::string diagnostic;
    if (!runtime.set_asset(asset, {}, &diagnostic)) {
        const bool duplicate = diagnostic.find("unique") != std::string::npos;
        return InputActionAssetResult::failed(
            duplicate ? InputActionAssetError::DuplicateUuid
                      : InputActionAssetError::ValidationFailed,
            "Input Action Asset validation failed", diagnostic);
    }
    return InputActionAssetResult::ok();
}

InputActionAssetResult validate_path(
    const ProjectContext& project, const std::filesystem::path& path,
    const InputActionAssetSaveOptions* options = nullptr) {
    std::string project_error;
    if (!project.valid(&project_error))
        return InputActionAssetResult::failed(
            InputActionAssetError::InvalidProject,
            "Current Project is invalid", project_error);
    if (path.extension() != InputActionAssetSerializer::kFileExtension &&
        path.extension() != InputActionAssetSerializer::kLegacyFileExtension)
        return InputActionAssetResult::failed(
            InputActionAssetError::InvalidExtension,
            "Input Action Asset must use .input (legacy .ninput is also accepted)");
    if (!within(path, project.assets_root))
        return InputActionAssetResult::failed(
            InputActionAssetError::OutsideAssetsRoot,
            "Input Action Asset must be inside the current Project AssetsRoot");
    if (options && !options->editor_installation_root.empty() &&
        within(path, options->editor_installation_root))
        return InputActionAssetResult::failed(
            InputActionAssetError::InstallationRootRejected,
            "Refusing to write an Input Action Asset into the Editor installation");
    return InputActionAssetResult::ok();
}

bool publish(const std::filesystem::path& temporary,
             const std::filesystem::path& destination,
             std::string& diagnostic) {
#ifdef _WIN32
    if (MoveFileExW(temporary.c_str(), destination.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    diagnostic = "Windows error " + std::to_string(GetLastError());
    return false;
#else
    std::error_code error;
    std::filesystem::rename(temporary, destination, error);
    diagnostic = error.message();
    return !error;
#endif
}

InputBindingDefinition make_binding(
    std::string path, InputCompositeType composite = InputCompositeType::None,
    InputCompositePart part = InputCompositePart::None) {
    InputBindingDefinition result;
    result.uuid = generate_asset_uuid();
    result.control_path = std::move(path);
    result.composite_type = composite;
    result.composite_part = part;
    return result;
}

InputActionDefinition make_action(
    std::string name, InputValueType type, InputExpectedControlType expected) {
    InputActionDefinition result;
    result.uuid = generate_asset_uuid();
    result.name = std::move(name);
    result.value_type = type;
    result.expected_control_type = expected;
    return result;
}

} // namespace

InputActionAssetResult InputActionAssetSerializer::serialize_to_utf8(
    const ProjectContext& project, const InputActionAsset& asset,
    std::string& bytes) {
    bytes.clear();
    std::string project_error;
    if (!project.valid(&project_error))
        return InputActionAssetResult::failed(
            InputActionAssetError::InvalidProject, "Current Project is invalid", project_error);
    if (const auto valid = validate(asset); !valid.success()) return valid;
    try {
        bytes = document(project, asset).dump(
            2, ' ', false, Json::error_handler_t::strict) + "\n";
        return InputActionAssetResult::ok();
    } catch (const std::exception& exception) {
        return InputActionAssetResult::failed(
            InputActionAssetError::InvalidUtf8,
            "Input Action Asset contains invalid UTF-8", exception.what());
    }
}

InputActionAssetResult InputActionAssetSerializer::deserialize_from_utf8(
    const ProjectContext& project, std::string_view bytes,
    InputActionAsset& asset) {
    try {
        InputActionAsset candidate = read_document(project, Json::parse(bytes));
        if (const auto valid = validate(candidate); !valid.success()) return valid;
        asset = std::move(candidate);
        return InputActionAssetResult::ok();
    } catch (const std::invalid_argument& exception) {
        return InputActionAssetResult::failed(
            InputActionAssetError::UnsupportedVersion,
            "Unsupported Input Action Asset version", exception.what());
    } catch (const std::domain_error& exception) {
        return InputActionAssetResult::failed(
            InputActionAssetError::ProjectMismatch,
            "Input Action Asset belongs to another Project", exception.what());
    } catch (const std::exception& exception) {
        return InputActionAssetResult::failed(
            InputActionAssetError::InvalidDocument,
            "Invalid Input Action Asset", exception.what());
    }
}

InputActionAssetResult InputActionAssetSerializer::save(
    const ProjectContext& project, const InputActionAsset& asset,
    const std::filesystem::path& path, InputActionAssetSaveOptions options) {
    if (project.runtime_read_only)
        return InputActionAssetResult::failed(InputActionAssetError::InvalidProject,
            "Published Player data is read-only");
    if (const auto valid_path = validate_path(project, path, &options);
        !valid_path.success()) return valid_path;
    std::string bytes;
    if (const auto serialized = serialize_to_utf8(project, asset, bytes);
        !serialized.success()) return serialized;
    std::filesystem::path temporary;
    try {
        std::error_code error;
        if (std::filesystem::exists(path, error)) {
            InputActionAsset existing;
            const auto loaded = load(project, path, existing);
            if (!loaded.success()) return loaded;
            if (existing.uuid != asset.uuid)
                return InputActionAssetResult::failed(
                    InputActionAssetError::AssetUuidConflict,
                    "Refusing to replace another Input Action Asset UUID");
        }
        std::filesystem::create_directories(path.parent_path(), error);
        if (error) return InputActionAssetResult::failed(
            InputActionAssetError::IoError, "Cannot create Input Action directory", error.message());
        temporary = path;
#ifdef _WIN32
        temporary += L".tmp." + std::to_wstring(GetCurrentProcessId()) + L"." +
            std::to_wstring(std::chrono::steady_clock::now().time_since_epoch().count());
#else
        temporary += ".tmp.0." + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count());
#endif
        {
            std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
            if (!output) return InputActionAssetResult::failed(
                InputActionAssetError::IoError, "Cannot open temporary Input Action Asset");
            output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            output.flush();
            if (!output) {
                output.close(); std::filesystem::remove(temporary, error);
                return InputActionAssetResult::failed(
                    InputActionAssetError::IoError, "Cannot write temporary Input Action Asset");
            }
        }
        std::string diagnostic;
        if (!publish(temporary, path, diagnostic)) {
            std::filesystem::remove(temporary, error);
            return InputActionAssetResult::failed(
                InputActionAssetError::AtomicPublishFailed,
                "Cannot atomically publish Input Action Asset", diagnostic);
        }
        return InputActionAssetResult::ok();
    } catch (const std::exception& exception) {
        if (!temporary.empty()) {
            std::error_code ignored; std::filesystem::remove(temporary, ignored);
        }
        return InputActionAssetResult::failed(
            InputActionAssetError::IoError,
            "Input Action Asset save failed", exception.what());
    }
}

InputActionAssetResult InputActionAssetSerializer::load(
    const ProjectContext& project, const std::filesystem::path& path,
    InputActionAsset& asset) {
    if (const auto valid_path = validate_path(project, path); !valid_path.success())
        return valid_path;
    try {
        if (std::filesystem::file_size(path) > 8ull * 1024 * 1024)
            return InputActionAssetResult::failed(
                InputActionAssetError::InvalidDocument,
                "Input Action Asset exceeds 8 MiB");
        std::ifstream input(path, std::ios::binary);
        if (!input) return InputActionAssetResult::failed(
            InputActionAssetError::IoError, "Cannot open Input Action Asset");
        std::string bytes((std::istreambuf_iterator<char>(input)), {});
        return deserialize_from_utf8(project, bytes, asset);
    } catch (const std::exception& exception) {
        return InputActionAssetResult::failed(
            InputActionAssetError::IoError,
            "Cannot read Input Action Asset", exception.what());
    }
}

InputActionAsset make_default_input_action_asset(std::string asset_uuid) {
    InputActionAsset asset;
    asset.uuid = asset_uuid.empty() ? generate_asset_uuid() : std::move(asset_uuid);
    asset.name = "Default Input Actions";
    InputActionMapDefinition gameplay;
    gameplay.uuid = generate_asset_uuid(); gameplay.name = "Gameplay";
    auto move = make_action("Move", InputValueType::Axis2D,
        InputExpectedControlType::Vector2);
    move.bindings = {
        make_binding("<Keyboard>/w", InputCompositeType::Vector2D, InputCompositePart::Up),
        make_binding("<Keyboard>/s", InputCompositeType::Vector2D, InputCompositePart::Down),
        make_binding("<Keyboard>/a", InputCompositeType::Vector2D, InputCompositePart::Left),
        make_binding("<Keyboard>/d", InputCompositeType::Vector2D, InputCompositePart::Right)};
    auto look = make_action("Look", InputValueType::Axis2D,
        InputExpectedControlType::Vector2);
    look.bindings = {make_binding("<Mouse>/delta")};
    auto jump = make_action("Jump", InputValueType::Button,
        InputExpectedControlType::Button);
    jump.bindings = {make_binding("<Keyboard>/space")};
    auto interact = make_action("Interact", InputValueType::Button,
        InputExpectedControlType::Button);
    interact.bindings = {make_binding("<Keyboard>/e")};
    gameplay.actions = {move, look, jump, interact};

    InputActionMapDefinition ui;
    ui.uuid = generate_asset_uuid(); ui.name = "UI";
    auto navigate = make_action("Navigate", InputValueType::Axis2D,
        InputExpectedControlType::Vector2);
    navigate.bindings = {
        make_binding("<Keyboard>/upArrow", InputCompositeType::Vector2D, InputCompositePart::Up),
        make_binding("<Keyboard>/downArrow", InputCompositeType::Vector2D, InputCompositePart::Down),
        make_binding("<Keyboard>/leftArrow", InputCompositeType::Vector2D, InputCompositePart::Left),
        make_binding("<Keyboard>/rightArrow", InputCompositeType::Vector2D, InputCompositePart::Right)};
    auto submit = make_action("Submit", InputValueType::Button,
        InputExpectedControlType::Button);
    submit.bindings = {make_binding("<Keyboard>/enter")};
    auto cancel = make_action("Cancel", InputValueType::Button,
        InputExpectedControlType::Button);
    cancel.bindings = {make_binding("<Keyboard>/escape")};
    ui.actions = {navigate, submit, cancel};
    asset.maps = {std::move(gameplay), std::move(ui)};
    return asset;
}

} // namespace sentwin::assets
