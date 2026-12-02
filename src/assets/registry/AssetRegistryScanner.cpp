#include "AssetRegistryScanner.h"

#include "../MaterialAssetSerializer.h"
#include "../AssetUuid.h"
#include "../prefab/PrefabAssetIdentity.h"
#include "../input/InputActionAssetIdentity.h"
#include <nlohmann/json.hpp>
#include <fstream>

#include <algorithm>
#include <system_error>
#include <utility>

namespace sentwin::assets {

namespace {

bool read_sidecar_source_entry(const std::filesystem::path& path,
    const std::filesystem::path& root, AssetType type,
    std::string_view metadata_type, AssetRegistryEntry& entry,
    std::string* error, bool allow_metadata_creation = true, std::string_view recovered_uuid = {}) {
    entry = {};
    std::error_code ec;
    entry.relative_path = std::filesystem::relative(path, root, ec);
    entry.type = type;
    if (ec || entry.relative_path.empty() || entry.relative_path.is_absolute()) {
        if (error) *error = "Source asset is outside AssetsRoot.";
        return false;
    }
    for (const auto& part : entry.relative_path) {
        if (part == "..") {
            if (error) *error = "Source asset is outside AssetsRoot.";
            return false;
        }
    }
    if (asset_type_from_extension(path.extension().string()) != type) {
        if (error) *error = "Source extension does not match its Asset type.";
        return false;
    }
    auto meta = path;
    meta += ".meta";
    try {
        if (!std::filesystem::is_regular_file(path))
            throw std::runtime_error("Source asset is not a regular file.");
        if (!std::filesystem::exists(meta)) {
            if(!allow_metadata_creation)throw std::runtime_error("Source metadata requires main-thread creation");
            const auto uuid = recovered_uuid.empty()?generate_asset_uuid():std::string(recovered_uuid);
            auto temporary = meta;
            temporary += "." + uuid + ".tmp";
            {
                std::ofstream output(temporary, std::ios::binary);
                output << nlohmann::json{{"version", 1},
                    {"assetType", metadata_type}, {"uuid", uuid}}.dump(2);
                output.flush();
                if (!output) {
                    std::filesystem::remove(temporary, ec);
                    throw std::runtime_error("Cannot persist source Asset UUID metadata.");
                }
            }
            std::filesystem::rename(temporary, meta, ec);
            if (ec) {
                std::filesystem::remove(temporary);
                if (!std::filesystem::exists(meta))
                    throw std::runtime_error("Cannot commit source Asset UUID metadata.");
            }
        }
        if (std::filesystem::file_size(meta) > 64 * 1024)
            throw std::runtime_error("Source Asset metadata exceeds 64 KiB.");
        std::ifstream input(meta, std::ios::binary);
        nlohmann::json data;
        input >> data;
        if (data.value("version", 0) != 1 ||
            data.value("assetType", std::string{}) != metadata_type)
            throw std::runtime_error(
                "Unsupported source Asset metadata; existing metadata was not overwritten.");
        entry.handle.uuid = data.at("uuid").get<std::string>();
        entry.file_size = std::filesystem::file_size(path);
        entry.last_write_time = std::filesystem::last_write_time(path);
        return entry.validate(error);
    } catch (const std::exception& exception) {
        if (error) *error = exception.what();
        return false;
    }
}

} // namespace

bool read_texture_source_entry(const std::filesystem::path& path,
    const std::filesystem::path& root, AssetRegistryEntry& entry,std::string* error) {
    const auto extension=path.extension().string();
    if(asset_type_from_extension(extension)!=AssetType::Texture ||
       extension==".texture" || extension==".ntexture") {
        if(error)*error="Not a supported source image.";return false;
    }
    return read_sidecar_source_entry(path, root, AssetType::Texture,
        "Texture", entry, error);
}

bool read_csharp_script_source_entry(const std::filesystem::path& path,
    const std::filesystem::path& root, AssetRegistryEntry& entry,
    std::string* error) {
    return read_sidecar_source_entry(path, root, AssetType::CSharpScript,
        "CSharpScript", entry, error);
}

bool read_font_source_entry(const std::filesystem::path& path,
    const std::filesystem::path& root, AssetRegistryEntry& entry,
    std::string* error) {
    return read_sidecar_source_entry(path, root, AssetType::Font,
        "Font", entry, error);
}

bool read_scene_source_entry(const std::filesystem::path& path,
    const std::filesystem::path& root, AssetRegistryEntry& entry,
    std::string* error) {
    return read_sidecar_source_entry(path, root, AssetType::Scene,
        "Scene", entry, error);
}

bool source_asset_needs_sidecar(const std::filesystem::path& path) {
    const auto type = asset_type_from_extension(path.extension().string());
    return type == AssetType::Scene || type == AssetType::Font || type == AssetType::CSharpScript ||
        (type == AssetType::Texture && path.extension() != ".texture" && path.extension() != ".ntexture");
}
bool source_asset_candidate(const std::filesystem::path& path) {
    const auto type = asset_type_from_extension(path.extension().string());
    const auto extension=path.extension();
    return source_asset_needs_sidecar(path) ||
        (type==AssetType::Material && (extension==".mat" || extension==".nmat" || extension==".nmaterial")) ||
        type == AssetType::Prefab || type == AssetType::InputAction;
}
bool read_source_asset_entry(const std::filesystem::path& path, const std::filesystem::path& root,
    std::string_view project, AssetRegistryEntry& entry, std::string* error, bool allow_metadata_creation, std::string_view recovered_uuid) {
    const auto type = asset_type_from_extension(path.extension().string());
    if (source_asset_needs_sidecar(path)) {
        auto meta = path; meta += ".meta"; std::error_code ec;
        if (!allow_metadata_creation && !std::filesystem::exists(meta, ec)) {
            if (error) *error = "Source metadata requires main-thread creation"; return false;
        }
        const auto label=type==AssetType::Texture?"Texture":type==AssetType::Scene?"Scene":type==AssetType::Font?"Font":"CSharpScript";
        return read_sidecar_source_entry(path,root,type,label,entry,error,allow_metadata_creation,recovered_uuid);
    }
    entry = {}; entry.type = type;
    if (type == AssetType::Material) {
        ::MaterialAsset material;
        if (!MaterialAssetSerializer::load(path, material, error)) return false;
        entry.handle = material.handle;
    } else if (type == AssetType::Prefab) {
        if (!read_prefab_asset_identity(path, entry.handle.uuid, error)) return false;
    } else if (type == AssetType::InputAction) {
        if (!read_input_action_asset_identity(path, project, entry.handle.uuid, error)) return false;
    } else { if (error) *error = "Unsupported source asset"; return false; }
    std::error_code ec;
    entry.relative_path = std::filesystem::relative(path, root, ec);
    if (!ec) entry.file_size = std::filesystem::file_size(path, ec);
    if (!ec) entry.last_write_time = std::filesystem::last_write_time(path, ec);
    if (ec) { if (error) *error = ec.message(); return false; }
    return entry.validate(error);
}

AssetRegistryScanResult scan_asset_registry(
    const std::filesystem::path& asset_root,
    std::string_view expected_project_uuid) {
    AssetRegistryScanResult result;
    std::error_code error;
    if (!std::filesystem::exists(asset_root, error)) {
        if (error) {
            result.issues.push_back({
                asset_root,
                "AssetRegistry.RootAccessFailed",
                error.message(),
            });
        }
        return result;
    }
    if (!std::filesystem::is_directory(asset_root, error) || error) {
        result.issues.push_back({
            asset_root,
            "AssetRegistry.RootNotDirectory",
            error ? error.message() : "Asset root is not a directory",
        });
        return result;
    }

    std::vector<std::filesystem::path> candidates;
    std::filesystem::recursive_directory_iterator iterator(
        asset_root,
        std::filesystem::directory_options::skip_permission_denied,
        error);
    const std::filesystem::recursive_directory_iterator end;
    while (!error && iterator != end) {
        const std::filesystem::directory_entry& entry = *iterator;
        std::error_code entry_error;
        if (entry.is_regular_file(entry_error)) {
            ++result.visited_file_count;
            const auto type=asset_type_from_extension(entry.path().extension().string());
            if (entry.path().extension() == MaterialAssetSerializer::kFileExtension ||
                entry.path().extension() == ".nmat" || entry.path().extension() == ".nmaterial" ||
                type == AssetType::Prefab ||
                type == AssetType::InputAction ||
                type == AssetType::Scene ||
                type == AssetType::CSharpScript ||
                type == AssetType::Font ||
                (type==AssetType::Texture && entry.path().extension()!=".texture" && entry.path().extension()!=".ntexture")) {
                candidates.push_back(entry.path());
            }
        } else if (entry_error) {
            result.issues.push_back({
                entry.path(),
                "AssetRegistry.EntryAccessFailed",
                entry_error.message(),
            });
        }
        iterator.increment(error);
    }
    if (error) {
        result.issues.push_back({
            asset_root,
            "AssetRegistry.ScanFailed",
            error.message(),
        });
    }

    std::sort(candidates.begin(), candidates.end(),
        [](const std::filesystem::path& left, const std::filesystem::path& right) {
            return left.generic_string() < right.generic_string();
        });
    result.candidate_asset_count = candidates.size();

    for (const std::filesystem::path& path : candidates) {
        if (asset_type_from_extension(path.extension().string()) == AssetType::Scene) {
            AssetRegistryEntry scene;
            std::string issue;
            const bool read = read_scene_source_entry(path, asset_root, scene, &issue);
            const auto registration = read
                ? result.registry.register_asset(std::move(scene), &issue)
                : AssetRegistrationResult::InvalidEntry;
            if (!read || registration != AssetRegistrationResult::Added)
                result.issues.push_back({path,
                    registration == AssetRegistrationResult::DuplicateUuid
                        ? "AssetRegistry.DuplicateUuid" : "AssetRegistry.InvalidSceneSource",
                    issue});
            else ++result.registered_asset_count;
            continue;
        }
        if (asset_type_from_extension(path.extension().string()) == AssetType::Font) {
            AssetRegistryEntry font;
            std::string issue;
            if (!read_font_source_entry(path, asset_root, font, &issue) ||
                result.registry.register_asset(std::move(font), &issue) !=
                    AssetRegistrationResult::Added)
                result.issues.push_back({path, "AssetRegistry.InvalidFontSource", issue});
            else ++result.registered_asset_count;
            continue;
        }
        if (asset_type_from_extension(path.extension().string()) ==
            AssetType::CSharpScript) {
            AssetRegistryEntry script;
            std::string issue;
            const bool read = read_csharp_script_source_entry(
                path, asset_root, script, &issue);
            const auto registration = read
                ? result.registry.register_asset(std::move(script), &issue)
                : AssetRegistrationResult::InvalidEntry;
            if (!read || registration != AssetRegistrationResult::Added) {
                result.issues.push_back({path,
                    registration == AssetRegistrationResult::DuplicateUuid
                        ? "AssetRegistry.DuplicateUuid"
                        : "AssetRegistry.InvalidCSharpScript",
                    issue});
            } else {
                ++result.registered_asset_count;
            }
            continue;
        }
        if(asset_type_from_extension(path.extension().string())==AssetType::Texture) {
            AssetRegistryEntry texture;std::string issue;
            if(!read_texture_source_entry(path,asset_root,texture,&issue) ||
               result.registry.register_asset(std::move(texture),&issue)!=AssetRegistrationResult::Added)
                result.issues.push_back({path,"AssetRegistry.InvalidTextureSource",issue});
            else ++result.registered_asset_count;
            continue;
        }
        if (path.extension() == ".prefab" || path.extension() == ".nprefab") {
            std::string uuid;
            std::string issue;
            if (!read_prefab_asset_identity(path, uuid, &issue)) {
                result.issues.push_back({path, "AssetRegistry.InvalidPrefab", issue});
                continue;
            }
            AssetRegistryEntry entry;
            entry.handle.uuid = std::move(uuid);
            entry.type = AssetType::Prefab;
            entry.relative_path = std::filesystem::relative(path, asset_root, error);
            if (!error) entry.file_size = std::filesystem::file_size(path, error);
            if (!error) entry.last_write_time = std::filesystem::last_write_time(path, error);
            if (error) {
                result.issues.push_back({path, "AssetRegistry.InvalidPrefab", error.message()});
                error.clear();
                continue;
            }
            if (result.registry.register_asset(std::move(entry), &issue) != AssetRegistrationResult::Added)
                result.issues.push_back({path, "AssetRegistry.InvalidPrefab", issue});
            else ++result.registered_asset_count;
            continue;
        }
        if (path.extension() == ".input" || path.extension() == ".ninput") {
            std::string uuid;
            std::string issue;
            if (!read_input_action_asset_identity(
                    path, expected_project_uuid, uuid, &issue)) {
                result.issues.push_back(
                    {path, "AssetRegistry.InvalidInputAction", issue});
                continue;
            }
            AssetRegistryEntry entry;
            entry.handle.uuid = std::move(uuid);
            entry.type = AssetType::InputAction;
            entry.relative_path =
                std::filesystem::relative(path, asset_root, error);
            if (!error)
                entry.file_size = std::filesystem::file_size(path, error);
            if (!error)
                entry.last_write_time =
                    std::filesystem::last_write_time(path, error);
            if (error) {
                result.issues.push_back(
                    {path, "AssetRegistry.InvalidInputAction", error.message()});
                error.clear();
                continue;
            }
            const auto registration =
                result.registry.register_asset(std::move(entry), &issue);
            if (registration != AssetRegistrationResult::Added) {
                result.issues.push_back({path,
                    registration == AssetRegistrationResult::DuplicateUuid
                        ? "AssetRegistry.DuplicateUuid"
                        : "AssetRegistry.InvalidInputAction",
                    issue});
            } else {
                ++result.registered_asset_count;
            }
            continue;
        }
        ::MaterialAsset material;
        std::string load_error;
        if (!MaterialAssetSerializer::load(path, material, &load_error)) {
            result.issues.push_back({
                path,
                load_error.find("uuid cannot be empty") != std::string::npos
                    ? "AssetRegistry.EmptyUuid"
                    : "AssetRegistry.InvalidMaterial",
                std::move(load_error),
            });
            continue;
        }

        AssetRegistryEntry registry_entry;
        registry_entry.handle = material.handle;
        registry_entry.type = AssetType::Material;
        registry_entry.relative_path = std::filesystem::relative(path, asset_root, error);
        if (error) {
            result.issues.push_back({
                path,
                "AssetRegistry.RelativePathFailed",
                error.message(),
            });
            error.clear();
            continue;
        }
        registry_entry.file_size = std::filesystem::file_size(path, error);
        if (error) {
            result.issues.push_back({
                path,
                "AssetRegistry.FileSizeFailed",
                error.message(),
            });
            error.clear();
            continue;
        }
        registry_entry.last_write_time = std::filesystem::last_write_time(path, error);
        if (error) {
            result.issues.push_back({
                path,
                "AssetRegistry.WriteTimeFailed",
                error.message(),
            });
            error.clear();
            continue;
        }

        std::string registration_error;
        const AssetRegistrationResult registration =
            result.registry.register_asset(std::move(registry_entry), &registration_error);
        if (registration != AssetRegistrationResult::Added) {
            result.issues.push_back({
                path,
                registration == AssetRegistrationResult::DuplicateUuid
                    ? "AssetRegistry.DuplicateUuid"
                    : registration == AssetRegistrationResult::ReservedUuid
                        ? "AssetRegistry.ReservedUuid"
                    : registration == AssetRegistrationResult::DuplicatePath
                        ? "AssetRegistry.DuplicatePath"
                        : "AssetRegistry.RegistrationFailed",
                std::move(registration_error),
            });
            continue;
        }
        ++result.registered_asset_count;
    }
    return result;
}

} // namespace sentwin::assets
