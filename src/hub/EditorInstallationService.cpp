#include "EditorInstallationService.h"

#include "EditorManifest.h"

#include <chrono>
#include <fstream>

namespace sentwin::hub {
namespace {
void report(const EditorInstallationService::Progress& callback,
    EditorInstallationStage stage, float value) {
    if (callback) callback(stage, value);
}

EditorInstallationResult fail(EditorPackageError error, std::string message,
    EditorInstallationStage stage) {
    return {error, std::move(message), stage, {}, false};
}

std::string unique_id(std::string_view version) {
    return "managed-" + std::string(version) + "-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
}
}

EditorInstallationResult EditorInstallationService::install_local_package(
    const std::filesystem::path& package_file,
    const std::filesystem::path& editors_root,
    const EditorInstallationRegistry& registry_snapshot,
    EditorVersionConflictPolicy conflict_policy,
    Progress progress, CancelCheck cancelled) {
    report(progress, EditorInstallationStage::Verifying, 0.05f);
    const auto verified = EditorDistributionPackageService::validate(
        package_file, current_editor_platform(), current_editor_architecture(), cancelled);
    if (!verified.success()) return fail(verified.error, verified.message,
        EditorInstallationStage::Verifying);
    if (cancelled && cancelled()) return fail(EditorPackageError::Cancelled,
        "Editor installation was cancelled", EditorInstallationStage::Verifying);

    const auto existing = registry_snapshot.find_by_version(
        verified.manifest.editor_version);
    if (existing && conflict_policy == EditorVersionConflictPolicy::Cancel)
        return fail(EditorPackageError::VersionAlreadyInstalled,
            "This Editor version is already registered; choose Cancel or Install Alongside",
            EditorInstallationStage::Verifying);

    report(progress, EditorInstallationStage::Extracting, 0.25f);
    std::string directory_name;
    if (existing && conflict_policy == EditorVersionConflictPolicy::InstallAlongside)
        directory_name = verified.manifest.editor_version + "-" + unique_id(
            verified.manifest.editor_version);
    const auto installed = EditorDistributionPackageService::install(
        package_file, editors_root, current_editor_platform(),
        current_editor_architecture(), cancelled, directory_name);
    if (!installed.success()) return fail(installed.error, installed.message,
        EditorInstallationStage::Extracting);
    const auto root = installed.installation_root;
    const auto rollback = [&] {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    };

    report(progress, EditorInstallationStage::Validating, 0.55f);
    const auto manifest = EditorManifestLoader::load(root,
        current_editor_platform(), current_editor_architecture());
    if (!manifest.success()) {
        rollback();
        return fail(EditorPackageError::EditorManifestInvalid, manifest.message,
            EditorInstallationStage::Validating);
    }
    if (cancelled && cancelled()) {
        rollback();
        return fail(EditorPackageError::Cancelled, "Editor installation was cancelled",
            EditorInstallationStage::Validating);
    }

    report(progress, EditorInstallationStage::Publishing, 0.75f);
    const auto marker_relative = manifest.manifest.integrity_marker.empty()
        ? std::filesystem::path(".sentwin-editor-complete")
        : manifest.manifest.integrity_marker;
    const auto marker = root / marker_relative;
    std::ofstream marker_stream(marker, std::ios::binary | std::ios::trunc);
    marker_stream << "SenTwinEditor " << manifest.manifest.editor_version
                  << " managed installation complete\n";
    marker_stream.close();
    if (!marker_stream) {
        rollback();
        return fail(EditorPackageError::PublishFailed,
            "Cannot write Editor Installation Marker",
            EditorInstallationStage::Publishing);
    }

    EditorInstallation installation;
    installation.editor_id.value = existing ? unique_id(manifest.manifest.editor_version)
        : (manifest.manifest.editor_id.empty()
            ? unique_id(manifest.manifest.editor_version)
            : manifest.manifest.editor_id);
    installation.editor_version = manifest.manifest.editor_version;
    installation.installation_root = root;
    installation.editor_executable = manifest.resolved_executable;
    installation.platform = manifest.manifest.platform;
    installation.architecture = manifest.manifest.architecture;
    installation.build_type = manifest.manifest.build_type;
    installation.installed_time = std::chrono::system_clock::now();
    installation.managed_installation = true;
    installation.integrity_marker = marker_relative;
    const auto validation = validate_editor_installation(installation,
        current_editor_platform(), current_editor_architecture());
    if (!validation.valid()) {
        rollback();
        return fail(EditorPackageError::EditorManifestInvalid,
            validation.error_message, EditorInstallationStage::Validating);
    }

    report(progress, EditorInstallationStage::Registering, 0.9f);
    auto updated_registry = registry_snapshot;
    std::string registry_error;
    if (!updated_registry.register_installation(installation, &registry_error) ||
        !updated_registry.save(&registry_error)) {
        rollback();
        return fail(EditorPackageError::PublishFailed,
            "Cannot update Editor Registry: " + registry_error,
            EditorInstallationStage::Registering);
    }
    report(progress, EditorInstallationStage::Completed, 1.0f);
    return {EditorPackageError::None, {}, EditorInstallationStage::Completed,
        std::move(installation), true};
}

const char* editor_installation_stage_name(EditorInstallationStage stage) {
    switch (stage) {
    case EditorInstallationStage::Verifying: return "Verifying";
    case EditorInstallationStage::Extracting: return "Extracting";
    case EditorInstallationStage::Validating: return "Validating";
    case EditorInstallationStage::Publishing: return "Publishing";
    case EditorInstallationStage::Registering: return "Registering";
    case EditorInstallationStage::Completed: return "Completed";
    }
    return "Unknown";
}
} // namespace sentwin::hub
