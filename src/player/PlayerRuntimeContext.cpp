#include "PlayerRuntimeContext.h"
#include "../core/Utf8Path.h"
#include "BuildVersion.h"
#include <fstream>
#include <set>
#include <nlohmann/json.hpp>
#define NOMINMAX
#include <windows.h>

namespace sentwin::player {
namespace {
PlayerStartupResult error(PlayerStartupStatus status, std::string message, const std::filesystem::path& path = {}) {
    if (!path.empty()) message += "\nPath: " + sentwin::core::path_to_utf8(path);
    return {status, std::move(message), path};
}
bool inside(const std::filesystem::path& path, const std::filesystem::path& root) {
    const auto relative = std::filesystem::weakly_canonical(path).lexically_relative(std::filesystem::weakly_canonical(root));
    return !relative.empty() && !relative.is_absolute() && *relative.begin() != "..";
}
}
PlayerStartupResult parse_player_command_line(std::span<const std::wstring> arguments, PlayerCommandLine& output) {
    PlayerCommandLine candidate;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const auto& argument = arguments[i];
        if (argument == L"--help" && !candidate.help) candidate.help = true;
        else if (argument == L"--version" && !candidate.version) candidate.version = true;
        else if (argument == L"--build-output" && candidate.build_output.empty()) {
            if (++i == arguments.size() || arguments[i].starts_with(L"--"))
                return error(PlayerStartupStatus::InvalidArguments, "--build-output requires an absolute build output directory.");
            candidate.build_output = arguments[i];
            if (!candidate.build_output.is_absolute())
                return error(PlayerStartupStatus::InvalidArguments, "Relative build output paths are not accepted.", candidate.build_output);
        } else return error(PlayerStartupStatus::InvalidArguments, "Unknown or repeated argument. Run SenTwinPlayer --help.");
    }
    if ((candidate.help || candidate.version) && arguments.size() != 1)
        return error(PlayerStartupStatus::InvalidArguments, "--help and --version must be used alone.");
    output = std::move(candidate);
    return {};
}
PlayerStartupResult resolve_player_runtime_context(const std::filesystem::path& executable,
    const PlayerCommandLine& command_line, PlayerRuntimeContext& output) {
    try {
        if (!executable.is_absolute() || (!command_line.build_output.empty() && !command_line.build_output.is_absolute()))
            return error(PlayerStartupStatus::InvalidRoot, "Player executable and explicit build output must have absolute paths.");
        PlayerRuntimeContext candidate;
        candidate.executable = std::filesystem::weakly_canonical(executable);
        candidate.binary_root = candidate.executable.parent_path();
        candidate.content_root = command_line.build_output.empty() ? candidate.binary_root
            : std::filesystem::weakly_canonical(command_line.build_output);
        candidate.manifest_path = candidate.content_root / "PlayerManifest.json";
        candidate.data_root = candidate.content_root / "Data";
        candidate.shader_root = candidate.data_root / "Shaders";
        if (!std::filesystem::is_regular_file(candidate.manifest_path))
            return error(PlayerStartupStatus::ManifestMissing, "PlayerManifest.json is missing. Use a complete Player output; no Editor/project fallback is allowed.", candidate.manifest_path);
        if (!inside(candidate.manifest_path, candidate.content_root))
            return error(PlayerStartupStatus::InvalidManifest, "Manifest resolves outside the Player output.", candidate.manifest_path);
        // Reject unreasonable metadata before parsing; content preparation is not performed here.
        if (std::filesystem::file_size(candidate.manifest_path) > 64ull * 1024 * 1024)
            return error(PlayerStartupStatus::InvalidManifest, "PlayerManifest is too large.", candidate.manifest_path);
        std::ifstream stream(candidate.manifest_path, std::ios::binary);
        const auto manifest = nlohmann::json::parse(stream);
        const auto mode = manifest.at("LaunchMode").get<std::string>();
        const auto format = manifest.at("FormatVersion").get<int>();
        if ((format != 1 && format != 2) || (mode != "ClearOnly" && mode != "Scene"))
            return error(PlayerStartupStatus::InvalidManifest, "Unsupported PlayerManifest format/mode.", candidate.manifest_path);
        if (format == 2) {
            PlayerManifest published;
            const auto loaded = load_player_manifest(candidate.manifest_path, published);
            if (!loaded.success()) return error(loaded.status == PlayerPackageStatus::VersionMismatch || loaded.status == PlayerPackageStatus::ScriptVersionMismatch
                ? PlayerStartupStatus::VersionMismatch : PlayerStartupStatus::InvalidManifest, loaded.message, loaded.path);
            const auto verified = verify_player_data(published, candidate.data_root);
            if (!verified.success()) return error(PlayerStartupStatus::InvalidAssetIndex, verified.message, verified.path);
            candidate.packaged_manifest = std::move(published);
        }
        candidate.scene_mode = mode == "Scene";
        if (candidate.scene_mode) {
            candidate.project_uuid = manifest.at("ProjectUuid").get<std::string>();
            candidate.startup_scene_uuid = manifest.at("StartupSceneUuid").get<std::string>();
            std::set<std::string> ids;
            bool found = false;
            if (!manifest.at("Scenes").is_array())
                return error(PlayerStartupStatus::InvalidManifest, "Scenes must be an ordered array.", candidate.manifest_path);
            for (const auto& item : manifest.at("Scenes")) {
                PlayerRuntimeContext::SceneEntry entry{item.at("AssetUuid").get<std::string>(), item.value("RelativePath", ""), item.value("Enabled", true)};
                if (entry.asset_uuid.empty() || !ids.insert(entry.asset_uuid).second)
                    return error(PlayerStartupStatus::InvalidManifest, "Empty or duplicate Scene UUID in ordered Scene table.", candidate.manifest_path);
                found |= entry.enabled && entry.asset_uuid == candidate.startup_scene_uuid;
                candidate.scenes.push_back(std::move(entry));
            }
            if (candidate.project_uuid.empty() || !found)
                return error(PlayerStartupStatus::StartupSceneMissing, "Startup Scene UUID is absent or disabled.", candidate.manifest_path);
            candidate.input_asset_uuid = manifest.value("InputActionAssetUuid", "");
            if (manifest.contains("ScriptRuntime")) {
                const auto& script = manifest.at("ScriptRuntime");
                candidate.dotnet_runtime_version = script.at("DotNetRuntimeVersion").get<std::string>();
                candidate.script_assembly_path = script.value("Assembly", "");
                candidate.script_manifest_path = script.value("Manifest", "");
                candidate.script_generation = script.value("Generation", 1ull);
                if (candidate.dotnet_runtime_version.empty() || candidate.dotnet_runtime_version.find_first_not_of("0123456789.") != std::string::npos || !candidate.script_generation)
                    return error(PlayerStartupStatus::InvalidManifest, "Invalid published Script Runtime version/generation.");
            }
        }
        if (manifest.at("EngineVersion").get<std::string>() != sentwin::build::EngineVersion)
            return error(PlayerStartupStatus::VersionMismatch, "Player output EngineVersion does not match this executable.", candidate.manifest_path);
        candidate.product_name = manifest.at("ProductName").get<std::string>();
        candidate.window_width = manifest.at("WindowWidth").get<unsigned>();
        candidate.window_height = manifest.at("WindowHeight").get<unsigned>();
        if (candidate.product_name.empty() || candidate.product_name.size() > 256 ||
            candidate.product_name.find('\0') != std::string::npos || candidate.window_width < 64 ||
            candidate.window_width > 16384 || candidate.window_height < 64 || candidate.window_height > 16384)
            return error(PlayerStartupStatus::InvalidManifest, "Invalid product name or initial window size.", candidate.manifest_path);
        if (!std::filesystem::is_directory(candidate.data_root) || !inside(candidate.data_root, candidate.content_root))
            return error(PlayerStartupStatus::DataMissing, "Data directory is missing or escapes the Player output.", candidate.data_root);
        for (const char* shader : {"mesh.vert.spv", "mesh.frag.spv", "mesh_point_shadow.frag.spv",
                "procedural_sky.vert.spv", "procedural_sky.frag.spv",
                "grid.vert.spv", "grid.frag.spv",
                "runtime_ui_rect.vert.spv", "runtime_ui_rect.frag.spv",
                "runtime_ui_world.vert.spv",
                "runtime_ui_text.vert.spv", "runtime_ui_text.frag.spv",
                "runtime_ui_texture.vert.spv", "runtime_ui_texture.frag.spv",
                "shadow_depth.vert.spv", "spot_shadow_depth.vert.spv", "spot_shadow_depth.frag.spv", "hiz_build.comp.spv", "occlusion_cull.comp.spv",
                "player_present.vert.spv", "player_present.frag.spv", "view_display.frag.spv"}) {
            if (!candidate.scene_mode && std::string_view(shader) != "mesh.vert.spv" &&
                std::string_view(shader) != "mesh.frag.spv") continue;
            const auto path = candidate.shader_root / shader;
            if (!std::filesystem::is_regular_file(path) || !inside(path, candidate.content_root))
                return error(PlayerStartupStatus::ShaderMissing, "Required packaged Shader is missing.", path);
            std::ifstream shader_stream(path, std::ios::binary);
            std::uint32_t magic = 0;
            shader_stream.read(reinterpret_cast<char*>(&magic), sizeof(magic));
            if (!shader_stream || magic != 0x07230203 || std::filesystem::file_size(path) < 20 || std::filesystem::file_size(path) % 4 != 0)
                return error(PlayerStartupStatus::ShaderMissing, "Required packaged Shader is not valid SPIR-V data.", path);
        }
        if (candidate.scene_mode &&
            !std::filesystem::is_regular_file(candidate.data_root / "Fonts/Inter-Regular.otf"))
            return error(PlayerStartupStatus::DataMissing,
                "Required packaged Runtime UI font is missing.", candidate.data_root / "Fonts/Inter-Regular.otf");
        // These native DLLs live beside the executable, even with a content override.
        if (!candidate.dotnet_runtime_version.empty()) {
            const auto path = candidate.binary_root / "nethost.dll";
            if (!std::filesystem::is_regular_file(path) || !inside(path, candidate.binary_root))
                return error(PlayerStartupStatus::DependencyMissing, "Packaged ScriptRuntime requires nethost.dll beside SenTwinPlayer.exe.", path);
            candidate.runtime_dependencies.push_back(path);
        }
        for (const char* file : {"glfw3.dll", "vulkan-1.dll",
#ifdef _DEBUG
            "spdlogd.dll", "fmtd.dll"
#else
            "spdlog.dll", "fmt.dll"
#endif
        }) {
            const auto path = candidate.binary_root / file;
            if (!std::filesystem::is_regular_file(path) || !inside(path, candidate.binary_root))
                return error(PlayerStartupStatus::DependencyMissing, "Required native runtime dependency is missing. Reinstall/copy the complete Player output.", path);
            candidate.runtime_dependencies.push_back(path);
        }
        output = std::move(candidate);
        return {};
    } catch (const nlohmann::json::exception& exception) {
        return error(PlayerStartupStatus::InvalidManifest, std::string("Cannot parse PlayerManifest: ") + exception.what());
    } catch (const std::exception& exception) {
        return error(PlayerStartupStatus::InternalError, std::string("Cannot validate Player output: ") + exception.what());
    }
}
std::filesystem::path player_executable_path() {
    std::vector<wchar_t> buffer(512);
    for (;;) {
        const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (!length) throw std::runtime_error("Windows could not locate SenTwinPlayer.exe.");
        if (length < buffer.size()) return std::filesystem::path(std::wstring(buffer.data(), length));
        if (buffer.size() >= 32768) throw std::runtime_error("Player executable path exceeds Windows limits.");
        buffer.resize(buffer.size() * 2);
    }
}
std::string_view player_startup_status_name(PlayerStartupStatus status) noexcept {
    switch (status) {
#define SENTWIN_PLAYER_STATUS(name) case PlayerStartupStatus::name: return #name;
        SENTWIN_PLAYER_STATUS(Success) SENTWIN_PLAYER_STATUS(InvalidArguments) SENTWIN_PLAYER_STATUS(InvalidRoot)
        SENTWIN_PLAYER_STATUS(ManifestMissing) SENTWIN_PLAYER_STATUS(InvalidManifest) SENTWIN_PLAYER_STATUS(VersionMismatch)
        SENTWIN_PLAYER_STATUS(DataMissing) SENTWIN_PLAYER_STATUS(ShaderMissing) SENTWIN_PLAYER_STATUS(DependencyMissing)
        SENTWIN_PLAYER_STATUS(InternalError)
        SENTWIN_PLAYER_STATUS(StartupSceneMissing) SENTWIN_PLAYER_STATUS(InvalidScene)
        SENTWIN_PLAYER_STATUS(InvalidAssetIndex) SENTWIN_PLAYER_STATUS(UserDataUnavailable)
        SENTWIN_PLAYER_STATUS(SceneUnavailable)
#undef SENTWIN_PLAYER_STATUS
    }
    return "InternalError";
}
} // namespace sentwin::player
