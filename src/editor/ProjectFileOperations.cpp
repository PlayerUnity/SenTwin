#include "ProjectFileOperations.h"
#include "ProjectFolderOperations.h"
#include "../assets/artifact/PersistentArtifactRegistry.h"
#include "../core/Utf8Path.h"
#include <chrono>
#include <fstream>
#include <stdexcept>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

namespace sentwin::editor {
namespace fs = std::filesystem;
namespace {
bool reparse(const fs::path& path) {
#ifdef _WIN32
    const auto attributes = GetFileAttributesW(path.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return true;
#endif
    std::error_code ec;
    return fs::is_symlink(fs::symlink_status(path, ec));
}
bool writable(const fs::path& path) {
    std::error_code ec;
    const auto permissions = fs::status(path, ec).permissions();
    return !ec && (permissions & (fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write)) != fs::perms::none;
}
fs::path sidecar(fs::path path) { path += ".meta"; return path; }
}

bool project_asset_descendant(const fs::path& root, const fs::path& path) {
    if (!root.is_absolute() || !path.is_absolute()) return false;
    std::error_code ec;
    const auto base = fs::weakly_canonical(root, ec);
    if (ec) return false;
    const auto target = fs::weakly_canonical(path, ec);
    if (ec) return false;
    const auto relative = target.lexically_relative(base);
    return !relative.empty() && relative != "." && !relative.is_absolute() && *relative.begin() != "..";
}

ProjectFileOperationResult perform_project_file_operation(const ProjectFileOperationRequest& q) {
    ProjectFileOperationResult r;
    r.source = q.source; r.destination = q.destination; r.operation = q.operation;
    bool moved = false, sidecar_moved = false;
    fs::path destination;
    std::vector<std::pair<fs::path, fs::path>> retired_artifacts;
    struct EmptyBucketCleanup {
        fs::path path;
        ~EmptyBucketCleanup() { if (!path.empty()) { std::error_code ec; fs::remove(path, ec); } }
    } bucket_cleanup;
    const auto cancelled = [&] { return q.cancelled && q.cancelled->load(); };
    try {
        if (q.project.runtime_read_only || !project_asset_descendant(q.project.project_root, q.project.assets_root) ||
            !project_asset_descendant(q.project.project_root, q.project.library_root) ||
            project_asset_descendant(q.project.assets_root, q.project.library_root) ||
            !project_asset_descendant(q.project.assets_root, q.source) || reparse(q.source) ||
            q.source.extension() == ".meta" || !fs::exists(q.source))
            throw std::runtime_error("只允许操作当前项目 Assets 内的真实文件/文件夹；根目录和链接不可修改。");
        for (auto parent = q.source.parent_path(); parent != q.project.assets_root && !parent.empty(); parent = parent.parent_path()) {
            if (reparse(parent)) throw std::runtime_error("路径包含链接目录，操作已拒绝。");
            if (parent == parent.parent_path()) break;
        }
        r.directory = fs::is_directory(q.source);
        if (!writable(q.source) || !writable(q.source.parent_path()))
            throw std::runtime_error("目标或父目录为只读。");
        if (r.directory) {
            for (const auto& entry : fs::recursive_directory_iterator(q.source)) {
                if (cancelled()) { r.cancelled = true; return r; }
                if (reparse(entry.path()) || !project_asset_descendant(q.project.assets_root, entry.path()))
                    throw std::runtime_error("文件夹包含链接或越界路径，操作已拒绝。");
                if (!writable(entry.path())) throw std::runtime_error("文件夹包含只读项目，操作已拒绝。");
                if (entry.is_regular_file() && entry.path().extension() != ".meta") r.files.push_back(entry.path());
            }
        } else r.files.push_back(q.source);
        std::sort(r.files.begin(), r.files.end());
        for (const auto& file : r.files) {
            auto extension = file.extension().string();
            std::transform(extension.begin(), extension.end(), extension.begin(),
                [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (extension != ".fbx" && extension != ".obj" && extension != ".gltf" && extension != ".glb") continue;
            if (!fs::exists(sidecar(file))) continue;
            auto temporary = sidecar(file); temporary += ".tmp";
            if (fs::exists(temporary)) throw std::runtime_error("Model metadata temporary file already exists; operation refused.");
            assets::ModelSourceMeta meta;
            std::string error;
            if (!assets::load_model_source_meta(sidecar(file), meta, &error)) throw std::runtime_error(error);
            r.models.emplace_back(file, std::move(meta));
        }
        if (q.operation == ProjectFileOperation::Move) {
            destination = q.destination;
            if (!project_asset_descendant(q.project.assets_root, destination) ||
                !valid_project_folder_name(core::path_to_utf8(destination.filename())) ||
                !fs::is_directory(destination.parent_path()) || !writable(destination.parent_path()) ||
                (r.directory && project_asset_descendant(q.source, destination)) ||
                destination == q.source || fs::exists(destination) || fs::exists(sidecar(destination)))
                throw std::runtime_error("目标无效、只读、已存在或位于源文件夹内部；不会覆盖已有文件。");
        } else {
            // Quarantine is outside Assets and inside this project. Never recursively
            // erase user data; a completed removal has an explicit recovery location.
            if (!project_asset_descendant(q.project.project_root, q.project.library_root) ||
                project_asset_descendant(q.project.assets_root, q.project.library_root))
                throw std::runtime_error("项目恢复目录无效。");
            const auto bucket = q.project.library_root / "DeletedAssets" /
                std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
            if (!project_asset_descendant(q.project.library_root, bucket))
                throw std::runtime_error("项目恢复目录越界。");
            if (cancelled()) { r.cancelled = true; return r; }
            if (!fs::create_directories(bucket)) throw std::runtime_error("无法建立唯一恢复目录。");
            bucket_cleanup.path = bucket;
            destination = bucket / q.source.filename();
            r.recovery_path = destination;
        }
        assets::PersistentArtifactRegistry registry;
        const bool registry_present = fs::exists(q.project.artifact_registry_path()) ||
            fs::exists(q.project.library_root / "ArtifactRegistry.nregistry");
        std::string error;
        if (!r.models.empty() && registry_present && !registry.load(q.project.artifact_registry_path(), &error))
            throw std::runtime_error(error);
        std::set<std::string> model_ids, source_ids;
        for (const auto& [source, meta] : r.models) {
            (void)source;
            if (!model_ids.insert(meta.model_artifact_uuid).second || !source_ids.insert(meta.source_uuid).second)
                throw std::runtime_error("Duplicate model/source UUID in folder; operation refused.");
            if (const auto* owner = registry.find(meta.model_artifact_uuid);
                owner && owner->source_uuid != meta.source_uuid)
                throw std::runtime_error("Model UUID ownership mismatch; operation refused.");
        }
        const auto removable_artifacts = q.operation == ProjectFileOperation::Remove
            ? registry.removable_artifacts_for_sources(source_ids) : std::set<std::string>{};
        if (cancelled()) { r.cancelled = true; return r; }
        fs::rename(q.source, destination); moved = true;
        if (fs::exists(sidecar(q.source))) {
            fs::rename(sidecar(q.source), sidecar(destination)); sidecar_moved = true;
        }
        const auto map_path = [&](const fs::path& old) {
            return r.directory ? destination / old.lexically_relative(q.source) : destination;
        };
        for (const auto& [source, original] : r.models) {
            if (q.operation == ProjectFileOperation::Remove) {
                assets::ModelAssetDeletionResult deletion;
                deletion.source_uuid = original.source_uuid;
                deletion.model_artifact_uuid = original.model_artifact_uuid;
                const auto* model_entry = registry.find(original.model_artifact_uuid);
                if ((model_entry && !removable_artifacts.contains(original.model_artifact_uuid)) ||
                    (!model_entry && !registry.dependents(original.model_artifact_uuid).empty()))
                    throw std::runtime_error("Model Artifact has external dependents; removal refused.");
                const auto retire_artifact = [&](const fs::path& relative) {
                    const auto artifact = q.project.artifact_root() / relative;
                    if (!project_asset_descendant(q.project.artifact_root(), artifact) || reparse(artifact))
                        throw std::runtime_error("Unsafe model Artifact path; removal refused.");
                    if (!fs::exists(artifact)) return;
                    const auto backup = destination.parent_path() / "artifacts" / relative;
                    if (!project_asset_descendant(destination.parent_path(), backup) || fs::exists(backup))
                        throw std::runtime_error("Unsafe Artifact recovery path.");
                    fs::create_directories(backup.parent_path());
                    fs::rename(artifact, backup);
                    retired_artifacts.emplace_back(artifact, backup);
                };
                for (const auto& entry : registry.entries_for_source(original.source_uuid)) {
                    if (removable_artifacts.contains(entry.uuid)) {
                        retire_artifact(entry.relative_path);
                        deletion.deleted_artifact_uuids.push_back(entry.uuid);
                    } else {
                        deletion.preserved_shared_artifact_uuids.push_back(entry.uuid);
                    }
                }
                if (!model_entry)
                    retire_artifact(assets::model_owned_artifact_path(original, original.model_artifact_uuid,
                        "models", ".model"));
                if (!registry.apply_delete_result(deletion))
                    throw std::runtime_error("Could not retire the model from the Artifact Registry.");
                r.model_deletions.emplace_back(source, std::move(deletion));
            } else {
                auto updated = original;
                updated.source_path = map_path(source);
                for (auto& dependency : updated.dependencies) {
                    auto absolute = (source.parent_path() / dependency.path).lexically_normal();
                    if (absolute == q.source || project_asset_descendant(q.source, absolute)) absolute = map_path(absolute);
                    dependency.path = absolute.lexically_relative(updated.source_path.parent_path());
                }
                if (!assets::save_model_source_meta(updated, sidecar(updated.source_path), &error))
                    throw std::runtime_error(error);
                registry.update_source_path(original.source_uuid, updated.source_path);
            }
        }
        if (!r.models.empty() && registry_present && !registry.save(q.project.artifact_registry_path(), &error))
            throw std::runtime_error(error);
        r.success = true;
        return r;
    } catch (const std::exception& exception) {
        r.error = exception.what();
        if (moved) {
            for (auto it = retired_artifacts.rbegin(); it != retired_artifacts.rend(); ++it) {
                std::error_code ec; fs::rename(it->second, it->first, ec);
                if (ec) r.error += " Artifact rollback failed: " + ec.message();
            }
            std::string restore_error;
            for (const auto& [source, original] : r.models) {
                const auto target = r.directory ? destination / source.lexically_relative(q.source) : destination;
                auto temporary = sidecar(target); temporary += ".tmp";
                std::error_code temporary_error; fs::remove(temporary, temporary_error);
                assets::save_model_source_meta(original, sidecar(target), &restore_error);
                if (!restore_error.empty()) r.error += " Metadata restore failed: " + restore_error;
            }
            std::error_code ec;
            if (sidecar_moved) fs::rename(sidecar(destination), sidecar(q.source), ec);
            if (ec) r.error += " Metadata rollback failed: " + ec.message();
            ec.clear(); fs::rename(destination, q.source, ec);
            if (ec) r.error += " Rollback failed; data retained at " + core::path_to_utf8(destination) + ": " + ec.message();
        }
        return r;
    }
}
} // namespace sentwin::editor
