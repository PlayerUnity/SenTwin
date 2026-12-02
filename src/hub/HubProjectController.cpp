#include "HubProjectController.h"

#include "../core/Utf8Path.h"

#include <algorithm>
#include <cctype>

namespace sentwin::hub {
namespace {

std::string lowercase_ascii(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
        [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
    return value;
}

} // namespace

HubProjectControllerLoadStatus HubProjectController::load(
    const std::filesystem::path& recent_projects_file) {
    recent_projects_file_ = std::filesystem::absolute(
        recent_projects_file).lexically_normal();
    auto loaded = core::RecentProjectsStore::load(recent_projects_file_);
    recent_projects_ = std::move(loaded.store);
    rebuild();
    return {loaded.damaged, std::move(loaded.error)};
}

bool HubProjectController::add_project(
    const core::ProjectLoadResult& loaded_project,
    std::string* error) {
    if (!recent_projects_.record_successful_load(loaded_project)) {
        if (error) *error = "Only a successfully loaded Project can be added";
        return false;
    }
    rebuild();
    selected_project_uuid_ = loaded_project.context.project_uuid;
    return save(error);
}

bool HubProjectController::remove_from_list(
    std::string_view project_uuid,
    std::string* error) {
    if (!recent_projects_.remove_uuid(project_uuid)) return false;
    if (selected_project_uuid_ == project_uuid) selected_project_uuid_.clear();
    rebuild();
    return save(error);
}

bool HubProjectController::remove_path_from_list(
    const std::filesystem::path& project_file,
    std::string* error) {
    const auto removed_uuid = std::find_if(projects_.begin(), projects_.end(),
        [&](const HubProjectViewModel& project) {
            return project.project_file == std::filesystem::absolute(
                project_file).lexically_normal();
        });
    if (!recent_projects_.remove_path(project_file)) return false;
    if (removed_uuid != projects_.end() &&
        selected_project_uuid_ == removed_uuid->project_uuid)
        selected_project_uuid_.clear();
    rebuild();
    return save(error);
}

bool HubProjectController::refresh(std::string* error) {
    recent_projects_.refresh_path_availability();
    rebuild();
    return save(error);
}

bool HubProjectController::request_relocation(
    std::string_view project_uuid,
    const std::filesystem::path& candidate_project_file,
    std::string* error) {
    const auto project = std::find_if(projects_.begin(), projects_.end(),
        [&](const HubProjectViewModel& value) {
            return value.project_uuid == project_uuid;
        });
    if (project == projects_.end()) {
        if (error) *error = "Project is not in Recent Projects";
        return false;
    }
    if (candidate_project_file.extension() != ".project") {
        if (error) *error = "Locate Project requires a .project file";
        return false;
    }
    validation_job_.cancel_all();
    ++validation_generation_;
    pending_relocation_.reset();
    relocation_result_.reset();
    selected_project_uuid_ = project_uuid;
    project->validation_state = HubProjectValidationState::Validating;
    project->error_message.clear();
    pending_relocation_ = ProjectValidationRequest{
        std::string(project_uuid),
        std::filesystem::absolute(candidate_project_file).lexically_normal(),
        validation_generation_};
    validation_job_.start(*pending_relocation_);
    rebuild_visible();
    return true;
}

void HubProjectController::set_search_query(std::string query) {
    search_query_ = std::move(query);
    rebuild_visible();
}

bool HubProjectController::select_project(std::string_view project_uuid) {
    const auto found = std::find_if(projects_.begin(), projects_.end(),
        [&](const HubProjectViewModel& project) {
            return project.project_uuid == project_uuid;
        });
    if (found == projects_.end()) return false;
    validation_job_.cancel_all();
    ++validation_generation_;
    selected_project_uuid_ = project_uuid;
    if (found->path_available) {
        found->validation_state = HubProjectValidationState::Validating;
        found->error_message.clear();
        validation_job_.start({
            found->project_uuid,
            found->project_file,
            validation_generation_});
        rebuild_visible();
    }
    return true;
}

void HubProjectController::clear_selection() {
    validation_job_.cancel_all();
    ++validation_generation_;
    selected_project_uuid_.clear();
    pending_relocation_.reset();
}

const HubProjectViewModel* HubProjectController::selected_project() const {
    const auto found = std::find_if(projects_.begin(), projects_.end(),
        [&](const HubProjectViewModel& project) {
            return project.project_uuid == selected_project_uuid_;
        });
    return found == projects_.end() ? nullptr : &*found;
}

void HubProjectController::poll_validation_results() {
    for (auto& result : validation_job_.take_ready_results()) {
        if (!project_validation_result_is_current(
                result, validation_generation_, selected_project_uuid_))
            continue;
        const auto project = std::find_if(projects_.begin(), projects_.end(),
            [&](const HubProjectViewModel& value) {
                return value.project_uuid == result.request.project_uuid;
            });
        if (project == projects_.end()) continue;
        const bool relocation = pending_relocation_ &&
            pending_relocation_->generation == result.request.generation;
        if (result.state == ProjectValidationJobState::Cancelled) {
            project->validation_state =
                HubProjectValidationState::PendingValidation;
            if (relocation) {
                relocation_result_ = HubProjectRelocationResult{
                    HubProjectRelocationStatus::Cancelled,
                    result.request.project_uuid,
                    project->project_name,
                    result.load_result,
                    "Project relocation was cancelled"};
                pending_relocation_.reset();
            }
            continue;
        }
        if (relocation) {
            HubProjectRelocationResult relocation_result;
            relocation_result.original_project_uuid =
                result.request.project_uuid;
            relocation_result.original_project_name = project->project_name;
            relocation_result.candidate = result.load_result;
            if (result.load_result.success &&
                result.load_result.context.project_uuid ==
                    result.request.project_uuid) {
                std::string save_error;
                if (recent_projects_.relocate_uuid(
                        result.request.project_uuid,
                        result.request.project_file) && save(&save_error)) {
                    pending_relocation_.reset();
                    rebuild();
                    relocation_result.status =
                        HubProjectRelocationStatus::Relocated;
                    relocation_result_ = std::move(relocation_result);
                    continue;
                }
                project->validation_state =
                    HubProjectValidationState::Invalid;
                project->error_message = save_error.empty()
                    ? "Cannot update Recent Projects path" : save_error;
                relocation_result.status = HubProjectRelocationStatus::Failed;
                relocation_result.error_message = project->error_message;
            } else {
                project->validation_state =
                    HubProjectValidationState::Invalid;
                project->error_message = result.load_result.success
                    ? "Selected Project UUID does not match the missing Project"
                    : result.load_result.message;
                relocation_result.status = result.load_result.success
                    ? HubProjectRelocationStatus::UuidMismatch
                    : HubProjectRelocationStatus::Failed;
                relocation_result.error_message = project->error_message;
            }
            relocation_result_ = std::move(relocation_result);
            pending_relocation_.reset();
            continue;
        }
        project->validation_state = result.load_result.success
            ? HubProjectValidationState::Valid
            : HubProjectValidationState::Invalid;
        project->error_message = result.load_result.success
            ? std::string{}
            : result.load_result.message;
    }
    rebuild_visible();
}

std::optional<HubProjectRelocationResult>
HubProjectController::take_relocation_result() {
    auto result = std::move(relocation_result_);
    relocation_result_.reset();
    return result;
}

bool HubProjectController::save(std::string* error) {
    if (recent_projects_file_.empty()) {
        if (error) *error = "Recent Projects file is not configured";
        return false;
    }
    return recent_projects_.save(recent_projects_file_, error);
}

void HubProjectController::rebuild() {
    projects_ = HubProjectViewModelBuilder::build(recent_projects_);
    std::stable_sort(projects_.begin(), projects_.end(),
        [](const HubProjectViewModel& left,
           const HubProjectViewModel& right) {
            return left.last_opened_time > right.last_opened_time;
        });
    validate_selection();
    rebuild_visible();
}

void HubProjectController::rebuild_visible() {
    visible_projects_.clear();
    const std::string query = lowercase_ascii(search_query_);
    for (const auto& project : projects_) {
        if (!query.empty()) {
            const std::string name = lowercase_ascii(project.project_name);
            if (name.find(query) == std::string::npos)
                continue;
        }
        visible_projects_.push_back(project);
    }
}

void HubProjectController::validate_selection() {
    if (selected_project_uuid_.empty()) return;
    if (std::none_of(projects_.begin(), projects_.end(),
        [&](const HubProjectViewModel& project) {
            return project.project_uuid == selected_project_uuid_;
        }))
        selected_project_uuid_.clear();
}

} // namespace sentwin::hub
