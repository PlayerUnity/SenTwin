#include "PrefabCreationService.h"

#include "PrefabAssetSerializer.h"
#include "../AssetUuid.h"
#include "../registry/AssetRegistryScanner.h"
#include "../../core/ProjectContext.h"
#include "../../scene/GameObject.h"
#include "../../scene/Scene.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cwctype>
#include <fstream>
#include <unordered_set>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#endif

namespace sentwin::assets {
namespace {

PrefabCreationResult fail(PrefabCreationStatus status, std::string user_error,
                          std::string diagnostic = {}) {
    PrefabCreationResult result;
    result.status = status;
    result.user_error = std::move(user_error);
    result.diagnostic = diagnostic.empty() ? result.user_error : std::move(diagnostic);
    return result;
}

std::string uppercase_ascii(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::toupper(ch));
    });
    return value;
}

bool reserved_windows_name(const std::string& value) {
    static const std::unordered_set<std::string> reserved{
        "CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4",
        "COM5", "COM6", "COM7", "COM8", "COM9", "LPT1", "LPT2",
        "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"};
    const std::size_t dot = value.find('.');
    return reserved.contains(uppercase_ascii(value.substr(0, dot)));
}

std::string safe_filename(std::string value) {
    constexpr std::string_view invalid = "<>:\"/\\|?*";
    for (char& ch : value) {
        const auto byte = static_cast<unsigned char>(ch);
        if (byte < 32 || invalid.find(ch) != std::string_view::npos) ch = '_';
    }
    while (!value.empty() && (value.back() == ' ' || value.back() == '.'))
        value.pop_back();
    if (value.empty() || value == "." || value == "..") value = "Prefab";
    if (reserved_windows_name(value)) value += '_';
    return value;
}

bool same_component(std::filesystem::path lhs, std::filesystem::path rhs) {
#ifdef _WIN32
    std::wstring left = lhs.native();
    std::wstring right = rhs.native();
    std::transform(left.begin(), left.end(), left.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(std::towlower(ch));
    });
    std::transform(right.begin(), right.end(), right.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(std::towlower(ch));
    });
    return left == right;
#else
    return lhs == rhs;
#endif
}

bool inside_root(const std::filesystem::path& root,
                 const std::filesystem::path& candidate) {
    std::error_code error;
    const auto normalized_root = std::filesystem::weakly_canonical(root, error);
    if (error) return false;
    const auto normalized_candidate = std::filesystem::weakly_canonical(candidate, error);
    if (error) return false;
    auto root_part = normalized_root.begin();
    auto candidate_part = normalized_candidate.begin();
    for (; root_part != normalized_root.end(); ++root_part, ++candidate_part) {
        if (candidate_part == normalized_candidate.end() ||
            !same_component(*root_part, *candidate_part)) return false;
    }
    return true;
}

std::filesystem::path editor_installation_root() {
#ifdef _WIN32
    std::array<wchar_t, 32768> buffer{};
    const DWORD length = GetModuleFileNameW(nullptr, buffer.data(),
        static_cast<DWORD>(buffer.size()));
    if (length == 0 || length >= buffer.size()) return {};
    return std::filesystem::path(std::wstring(buffer.data(), length)).parent_path();
#else
    std::error_code error;
    const auto executable = std::filesystem::read_symlink("/proc/self/exe", error);
    return error ? std::filesystem::path{} : executable.parent_path();
#endif
}

std::filesystem::path unique_path(std::filesystem::path requested) {
    std::error_code error;
    if (!std::filesystem::exists(requested, error)) return requested;
    const auto parent = requested.parent_path();
    const auto stem = requested.stem().native();
    const auto extension = requested.extension().native();
    for (std::uint64_t index = 1;; ++index) {
        auto candidate = parent / (stem + std::filesystem::path(" (" +
            std::to_string(index) + ")").native() + extension);
        if (!std::filesystem::exists(candidate, error)) return candidate;
    }
}

bool atomically_publish_new(const std::filesystem::path& temporary,
                            const std::filesystem::path& destination,
                            std::string& error) {
#ifdef _WIN32
    if (MoveFileExW(temporary.c_str(), destination.c_str(), MOVEFILE_WRITE_THROUGH))
        return true;
    error = "MoveFileExW failed with Windows error " + std::to_string(GetLastError());
    return false;
#else
    std::error_code code;
    if (std::filesystem::exists(destination, code)) {
        error = "Destination appeared before Prefab publication";
        return false;
    }
    std::filesystem::rename(temporary, destination, code);
    if (!code) return true;
    error = "Atomic rename failed: " + code.message();
    return false;
#endif
}

} // namespace

PrefabCreationResult PrefabCreationService::create(
    const sentwin::core::ProjectContext& project,
    const Scene& scene,
    const GameObjectId& root_id,
    const std::filesystem::path& requested_path,
    std::optional<AssetHandle> requested_uuid) {
    std::string project_error;
    if (!project.valid(&project_error))
        return fail(PrefabCreationStatus::InvalidProject,
            "当前项目无效，无法创建 Prefab。", project_error);
    const GameObject* root = scene.game_object(root_id);
    if (!root)
        return fail(PrefabCreationStatus::BuildFailed,
            "要保存为 Prefab 的对象不存在。", "Prefab root GameObject is missing");

    std::error_code code;
    const auto assets_root = std::filesystem::weakly_canonical(project.assets_root, code);
    if (code)
        return fail(PrefabCreationStatus::InvalidProject,
            "项目 Assets 目录不可用。", code.message());

    std::filesystem::path target;
    if (requested_path.empty()) {
        target = assets_root / std::filesystem::u8path(safe_filename(root->name()) + PrefabAssetSerializer::kFileExtension);
    } else {
        target = requested_path.is_absolute() ? requested_path : assets_root / requested_path;
        if (std::filesystem::is_directory(target, code))
            target /= std::filesystem::u8path(safe_filename(root->name()) + PrefabAssetSerializer::kFileExtension);
    }
    if (target.extension() != PrefabAssetSerializer::kFileExtension)
        return fail(PrefabCreationStatus::InvalidExtension,
            "Prefab 文件必须使用 .prefab 扩展名。", target.string());
    const auto installation_root = editor_installation_root();
    if (!installation_root.empty() && inside_root(installation_root, target))
        return fail(PrefabCreationStatus::InstallationRootRejected,
            "禁止将项目 Prefab 写入 Editor 安装目录。", target.string());
    if (!inside_root(assets_root, target))
        return fail(PrefabCreationStatus::OutsideAssetsRoot,
            "Prefab 只能保存在当前项目的 Assets 目录中。", target.string());

    std::filesystem::create_directories(target.parent_path(), code);
    if (code)
        return fail(PrefabCreationStatus::TemporaryWriteFailed,
            "无法创建 Prefab 目标目录。", code.message());
    const auto permissions = std::filesystem::status(target.parent_path(), code).permissions();
    if (!code && (permissions & (std::filesystem::perms::owner_write |
            std::filesystem::perms::group_write | std::filesystem::perms::others_write)) ==
            std::filesystem::perms::none)
        return fail(PrefabCreationStatus::DirectoryNotWritable,
            "Prefab 目标目录为只读。", target.parent_path().string());

    target = unique_path(std::filesystem::weakly_canonical(target, code));
    if (code)
        return fail(PrefabCreationStatus::InvalidTarget,
            "Prefab 目标路径无效。", code.message());

    const auto registry_scan = scan_asset_registry(assets_root);
    AssetHandle asset_uuid = requested_uuid.value_or(AssetHandle{});
    if (asset_uuid.valid() && registry_scan.registry.contains_uuid(asset_uuid.uuid))
        return fail(PrefabCreationStatus::AssetUuidConflict,
            "指定的 Prefab UUID 已属于现有资产。", asset_uuid.uuid);
    if (!asset_uuid.valid()) {
        do { asset_uuid.uuid = generate_asset_uuid(); }
        while (registry_scan.registry.contains_uuid(asset_uuid.uuid));
    }

    auto built = sentwin::scene::PrefabDataBuilder::build(
        scene, root_id, asset_uuid);
    if (!built.success())
        return fail(PrefabCreationStatus::BuildFailed,
            "无法从所选对象创建 Prefab 数据。", built.diagnostic);

    std::string bytes;
    std::string serializer_error;
    if (!PrefabAssetSerializer::serialize_to_utf8(*built.data, bytes, &serializer_error))
        return fail(PrefabCreationStatus::SerializationFailed,
            "Prefab 数据序列化失败。", serializer_error);

    const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto temporary = target.parent_path() /
        (target.stem().native() + std::filesystem::path(".creating." +
            std::to_string(nonce) + PrefabAssetSerializer::kFileExtension).native());
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() { if (!path.empty()) { std::error_code ignored; std::filesystem::remove(path, ignored); } }
    } cleanup{temporary};
    {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        if (!output)
            return fail(PrefabCreationStatus::TemporaryWriteFailed,
                "无法创建 Prefab 临时文件。", temporary.string());
        output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        output.flush();
        if (!output)
            return fail(PrefabCreationStatus::TemporaryWriteFailed,
                "写入 Prefab 临时文件失败。", temporary.string());
    }

    sentwin::scene::PrefabData verified;
    if (!PrefabAssetSerializer::load(temporary, verified, &serializer_error) ||
        verified.asset_uuid != asset_uuid)
        return fail(PrefabCreationStatus::VerificationFailed,
            "Prefab 临时文件验证失败。", serializer_error);

    std::string publish_error;
    if (!atomically_publish_new(temporary, target, publish_error))
        return fail(PrefabCreationStatus::PublishFailed,
            "无法发布 Prefab 文件。", publish_error);
    cleanup.path.clear();

    PrefabCreationResult result;
    result.status = PrefabCreationStatus::Success;
    result.prefab_asset_uuid = asset_uuid;
    result.final_path = target;
    result.prefab_data = std::move(*built.data);
    result.game_object_to_prefab_node = std::move(built.game_object_to_prefab_node);
    return result;
}

} // namespace sentwin::assets
