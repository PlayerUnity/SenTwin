#include "ScriptSourceState.h"
#include "../runtime/NativeManagedBridge.h"
#include "../core/Utf8Path.h"
#include "../platform/LinuxSha256.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <array>
#include <set>
#include <cctype>
#include <stdexcept>
#ifdef _WIN32
#define NOMINMAX
#include <Windows.h>
#include <bcrypt.h>
#ifdef _MSC_VER
#pragma comment(lib, "bcrypt.lib")
#endif
#endif
#ifdef __linux__
#include <sys/stat.h>
#endif

namespace sentwin::editor {
std::string script_file_sha256(const std::filesystem::path& path, const std::atomic_bool* cancelled) {
#ifdef _WIN32
    struct Hash {
        BCRYPT_ALG_HANDLE algorithm = nullptr;
        BCRYPT_HASH_HANDLE hash = nullptr;
        ~Hash() { if (hash) BCryptDestroyHash(hash); if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0); }
    } h;
    if (BCryptOpenAlgorithmProvider(&h.algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0 ||
        BCryptCreateHash(h.algorithm, &h.hash, nullptr, 0, nullptr, 0, 0) < 0)
        throw std::runtime_error("Cannot initialize script SHA-256.");
    if (std::filesystem::file_size(path) > 512ull * 1024 * 1024) throw std::runtime_error("Script input exceeds safety limit.");
    std::ifstream stream(path, std::ios::binary);
    if (!stream) throw std::runtime_error("Cannot read script input: " + core::path_to_utf8(path));
    std::array<unsigned char, 65536> buffer;
    while (stream) {
        if (cancelled && cancelled->load()) throw std::runtime_error("Script detection cancelled.");
        stream.read(reinterpret_cast<char*>(buffer.data()), buffer.size());
        if (stream.gcount() && BCryptHashData(h.hash, buffer.data(), static_cast<ULONG>(stream.gcount()), 0) < 0)
            throw std::runtime_error("Script hash update failed.");
    }
    if (!stream.eof()) throw std::runtime_error("Script input read failed.");
    std::array<unsigned char, 32> digest;
    if (BCryptFinishHash(h.hash, digest.data(), digest.size(), 0) < 0) throw std::runtime_error("Script hash failed.");
    constexpr char hex[] = "0123456789abcdef";
    std::string out;
    for (const auto b : digest) { out += hex[b >> 4]; out += hex[b & 15]; }
    return out;
#elif defined(__linux__)
    return platform::linux_file_sha256(path, cancelled);
#else
    throw std::runtime_error("Script hashing backend is currently Windows-only.");
#endif
}

ScriptSourceInventory collect_script_sources(const std::filesystem::path& assets, const std::atomic_bool* cancelled) {
    ScriptSourceInventory result;
    if (!std::filesystem::exists(assets)) return result;
    for (auto it = std::filesystem::recursive_directory_iterator(assets);
         it != std::filesystem::recursive_directory_iterator{}; ++it) {
        if (cancelled && cancelled->load()) throw std::runtime_error("Script detection cancelled.");
        const auto status = it->symlink_status();
        if (std::filesystem::is_symlink(status)) { it.disable_recursion_pending(); continue; }
#ifdef _WIN32
        if ((GetFileAttributesW(it->path().c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            it.disable_recursion_pending(); continue;
        }
#endif
        if (!std::filesystem::is_regular_file(status)) continue;
        auto ext = it->path().extension().string();
        for (auto& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (ext != ".cs") continue;
        const auto path = it->path().lexically_normal();
        ScriptSourceFile file{script_file_sha256(path, cancelled), {}};
#ifdef _WIN32
        const auto handle = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle != INVALID_HANDLE_VALUE) {
            BY_HANDLE_FILE_INFORMATION info{};
            if (GetFileInformationByHandle(handle, &info)) {
                file.volume = info.dwVolumeSerialNumber;
                file.file_id = (static_cast<std::uint64_t>(info.nFileIndexHigh) << 32) | info.nFileIndexLow;
            }
            CloseHandle(handle);
        }
#elif defined(__linux__)
        struct stat info{};
        if (lstat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode)) {
            file.volume = static_cast<std::uint64_t>(info.st_dev);
            file.file_id = static_cast<std::uint64_t>(info.st_ino);
        }
#endif
        auto meta = path; meta += ".meta";
        std::ifstream input(meta, std::ios::binary);
        if (input) {
            const auto json = nlohmann::json::parse(input);
            file.uuid = json.value("uuid", "");
        }
        result.emplace(path, std::move(file));
    }
    return result;
}

std::vector<ProjectAssetEvent> diff_script_sources(const ScriptSourceInventory& before,
    const ScriptSourceInventory& after) {
    std::vector<ProjectAssetEvent> events;
    std::set<std::filesystem::path> moved_from, moved_to;
    // A moved sidecar or same-volume filesystem file identity is authoritative.
    // Never infer a move from a similar name/content (copies may be identical).
    for (const auto& [path, file] : after) {
        if (before.contains(path)) continue;
        std::filesystem::path source;
        for (const auto& [old, previous] : before) {
            const bool same_identity = !file.uuid.empty() && previous.uuid == file.uuid;
            const bool same_file = file.uuid.empty() && !previous.uuid.empty() && file.file_id &&
                file.file_id == previous.file_id && file.volume == previous.volume;
            if (!after.contains(old) && (same_identity || same_file)) {
                if (!source.empty()) { source.clear(); break; }
                source = old;
            }
        }
        if (!source.empty()) {
            events.push_back({ProjectAssetEventType::Moved, source, path, before.at(source).uuid});
            moved_from.insert(source); moved_to.insert(path);
        }
    }
    for (const auto& [path, previous] : before)
        if (!after.contains(path) && !moved_from.contains(path))
            events.push_back({ProjectAssetEventType::Deleted, path, {}, previous.uuid});
    for (const auto& [path, file] : after) {
        if (moved_to.contains(path)) continue;
        const auto old = before.find(path);
        if (old == before.end()) events.push_back({ProjectAssetEventType::Created, path, {}, file.uuid});
        else if (!old->second.uuid.empty() && file.uuid.empty()) {
            auto meta = path; meta += ".meta";
            events.push_back({ProjectAssetEventType::MetaDeleted, meta, {}, old->second.uuid});
        } else if (old->second.hash != file.hash ||
                 (!old->second.uuid.empty() && old->second.uuid != file.uuid))
            events.push_back({ProjectAssetEventType::Modified, path, {}, file.uuid});
    }
    return events;
}

bool script_manifest_current(const std::filesystem::path& project,
    const std::filesystem::path& manifest, const std::filesystem::path& core_path,
    const ScriptSourceInventory& sources, std::string& error, std::string_view project_uuid) {
    try {
        std::ifstream stream(manifest, std::ios::binary);
        if (!stream) throw std::runtime_error("Script manifest is missing.");
        const auto json = nlohmann::json::parse(stream);
        if (!project_uuid.empty() && json.at("projectUuid").get<std::string>() != project_uuid)
            throw std::runtime_error("Script manifest belongs to another project.");
        if (json.at("formatVersion").get<int>() != 2 || json.at("scriptApiVersion").get<std::uint32_t>() != SENTWIN_MANAGED_BRIDGE_ABI_VERSION)
            throw std::runtime_error("Script format/API version is incompatible.");
        if (json.at("sources").size() != sources.size()) throw std::runtime_error("Script source set changed.");
        std::set<std::filesystem::path> seen;
        std::set<std::string> uuids;
        for (const auto& source : json.at("sources")) {
            const auto relative = core::path_from_utf8(source.at("path").get<std::string>());
            if (relative.is_absolute() || relative.empty()) throw std::runtime_error("Unsafe script manifest source path.");
            const auto path = (project / relative).lexically_normal();
            const auto found = sources.find(path);
            const auto uuid = source.at("assetUuid").get<std::string>();
            if (found != sources.end() && found->second.uuid.empty())
                throw std::runtime_error("Script metadata is missing; restore its .meta identity before compiling.");
            if (found == sources.end() || !seen.insert(path).second || uuid.empty() || !uuids.insert(uuid).second ||
                found->second.hash != source.at("sha256").get<std::string>() ||
                found->second.uuid.empty() || found->second.uuid != uuid)
                throw std::runtime_error("Script source content or identity changed; compile again.");
        }
        if (script_file_sha256(manifest.parent_path() / "ProjectScripts.dll") != json.at("assemblySha256").get<std::string>() ||
            script_file_sha256(manifest.parent_path() / "ProjectScripts.pdb") != json.at("pdbSha256").get<std::string>() ||
            script_file_sha256(core_path) != json.at("scriptCoreSha256").get<std::string>())
            throw std::runtime_error("Script assembly, symbols or API hash mismatch.");
        error.clear(); return true;
    } catch (const std::exception& e) { error = e.what(); return false; }
}
}
