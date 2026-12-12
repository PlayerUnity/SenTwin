#include "PlayerDataBuilder.h"
#include "../scene/ViewDisplaySettings.h"
#include "../assets/AssetUuid.h"
#include "../assets/MaterialAssetSerializer.h"
#include "../assets/artifact/ArtifactHeader.h"
#include "../core/Utf8Path.h"
#include "BuildVersion.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <map>
#include <set>
#include <array>
#include <algorithm>
#include <charconv>
#include <optional>
#include <cwctype>
#define NOMINMAX
#include <windows.h>

namespace sentwin::build {
namespace {
namespace fs = std::filesystem;
using namespace sentwin::player;
using Status = PlayerPackageStatus;
using assets::AssetType;
using Json = nlohmann::json;
std::string package_extension(const fs::path& source, DependencyStorage storage) {
    const auto extension = core::path_to_utf8(source.extension());
    if (extension == ".nmat" || extension == ".nmaterial")
        return storage == DependencyStorage::Artifact ? ".material" : ".mat";
    static constexpr std::pair<std::string_view, std::string_view> aliases[] = {
        {".nscene", ".scene"}, {".nprefab", ".prefab"}, {".ninput", ".input"},
        {".nmodel", ".model"}, {".nmesh", ".mesh"}, {".ntexture", ".texture"},
        {".nskeleton", ".skeleton"}, {".nanimation", ".animation"}};
    for (const auto& [legacy, canonical] : aliases)
        if (extension == legacy) return std::string(canonical);
    return extension;
}
bool runtime_patch_compatible(std::string_view required, std::string_view packaged) {
    auto parse = [](std::string_view text) -> std::optional<std::array<unsigned, 3>> {
        std::array<unsigned, 3> parts{};
        for (auto& part : parts) {
            const auto separator = text.find('.');
            const auto segment = text.substr(0, separator);
            const auto [end, error] = std::from_chars(segment.data(), segment.data() + segment.size(), part);
            if (error != std::errc{} || end != segment.data() + segment.size()) return {};
            text = separator == std::string_view::npos ? std::string_view{} : text.substr(separator + 1);
        }
        if (!text.empty()) return {};
        return parts;
    };
    const auto a = parse(required), b = parse(packaged);
    return a && b && (*a)[0] == (*b)[0] && (*a)[1] == (*b)[1] && (*b)[2] >= (*a)[2];
}
struct Failure { PlayerPackageResult result; };
void fail(Status code, std::string message, fs::path path = {}) { throw Failure{{code, std::move(message), std::move(path)}}; }
void require(PlayerPackageResult result) { if (!result.success()) throw Failure{std::move(result)}; }
std::wstring canonical_key(const fs::path& path) {
    auto key = fs::weakly_canonical(path).generic_wstring();
    std::transform(key.begin(), key.end(), key.begin(), [](wchar_t c) { return std::towlower(c); }); return key;
}
bool inside(const fs::path& child, const fs::path& root) {
    const auto c = canonical_key(child), r = canonical_key(root);
    return c == r || (c.size() > r.size() && c.starts_with(r) && c[r.size()] == L'/');
}
Json json_file(const fs::path& path) {
    if (!fs::is_regular_file(path) || fs::file_size(path) > 64ull * 1024 * 1024) fail(Status::MissingFile, "Missing/oversized metadata.", path);
    std::ifstream stream(path, std::ios::binary); return Json::parse(stream);
}
void json_write(const fs::path& path, const Json& json) {
    fs::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::binary); stream << json.dump(2); stream.flush();
    if (!stream) fail(Status::IoError, "Cannot write package metadata.", path);
}
struct Builder {
    const PlayerDataBuildRequest& request;
    std::stop_token cancellation;
    PlayerDataBuildResult result;
    fs::path staging;
    std::map<fs::path, std::string> input_hashes;
    std::set<fs::path> destinations;
    // Only this invocation's exclusively-created staging directory is removed.
    ~Builder() { if (!staging.empty()) { std::error_code ec; fs::remove_all(staging, ec); } }
    void check_cancel() { if (cancellation.stop_requested()) fail(Status::Cancelled, "Player data build cancelled."); }
    std::string hash(const fs::path& file) {
        std::string value; require(player_file_sha256(file, value, cancellation)); return value;
    }
    void remember(const fs::path& file, const std::string& value) { input_hashes[file] = value; }
    void register_file(const fs::path& relative) {
        fs::path file; require(resolve_player_data_path(staging / "Data", relative, file));
        result.manifest.files.push_back({relative, fs::file_size(file), hash(file)});
    }
    void copy(const fs::path& source, const fs::path& relative) {
        check_cancel();
        fs::path destination; require(resolve_player_data_path(staging / "Data", relative, destination));
        if (!destinations.insert(destination).second) fail(Status::InvalidManifest, "Duplicate package destination.", relative);
        const auto expected = hash(source);
        const auto size = fs::file_size(source);
        const auto timestamp = fs::last_write_time(source);
        fs::create_directories(destination.parent_path());
        std::ifstream in(source, std::ios::binary);
        std::ofstream out(destination, std::ios::binary);
        std::array<char, 65536> bytes;
        while (in) {
            check_cancel(); in.read(bytes.data(), bytes.size()); out.write(bytes.data(), in.gcount());
            if (!out) fail(Status::IoError, "Package copy failed.", destination);
        }
        out.flush(); out.close();
        if (!in.eof() || !out || fs::file_size(source) != size || fs::last_write_time(source) != timestamp || hash(destination) != expected)
            fail(Status::IntegrityMismatch, "Input changed while copying; no output published.", source);
        remember(source, expected);
        result.copied_bytes += size;
        result.manifest.files.push_back({relative, size, expected});
    }
    void validate_output() {
        const auto& r = request;
        const auto& p = r.dependency_request.project;
        const auto output = r.output_directory;
        if (!output.is_absolute() || output == output.root_path() || fs::exists(output) ||
            r.editor_installation_root.empty() || r.hub_installation_root.empty() ||
            !r.editor_installation_root.is_absolute() || !r.hub_installation_root.is_absolute())
            fail(Status::UnsafePath, "Output must be a new absolute directory; installation roots are required.", output);
        // Reject overlaps and ancestors, including case aliases and existing junctions.
        for (const auto& protected_root : {p.assets_root, p.library_root, p.project_settings_root,
            p.logs_root, p.temp_root, r.editor_installation_root, r.hub_installation_root})
            if (inside(output, protected_root) || inside(protected_root, output))
                fail(Status::UnsafePath, "Output overlaps a protected project/installation path.", output);
        if (inside(p.project_file, output)) fail(Status::UnsafePath, "Output contains the original project.", output);
        if (!fs::is_directory(output.parent_path())) fail(Status::UnsafePath, "Output parent must already exist.", output);
    }
    Json validate_scripts() {
        const auto& p = request.dependency_request.project;
        const auto& s = request.scripts;
        bool sources = false;
        for (const auto& e : request.dependency_request.asset_registry.entries()) sources |= e.type == AssetType::CSharpScript && !e.missing;
        if (s.latest_failed || request.script_compile_pending) fail(Status::ScriptCompileFailed, "Latest Script compilation failed or is pending: " + s.latest_diagnostic);
        if (!sources && !s.available) return {};
        const auto root = p.library_root / "ScriptAssemblies";
        if (!s.available || s.project_uuid != p.project_uuid || !request.project_generation ||
            s.project_generation != request.project_generation || !s.compile_generation ||
            !inside(s.assembly_path, root) || !inside(s.manifest_path, root) || s.assembly_path.extension() != ".dll")
            fail(Status::ScriptStale, "No current-project successful ScriptAssemblies catalog.");
        const auto manifest_hash = hash(s.manifest_path);
        auto m = json_file(s.manifest_path);
        if (hash(s.manifest_path) != manifest_hash) fail(Status::ScriptStale, "Script manifest changed during validation.");
        if (m.at("formatVersion") != 2 || m.at("projectUuid") != p.project_uuid || m.at("generation") != s.compile_generation ||
            m.value("scriptApiVersion", 0u) != kPlayerScriptApiVersion)
            fail(Status::ScriptVersionMismatch, "Script manifest Project/Generation/API version mismatch; recompile scripts.", s.manifest_path);
        if (hash(s.assembly_path) != m.at("assemblySha256").get<std::string>()) fail(Status::ScriptStale, "DLL differs from successful compiler manifest.", s.assembly_path);
        std::set<std::string> published;
        for (const auto& source : m.at("sources")) {
            const auto uuid = source.at("assetUuid").get<std::string>();
            const auto* entry = request.dependency_request.asset_registry.find_by_uuid(uuid);
            if (!published.insert(uuid).second || !entry || entry->missing || entry->type != AssetType::CSharpScript)
                fail(Status::ScriptStale, "Script source set changed after successful compilation.");
            fs::path path; require(resolve_player_data_path(p.assets_root, entry->relative_path, path));
            const auto value = hash(path);
            if (value != source.at("sha256").get<std::string>()) fail(Status::ScriptStale, "Script source changed; rebuild before packaging.", path);
            remember(path, value);
        }
        for (const auto& source : request.dependency_request.asset_registry.entries())
            if (source.type == AssetType::CSharpScript && !source.missing && !published.contains(source.handle.uuid))
                fail(Status::ScriptStale, "New Script source has not been compiled.");
        const PlayerRuntimeFileInput* core = nullptr;
        for (const auto& file : request.runtime_files) if (file.data_relative_path == "Managed/SenTwin.ScriptCore.dll") core = &file;
        if (!core || hash(core->source) != m.value("scriptCoreSha256", std::string{}))
            fail(Status::ScriptVersionMismatch, "Packaged ScriptCore is not the compiler's exact API assembly; recompile scripts.");
        remember(s.manifest_path, manifest_hash);
        return m;
    }
    void format(const PlayerDependency& node, const fs::path& file) {
        if (node.storage == DependencyStorage::Artifact) {
            assets::ArtifactIdentity identity; std::string error;
            if (!assets::read_artifact_identity(file, identity, &error)) fail(Status::UnsupportedFormat, error, file);
            const auto version = identity.header.format_version;
            const bool supported =
                (node.type == AssetType::Model && version == 2) ||
                (node.type == AssetType::Mesh && version == assets::kMeshArtifactFormatVersion) ||
                (node.type == AssetType::Texture && version == assets::kTextureArtifactFormatVersion) ||
                (node.type == AssetType::Material && version == 1) ||
                (node.type == AssetType::Environment && version == 1) ||
                ((node.type == AssetType::Skeleton || node.type == AssetType::Animation) &&
                    version == assets::kBinaryArtifactFormatVersion);
            if (!supported || identity.uuid != node.asset_uuid || identity.header.asset_type != node.type)
                fail(Status::UnsupportedFormat, "Player cannot read this Artifact identity/type/version; no conversion was performed.", file);
        } else if (node.type == AssetType::Scene) {
            const auto json = json_file(file);
            if (json.at("version") != 4 && json.at("version") != 5 && json.at("version") != 6) fail(Status::UnsupportedFormat, "Unsupported Player Scene format.", file);
            (void)scene::read_display_settings(json);
            for (const auto& object : json.at("game_objects")) {
                std::set<std::string> components;
                for (const auto& c : object.at("components")) components.insert(c.at("type"));
                if (!components.contains("Transform")) fail(Status::UnsupportedFormat, "Scene object has no Transform.", file);
            }
        } else if (node.type == AssetType::Skeleton || node.type == AssetType::Animation || node.type == AssetType::CSharpScript)
            fail(Status::UnsupportedFormat, "Resource type is not supported by this Player data stage.", file);
    }
    PlayerDataBuildResult run() {
        validate_output(); check_cancel();
        const auto& r = request.dependency_request;
        const auto& original = request.dependencies;
        if (!original.complete() || original.project_uuid != r.project.project_uuid ||
            original.request_generation != r.request_generation || !r.request_generation)
            fail(Status::InvalidDependencies, "Dependency report is incomplete or belongs to an old project/request.");
        // Re-read reachable inputs, not a scan, so deletions/reimports cannot reuse an old list.
        const auto fresh = PlayerDependencyCollector::collect(r, cancellation);
        if (!fresh.complete()) fail(fresh.cancelled ? Status::Cancelled : Status::InvalidDependencies,
            fresh.diagnostics.empty() ? "Dependency revalidation failed." : fresh.diagnostics.front().message);
        if (fresh.enabled_scene_uuids != original.enabled_scene_uuids || fresh.by_type.size() != original.by_type.size())
            fail(Status::InvalidDependencies, "Dependency report changed; run collection again.");
        for (const auto& [type, entries] : fresh.by_type) {
            const auto found = original.by_type.find(type);
            if (found == original.by_type.end() || found->second.size() != entries.size()) fail(Status::InvalidDependencies, "Dependency set changed.");
            for (std::size_t i = 0; i < entries.size(); ++i) {
                const auto& old = found->second[i]; const auto& now = entries[i];
                if (old.asset_uuid != now.asset_uuid || old.storage != now.storage || old.relative_path != now.relative_path ||
                    old.dependencies != now.dependencies || old.format_version != now.format_version ||
                    old.file_bytes != now.file_bytes || old.model_prefab_uuid != now.model_prefab_uuid ||
                    old.model_generation != now.model_generation)
                    fail(Status::InvalidDependencies, "Dependency identity/path/content changed; recollect.");
            }
        }
        if (request.phase_changed) request.phase_changed(PlayerDataBuildPhase::PreparingInputs);
        const auto scripts = validate_scripts();
        result.manifest.engine_version = sentwin::build::EngineVersion;
        result.manifest.project_uuid = r.project.project_uuid;
        result.manifest.product_name = r.settings.product_name;
        result.manifest.window_width = r.settings.window_width; result.manifest.window_height = r.settings.window_height;
        result.manifest.startup_scene_uuid = r.settings.startup_scene_uuid;
        if (r.input_action_asset_uuids.size() > 1) {
            std::set<std::string> unique(r.input_action_asset_uuids.begin(), r.input_action_asset_uuids.end());
            if (unique.size() > 1) fail(Status::UnsupportedFormat, "Current Player supports one active Input Action asset.");
        }
        if (!r.input_action_asset_uuids.empty()) result.manifest.input_action_asset_uuid = r.input_action_asset_uuids.front();
        if (request.phase_changed) request.phase_changed(PlayerDataBuildPhase::WritingOutput);
        // PlayerBuildService already owns an outer exclusive staging folder.
        // Avoid spending another 58 path characters here: the shipped .NET
        // runtime has long filenames which otherwise exceed Win32 CRT limits
        // even when the FINAL package path is short. Exclusive create still
        // rejects collisions; only the temporary basename is shortened.
        const auto candidate = request.output_directory.parent_path() / (".sentwin-player-" + generate_asset_uuid().substr(0,12));
        if (!fs::create_directory(candidate)) fail(Status::IoError, "Could not exclusively create staging directory.");
        staging = candidate; fs::create_directories(staging / "Data");
        std::map<std::string, fs::path> paths;
        for (const auto& [type, entries] : fresh.by_type) for (std::size_t i = 0; i < entries.size(); ++i) {
            const auto& node = entries[i];
            PlayerResourceRecord resource; resource.asset_uuid = node.asset_uuid; resource.type = node.type;
            resource.format_version = node.format_version; resource.dependencies = node.dependencies;
            resource.model_prefab_uuid = node.model_prefab_uuid;
            resource.model_generation = node.model_generation;
            if (node.storage == DependencyStorage::Builtin) resource.storage = PlayerResourceStorage::Builtin;
            else {
                const auto root = node.storage == DependencyStorage::PublishedScriptAssembly ? r.project.library_root / "ScriptAssemblies" :
                    node.storage == DependencyStorage::Artifact ? r.project.artifact_root() : r.project.assets_root;
                fs::path source; require(resolve_player_data_path(root, node.relative_path, source));
                format(node, source);
                resource.storage = node.storage == DependencyStorage::Artifact ? PlayerResourceStorage::Artifact : PlayerResourceStorage::Asset;
                if (type == AssetType::ScriptAssembly) {
                    if (scripts.is_null() || canonical_key(source) != canonical_key(request.scripts.assembly_path))
                        fail(Status::ScriptStale, "Assembly is not the current successful catalog DLL.", source);
                    resource.relative_path = "Managed/ProjectScripts.dll";
                } else resource.relative_path = fs::path(node.storage == DependencyStorage::Artifact ? "Artifacts" : "Assets") /
                    assets::asset_type_name(type) / (std::to_string(i) + package_extension(node.relative_path, node.storage));
                copy(source, resource.relative_path);
                if(type==AssetType::Material&&node.storage==DependencyStorage::Asset) {
                    // Check the staged bytes, not an editor display value or
                    // another read of a source that can change during copy.
                    MaterialAsset staged;std::string diagnostic;
                    const auto packaged=staging/"Data"/resource.relative_path;
                    if(!MaterialAssetSerializer::load(packaged,staged,&diagnostic)||staged.handle.uuid!=node.asset_uuid||
                        staged.source_version!=node.format_version)
                        fail(Status::IntegrityMismatch,"Source Material changed after dependency collection. "+diagnostic,source);
                    std::vector<std::string> dependencies;
                    for(const auto& texture:staged.textures)dependencies.push_back(texture.texture_ref.uuid);
                    std::sort(dependencies.begin(),dependencies.end());
                    dependencies.erase(std::unique(dependencies.begin(),dependencies.end()),dependencies.end());
                    if(dependencies!=node.dependencies)
                        fail(Status::IntegrityMismatch,"Source Material texture dependencies changed during the build; rebuild.",source);
                }
                paths.emplace(node.asset_uuid, resource.relative_path);
            }
            // Source Script nodes aren't runtime resources; remap dependency edges to their assemblies.
            for (auto& id : resource.dependencies) {
                const auto source = std::find_if(fresh.compilation_sources.begin(), fresh.compilation_sources.end(),
                    [&](const auto& entry) { return entry.asset_uuid == id; });
                if (source != fresh.compilation_sources.end() && source->dependencies.size() == 1) id = source->dependencies.front();
            }
            std::sort(resource.dependencies.begin(), resource.dependencies.end());
            resource.dependencies.erase(std::unique(resource.dependencies.begin(), resource.dependencies.end()), resource.dependencies.end());
            result.manifest.resources.push_back(std::move(resource));
        }
        for (const auto& uuid : fresh.enabled_scene_uuids) result.manifest.scenes.push_back({uuid, paths.at(uuid), true});
        for (const auto& runtime : request.runtime_files) {
            check_cancel();
            const bool trusted = inside(runtime.source, request.editor_installation_root) ||
                std::any_of(request.runtime_input_roots.begin(), request.runtime_input_roots.end(),
                    [&](const auto& root) { return !root.empty() && inside(runtime.source, root); });
            if (!runtime.source.is_absolute() || !trusted ||
                !safe_player_relative_path(runtime.data_relative_path)) fail(Status::UnsafePath, "Runtime input must be an explicit installed resource.", runtime.source);
            const auto group = *runtime.data_relative_path.begin();
            if (group != "Shaders" && group != "Fonts" && group != "Managed" && group != "DotNet" && group != "Builtins" && group != "Licenses")
                fail(Status::UnsafePath, "Runtime file is outside allowed Data resource groups.", runtime.data_relative_path);
            copy(runtime.source, runtime.data_relative_path);
        }
        for (const auto* required : {
                "Shaders/mesh.vert.spv", "Shaders/mesh.frag.spv", "Shaders/mesh_point_shadow.frag.spv",
                "Shaders/procedural_sky.vert.spv", "Shaders/procedural_sky.frag.spv",
                "Shaders/grid.vert.spv", "Shaders/grid.frag.spv",
                "Shaders/runtime_ui_rect.vert.spv", "Shaders/runtime_ui_rect.frag.spv",
                "Shaders/runtime_ui_world.vert.spv",
                "Shaders/runtime_ui_text.vert.spv", "Shaders/runtime_ui_text.frag.spv",
                "Shaders/runtime_ui_texture.vert.spv", "Shaders/runtime_ui_texture.frag.spv",
                "Shaders/shadow_depth.vert.spv", "Shaders/spot_shadow_depth.vert.spv", "Shaders/spot_shadow_depth.frag.spv", "Shaders/hiz_build.comp.spv",
                "Shaders/occlusion_cull.comp.spv", "Shaders/player_present.vert.spv",
                "Shaders/player_present.frag.spv", "Shaders/view_display.frag.spv", "Fonts/Inter-Regular.otf"})
            if (!fs::is_regular_file(staging / "Data" / required)) fail(Status::MissingFile, "Required Player render resource omitted.", required);
        if (!scripts.is_null()) {
            result.manifest.scripts = {true, request.dotnet_runtime_version, "Managed/ProjectScripts.dll", "Managed/ScriptManifest.json", request.scripts.compile_generation};
            if (!fs::exists(staging / "Data" / result.manifest.scripts.assembly))
                copy(request.scripts.assembly_path, result.manifest.scripts.assembly);
            copy(request.scripts.manifest_path, result.manifest.scripts.manifest);
            if (request.include_script_pdb) {
                auto pdb = request.scripts.assembly_path; pdb.replace_extension(".pdb");
                if (hash(pdb) != scripts.value("pdbSha256", std::string{})) fail(Status::ScriptStale, "PDB is not the published compiler output.", pdb);
                copy(pdb, "Managed/ProjectScripts.pdb");
            }
            const auto config = json_file(staging / "Data/Managed/SenTwin.ScriptHost.runtimeconfig.json");
            if (!runtime_patch_compatible(
                    config.at("runtimeOptions").at("framework").at("version").get<std::string>(),
                    request.dotnet_runtime_version))
                fail(Status::ScriptVersionMismatch, "Packaged .NET version differs from ScriptHost runtime configuration.");
        }
        // Compatibility index for v1 hosts/tools; v2 Player uses the embedded Manifest index.
        Json index{{"FormatVersion", 1}, {"ProjectUuid", r.project.project_uuid}, {"Assets", Json::array()}, {"Artifacts", Json::array()}};
        for (const auto& resource : result.manifest.resources) {
            if (resource.storage == PlayerResourceStorage::Builtin) continue;
            const bool artifact = resource.storage == PlayerResourceStorage::Artifact;
            auto relative = artifact ? resource.relative_path.lexically_relative("Artifacts") : resource.relative_path;
            index[artifact ? "Artifacts" : "Assets"].push_back({{"AssetUuid", resource.asset_uuid}, {"RelativePath", core::path_to_utf8(relative)}});
        }
        json_write(staging / "Data/AssetIndex.json", index); register_file("AssetIndex.json");
        std::sort(result.manifest.files.begin(), result.manifest.files.end(), [](const auto& a, const auto& b) { return a.relative_path.generic_wstring() < b.relative_path.generic_wstring(); });
        if (request.phase_changed) request.phase_changed(PlayerDataBuildPhase::ValidatingOutput);
        require(save_player_manifest(staging / "PlayerManifest.json", result.manifest));
        PlayerManifest reloaded; require(load_player_manifest(staging / "PlayerManifest.json", reloaded));
        require(verify_player_data(reloaded, staging / "Data", cancellation));
        // Final source validation, including scripts not copied into the package.
        for (const auto& [path, expected] : input_hashes) if (hash(path) != expected) fail(Status::IntegrityMismatch, "Build input changed before publication.", path);
        check_cancel();
        if (!MoveFileExW(staging.c_str(), request.output_directory.c_str(), MOVEFILE_WRITE_THROUGH)) fail(Status::IoError, "Atomic package publish failed; existing output was not overwritten.", request.output_directory);
        staging.clear(); result.output_directory = request.output_directory; return std::move(result);
    }
};
}
PlayerDataBuildResult PlayerDataBuilder::build(const PlayerDataBuildRequest& request, std::stop_token cancellation) {
    try { return Builder{request, cancellation}.run(); }
    catch (const Failure& failure) { PlayerDataBuildResult r; r.result = failure.result; return r; }
    catch (const std::exception& error) { PlayerDataBuildResult r; r.result = {PlayerPackageStatus::InternalError, error.what()}; return r; }
}
} // namespace sentwin::build
