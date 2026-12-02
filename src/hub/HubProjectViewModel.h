#pragma once

#include "../core/RecentProjectsStore.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace sentwin::hub {

enum class HubProjectValidationState : uint8_t {
    Unchecked,
    PendingValidation,
    Validating,
    Valid,
    Invalid,
    PathMissing,
};

struct HubProjectViewModel {
    std::string project_name;
    std::string project_uuid;
    std::filesystem::path project_file;
    int64_t last_opened_time = 0;
    std::string engine_version;
    bool path_available = false;
    HubProjectValidationState validation_state =
        HubProjectValidationState::Unchecked;
    std::filesystem::path thumbnail_path;
    std::string error_message;
};

class HubProjectViewModelBuilder {
public:
    static std::vector<HubProjectViewModel> build(
        const core::RecentProjectsStore& recent_projects);
    static std::vector<HubProjectViewModel> build(
        const std::vector<core::RecentProjectEntry>& entries);
};

} // namespace sentwin::hub
