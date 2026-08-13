#include "EditorVersionResolver.h"

#include "../core/EngineVersionCompatibility.h"

#include <algorithm>

namespace nexus::hub {
namespace {

bool version_less(const EditorInstallation* left,
    const EditorInstallation* right) {
    core::SemanticVersion a, b;
    core::parse_semantic_version(left->editor_version, a);
    core::parse_semantic_version(right->editor_version, b);
    if (a.major != b.major) return a.major < b.major;
    if (a.minor != b.minor) return a.minor < b.minor;
    if (a.patch != b.patch) return a.patch < b.patch;
    return left->installation_root.generic_string() <
        right->installation_root.generic_string();
}

} // namespace

EditorVersionResolutionResult EditorVersionResolver::resolve(
    const core::ProjectDescriptor& project,
    const EditorInstallationRegistry& registry) {
    EditorVersionResolutionResult result;
    if (project.engine_version.empty()) {
        result.resolution = EditorVersionResolution::VersionMissing;
        result.reason = "Project does not declare an EngineVersion";
        return result;
    }
    if (registry.list().empty()) {
        result.resolution = EditorVersionResolution::InstallationMissing;
        result.reason = "No Nexus Editor installation is registered";
        return result;
    }
    for (const auto& editor : registry.list()) {
        if (editor.editor_version != project.engine_version) continue;
        result.candidates.push_back(&editor);
        if (editor.validation_state == EditorInstallationValidationState::Valid) {
            result.resolution = EditorVersionResolution::ExactMatch;
            result.selected = &editor;
            result.reason = "An exact Nexus Editor version is installed";
            return result;
        }
    }
    if (!result.candidates.empty()) {
        result.resolution = EditorVersionResolution::InstallationDamaged;
        result.reason = "The exact Nexus Editor installation is missing or damaged";
        return result;
    }
    bool has_damaged_compatible = false;
    for (const auto& editor : registry.list()) {
        const auto compatibility = core::check_engine_version_compatibility(
            project.engine_version, editor.editor_version);
        if (compatibility.compatibility ==
            core::EngineVersionCompatibility::Warning) {
            if (editor.validation_state == EditorInstallationValidationState::Valid)
                result.candidates.push_back(&editor);
            else
                has_damaged_compatible = true;
        }
    }
    if (!result.candidates.empty()) {
        std::sort(result.candidates.begin(), result.candidates.end(), version_less);
        result.selected = result.candidates.back();
        result.resolution = EditorVersionResolution::CompatibleMatch;
        result.requires_confirmation = true;
        result.reason = "A patch-compatible Nexus Editor is available";
        return result;
    }
    if (has_damaged_compatible) {
        result.resolution = EditorVersionResolution::InstallationDamaged;
        result.reason = "Compatible Nexus Editor installations are damaged";
        return result;
    }
    result.resolution = EditorVersionResolution::Incompatible;
    result.reason = "Installed Nexus Editor versions are incompatible with this Project";
    return result;
}

} // namespace nexus::hub
