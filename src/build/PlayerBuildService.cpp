#include "PlayerBuildService.h"
#include "../player/PlayerRuntimeContext.h"
#include "../assets/AssetUuid.h"
#include "BuildVersion.h"
#include <mutex>
#include <thread>
#include <fstream>
#include <array>
#include <algorithm>
#include <cwctype>
#define NOMINMAX
#include <windows.h>

namespace sentwin::build {
namespace {
namespace fs = std::filesystem;
using Status = PlayerBuildStatus;
using Stage = PlayerBuildStage;
struct Failure { Status status; std::string message; fs::path path; };
void fail(Status status, std::string message, fs::path path = {}) { throw Failure{status, std::move(message), std::move(path)}; }
std::wstring key(const fs::path& p) {
    auto value = fs::weakly_canonical(p).generic_wstring();
    for (auto& c : value) c = std::towlower(c);
    return value;
}
bool inside(const fs::path& child, const fs::path& parent) {
    const auto c = key(child), p = key(parent);
    return c == p || (c.size() > p.size() && c.starts_with(p) && c[p.size()] == L'/');
}
void package_require(const player::PlayerPackageResult& r, Status status) {
    if (!r.success()) fail(r.status == player::PlayerPackageStatus::Cancelled ? Status::Cancelled : status, r.message, r.path);
}
}
struct PlayerBuildService::Control {
    mutable std::mutex mutex;
    std::stop_source stop;
    PlayerBuildProgress progress;
    PlayerBuildResult result;
    bool ready = false;
    bool consumed = false;
    fs::path owned_directory;
    fs::path canonical_owned_directory;
    fs::path payload;
    fs::path final_output;
    fs::path final_parent_identity;
    ~Control() { cleanup(); }
    void cleanup() noexcept {
        if (owned_directory.empty()) return;
        // Never derive a delete target from the requested output. Only the unique
        // directory exclusively created by this job, with its original resolution.
        try {
            if (owned_directory.is_absolute() &&
                owned_directory.filename().wstring().starts_with(L".sentwin-build-") &&
                !fs::is_symlink(owned_directory) &&
                fs::weakly_canonical(owned_directory) == canonical_owned_directory) {
                std::error_code ec; fs::remove_all(owned_directory, ec);
            }
        } catch (...) { /* Never delete a changed/unresolvable target. */ }
        owned_directory.clear();
    }
    void stage(Stage value, float fraction) {
        std::lock_guard lock(mutex); progress.stage = value; progress.fraction = fraction;
    }
    void check_cancel() const { if (stop.stop_requested()) fail(Status::Cancelled, "Player build cancelled."); }
    void run(PlayerBuildRequest request) {
        try {
            auto& data = request.data;
            auto& dep = data.dependency_request;
            final_output = data.output_directory;
            if (!request.build_generation || !data.project_generation || !final_output.is_absolute() ||
                final_output == final_output.root_path()) fail(Status::InvalidRequest, "Explicit output and nonzero project/build generations are required.", final_output);
            if (fs::exists(final_output)) fail(Status::TargetExists, "Output already exists. Replace/rebuild is not supported; choose a new directory.", final_output);
            if (!fs::is_directory(final_output.parent_path())) fail(Status::IoError, "Output parent must be an existing writable directory.", final_output.parent_path());
            final_parent_identity = fs::weakly_canonical(final_output.parent_path());
            check_cancel(); stage(Stage::Preflight, .05f);
            PlayerBuildPreflightRequest pre;
            pre.project = dep.project; pre.settings = dep.settings;
            pre.asset_registry = dep.asset_registry; pre.artifact_registry = dep.artifact_registry;
            pre.artifact_dependencies = dep.artifact_dependencies;
            pre.scripts = data.scripts; pre.script_compile_pending = data.script_compile_pending;
            pre.output_directory = final_output;
            pre.editor_installation_root = data.editor_installation_root;
            pre.hub_installation_root = data.hub_installation_root;
            pre.player_build_version = sentwin::build::EngineVersion;
            pre.request_generation = request.build_generation;
            if (!dep.input_action_asset_uuids.empty()) pre.input_action_asset_uuid = dep.input_action_asset_uuids.front();
            result.preflight = PlayerBuildPreflight::evaluate(pre, stop.get_token());
            check_cancel();
            if (!result.preflight.can_build()) {
                const auto& errors = result.preflight.errors;
                fail(Status::PreflightFailed, errors.empty() ? "No buildable Scene." : errors.front().message,
                    errors.empty() ? fs::path{} : errors.front().path);
            }
            stage(Stage::CollectingDependencies, .2f);
            dep.request_generation = request.build_generation;
            data.dependencies = PlayerDependencyCollector::collect(dep, stop.get_token());
            check_cancel();
            if (!data.dependencies.complete()) {
                const auto& issues = data.dependencies.diagnostics;
                const auto failure = std::find_if(issues.begin(), issues.end(), [](const auto& issue) {
                    return issue.severity == DependencySeverity::Error;
                });
                fs::path path;
                std::string message = "Incomplete Player dependencies.";
                if (failure != issues.end()) {
                    const auto* artifact = dep.artifact_registry.find_by_uuid(failure->asset_uuid);
                    const auto* asset = dep.asset_registry.find_by_uuid(failure->asset_uuid);
                    if (artifact) path = (artifact->type == assets::AssetType::ScriptAssembly ? dep.project.library_root : dep.project.artifact_root()) / artifact->relative_path;
                    else if (asset) path = dep.project.assets_root / asset->relative_path;
                    message = failure->message;
                    if (!failure->asset_uuid.empty()) message += " UUID: " + failure->asset_uuid;
                    if (!failure->reference_chain.empty()) {
                        message += " Reference chain:";
                        for (const auto& uuid : failure->reference_chain) message += " " + uuid;
                    }
                }
                fail(Status::DependencyFailed, std::move(message), path);
            }
            // Preflight has checked project/installation overlap before any writes.
            const auto temporary = final_output.parent_path() / (".sentwin-build-" + generate_asset_uuid() + ".staging");
            if (!fs::create_directory(temporary)) fail(Status::IoError, "Cannot create exclusive build staging directory.", temporary);
            owned_directory = temporary;
            canonical_owned_directory = fs::weakly_canonical(temporary);
            payload = temporary / "Package";
            data.output_directory = payload;
            // Expand only explicitly selected installed runtime directories, on
            // the worker. UI never recursively scans/copies the project or SDK.
            for (const auto& directory : request.runtime_directories) {
                check_cancel();
                if (!directory.source_directory.is_absolute() ||
                    !player::safe_player_relative_path(directory.data_relative_directory) ||
                    !fs::is_directory(directory.source_directory))
                    fail(Status::InvalidRequest, "Invalid installed runtime directory.", directory.source_directory);
                std::error_code walk_error;
                for (fs::recursive_directory_iterator it(directory.source_directory,
                         fs::directory_options::skip_permission_denied, walk_error), end;
                     it != end; it.increment(walk_error)) {
                    check_cancel();
                    if (walk_error) fail(Status::IoError, "Cannot enumerate installed runtime directory.", directory.source_directory);
                    if (it->is_symlink() || !it->is_regular_file()) continue;
                    const auto relative = it->path().lexically_relative(directory.source_directory);
                    if (!player::safe_player_relative_path(relative))
                        fail(Status::InvalidRequest, "Unsafe installed runtime path.", it->path());
                    data.runtime_files.push_back({it->path(), directory.data_relative_directory / relative});
                    if (data.runtime_files.size() > 20000)
                        fail(Status::InvalidRequest, "Installed runtime file limit exceeded.", directory.source_directory);
                }
                if (walk_error) fail(Status::IoError, "Cannot enumerate installed runtime directory.", directory.source_directory);
            }
            data.phase_changed = [this](PlayerDataBuildPhase phase) {
                check_cancel();
                if (phase == PlayerDataBuildPhase::PreparingInputs) stage(Stage::PreparingInputs, .35f);
                else if (phase == PlayerDataBuildPhase::WritingOutput) stage(Stage::WritingOutput, .5f);
                else stage(Stage::WritingOutput, .7f); // Data-only validation; final validation follows native staging.
            };
            auto built = PlayerDataBuilder::build(data, stop.get_token());
            result.package_result = built.result;
            check_cancel();
            package_require(built.result, built.result.status == player::PlayerPackageStatus::IoError ? Status::IoError : Status::PreparationFailed);
            stage(Stage::WritingOutput, .8f);
            // Native dependencies are explicit installed inputs, not a recursive copy
            // of the Editor installation. Their bytes are checked after streaming copy.
            std::vector<std::pair<fs::path, std::string>> binary_hashes;
            for (const auto& file : request.player_files) {
                check_cancel();
                const bool trusted = inside(file.source, data.editor_installation_root) ||
                    std::any_of(request.player_file_roots.begin(), request.player_file_roots.end(),
                        [&](const auto& root) { return !root.empty() && inside(file.source, root); });
                if (!file.source.is_absolute() || !trusted ||
                    !player::safe_player_relative_path(file.package_relative_path) ||
                    file.package_relative_path.has_parent_path() || file.package_relative_path == "PlayerManifest.json")
                    fail(Status::InvalidRequest, "Player files must be explicit installed files beside the executable.", file.source);
                fs::path destination;
                package_require(player::resolve_player_data_path(payload, file.package_relative_path, destination), Status::ValidationFailed);
                if (fs::exists(destination)) fail(Status::InvalidRequest, "Duplicate Player file destination.", destination);
                std::string hash;
                package_require(player::player_file_sha256(file.source, hash, stop.get_token()), Status::IoError);
                std::ifstream in(file.source, std::ios::binary);
                std::ofstream out(destination, std::ios::binary);
                std::array<char, 65536> buffer;
                while (in) {
                    check_cancel(); in.read(buffer.data(), buffer.size()); out.write(buffer.data(), in.gcount());
                    if (!out) fail(Status::IoError, "Cannot write Player runtime file.", destination);
                }
                out.flush(); out.close();
                if (!in.eof() || !out) fail(Status::IoError, "Player runtime copy failed.", destination);
                binary_hashes.emplace_back(destination, std::move(hash));
            }
            stage(Stage::ValidatingOutput, .9f);
            player::PlayerManifest verified;
            package_require(player::load_player_manifest(payload / "PlayerManifest.json", verified), Status::ValidationFailed);
            package_require(player::verify_player_data(verified, payload / "Data", stop.get_token()), Status::ValidationFailed);
            for (const auto& [path, expected] : binary_hashes) {
                std::string hash;
                package_require(player::player_file_sha256(path, hash, stop.get_token()), Status::ValidationFailed);
                if (hash != expected) fail(Status::ValidationFailed, "Player runtime file checksum mismatch.", path);
            }
            if (!fs::is_regular_file(payload / "SenTwinPlayer.exe")) fail(Status::ValidationFailed, "SenTwinPlayer.exe was not supplied.", payload / "SenTwinPlayer.exe");
            if (!fs::is_regular_file(payload / "nethost.dll")) fail(Status::ValidationFailed, "Linked Player host dependency nethost.dll was not supplied.", payload / "nethost.dll");
            player::PlayerRuntimeContext context;
            const auto startup = player::resolve_player_runtime_context(payload / "SenTwinPlayer.exe", {}, context);
            if (!startup.success()) fail(Status::ValidationFailed, startup.message, startup.path);
            check_cancel();
            result.manifest = std::move(verified);
            { std::lock_guard lock(mutex);
                progress.copied_bytes = built.copied_bytes;
                progress.stage = Stage::AwaitingPublication; progress.fraction = .95f;
                ready = true;
            }
            return;
        } catch (const Failure& error) {
            result.status = error.status; result.message = error.message; result.error_path = error.path;
        } catch (const fs::filesystem_error& error) {
            result.status = Status::IoError; result.message = error.what(); result.error_path = error.path1();
        } catch (const std::exception& error) {
            result.status = Status::InternalError; result.message = error.what();
        } catch (...) {
            result.status = Status::InternalError; result.message = "Unexpected Player build failure.";
        }
        result.failure_stage = progress.stage;
        cleanup();
        std::lock_guard lock(mutex);
        progress.stage = result.status == Status::Cancelled ? Stage::Cancelled : Stage::Failed;
        ready = true;
    }
};
PlayerBuildService::~PlayerBuildService() { cancel(); }
bool PlayerBuildService::start(PlayerBuildRequest request) {
    if (control_) return false; // Previous result must be consumed; never abandon staged output.
    auto control = std::make_shared<Control>();
    control->progress.project_uuid = request.data.dependency_request.project.project_uuid;
    control->progress.build_generation = request.build_generation;
    control->result.project_uuid = control->progress.project_uuid;
    control->result.build_generation = request.build_generation;
    control_ = control;
    try { std::thread([control, request = std::move(request)]() mutable { control->run(std::move(request)); }).detach(); return true; }
    catch (...) { control_.reset(); return false; }
}
void PlayerBuildService::cancel() {
    if (!control_) return;
    std::lock_guard lock(control_->mutex);
    control_->stop.request_stop();
}
bool PlayerBuildService::busy() const {
    if (!control_) return false;
    std::lock_guard lock(control_->mutex); return !control_->ready;
}
PlayerBuildProgress PlayerBuildService::progress() const {
    if (!control_) return {};
    std::lock_guard lock(control_->mutex); return control_->progress;
}
std::optional<PlayerBuildResult> PlayerBuildService::try_take_result(const std::string& project, std::uint64_t generation) {
    if (!control_) return {};
    const auto control = control_;
    std::unique_lock lock(control->mutex);
    if (project != control->result.project_uuid || generation != control->result.build_generation) {
        control->stop.request_stop();
        if (!control->ready) return {};
        control->result.status = Status::AsyncResultExpired;
        control->result.message = "Build belongs to a different Project/Generation; nothing published.";
        control->progress.stage = Stage::Expired;
    } else if (!control->ready) return {};
    else if (control->stop.stop_requested()) {
        control->result.status = Status::Cancelled; control->result.message = "Build cancelled before publication.";
        control->progress.stage = Stage::Cancelled;
    } else if (control->result.success()) {
        control->progress.stage = Stage::Publishing;
        // No replace flag: a raced creation of the target must fail without removal.
        std::error_code ec;
        const auto parent = fs::weakly_canonical(control->final_output.parent_path(), ec);
        const bool changed_parent = ec || parent != control->final_parent_identity;
        const bool exists = fs::exists(control->final_output, ec);
        if (changed_parent || ec || exists || !MoveFileExW(control->payload.c_str(), control->final_output.c_str(), MOVEFILE_WRITE_THROUGH)) {
            control->result.status = exists ? Status::TargetExists : Status::IoError;
            control->result.message = "Cannot publish output; existing target was not modified.";
            control->result.error_path = control->final_output;
            control->result.failure_stage = Stage::Publishing;
            control->progress.stage = Stage::Failed;
        } else {
            control->result.output_directory = control->final_output;
            control->progress.stage = Stage::Completed; control->progress.fraction = 1;
        }
    }
    auto result = std::move(control->result);
    control->consumed = true;
    lock.unlock(); control->cleanup(); control_.reset();
    return result;
}
} // namespace sentwin::build
