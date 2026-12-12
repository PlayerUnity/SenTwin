#include "PlayerManifest.h"
#include "../core/Utf8Path.h"
#include "BuildVersion.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <map>
#include <set>
#include <algorithm>
#include <array>
#include <cwctype>
#include <atomic>
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>

namespace sentwin::player {
namespace {
using Json = nlohmann::json;
using Status = PlayerPackageStatus;
namespace fs = std::filesystem;
PlayerPackageResult fail(Status code, std::string text, fs::path path = {}) { return {code, std::move(text), std::move(path)}; }
std::wstring path_key(const fs::path& p) {
    auto key = p.lexically_normal().generic_wstring();
    std::transform(key.begin(), key.end(), key.begin(), [](wchar_t c) { return std::towlower(c); });
    return key;
}
bool hash_valid(const std::string& hash) {
    return hash.size() == 64 && hash.find_first_not_of("0123456789abcdef") == std::string::npos;
}
struct Sha256 {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    ~Sha256() { if (hash) BCryptDestroyHash(hash); if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0); }
    bool initialize() {
        return BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0 &&
            BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0;
    }
    bool append(std::string_view bytes) {
        // BCryptHashData's input is read-only despite its legacy mutable parameter.
        return BCryptHashData(hash, reinterpret_cast<PUCHAR>(const_cast<char*>(bytes.data())),
            static_cast<ULONG>(bytes.size()), 0) >= 0;
    }
    PlayerPackageResult finish(std::string& output, const fs::path& path = {}) {
        std::array<unsigned char, 32> digest;
        if (BCryptFinishHash(hash, digest.data(), digest.size(), 0) < 0)
            return fail(Status::InternalError, "SHA-256 finish failed.", path);
        constexpr char hex[] = "0123456789abcdef";
        std::string value; value.reserve(64);
        for (auto byte : digest) { value += hex[byte >> 4]; value += hex[byte & 15]; }
        output = std::move(value); return {};
    }
};
constexpr std::size_t hash_chunk_bytes = 65536;
}
bool safe_player_relative_path(const fs::path& path) {
    if (path.empty() || path.is_absolute() || path.has_root_path()) return false;
    for (const auto& part : path) {
        const auto name = part.wstring();
        if (name.empty() || name == L"." || name == L".." || name.back() == L'.' || name.back() == L' ' ||
            name.find_first_of(L"<>:\"|?*") != std::wstring::npos || name.find(L'\0') != std::wstring::npos)
            return false;
        for (auto c : name) if (c < 32) return false;
        auto base = path_key(part).substr(0, name.find(L'.'));
        if (base == L"con" || base == L"prn" || base == L"aux" || base == L"nul" ||
            (base.size() == 4 && (base.starts_with(L"com") || base.starts_with(L"lpt")) && base[3] >= L'1' && base[3] <= L'9'))
            return false;
    }
    return true;
}
PlayerPackageResult resolve_player_data_path(const fs::path& root, const fs::path& relative, fs::path& output) {
    try {
        if (!root.is_absolute() || !safe_player_relative_path(relative)) return fail(Status::UnsafePath, "Invalid package-relative path.", relative);
        const auto canonical_root = fs::weakly_canonical(root);
        const auto canonical_file = fs::weakly_canonical(root / relative);
        const auto remainder = canonical_file.lexically_relative(canonical_root);
        if (remainder.empty() || remainder.is_absolute() || *remainder.begin() == "..")
            return fail(Status::UnsafePath, "Package path resolves outside Data (possibly a junction).", relative);
        output = canonical_file; return {};
    } catch (const std::exception& e) { return fail(Status::UnsafePath, e.what(), relative); }
}
PlayerPackageResult player_file_sha256(const fs::path& path, std::string& output, std::stop_token cancellation) {
    Sha256 hash;
    if (!hash.initialize())
        return fail(Status::InternalError, "SHA-256 initialization failed.", path);
    std::ifstream stream(path, std::ios::binary);
    if (!stream) return fail(Status::MissingFile, "Cannot read required package input.", path);
    std::array<char, hash_chunk_bytes> bytes;
    while (stream) {
        if (cancellation.stop_requested()) return fail(Status::Cancelled, "Package hashing cancelled.", path);
        stream.read(bytes.data(), bytes.size());
        const auto count = static_cast<std::size_t>(stream.gcount());
        if (count && !hash.append({bytes.data(), count}))
            return fail(Status::IoError, "SHA-256 update failed.", path);
    }
    if (!stream.eof()) return fail(Status::IoError, "File read failed.", path);
    return hash.finish(output, path);
}
PlayerPackageResult player_bytes_sha256(std::string_view bytes, std::string& output, std::stop_token cancellation) {
    Sha256 hash;
    if (!hash.initialize()) return fail(Status::InternalError, "SHA-256 initialization failed.");
    while (!bytes.empty()) {
        if (cancellation.stop_requested()) return fail(Status::Cancelled, "Package hashing cancelled.");
        const auto chunk = bytes.substr(0, hash_chunk_bytes);
        if (!hash.append(chunk)) return fail(Status::IoError, "SHA-256 update failed.");
        bytes.remove_prefix(chunk.size());
    }
    if (cancellation.stop_requested()) return fail(Status::Cancelled, "Package hashing cancelled.");
    return hash.finish(output);
}
PlayerPackageResult validate_player_manifest(const PlayerManifest& m) {
    if (m.format_version != kPlayerManifestVersion) return fail(Status::VersionMismatch, "Unsupported PlayerManifest format.");
    if (m.engine_version != sentwin::build::EngineVersion || m.platform != "Windows" || m.architecture != "x64")
        return fail(Status::VersionMismatch, "Player EngineVersion/Platform/Architecture mismatch.");
    if (m.script_api_version != kPlayerScriptApiVersion) return fail(Status::ScriptVersionMismatch, "Script API version differs from native Player.");
    if (m.project_uuid.empty() || m.project_uuid.size() > 128 ||
        m.project_uuid.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") != std::string::npos ||
        m.product_name.empty() || m.product_name.size() > 256 || m.product_name.find('\0') != std::string::npos ||
        m.window_width < 64 || m.window_width > 16384 || m.window_height < 64 || m.window_height > 16384)
        return fail(Status::InvalidManifest, "Invalid project/product/window fields.");
    std::map<std::wstring, const PlayerFileRecord*> files;
    for (const auto& f : m.files) {
        if (!safe_player_relative_path(f.relative_path)) return fail(Status::UnsafePath, "Unsafe file path.", f.relative_path);
        if (!hash_valid(f.sha256) || !files.emplace(path_key(f.relative_path), &f).second)
            return fail(Status::InvalidManifest, "Duplicate file or invalid SHA-256.", f.relative_path);
    }
    std::map<std::string, const PlayerResourceRecord*> resources;
    std::set<std::wstring> resource_paths;
    for (const auto& r : m.resources) {
        if (r.asset_uuid.empty() || r.type == assets::AssetType::Unknown ||
            r.type == assets::AssetType::CSharpScript || r.type > assets::AssetType::Environment ||
            r.storage > PlayerResourceStorage::Builtin || !resources.emplace(r.asset_uuid, &r).second)
            return fail(Status::InvalidManifest, "Invalid/duplicate resource UUID/type.");
        if (r.storage != PlayerResourceStorage::Builtin) {
            if (!safe_player_relative_path(r.relative_path)) return fail(Status::UnsafePath, "Unsafe resource path.", r.relative_path);
            if (!files.contains(path_key(r.relative_path)) || !resource_paths.insert(path_key(r.relative_path)).second ||
                assets::asset_type_from_extension(core::path_to_utf8(r.relative_path.extension())) != r.type)
                return fail(Status::InvalidManifest, "Resource lacks a checksum, has duplicate path or incompatible extension.", r.relative_path);
            if (r.storage == PlayerResourceStorage::Artifact && *r.relative_path.begin() != "Artifacts")
                return fail(Status::InvalidManifest, "Artifact resource must be in Data/Artifacts.");
        } else if (!r.relative_path.empty()) return fail(Status::InvalidManifest, "Builtin must not carry a disk path.");
    }
    std::set<std::string> model_prefabs;
    for (const auto& r : m.resources) {
        if (!r.model_prefab_uuid.empty() || !r.model_generation.empty()) {
            const auto valid_id = [](const std::string& id) {
                return !id.empty() && id.size() <= 256 &&
                    id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.:") == std::string::npos;
            };
            if (r.type != assets::AssetType::Model || r.storage != PlayerResourceStorage::Artifact ||
                r.format_version != 2 || !valid_id(r.model_prefab_uuid) || !valid_id(r.model_generation) ||
                resources.contains(r.model_prefab_uuid) || !model_prefabs.insert(r.model_prefab_uuid).second)
                return fail(Status::InvalidManifest, "Invalid or duplicate generated Model Prefab identity.");
        }
        for (const auto& id : r.dependencies)
            if (!resources.contains(id)) return fail(Status::InvalidDependencies, "Resource dependency is absent from package: " + id);
    }
    std::set<std::string> scene_ids;
    bool startup = false;
    for (const auto& s : m.scenes) {
        const auto it = resources.find(s.asset_uuid);
        if (!scene_ids.insert(s.asset_uuid).second || it == resources.end() || it->second->type != assets::AssetType::Scene ||
            s.relative_path != it->second->relative_path || !s.enabled)
            return fail(Status::InvalidManifest, "Invalid enabled Scene UUID/path/order table.");
        startup |= s.asset_uuid == m.startup_scene_uuid;
    }
    if (!startup) return fail(Status::InvalidManifest, "Startup Scene is absent or disabled.");
    if (!m.input_action_asset_uuid.empty()) {
        const auto it = resources.find(m.input_action_asset_uuid);
        if (it == resources.end() || it->second->type != assets::AssetType::InputAction)
            return fail(Status::InvalidDependencies, "Input Action UUID is absent from package.");
    }
    if (m.scripts.enabled) {
        if (!m.scripts.generation || m.scripts.dotnet_runtime_version.empty() ||
            m.scripts.dotnet_runtime_version.find_first_not_of("0123456789.") != std::string::npos)
            return fail(Status::InvalidManifest, "Invalid ScriptRuntime generation/version.");
        for (const auto& p : {m.scripts.assembly, m.scripts.manifest}) {
            if (!safe_player_relative_path(p)) return fail(Status::UnsafePath, "Unsafe ScriptRuntime path.", p);
            if (!files.contains(path_key(p))) return fail(Status::InvalidDependencies, "ScriptRuntime file not covered by integrity table.", p);
        }
        for (const auto& p : {fs::path("Managed/SenTwin.ScriptCore.dll"), fs::path("Managed/SenTwin.ScriptHost.dll"),
            fs::path("Managed/SenTwin.ScriptHost.runtimeconfig.json"), fs::path("DotNet/host/fxr") / m.scripts.dotnet_runtime_version / "hostfxr.dll"})
            if (!files.contains(path_key(p))) return fail(Status::InvalidDependencies, "Required ScriptRuntime support file absent.", p);
    }
    return {};
}
PlayerPackageResult save_player_manifest(const fs::path& file, const PlayerManifest& m) {
    if (!file.is_absolute()) return fail(Status::UnsafePath, "PlayerManifest path must be explicit and absolute.", file);
    if (auto result = validate_player_manifest(m); !result.success()) return result;
    fs::path temporary;
    try {
        Json j{{"FormatVersion", m.format_version}, {"EngineVersion", m.engine_version}, {"ScriptApiVersion", m.script_api_version},
            {"Platform", m.platform}, {"Architecture", m.architecture}, {"LaunchMode", "Scene"}, {"ProjectUuid", m.project_uuid},
            {"ProductName", m.product_name}, {"WindowWidth", m.window_width}, {"WindowHeight", m.window_height},
            {"StartupSceneUuid", m.startup_scene_uuid}, {"InputActionAssetUuid", m.input_action_asset_uuid},
            {"Scenes", Json::array()}, {"Resources", Json::array()}, {"Files", Json::array()}};
        for (const auto& s : m.scenes) j["Scenes"].push_back({{"AssetUuid", s.asset_uuid}, {"RelativePath", core::path_to_utf8(s.relative_path)}, {"Enabled", s.enabled}});
        for (const auto& r : m.resources) {
            Json row{{"AssetUuid", r.asset_uuid}, {"Type", static_cast<unsigned>(r.type)},
                {"Storage", static_cast<unsigned>(r.storage)}, {"RelativePath", core::path_to_utf8(r.relative_path)},
                {"FormatVersion", r.format_version}, {"Dependencies", r.dependencies}};
            if (!r.model_prefab_uuid.empty()) {
                row["ModelPrefabUuid"] = r.model_prefab_uuid;
                row["ModelGeneration"] = r.model_generation;
            }
            j["Resources"].push_back(std::move(row));
        }
        for (const auto& f : m.files) j["Files"].push_back({{"RelativePath", core::path_to_utf8(f.relative_path)}, {"Size", f.size}, {"Sha256", f.sha256}});
        if (m.scripts.enabled) j["ScriptRuntime"] = {{"DotNetRuntimeVersion", m.scripts.dotnet_runtime_version},
            {"Assembly", core::path_to_utf8(m.scripts.assembly)}, {"Manifest", core::path_to_utf8(m.scripts.manifest)}, {"Generation", m.scripts.generation}};
        static std::atomic<unsigned long long> sequence{0};
        temporary = file; temporary += L"." + std::to_wstring(GetCurrentProcessId()) + L"." +
            std::to_wstring(GetTickCount64()) + L"." + std::to_wstring(++sequence) + L".tmp";
        { std::ofstream stream(temporary, std::ios::binary); stream << j.dump(2); stream.flush();
          if (!stream) { std::error_code ec; fs::remove(temporary, ec); return fail(Status::IoError, "Cannot write PlayerManifest temporary.", file); } }
        if (!MoveFileExW(temporary.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            std::error_code ec; fs::remove(temporary, ec); return fail(Status::IoError, "Cannot atomically publish PlayerManifest.", file);
        }
        return {};
    } catch (const std::exception& e) {
        if (!temporary.empty()) { std::error_code ec; fs::remove(temporary, ec); }
        return fail(Status::IoError, e.what(), file);
    }
}
PlayerPackageResult load_player_manifest(const fs::path& file, PlayerManifest& output) {
    if (!file.is_absolute()) return fail(Status::UnsafePath, "PlayerManifest path must be explicit and absolute.", file);
    try {
        if (!fs::is_regular_file(file)) return fail(Status::MissingFile, "PlayerManifest missing.", file);
        if (fs::file_size(file) > 64ull * 1024 * 1024) return fail(Status::InvalidManifest, "PlayerManifest exceeds safety budget.", file);
        std::ifstream stream(file, std::ios::binary); const auto j = Json::parse(stream);
        PlayerManifest m;
        m.format_version = j.at("FormatVersion"); m.engine_version = j.at("EngineVersion");
        m.script_api_version = j.at("ScriptApiVersion"); m.platform = j.at("Platform"); m.architecture = j.at("Architecture");
        if (j.at("LaunchMode") != "Scene") return fail(Status::InvalidManifest, "Published v2 manifest must use Scene mode.");
        m.project_uuid = j.at("ProjectUuid"); m.product_name = j.at("ProductName");
        m.window_width = j.at("WindowWidth"); m.window_height = j.at("WindowHeight");
        m.startup_scene_uuid = j.at("StartupSceneUuid"); m.input_action_asset_uuid = j.value("InputActionAssetUuid", "");
        for (const auto& v : j.at("Scenes")) m.scenes.push_back({v.at("AssetUuid"), core::path_from_utf8(v.at("RelativePath").get<std::string>()), v.at("Enabled")});
        for (const auto& v : j.at("Resources")) {
            const auto storage = v.at("Storage").get<unsigned>();
            const auto type = v.at("Type").get<unsigned>();
            if (storage > static_cast<unsigned>(PlayerResourceStorage::Builtin) || type > static_cast<unsigned>(assets::AssetType::Environment))
                return fail(Status::InvalidManifest, "Invalid resource storage/type.");
            m.resources.push_back({v.at("AssetUuid"), static_cast<assets::AssetType>(type),
                static_cast<PlayerResourceStorage>(storage), core::path_from_utf8(v.at("RelativePath").get<std::string>()),
                v.at("FormatVersion"), v.at("Dependencies"), v.value("ModelPrefabUuid", ""), v.value("ModelGeneration", "")});
        }
        for (const auto& v : j.at("Files")) m.files.push_back({core::path_from_utf8(v.at("RelativePath").get<std::string>()), v.at("Size"), v.at("Sha256")});
        if (j.contains("ScriptRuntime")) { const auto& v = j.at("ScriptRuntime"); m.scripts = {true, v.at("DotNetRuntimeVersion"),
            core::path_from_utf8(v.at("Assembly").get<std::string>()), core::path_from_utf8(v.at("Manifest").get<std::string>()), v.at("Generation")}; }
        const auto valid = validate_player_manifest(m); if (!valid.success()) return valid;
        output = std::move(m); return {};
    } catch (const std::exception& e) { return fail(Status::InvalidManifest, e.what(), file); }
}
PlayerPackageResult verify_player_data(const PlayerManifest& m, const fs::path& root, std::stop_token cancellation) {
    if (auto valid = validate_player_manifest(m); !valid.success()) return valid;
    for (const auto& f : m.files) {
        if (cancellation.stop_requested()) return fail(Status::Cancelled, "Data verification cancelled.");
        fs::path file;
        if (auto valid = resolve_player_data_path(root, f.relative_path, file); !valid.success()) return valid;
        std::error_code ec;
        if (!fs::is_regular_file(file, ec)) return fail(Status::MissingFile, "Required package file missing.", file);
        if (fs::file_size(file, ec) != f.size || ec) return fail(Status::IntegrityMismatch, "Package file size changed.", file);
        std::string hash;
        if (auto valid = player_file_sha256(file, hash, cancellation); !valid.success()) return valid;
        if (hash != f.sha256) return fail(Status::IntegrityMismatch, "Package SHA-256 mismatch.", file);
    }
    return {};
}
} // namespace sentwin::player
