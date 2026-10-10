#include "build/PlayerBuildService.h"
#include "core/ProjectDescriptor.h"
#include "core/Utf8Path.h"
#include "assets/AssetUuid.h"
#include "BuildVersion.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>
#include <thread>
#include <chrono>

namespace {
namespace fs = std::filesystem;
using namespace nexus;
using Json = nlohmann::json;
using Status = build::PlayerBuildStatus;
using Stage = build::PlayerBuildStage;
void require(bool value, const std::string& message) { if (!value) throw std::runtime_error(message); }
void write(const fs::path& file, const std::string& value) {
    fs::create_directories(file.parent_path()); std::ofstream out(file, std::ios::binary); out << value;
    require(static_cast<bool>(out), "Fixture write failed");
}
void wait(build::PlayerBuildService& service) {
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (service.busy() && std::chrono::steady_clock::now() < limit) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    require(!service.busy(), "Build worker timeout");
}
build::PlayerBuildResult take(build::PlayerBuildService& service, const build::PlayerBuildRequest& r) {
    wait(service);
    auto result = service.try_take_result(r.data.dependency_request.project.project_uuid, r.build_generation);
    require(result.has_value(), "Expected structured result"); return std::move(*result);
}
build::PlayerBuildResult run(build::PlayerBuildRequest request) {
    build::PlayerBuildService service; require(service.start(request), "Start failed"); return take(service, request);
}
bool clean(const fs::path& root) {
    for (const auto& file : fs::directory_iterator(root))
        if (file.path().filename().wstring().starts_with(L".nexus-build-") || file.path().filename().wstring().starts_with(L".nexus-player-")) return false;
    return true;
}
}
int wmain(int argc, wchar_t** argv) {
    const auto root = fs::temp_directory_path() / core::path_from_utf8("Nexus 构建服务 " + generate_asset_uuid());
    int checks = 0;
    try {
        build::PlayerBuildRequest request;
        auto& data = request.data; auto& dep = data.dependency_request;
        request.build_generation = 7; data.project_generation = 2;
        dep.project = core::ProjectContext::legacy_development(root / "Project", "Build Test", generate_asset_uuid());
        require(dep.project.ensure_writable_directories(), "Project setup");
        core::ProjectDescriptor descriptor;
        descriptor.project_name = dep.project.project_name; descriptor.project_uuid = dep.project.project_uuid;
        descriptor.engine_version = nexus::build::EngineVersion;
        require(core::ProjectDescriptorSerializer::save(dep.project.project_file, descriptor), "Project descriptor");
        dep.settings.project_uuid = dep.project.project_uuid; dep.settings.product_name = "中文构建测试";
        dep.settings.scenes = {{"startup", "Assets/Main.nscene", true}}; dep.settings.startup_scene_uuid = "startup";
        const Json document{{"version", 5}, {"game_objects", Json::array({{
            {"id", "cube"}, {"parent_id", ""}, {"name", "Cube"}, {"active", true}, {"components", Json::array({
                {{"type", "Transform"}, {"position", {0,0,0}}, {"rotation", {0,0,0}}, {"scale", {1,1,1}}},
                {{"type", "MeshRenderer"}, {"mesh_ref", {{"uuid", "mesh:primitive:cube"}}}, {"material_ref", {{"uuid", "material:default"}}}}
            })}}})}};
        const auto scene = dep.project.assets_root / "Main.nscene";
        write(scene, document.dump(2));
        write(fs::path(scene.wstring() + L".meta"), Json{{"version", 1}, {"assetType", "Scene"}, {"uuid", "startup"}}.dump());
        assets::AssetRegistryEntry entry; entry.handle.uuid = "startup"; entry.type = assets::AssetType::Scene; entry.relative_path = "Main.nscene";
        require(dep.asset_registry.register_asset(entry) == assets::AssetRegistrationResult::Added, "Scene registration");
        data.editor_installation_root = root / "Editor"; data.hub_installation_root = root / "Hub";
        std::string spirv(20, '\0'); spirv[0] = 3; spirv[1] = 2; spirv[2] = 0x23; spirv[3] = 7;
        for (const auto* name : {"mesh.vert.spv", "mesh.frag.spv",
                "procedural_sky.vert.spv", "procedural_sky.frag.spv",
                "grid.vert.spv", "grid.frag.spv",
                "runtime_ui_rect.vert.spv", "runtime_ui_rect.frag.spv",
                "runtime_ui_text.vert.spv", "runtime_ui_text.frag.spv",
                "runtime_ui_texture.vert.spv", "runtime_ui_texture.frag.spv",
                "shadow_depth.vert.spv", "hiz_build.comp.spv", "occlusion_cull.comp.spv",
                "player_present.vert.spv", "player_present.frag.spv"}) {
            const auto source = data.editor_installation_root / "Shaders" / name; write(source, spirv);
            data.runtime_files.push_back({source, fs::path("Shaders") / name});
        }
        const auto font = data.editor_installation_root / "Fonts/Inter-Regular.otf";
        write(font, "font-fixture"); data.runtime_files.push_back({font, "Fonts/Inter-Regular.otf"});
        // Native file fixtures validate orchestration/layout, not executable/driver behavior.
        for (const auto* name : {"NexusPlayer.exe", "glfw3.dll", "vulkan-1.dll", "spdlogd.dll", "spdlog.dll", "fmtd.dll", "fmt.dll", "nethost.dll"}) {
            const auto source = data.editor_installation_root / name; write(source, "native-fixture");
            request.player_files.push_back({source, name});
        }
        const auto runtime_directory = data.editor_installation_root / "RuntimeFixtures";
        write(runtime_directory / "nested" / "example.dat", "runtime-fixture");
        request.runtime_directories.push_back({runtime_directory, "Builtins"});
        const auto player_template = root / "InstalledPlayer";
        write(player_template / "optional.dll", "trusted-player-fixture");
        write(player_template / "Data/Shaders/mesh.vert.spv", spirv);
        data.runtime_files.front().source = player_template / "Data/Shaders/mesh.vert.spv";
        data.runtime_input_roots.push_back(player_template);
        request.player_file_roots.push_back(player_template);
        request.player_files.push_back({player_template / "optional.dll", "optional.dll"});
        data.output_directory = root / "Output";
        build::PlayerBuildService service;
        require(service.start(request) && !service.start(request), "Reject duplicate start"); ++checks;
        wait(service);
        if (service.progress().stage != Stage::AwaitingPublication) {
            auto failure = take(service, request);
            throw std::runtime_error("No publication before identity gate: " + failure.message);
        }
        require(service.progress().stage == Stage::AwaitingPublication && !fs::exists(data.output_directory), "No publication before identity gate"); ++checks;
        auto result = take(service, request);
        require(result.success() && fs::is_regular_file(data.output_directory / "NexusPlayer.exe") &&
            fs::is_regular_file(data.output_directory / "PlayerManifest.json") && fs::is_directory(data.output_directory / "Data") &&
            fs::is_regular_file(data.output_directory / "Data/Builtins/nested/example.dat") &&
            fs::is_regular_file(data.output_directory / "optional.dll"), "Publish failed: " + result.message); ++checks;
        require(result.project_uuid == dep.project.project_uuid && result.build_generation == request.build_generation && clean(root), "Identity/cleanup"); ++checks;
        auto changed = request;
        require(run(changed).status == Status::TargetExists && fs::exists(data.output_directory / "NexusPlayer.exe"), "Preserve successful output"); ++checks;
        changed.data.output_directory = root / "EmptyExisting"; fs::create_directory(changed.data.output_directory);
        require(run(changed).status == Status::TargetExists && fs::is_empty(changed.data.output_directory), "Existing empty directory also refused"); ++checks;
        changed.data.output_directory = root / "Cancelled";
        require(service.start(changed), "Cancel start"); service.cancel(); service.cancel();
        require(take(service, changed).status == Status::Cancelled && !fs::exists(changed.data.output_directory) && clean(root), "Repeated cancellation"); ++checks;
        changed.data.output_directory = root / "CancelledReady";
        require(service.start(changed), "Ready cancel start"); wait(service); service.cancel();
        require(take(service, changed).status == Status::Cancelled && clean(root), "Cancel prepared package"); ++checks;
        changed.data.output_directory = root / "Expired";
        require(service.start(changed), "Expired start"); wait(service);
        result = *service.try_take_result("project-b", changed.build_generation);
        require(result.status == Status::AsyncResultExpired && !fs::exists(changed.data.output_directory) && clean(root), "Project B cannot publish A"); ++checks;
        changed.data.output_directory = root / "ExpiredGeneration";
        require(service.start(changed), "Generation start"); wait(service);
        result = *service.try_take_result(dep.project.project_uuid, changed.build_generation + 1);
        require(result.status == Status::AsyncResultExpired && clean(root), "Expired generation"); ++checks;
        changed.data.output_directory = root / "ExpiredInFlight";
        require(service.start(changed), "In-flight generation start");
        auto expired = service.try_take_result("project-b", changed.build_generation);
        if (!expired) { wait(service); expired = service.try_take_result("project-b", changed.build_generation); }
        require(expired && expired->status == Status::AsyncResultExpired && clean(root) &&
            !fs::exists(changed.data.output_directory), "Project switch cancels in-flight build"); ++checks;
        changed.data.output_directory = root / "RacedTarget";
        require(service.start(changed), "Race start"); wait(service);
        write(changed.data.output_directory / "keep.txt", "user-owned");
        require(take(service, changed).status == Status::TargetExists && fs::file_size(changed.data.output_directory / "keep.txt") == 10 && clean(root), "Raced target not overwritten"); ++checks;
        write(root / "ParentFile", "not-a-directory"); changed.data.output_directory = root / "ParentFile/Output";
        require(run(changed).status == Status::IoError && fs::file_size(root / "ParentFile") == 15, "Unwritable output path safe failure"); ++checks;
        changed = request; changed.data.output_directory = root / "WriteFailure";
        changed.player_files.push_back({request.player_files.front().source, fs::path(std::wstring(500, L'x') + L".dll")});
        const auto write_failure = run(changed);
        require(write_failure.status == Status::IoError && !write_failure.error_path.empty() &&
            !fs::exists(changed.data.output_directory) && clean(root), "Filesystem write target failure must clean staging: " + write_failure.message); ++checks;
        changed = request; changed.data.output_directory = dep.project.assets_root / "UnsafeBuild";
        require(run(changed).status == Status::PreflightFailed && !fs::exists(changed.data.output_directory), "Protected Assets rejected before writes"); ++checks;
        write(scene, "{broken"); changed.data.output_directory = root / "CorruptScene";
        require(run(changed).status == Status::PreflightFailed && clean(root), "Corrupt Scene safe failure"); ++checks;
        write(scene, document.dump(2));
        changed = request; changed.data.output_directory = root / "MissingNative";
        std::erase_if(changed.player_files, [](const auto& file) { return file.package_relative_path == "nethost.dll"; });
        require(run(changed).status == Status::ValidationFailed && !fs::exists(changed.data.output_directory) && clean(root), "Missing required file blocks publication"); ++checks;
        changed = request; changed.data.output_directory = root / "CorruptShader";
        write(data.runtime_files[0].source, "not-spirv");
        require(run(changed).status == Status::ValidationFailed && clean(root), "Corrupt shader blocks publication"); ++checks;
        write(data.runtime_files[0].source, spirv);
        changed = request; changed.data.output_directory = root / "CorruptArtifact";
        auto referenced = document;
        referenced["game_objects"][0]["components"].push_back({{"type", "UIRect"}});
        referenced["game_objects"][0]["components"].push_back({{"type", "UIImage"}, {"texture_uuid", "broken-texture"}});
        write(scene, referenced.dump(2));
        const auto broken_artifact = dep.project.artifact_root() / "broken.ntexture";
        write(broken_artifact, "corrupt-artifact");
        entry.handle.uuid = "broken-texture"; entry.type = assets::AssetType::Texture; entry.relative_path = "broken.ntexture";
        require(changed.data.dependency_request.artifact_registry.register_asset(entry) == assets::AssetRegistrationResult::Added, "Artifact registry");
        const auto corruption = run(changed);
        require(corruption.status == Status::DependencyFailed && corruption.error_path == broken_artifact &&
            clean(root) && !fs::exists(changed.data.output_directory), "Corrupt Artifact diagnostics: " + corruption.message); ++checks;
        write(scene, document.dump(2));
        changed = request; changed.data.output_directory = root / "ScriptFailure"; changed.data.scripts.latest_failed = true;
        require(run(changed).status == Status::PreflightFailed && clean(root), "Compile failure blocks build"); ++checks;
        changed = request; changed.data.output_directory = root / "Reuse";
        require(service.start(changed) && take(service, changed).success(), "Service reused after failure/cancel"); ++checks;
        // Optional retained sample built from the REAL development Player installation.
        if (argc == 3 || argc == 5) {
            changed = request; changed.data.output_directory = fs::path(argv[1]);
            changed.data.editor_installation_root = fs::path(argv[2]);
            changed.runtime_directories.clear();
            changed.player_files.clear(); changed.data.runtime_files.clear();
            for (const auto* name : {"NexusPlayer.exe", "glfw3.dll", "vulkan-1.dll",
                    "spdlogd.dll", "spdlog.dll", "fmtd.dll", "fmt.dll", "nethost.dll"}) {
                const auto source = changed.data.editor_installation_root / name;
                if (fs::is_regular_file(source)) changed.player_files.push_back({source, name});
            }
            for (const auto* name : {"mesh.vert.spv", "mesh.frag.spv",
                    "procedural_sky.vert.spv", "procedural_sky.frag.spv",
                    "grid.vert.spv", "grid.frag.spv",
                    "runtime_ui_rect.vert.spv", "runtime_ui_rect.frag.spv",
                    "runtime_ui_text.vert.spv", "runtime_ui_text.frag.spv",
                    "runtime_ui_texture.vert.spv", "runtime_ui_texture.frag.spv",
                    "shadow_depth.vert.spv", "hiz_build.comp.spv", "occlusion_cull.comp.spv",
                    "player_present.vert.spv", "player_present.frag.spv"})
                changed.data.runtime_files.push_back({changed.data.editor_installation_root / "Data/Shaders" / name,
                    fs::path("Shaders") / name});
            changed.data.runtime_files.push_back({changed.data.editor_installation_root / "Data/Fonts/Inter-Regular.otf", "Fonts/Inter-Regular.otf"});
            for (const auto& item : fs::directory_iterator(changed.data.editor_installation_root / "Data/Licenses"))
                if (item.is_regular_file()) changed.data.runtime_files.push_back({item.path(), fs::path("Licenses") / item.path().filename()});
            if (argc == 5) {
                const fs::path managed = argv[3], dotnet = argv[4];
                changed.data.runtime_input_roots.push_back(managed);
                changed.data.runtime_input_roots.push_back(dotnet);
                for (const auto* name : {"Nexus.ScriptCore.dll", "Nexus.ScriptHost.dll", "Nexus.ScriptHost.runtimeconfig.json"})
                    changed.data.runtime_files.push_back({managed / name, fs::path("Managed") / name});
                const auto fxr = dotnet / "host/fxr";
                auto version = fs::directory_iterator(fxr)->path().filename();
                changed.data.dotnet_runtime_version = core::path_to_utf8(version);
                changed.runtime_directories.push_back({fxr / version, fs::path("DotNet/host/fxr") / version});
                changed.runtime_directories.push_back({dotnet / "shared/Microsoft.NETCore.App" / version,
                    fs::path("DotNet/shared/Microsoft.NETCore.App") / version});
            }
            const auto sample = run(changed); require(sample.success(), "Real sample: " + sample.message);
            std::wcout << L"Retained output: " << sample.output_directory.wstring() << L'\n';
        }
        fs::remove_all(root); // Unique, exclusively test-owned fixture.
        std::cout << "PlayerBuildService: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "PlayerBuildService failed after " << checks << " checks: " << e.what() << '\n';
        std::error_code ec; fs::remove_all(root, ec); return 1;
    }
}
