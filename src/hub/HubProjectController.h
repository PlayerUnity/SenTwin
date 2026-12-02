#pragma once

#include "HubProjectViewModel.h"
#include "ProjectValidationJob.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sentwin::hub {

struct HubProjectControllerLoadStatus {
    bool damaged = false;
    std::string error;
};

enum class HubProjectRelocationStatus : uint8_t {
    Relocated,
    UuidMismatch,
    Failed,
    Cancelled,
};

struct HubProjectRelocationResult {
    HubProjectRelocationStatus status = HubProjectRelocationStatus::Failed;
    std::string original_project_uuid;
    std::string original_project_name;
    core::ProjectLoadResult candidate;
    std::string error_message;
};

class HubProjectController {
public:
    HubProjectControllerLoadStatus load(
        const std::filesystem::path& recent_projects_file);
    bool add_project(
        const core::ProjectLoadResult& loaded_project,
        std::string* error = nullptr);
    bool remove_from_list(
        std::string_view project_uuid,
        std::string* error = nullptr);
    bool remove_path_from_list(
        const std::filesystem::path& project_file,
        std::string* error = nullptr);
    bool refresh(std::string* error = nullptr);
    bool request_relocation(
        std::string_view project_uuid,
        const std::filesystem::path& candidate_project_file,
        std::string* error = nullptr);

    void set_search_query(std::string query);
    const std::string& search_query() const { return search_query_; }
    bool select_project(std::string_view project_uuid);
    void clear_selection();
    const std::string& selected_project_uuid() const {
        return selected_project_uuid_;
    }
    const HubProjectViewModel* selected_project() const;
    void poll_validation_results();
    std::optional<HubProjectRelocationResult> take_relocation_result();
    uint64_t validation_generation() const { return validation_generation_; }
    size_t active_validation_count() const {
        return validation_job_.active_count();
    }

    const std::vector<HubProjectViewModel>& projects() const {
        return projects_;
    }
    const std::vector<HubProjectViewModel>& visible_projects() const {
        return visible_projects_;
    }
    const core::RecentProjectsStore& recent_projects() const {
        return recent_projects_;
    }

private:
    bool save(std::string* error);
    void rebuild();
    void rebuild_visible();
    void validate_selection();

    std::filesystem::path recent_projects_file_;
    core::RecentProjectsStore recent_projects_;
    std::vector<HubProjectViewModel> projects_;
    std::vector<HubProjectViewModel> visible_projects_;
    std::string search_query_;
    std::string selected_project_uuid_;
    uint64_t validation_generation_ = 0;
    ProjectValidationJob validation_job_;
    std::optional<ProjectValidationRequest> pending_relocation_;
    std::optional<HubProjectRelocationResult> relocation_result_;
};

} // namespace sentwin::hub
