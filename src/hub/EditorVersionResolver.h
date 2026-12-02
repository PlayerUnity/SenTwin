#pragma once

#include "EditorInstallationRegistry.h"
#include "../core/ProjectDescriptor.h"

#include <vector>

namespace sentwin::hub {

enum class EditorVersionResolution : uint8_t {
    ExactMatch,
    CompatibleMatch,
    VersionMissing,
    InstallationMissing,
    InstallationDamaged,
    Incompatible,
};

struct EditorVersionResolutionResult {
    EditorVersionResolution resolution = EditorVersionResolution::InstallationMissing;
    const EditorInstallation* selected = nullptr;
    std::vector<const EditorInstallation*> candidates;
    std::string reason;
    bool requires_confirmation = false;
};

class EditorVersionResolver {
public:
    static EditorVersionResolutionResult resolve(
        const core::ProjectDescriptor& project,
        const EditorInstallationRegistry& registry);
};

} // namespace sentwin::hub
