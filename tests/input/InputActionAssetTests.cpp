#include "assets/AssetUuid.h"
#include "assets/input/InputActionAssetLoadService.h"
#include "assets/input/InputActionAssetSerializer.h"
#include "assets/registry/AssetRegistry.h"
#include "assets/registry/AssetRegistryScanner.h"
#include "editor/InputActionAssetCreationService.h"
#include "editor/ProjectAssetEventQueue.h"
#include "input/InputActionRuntime.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>

#ifdef _WIN32
#include <crtdbg.h>
#endif

namespace {

using sentwin::assets::AssetRegistry;
using sentwin::assets::AssetRegistryEntry;
using sentwin::assets::AssetType;
using sentwin::assets::InputActionAssetError;
using sentwin::assets::InputActionAssetLoadService;
using sentwin::assets::InputActionAssetSerializer;
using sentwin::core::ProjectContext;

bool require(bool condition, const char* message) {
    if (!condition) std::cerr << "FAILED: " << message << '\n';
    return condition;
}

std::filesystem::path unique_root() {
    const auto suffix = std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count());
    return std::filesystem::temp_directory_path() /
        ("sentwin-input-action-asset-tests-" + suffix);
}

ProjectContext project_at(
    const std::filesystem::path& root, std::string uuid) {
    auto project = ProjectContext::legacy_development(
        root, "Input Action Tests", std::move(uuid));
    std::filesystem::create_directories(project.assets_root);
    return project;
}

std::filesystem::path unicode_directory() {
#ifdef _WIN32
    return std::filesystem::path(L"输入配置");
#else
    return std::filesystem::path("输入配置");
#endif
}

AssetRegistry registry_for(
    std::string uuid, const std::filesystem::path& relative_path) {
    AssetRegistry registry;
    AssetRegistryEntry entry;
    entry.handle.uuid = std::move(uuid);
    entry.type = AssetType::InputAction;
    entry.relative_path = relative_path;
    std::string error;
    (void)registry.register_asset(std::move(entry), &error);
    return registry;
}

bool test_round_trip_and_explicit_template(
    const ProjectContext& project) {
    bool passed = true;
    const auto directory = project.assets_root / unicode_directory();
    const auto path = directory / "默认输入.input";
    passed &= require(!std::filesystem::exists(path),
        "opening a Project must not create the default template");

    ProjectAssetEventQueue events;
    const auto created =
        sentwin::editor::InputActionAssetCreationService::create_default(
            project, path, events, "input-action:default");
    passed &= require(created.status.success(),
        "explicit default Input Action creation must succeed");
    passed &= require(std::filesystem::exists(path),
        "explicit creation must publish a .input file");
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        passed &= require(
            entry.path().filename().string().find(".tmp.") == std::string::npos,
            "atomic save must not leave a temporary file");
    }
    const auto queued = events.drain_ready(8, std::chrono::milliseconds(10), true);
    passed &= require(queued.size() == 1 &&
            queued.front().type == ProjectAssetEventType::Created &&
            queued.front().guid_hint == "input-action:default",
        "creation must enqueue one incremental Created event");

    sentwin::input::InputActionAsset loaded;
    const auto load = InputActionAssetSerializer::load(project, path, loaded);
    passed &= require(load.success(), "saved template must load");
    passed &= require(loaded.uuid == "input-action:default" &&
            loaded.maps.size() == 2 &&
            loaded.maps[0].name == "Gameplay" &&
            loaded.maps[0].actions.size() == 4 &&
            loaded.maps[1].name == "UI" &&
            loaded.maps[1].actions.size() == 3 &&
            loaded.maps[1].actions[0].name == "Navigate" &&
            loaded.maps[1].actions[0].bindings.size() == 4,
        "default template must contain Gameplay and UI actions");
    passed &= require(loaded.maps[0].actions[0].bindings.size() == 4 &&
            loaded.maps[0].actions[0].bindings[0].composite_type ==
                sentwin::input::InputCompositeType::Vector2D,
        "Move must persist its WASD composite");

    sentwin::input::InputActionRuntime runtime;
    std::string diagnostic;
    passed &= require(runtime.set_asset(loaded, {}, &diagnostic),
        "loaded default template must compile without per-frame path parsing");
    const auto scan = sentwin::assets::scan_asset_registry(
        project.assets_root, project.project_uuid);
    const auto* registered = scan.registry.find_by_uuid(loaded.uuid);
    passed &= require(registered &&
            registered->type == AssetType::InputAction &&
            registered->relative_path == path.lexically_relative(
                project.assets_root),
        "Registry scan must index .input by embedded UUID and current path");
    return passed;
}

bool test_validation_errors(const ProjectContext& project) {
    bool passed = true;
    const auto path = project.assets_root / "Validation.ninput";
    auto asset = sentwin::assets::make_default_input_action_asset(
        "input-action:validation");
    passed &= require(InputActionAssetSerializer::save(
            project, asset, path).success(),
        "validation fixture must save");

    std::ifstream input(path, std::ios::binary);
    nlohmann::json json;
    input >> json;
    input.close();
    passed &= require(json.value("asset_type", std::string{}) == "InputAction",
        "new Input Action assets must not serialize a product-prefixed type");
    auto legacy_type = json;
    legacy_type["asset_type"] = "\x4e\x65\x78\x75\x73.InputAction";
    sentwin::input::InputActionAsset legacy_candidate;
    passed &= require(InputActionAssetSerializer::deserialize_from_utf8(
            project, legacy_type.dump(), legacy_candidate).success(),
        "legacy Input Action asset_type must remain readable");

    auto incompatible = json;
    incompatible["format_version"] = 999;
    std::string bytes = incompatible.dump();
    sentwin::input::InputActionAsset candidate;
    passed &= require(
        InputActionAssetSerializer::deserialize_from_utf8(
            project, bytes, candidate).error ==
            InputActionAssetError::UnsupportedVersion,
        "incompatible version must return a structured error");

    passed &= require(
        InputActionAssetSerializer::deserialize_from_utf8(
            project, "{broken", candidate).error ==
            InputActionAssetError::InvalidDocument,
        "corrupt JSON must return InvalidDocument");

    asset.maps[0].actions[1].uuid = asset.maps[0].actions[0].uuid;
    std::string ignored;
    passed &= require(
        InputActionAssetSerializer::serialize_to_utf8(
            project, asset, ignored).error ==
            InputActionAssetError::DuplicateUuid,
        "duplicate stable UUIDs must be rejected");

    const auto outside = project.project_root.parent_path() / "escape.ninput";
    passed &= require(InputActionAssetSerializer::save(
            project, sentwin::assets::make_default_input_action_asset(
                         "input-action:escape"), outside).error ==
            InputActionAssetError::OutsideAssetsRoot,
        "saving outside AssetsRoot must be rejected");
    sentwin::assets::InputActionAssetSaveOptions installation_guard;
    installation_guard.editor_installation_root = project.project_root;
    passed &= require(InputActionAssetSerializer::save(
            project, sentwin::assets::make_default_input_action_asset(
                         "input-action:installation"),
            project.assets_root / "Installation.ninput",
            installation_guard).error ==
            InputActionAssetError::InstallationRootRejected,
        "an Editor installation root guard must reject writes");
    return passed;
}

bool test_project_isolation(
    const ProjectContext& project_a,
    const ProjectContext& project_b) {
    const auto path_a = project_a.assets_root / "ProjectA.ninput";
    auto asset = sentwin::assets::make_default_input_action_asset(
        "input-action:isolated");
    bool passed = require(InputActionAssetSerializer::save(
        project_a, asset, path_a).success(), "ProjectA fixture must save");
    const auto copied = project_b.assets_root / "CopiedFromA.ninput";
    std::filesystem::copy_file(path_a, copied,
        std::filesystem::copy_options::overwrite_existing);
    sentwin::input::InputActionAsset loaded;
    passed &= require(InputActionAssetSerializer::load(
            project_b, copied, loaded).error ==
            InputActionAssetError::ProjectMismatch,
        "ProjectA Input Action Asset must not load into ProjectB");
    const auto scan_b = sentwin::assets::scan_asset_registry(
        project_b.assets_root, project_b.project_uuid);
    passed &= require(!scan_b.registry.contains_uuid("input-action:isolated") &&
            scan_b.has_issues(),
        "ProjectB Registry must reject a ProjectA .ninput identity");
    return passed;
}

bool test_move_and_generation(const ProjectContext& project) {
    bool passed = true;
    const std::string uuid = "input-action:generation";
    const auto old_relative = std::filesystem::path("Input/Old.ninput");
    const auto new_relative = std::filesystem::path("Input/Renamed.input");
    const auto old_path = project.assets_root / old_relative;
    const auto new_path = project.assets_root / new_relative;
    auto asset = sentwin::assets::make_default_input_action_asset(uuid);
    passed &= require(InputActionAssetSerializer::save(
            project, asset, old_path).success(),
        "generation fixture must save");

    AssetRegistry registry = registry_for(uuid, old_relative);
    InputActionAssetLoadService service(project);
    auto first = service.begin_load(uuid, registry);
    std::optional<sentwin::assets::InputActionAssetLoadResult> parsed_first;
    if (first) {
        parsed_first = service.load(*first);
        passed &= require(parsed_first->status.success(),
            "the current generation must parse before invalidation");
    }
    service.invalidate_asset(uuid);
    if (parsed_first) {
        sentwin::input::InputActionRuntime runtime;
        passed &= require(service.publish(std::move(*parsed_first), runtime).error ==
                InputActionAssetError::AsyncResultExpired,
            "a parsed old generation must not overwrite the runtime");
    }
    auto second = service.begin_load(uuid, registry);
    passed &= require(first && second &&
            first->request_generation < second->request_generation,
        "new requests must advance the asset generation");
    if (second) {
        auto result = service.load(*second);
        sentwin::input::InputActionRuntime runtime;
        passed &= require(result.status.success() &&
                service.publish(std::move(result), runtime).success(),
            "the newest generation must publish");
    }

    std::filesystem::rename(old_path, new_path);
    const auto* previous = registry.find_by_uuid(uuid);
    AssetRegistryEntry moved = previous ? *previous : AssetRegistryEntry{};
    moved.relative_path = new_relative;
    std::string registry_error;
    passed &= require(registry.apply_moved(moved, &registry_error) ==
            sentwin::assets::AssetRegistrationResult::Updated,
        "registry move must retain the same UUID");
    auto moved_request = service.begin_load(uuid, registry);
    passed &= require(moved_request &&
            moved_request->relative_path == new_relative,
        "load requests must resolve the current Registry path after rename");
    if (moved_request) {
        auto result_before_close = service.load(*moved_request);
        service.invalidate_project();
        sentwin::input::InputActionRuntime runtime;
        passed &= require(service.publish(
                std::move(result_before_close), runtime).error ==
                InputActionAssetError::AsyncResultExpired,
            "Project close must reject an already parsed Input Action result");
    }
    return passed;
}

} // namespace

int main() {
#ifdef _WIN32
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
#endif
    const auto root = unique_root();
#ifdef _WIN32
    const auto project_a = project_at(
        root / std::filesystem::path(L"中文项目甲"), "project-a");
    const auto project_b = project_at(
        root / std::filesystem::path(L"中文项目乙"), "project-b");
#else
    const auto project_a = project_at(root / "中文项目甲", "project-a");
    const auto project_b = project_at(root / "中文项目乙", "project-b");
#endif
    bool passed = true;
    try {
        passed &= test_round_trip_and_explicit_template(project_a);
        passed &= test_validation_errors(project_a);
        passed &= test_project_isolation(project_a, project_b);
        passed &= test_move_and_generation(project_a);
    } catch (const std::exception& exception) {
        std::cerr << "Unexpected exception: " << exception.what() << '\n';
        passed = false;
    }
    std::error_code ignored;
    std::filesystem::remove_all(root, ignored);
    if (!passed) return 1;
    std::cout << "Input Action Asset tests passed\n";
    return 0;
}
