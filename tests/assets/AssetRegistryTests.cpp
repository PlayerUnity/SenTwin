#include "../../src/assets/registry/AssetRegistry.h"
#include "../../src/assets/registry/AssetRegistryScanner.h"
#include "../../src/assets/registry/AssetRegistryDiff.h"
#include "../../src/assets/registry/ArtifactRegistryScanner.h"
#include "../../src/assets/artifact/ArtifactHeader.h"
#include "../../src/assets/MaterialAssetSerializer.h"

#include <fstream>
#include <nlohmann/json.hpp>
#include <iostream>
#include <type_traits>
#include <vector>

namespace {

using namespace sentwin::assets;

bool require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << message << '\n';
        return false;
    }
    return true;
}

AssetRegistryEntry material_entry(
    std::string uuid,
    std::filesystem::path path,
    uint64_t file_size = 100) {
    AssetRegistryEntry entry;
    entry.handle.uuid = std::move(uuid);
    entry.type = AssetType::Material;
    entry.relative_path = std::move(path);
    entry.file_size = file_size;
    return entry;
}

template <typename Integer>
void append_little_endian(std::vector<uint8_t>& bytes, Integer value) {
    static_assert(std::is_unsigned_v<Integer>);
    for (size_t index = 0; index < sizeof(Integer); ++index) {
        bytes.push_back(static_cast<uint8_t>(value >> (index * 8)));
    }
}

void append_string(std::vector<uint8_t>& bytes, const std::string& value) {
    append_little_endian(bytes, static_cast<uint32_t>(value.size()));
    bytes.insert(bytes.end(), value.begin(), value.end());
}

bool write_test_artifact(
    const std::filesystem::path& path,
    AssetType type,
    const std::string& uuid,
    const std::string& name) {
    std::vector<uint8_t> metadata;
    append_string(metadata, uuid);
    append_string(metadata, name);

    std::vector<uint8_t> bytes;
    bytes.insert(bytes.end(), kArtifactMagic.begin(), kArtifactMagic.end());
    append_little_endian(bytes, kArtifactEndianMarker);
    append_little_endian(bytes, kArtifactHeaderVersion);
    append_little_endian(bytes, artifact_asset_type_code(type));
    append_little_endian(bytes, uint32_t{1});
    append_little_endian(bytes, uint32_t{0});
    append_little_endian(bytes, kArtifactHeaderSizeV1);
    append_little_endian(bytes,
        static_cast<uint64_t>(kArtifactHeaderSizeV1 + metadata.size()));
    append_little_endian(bytes, static_cast<uint64_t>(kArtifactHeaderSizeV1));
    append_little_endian(bytes, static_cast<uint64_t>(metadata.size()));
    append_little_endian(bytes,
        static_cast<uint64_t>(kArtifactHeaderSizeV1 + metadata.size()));
    append_little_endian(bytes, uint32_t{0});
    append_little_endian(bytes, uint32_t{0});
    bytes.insert(bytes.end(), 32, uint8_t{0});
    if (bytes.size() != kArtifactHeaderSizeV1) return false;
    bytes.insert(bytes.end(), metadata.begin(), metadata.end());

    std::filesystem::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()),
        static_cast<std::streamsize>(bytes.size()));
    return file.good();
}

} // namespace

int main() {
    AssetRegistry registry;
    std::string error;
    bool passed = true;

    passed &= require(
        registry.register_asset(material_entry("uuid-red", "materials/Red.mat"), &error) ==
            AssetRegistrationResult::Added,
        "Valid material was not added");
    passed &= require(registry.size() == 1, "Registry size is incorrect after add");
    passed &= require(registry.find_by_uuid("uuid-red") != nullptr,
        "UUID lookup failed");
    passed &= require(registry.find_by_path("materials/Red.mat") != nullptr,
        "Path lookup failed");
    const auto red_path = registry.relative_path_for_uuid("uuid-red");
    passed &= require(red_path.has_value() &&
        red_path->generic_string() == "materials/Red.mat",
        "UUID to relative path index failed");
    const auto red_uuid = registry.uuid_for_relative_path("materials/./Red.mat");
    passed &= require(red_uuid.has_value() && *red_uuid == "uuid-red",
        "Normalized relative path to UUID index failed");
    passed &= require(!registry.relative_path_for_uuid("missing-uuid").has_value(),
        "Missing UUID must not resolve to a path");
    passed &= require(!registry.uuid_for_relative_path("materials/Missing.mat").has_value(),
        "Missing path must not resolve to a UUID");
#ifdef _WIN32
    passed &= require(registry.find_by_path("MATERIALS/red.MAT") != nullptr,
        "Windows path lookup must be case-insensitive");
#endif

    passed &= require(
        registry.register_asset(material_entry("uuid-red", "materials/Red.mat"), &error) ==
            AssetRegistrationResult::Unchanged,
        "Identical registration must be unchanged");
    passed &= require(
        registry.register_asset(material_entry("uuid-red", "materials/Red.mat", 200), &error) ==
            AssetRegistrationResult::Updated,
        "Metadata change must update an existing entry");

    passed &= require(
        registry.register_asset(material_entry("uuid-red", "materials/Moved.mat"), &error) ==
            AssetRegistrationResult::DuplicateUuid,
        "Duplicate UUID at another path was not rejected");
    passed &= require(
        registry.register_asset(material_entry("uuid-blue", "materials/Red.mat"), &error) ==
            AssetRegistrationResult::DuplicatePath,
        "Duplicate path with another UUID was not rejected");
    passed &= require(
        registry.register_asset(material_entry("uuid-escape", "../Outside.mat"), &error) ==
            AssetRegistrationResult::InvalidEntry,
        "Escaping relative path was not rejected");
    passed &= require(
        registry.register_asset(material_entry("uuid-wrong", "materials/Wrong.mesh"), &error) ==
            AssetRegistrationResult::InvalidEntry,
        "Type/extension mismatch was not rejected");
    passed &= require(
        registry.register_asset(material_entry("", "materials/Empty.mat"), &error) ==
            AssetRegistrationResult::InvalidEntry,
        "Empty UUID was not rejected");
    passed &= require(
        registry.register_asset(material_entry("material:default", "materials/Default.mat"), &error) ==
            AssetRegistrationResult::ReservedUuid,
        "Built-in default Material UUID was not rejected");
    passed &= require(
        registry.register_asset(material_entry("mesh:primitive:cube", "materials/Cube.mat"), &error) ==
            AssetRegistrationResult::ReservedUuid,
        "Built-in Primitive Mesh UUID namespace was not rejected");

    passed &= require(registry.remove_by_path("materials/Red.mat"),
        "Remove by path failed");
    passed &= require(registry.empty(), "Registry is not empty after remove");
    passed &= require(!registry.relative_path_for_uuid("uuid-red").has_value() &&
        !registry.uuid_for_relative_path("materials/Red.mat").has_value(),
        "Removing an asset did not clear both indexes");

    AssetRegistry mutation_registry;
    const auto movable =
        material_entry("uuid-move", "materials/Before.mat");
    passed &= require(
        mutation_registry.apply_created(movable, &error) ==
            AssetRegistrationResult::Added,
        "apply_created did not add an Asset");
    auto moved_entry = movable;
    moved_entry.relative_path = "archive/After.mat";
    passed &= require(
        mutation_registry.apply_moved(moved_entry, &error) ==
            AssetRegistrationResult::Updated &&
        mutation_registry.find_by_path("materials/Before.mat") == nullptr &&
        mutation_registry.find_by_path("archive/After.mat") != nullptr &&
        mutation_registry.validate_indices(&error),
        "apply_moved did not atomically update both indexes");
    mutation_registry.apply_created(
        material_entry("uuid-owner", "materials/Occupied.mat"));
    auto conflicting_move = moved_entry;
    conflicting_move.relative_path = "materials/Occupied.mat";
    passed &= require(
        mutation_registry.apply_moved(conflicting_move, &error) ==
            AssetRegistrationResult::DuplicatePath &&
        mutation_registry.find_by_path("archive/After.mat") != nullptr &&
        mutation_registry.validate_indices(&error),
        "Rejected move corrupted the UUID/path indexes");
    passed &= require(
        mutation_registry.mark_missing("uuid-move") &&
        mutation_registry.find_by_uuid("uuid-move")->missing &&
        mutation_registry.find_by_path("archive/After.mat")->missing,
        "mark_missing did not preserve one shared indexed entry");
    passed &= require(
        mutation_registry.remove_uuid("uuid-move") &&
        !mutation_registry.contains_path("archive/After.mat") &&
        mutation_registry.remove_path("materials/Occupied.mat") &&
        mutation_registry.empty() &&
        mutation_registry.validate_indices(&error),
        "Incremental removal left a UUID or path index dangling");

    AssetRegistry previous_registry;
    AssetRegistry current_registry;
    AssetRegistryEntry unchanged = material_entry("uuid-unchanged", "materials/Unchanged.mat");
    AssetRegistryEntry modified = material_entry("uuid-modified", "materials/Modified.mat", 100);
    AssetRegistryEntry moved = material_entry("uuid-moved", "materials/Old.mat", 100);
    AssetRegistryEntry removed = material_entry("uuid-removed", "materials/Removed.mat");
    previous_registry.register_asset(unchanged);
    previous_registry.register_asset(modified);
    previous_registry.register_asset(moved);
    previous_registry.register_asset(removed);

    current_registry.register_asset(unchanged);
    modified.file_size = 200;
    current_registry.register_asset(modified);
    moved.relative_path = "materials/New.mat";
    moved.file_size = 150;
    current_registry.register_asset(moved);
    current_registry.register_asset(material_entry("uuid-added", "materials/Added.mat"));

    const std::vector<AssetRegistryChange> changes =
        diff_asset_registries(previous_registry, current_registry);
    passed &= require(changes.size() == 4,
        "Registry diff did not return Added, Modified, Moved and Removed changes");
    bool found_added = false;
    bool found_modified = false;
    bool found_moved = false;
    bool found_removed = false;
    for (const AssetRegistryChange& change : changes) {
        found_added |= change.type == AssetRegistryChangeType::Added &&
            change.uuid() == "uuid-added";
        found_modified |= change.type == AssetRegistryChangeType::Modified &&
            change.uuid() == "uuid-modified" && change.content_modified;
        found_moved |= change.type == AssetRegistryChangeType::Moved &&
            change.uuid() == "uuid-moved" && change.content_modified &&
            change.previous && change.current &&
            change.previous->relative_path == "materials/Old.mat" &&
            change.current->relative_path == "materials/New.mat";
        found_removed |= change.type == AssetRegistryChangeType::Removed &&
            change.uuid() == "uuid-removed";
    }
    passed &= require(found_added, "Registry diff did not identify Added asset");
    passed &= require(found_modified, "Registry diff did not identify Modified asset");
    passed &= require(found_moved, "Registry diff did not identify Moved asset");
    passed &= require(found_removed, "Registry diff did not identify Removed asset");

    const std::filesystem::path scan_root =
        std::filesystem::temp_directory_path() / "sentwin_asset_registry_scan_test";
    std::error_code filesystem_error;
    std::filesystem::remove_all(scan_root, filesystem_error);
    std::filesystem::create_directories(scan_root / "nested/materials", filesystem_error);
    passed &= require(!filesystem_error, "Cannot create Registry scan test directory");

    ::MaterialAsset first_material;
    first_material.handle.uuid = "scan-uuid-red";
    first_material.name = "Red";
    std::string save_error;
    passed &= require(MaterialAssetSerializer::save(
        first_material, scan_root / "Red.mat", &save_error),
        "Cannot save root Material test asset");
    auto material_document = nlohmann::json::parse(std::ifstream(scan_root / "Red.mat"));
    passed &= require(material_document.value("asset_type", std::string{}) == "Material",
        "New Material files must use a neutral asset_type");
    material_document["asset_type"] = "\x4e\x65\x78\x75\x73.Material";
    const auto legacy_material_path = scan_root / "Legacy.nmat";
    { std::ofstream output(legacy_material_path); output << material_document.dump(); }
    ::MaterialAsset legacy_material;
    passed &= require(MaterialAssetSerializer::load(legacy_material_path,
            legacy_material, &save_error) && legacy_material.handle.uuid == first_material.handle.uuid,
        "Legacy Material envelopes must retain their UUID when read");
    std::filesystem::remove(legacy_material_path, filesystem_error);
    passed &= require(asset_type_from_extension(".prefab") == AssetType::Prefab &&
        asset_type_from_extension(".input") == AssetType::InputAction,
        "Canonical asset extensions must resolve to the correct types");

    ::MaterialAsset nested_material;
    nested_material.handle.uuid = "scan-uuid-blue";
    nested_material.name = "Blue";
    passed &= require(MaterialAssetSerializer::save(
        nested_material, scan_root / "nested/materials/Blue.mat", &save_error),
        "Cannot save nested Material test asset");

    ::MaterialAsset duplicate_material;
    duplicate_material.handle.uuid = first_material.handle.uuid;
    duplicate_material.name = "Duplicate Red";
    passed &= require(MaterialAssetSerializer::save(
        duplicate_material, scan_root / "nested/Duplicate.mat", &save_error),
        "Cannot save duplicate UUID test asset");

    ::MaterialAsset reserved_material;
    reserved_material.handle.uuid = "material:default";
    reserved_material.name = "Invalid Default";
    passed &= require(MaterialAssetSerializer::save(
        reserved_material, scan_root / "nested/Reserved.mat", &save_error),
        "Cannot save reserved UUID test asset");
    {
        std::ofstream empty_uuid_file(scan_root / "nested/EmptyUuid.nmat");
        empty_uuid_file << R"({
            "asset_type": "SenTwin.Material",
            "format_version": 1,
            "uuid": "",
            "name": "Empty UUID",
            "material": {
                "base_color": [1.0, 1.0, 1.0],
                "roughness": 0.5,
                "metallic": 0.0,
                "texture_slot": ""
            }
        })";
    }

    const AssetRegistryScanResult scan = scan_asset_registry(scan_root);
    passed &= require(scan.registered_asset_count == 2,
        "Recursive Registry scan did not register both Material assets");
    bool found_duplicate_issue = false;
    bool found_reserved_issue = false;
    bool found_empty_issue = false;
    for (const AssetRegistryScanIssue& issue : scan.issues) {
        found_duplicate_issue |= issue.code == "AssetRegistry.DuplicateUuid";
        found_reserved_issue |= issue.code == "AssetRegistry.ReservedUuid";
        found_empty_issue |= issue.code == "AssetRegistry.EmptyUuid";
    }
    passed &= require(found_duplicate_issue,
        "Recursive Registry scan did not report a duplicate UUID");
    passed &= require(found_reserved_issue,
        "Recursive Registry scan did not report a reserved UUID");
    passed &= require(found_empty_issue,
        "Recursive Registry scan did not report an empty UUID");
    passed &= require(scan.registry.find_by_uuid("scan-uuid-red") != nullptr,
        "Root Material UUID is absent after scan");
    const AssetRegistryEntry* nested = scan.registry.find_by_uuid("scan-uuid-blue");
    passed &= require(nested != nullptr, "Nested Material UUID is absent after scan");
    if (nested) {
        passed &= require(
            nested->relative_path.generic_string() == "nested/materials/Blue.mat",
            "Nested Material path is not relative to asset root");
    }
    const auto scanned_path = scan.registry.relative_path_for_uuid("scan-uuid-blue");
    passed &= require(scanned_path.has_value() &&
        scanned_path->generic_string() == "nested/materials/Blue.mat",
        "Scanned UUID did not resolve through the path index");
    const auto scanned_uuid =
        scan.registry.uuid_for_relative_path("nested/materials/Blue.mat");
    passed &= require(scanned_uuid.has_value() && *scanned_uuid == "scan-uuid-blue",
        "Scanned path did not resolve through the UUID index");

    const std::filesystem::path moved_material_path =
        scan_root / "nested/materials/RenamedBlue.mat";
    std::filesystem::rename(
        scan_root / "nested/materials/Blue.mat",
        moved_material_path,
        filesystem_error);
    passed &= require(!filesystem_error, "Cannot rename Material test asset");
    const AssetRegistryScanResult renamed_scan = scan_asset_registry(scan_root);
    const auto uuid_after_rename =
        renamed_scan.registry.uuid_for_relative_path("nested/materials/RenamedBlue.mat");
    passed &= require(uuid_after_rename.has_value() && *uuid_after_rename == "scan-uuid-blue",
        "Material UUID changed after its file was renamed");
    const std::vector<AssetRegistryChange> rename_changes =
        diff_asset_registries(scan.registry, renamed_scan.registry);
    bool rename_reported_as_move = false;
    for (const AssetRegistryChange& change : rename_changes) {
        rename_reported_as_move |=
            change.type == AssetRegistryChangeType::Moved &&
            change.uuid() == "scan-uuid-blue" &&
            change.previous && change.current &&
            change.previous->relative_path.generic_string() ==
                "nested/materials/Blue.mat" &&
            change.current->relative_path.generic_string() ==
                "nested/materials/RenamedBlue.mat";
    }
    passed &= require(rename_reported_as_move,
        "Material rename was not reported as a Moved Registry entry");
    {
        std::ofstream image(scan_root/"CC.jpg",std::ios::binary);image<<"Scanner must not decode pixels";
    }
    const auto texture_scan=scan_asset_registry(scan_root);
    const auto texture_uuid=texture_scan.registry.uuid_for_relative_path("CC.jpg");
    passed &= require(texture_uuid && texture_scan.registry.find_by_uuid(*texture_uuid)->type==AssetType::Texture,
        "Source CC.jpg was not registered with a real Texture UUID");
    passed &= require(std::filesystem::exists(scan_root/"CC.jpg.meta"),"Texture UUID metadata was not persisted");
    const auto texture_reload=scan_asset_registry(scan_root);
    passed &= require(texture_reload.registry.uuid_for_relative_path("CC.jpg")==texture_uuid,
        "Texture UUID changed on project reload");
    std::filesystem::rename(scan_root/"CC.jpg",scan_root/"Renamed.jpg",filesystem_error);
    std::filesystem::rename(scan_root/"CC.jpg.meta",scan_root/"Renamed.jpg.meta",filesystem_error);
    passed &= require(scan_asset_registry(scan_root).registry.uuid_for_relative_path("Renamed.jpg")==texture_uuid,
        "Texture UUID changed after a source/metadata move");
    {std::ofstream corrupt(scan_root/"Renamed.jpg.meta");corrupt<<"corrupt";}
    const auto invalid_texture=scan_asset_registry(scan_root);
    passed &= require(!invalid_texture.registry.contains_path("Renamed.jpg") && invalid_texture.has_issues(),
        "Corrupt Texture metadata was silently assigned a new UUID");
    passed &= require(asset_type_from_extension(".JPG")==AssetType::Texture && asset_type_from_extension(".png")==AssetType::Texture,
        "Source Texture extension recognition is incomplete");

    const std::filesystem::path script_path =
        scan_root / std::filesystem::path(L"玩家行为.cs");
    {
        std::ofstream script(script_path, std::ios::binary);
        script << "public sealed class PlayerBehavior {}";
    }
    const auto script_scan = scan_asset_registry(scan_root);
    const auto script_uuid = script_scan.registry.uuid_for_relative_path(
        std::filesystem::path(L"玩家行为.cs"));
    passed &= require(script_uuid.has_value() &&
        script_scan.registry.find_by_uuid(*script_uuid)->type ==
            AssetType::CSharpScript,
        "UTF-8 C# source was not registered as CSharpScript");
    passed &= require(std::filesystem::exists(script_path.string() + ".meta"),
        "C# Script UUID metadata was not persisted");
    const auto script_reload = scan_asset_registry(scan_root);
    passed &= require(script_reload.registry.uuid_for_relative_path(
            std::filesystem::path(L"玩家行为.cs")) == script_uuid,
        "C# Script UUID changed on project reload");

    const std::filesystem::path renamed_script =
        scan_root / std::filesystem::path(L"移动后脚本.cs");
    const std::filesystem::path script_meta = script_path.string() + ".meta";
    const std::filesystem::path renamed_meta = renamed_script.string() + ".meta";
    std::filesystem::rename(script_path, renamed_script, filesystem_error);
    passed &= require(!filesystem_error, "Cannot rename UTF-8 C# Script source");
    std::filesystem::rename(script_meta, renamed_meta, filesystem_error);
    passed &= require(!filesystem_error, "Cannot move C# Script metadata");
    const auto moved_script_scan = scan_asset_registry(scan_root);
    passed &= require(moved_script_scan.registry.uuid_for_relative_path(
            std::filesystem::path(L"移动后脚本.cs")) == script_uuid,
        "C# Script UUID changed after move/rename");

    const std::filesystem::path duplicate_script = scan_root / "Duplicate.cs";
    {
        std::ofstream script(duplicate_script, std::ios::binary);
        script << "public sealed class DuplicateBehavior {}";
    }
    std::filesystem::copy_file(renamed_meta,
        duplicate_script.string() + ".meta",
        std::filesystem::copy_options::overwrite_existing, filesystem_error);
    passed &= require(!filesystem_error,
        "Cannot prepare duplicate C# Script UUID metadata");
    const auto duplicate_script_scan = scan_asset_registry(scan_root);
    passed &= require(std::any_of(duplicate_script_scan.issues.begin(),
            duplicate_script_scan.issues.end(), [](const auto& issue) {
                return issue.code == "AssetRegistry.DuplicateUuid";
            }),
        "Duplicate C# Script UUID was not rejected");

    std::filesystem::remove(renamed_script, filesystem_error);
    std::filesystem::remove(duplicate_script, filesystem_error);
    std::filesystem::remove(duplicate_script.string() + ".meta", filesystem_error);
    const auto deleted_script_scan = scan_asset_registry(scan_root);
    passed &= require(!deleted_script_scan.registry.contains_uuid(*script_uuid),
        "Deleted C# Script remained in the Asset Registry");
    passed &= require(asset_type_from_extension(".cs") == AssetType::CSharpScript &&
        asset_type_from_extension(".CS") == AssetType::CSharpScript,
        "C# Script extension recognition is incomplete");
    const auto font_path = scan_root / std::filesystem::path(L"字体.otf");
    { std::ofstream font(font_path, std::ios::binary); font << "test-font-metadata"; }
    AssetRegistryEntry font_entry;
    std::string font_issue;
    passed &= require(read_font_source_entry(font_path, scan_root,
        font_entry, &font_issue) && font_entry.type == AssetType::Font &&
        !font_entry.handle.uuid.empty(), "Font source UUID registration failed");
    const auto font_uuid = font_entry.handle.uuid;
    const auto moved_font = scan_root / "MovedFont.otf";
    std::filesystem::rename(font_path, moved_font, filesystem_error);
    std::filesystem::rename(font_path.string() + ".meta",
        moved_font.string() + ".meta", filesystem_error);
    AssetRegistryEntry moved_font_entry;
    passed &= require(read_font_source_entry(moved_font, scan_root,
        moved_font_entry, &font_issue) &&
        moved_font_entry.handle.uuid == font_uuid &&
        scan_asset_registry(scan_root).registry.relative_path_for_uuid(font_uuid) ==
            std::optional<std::filesystem::path>{"MovedFont.otf"},
        "Moving a Font source changed its UUID or Registry path");
    passed &= require(asset_type_from_extension(".ttf") == AssetType::Font &&
        asset_type_from_extension(".OTF") == AssetType::Font,
        "Font source extension recognition is incomplete");
    std::filesystem::remove_all(scan_root, filesystem_error);

    const std::filesystem::path artifact_root =
        std::filesystem::temp_directory_path() / "sentwin_artifact_registry_scan_test";
    std::filesystem::remove_all(artifact_root, filesystem_error);
    passed &= require(write_test_artifact(
        artifact_root / "models/Test.model", AssetType::Model,
        "artifact-model", "Test Model"), "Cannot write .model test Artifact");
    passed &= require(write_test_artifact(
        artifact_root / "meshes/Test.mesh", AssetType::Mesh,
        "artifact-mesh", "Test Mesh"), "Cannot write .mesh test Artifact");
    passed &= require(write_test_artifact(
        artifact_root / "materials/Test.material", AssetType::Material,
        "artifact-material", "Test Material"), "Cannot write .material test Artifact");
    passed &= require(write_test_artifact(
        artifact_root / "textures/Test.texture", AssetType::Texture,
        "artifact-texture", "Test Texture"), "Cannot write .texture test Artifact");

    const AssetRegistryScanResult artifact_scan =
        scan_artifact_registry(artifact_root);
    if (artifact_scan.registered_asset_count != 4) {
        for (const AssetRegistryScanIssue& issue : artifact_scan.issues) {
            std::cerr << issue.code << ": " << issue.message << '\n';
        }
    }
    passed &= require(artifact_scan.registered_asset_count == 4,
        "Artifact Registry did not scan all runtime Artifact types");
    passed &= require(
        artifact_scan.registry.uuid_for_relative_path("models/Test.model") ==
            std::optional<std::string>{"artifact-model"},
        ".model Artifact path index failed");
    passed &= require(
        artifact_scan.registry.relative_path_for_uuid("artifact-mesh") ==
            std::optional<std::filesystem::path>{"meshes/Test.mesh"},
        ".mesh Artifact UUID index failed");
    passed &= require(
        artifact_scan.registry.contains_uuid("artifact-material") &&
        artifact_scan.registry.contains_uuid("artifact-texture"),
        "Material or Texture Artifact is absent from Registry");
    std::filesystem::remove_all(artifact_root, filesystem_error);
    return passed ? 0 : 1;
}
