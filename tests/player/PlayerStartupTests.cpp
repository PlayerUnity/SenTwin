#include "player/PlayerRuntimeContext.h"
#include "core/Utf8Path.h"
#include "BuildVersion.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>
#include <stdexcept>
#define NOMINMAX
#include <windows.h>

using namespace sentwin::player;
namespace {
void require(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }
struct Fixture {
    std::filesystem::path root = std::filesystem::temp_directory_path() /
        ("SenTwinPlayerStartup-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64()));
    std::filesystem::path original_cwd = std::filesystem::current_path();
    Fixture() { std::filesystem::create_directories(root); }
    ~Fixture() {
        std::error_code ignored;
        std::filesystem::current_path(original_cwd, ignored);
        std::filesystem::remove_all(root, ignored); // Only this test's unique owned directory.
    }
};
nlohmann::json metadata() {
    return {{"FormatVersion", 1}, {"EngineVersion", sentwin::build::EngineVersion}, {"LaunchMode", "ClearOnly"},
        {"ProductName", "独立测试 Player"}, {"WindowWidth", 1280}, {"WindowHeight", 720}};
}
void save_manifest(const std::filesystem::path& root, const nlohmann::json& value) {
    std::ofstream(root / "PlayerManifest.json", std::ios::binary) << value.dump(2);
}
void populate(const std::filesystem::path& root) {
    std::filesystem::create_directories(root / "Data/Shaders");
    save_manifest(root, metadata());
    for (const auto* file : {"mesh.vert.spv", "mesh.frag.spv"}) {
        std::ofstream stream(root / "Data/Shaders" / file, std::ios::binary);
        const std::uint32_t header[5]{0x07230203, 0x00010000, 0, 1, 0};
        stream.write(reinterpret_cast<const char*>(header), sizeof(header));
    }
    for (const auto* file : {"glfw3.dll", "vulkan-1.dll",
#ifdef _DEBUG
        "spdlogd.dll", "fmtd.dll"
#else
        "spdlog.dll", "fmt.dll"
#endif
    }) std::ofstream(root / file, std::ios::binary) << "unit test dependency placeholder, never loaded";
}
}
int main() {
    try {
        Fixture fixture;
        const auto package = fixture.root / sentwin::core::path_from_utf8("中文 游戏包");
        const auto elsewhere = fixture.root / "unrelated-cwd";
        populate(package); populate(elsewhere);
        std::filesystem::current_path(elsewhere);
        PlayerCommandLine options;
        PlayerRuntimeContext context;
        require(resolve_player_runtime_context(package / "SenTwinPlayer.exe", options, context).success() &&
            context.content_root == package && context.shader_root == package / "Data/Shaders" &&
            context.product_name == "独立测试 Player", "Default startup used CWD or failed Unicode paths");
        const auto missing = fixture.root / "missing-output";
        require(resolve_player_runtime_context(missing / "SenTwinPlayer.exe", options, context).status == PlayerStartupStatus::ManifestMissing &&
            context.content_root == package, "Missing output fell back to valid CWD or partially replaced context");
        std::vector<std::wstring> args{L"--build-output", package.wstring()};
        require(parse_player_command_line(args, options).success(), "Unicode explicit build output failed");
        require(resolve_player_runtime_context(elsewhere / "SenTwinPlayer.exe", options, context).success() &&
            context.content_root == package && context.binary_root == elsewhere, "Content override incorrectly changed native dependency root");
        for (const auto invalid : {std::vector<std::wstring>{L"--bad"}, {L"--build-output"},
                {L"--build-output", L"relative"}, {L"--help", L"--version"}, {L"--version", L"--version"},
                {L"--build-output", package.wstring(), L"--build-output", package.wstring()}})
            require(parse_player_command_line(invalid, options).status == PlayerStartupStatus::InvalidArguments, "Invalid arguments were accepted");
        require(parse_player_command_line(std::vector<std::wstring>{L"--help"}, options).success() && options.help, "Help failed");
        require(parse_player_command_line(std::vector<std::wstring>{L"--version"}, options).success() && options.version, "Version failed");
        options = {};
        const auto check = [&](PlayerStartupStatus expected) {
            auto result = resolve_player_runtime_context(package / "SenTwinPlayer.exe", options, context);
            require(result.status == expected && !result.message.empty(), "Startup classification or diagnostic is wrong");
        };
        auto manifest = metadata(); manifest["FormatVersion"] = 100; save_manifest(package, manifest); check(PlayerStartupStatus::InvalidManifest);
        manifest = metadata(); manifest["LaunchMode"] = "Scene"; manifest["ProjectUuid"] = "project-a";
        manifest["StartupSceneUuid"] = "scene-a";
        manifest["Scenes"] = nlohmann::json::array({{{"AssetUuid", "scene-a"}, {"RelativePath", "Scenes/main.nscene"}, {"Enabled", true}}});
        for (const auto* file : {"mesh_point_shadow.frag.spv", "procedural_sky.vert.spv", "procedural_sky.frag.spv",
                "grid.vert.spv", "grid.frag.spv", "runtime_ui_rect.vert.spv", "runtime_ui_rect.frag.spv",
                "runtime_ui_world.vert.spv",
                "runtime_ui_text.vert.spv", "runtime_ui_text.frag.spv", "runtime_ui_texture.vert.spv",
                "runtime_ui_texture.frag.spv", "shadow_depth.vert.spv", "spot_shadow_depth.vert.spv", "spot_shadow_depth.frag.spv", "hiz_build.comp.spv",
                "occlusion_cull.comp.spv", "player_present.vert.spv", "player_present.frag.spv", "view_display.frag.spv"}) {
            std::ofstream stream(package / "Data/Shaders" / file, std::ios::binary);
            const std::uint32_t header[5]{0x07230203, 0x00010000, 0, 1, 0};
            stream.write(reinterpret_cast<const char*>(header), sizeof(header));
        }
        std::filesystem::create_directories(package / "Data/Fonts");
        std::ofstream(package / "Data/Fonts/Inter-Regular.otf", std::ios::binary) << "font fixture";
        save_manifest(package, manifest);
        require(resolve_player_runtime_context(package / "SenTwinPlayer.exe", options, context).success() && context.scene_mode && context.scenes.size() == 1, "Scene Manifest rejected");
        manifest["Scenes"][0]["Enabled"] = false; save_manifest(package, manifest); check(PlayerStartupStatus::StartupSceneMissing);
        manifest["Scenes"][0]["Enabled"] = true; manifest["Scenes"].push_back(manifest["Scenes"][0]);
        save_manifest(package, manifest); check(PlayerStartupStatus::InvalidManifest);
        manifest = metadata(); manifest["EngineVersion"] = "incompatible"; save_manifest(package, manifest); check(PlayerStartupStatus::VersionMismatch);
        manifest = metadata(); manifest["WindowWidth"] = -1; save_manifest(package, manifest); check(PlayerStartupStatus::InvalidManifest);
        std::ofstream(package / "PlayerManifest.json") << "{broken"; check(PlayerStartupStatus::InvalidManifest);
        save_manifest(package, metadata());
        std::filesystem::rename(package / "Data", package / "MissingData"); check(PlayerStartupStatus::DataMissing);
        std::filesystem::rename(package / "MissingData", package / "Data");
        std::filesystem::remove(package / "Data/Shaders/mesh.vert.spv"); check(PlayerStartupStatus::ShaderMissing);
        populate(package);
        std::ofstream(package / "Data/Shaders/mesh.frag.spv", std::ios::binary) << "bad"; check(PlayerStartupStatus::ShaderMissing);
        populate(package);
        std::filesystem::remove(package / "glfw3.dll"); check(PlayerStartupStatus::DependencyMissing);
        require(resolve_player_runtime_context("SenTwinPlayer.exe", options, context).status == PlayerStartupStatus::InvalidRoot, "Relative executable path was accepted");
        require(player_executable_path().is_absolute(), "OS executable path is not absolute");
        std::cout << "Player CLI, Unicode, arbitrary CWD, atomic context and missing-resource checks passed.\n";
        return 0;
    } catch (const std::exception& exception) { std::cerr << exception.what() << '\n'; return 1; }
}
