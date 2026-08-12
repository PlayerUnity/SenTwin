#include "HubErrorPresenter.h"

#include "../core/Utf8Path.h"

#include <algorithm>

namespace nexus::hub {
namespace {
std::string path_detail(const std::filesystem::path& path) {
    return path.empty() ? std::string{} : "\nPath: " + core::path_to_utf8(path);
}
}

HubErrorPresenter::HubErrorPresenter(size_t retention) : retention_(retention) {}

void HubErrorPresenter::set_log_file(std::filesystem::path log_file) {
    log_file_ = std::move(log_file);
}

const HubPresentedError& HubErrorPresenter::present(
    const core::ProjectLoadResult& error) {
    const auto code = std::string(core::project_load_error_name(error.error));
    return present("ProjectLoad:" + code, "Project could not be opened",
        error.message.empty() ? "Check the Project file and try again." :
            error.message,
        code + path_detail(error.related_path) +
            (error.underlying_error.empty() ? "" :
                "\nUnderlying error: " + error.underlying_error));
}

const HubPresentedError& HubErrorPresenter::present(
    const core::ProjectCreationResult& error) {
    const auto code = std::to_string(static_cast<unsigned>(error.error));
    return present("ProjectCreation:" + code,
        "Project could not be created",
        error.message.empty() ? "Review the Project name and location." :
            error.message,
        "Creation error: " + code + "\nStage: " +
            std::to_string(static_cast<unsigned>(error.stage)) +
            path_detail(error.related_path) +
            (error.underlying_error.empty() ? "" :
                "\nUnderlying error: " + error.underlying_error));
}

const HubPresentedError& HubErrorPresenter::present(
    const ProjectTemplateInfo& error) {
    return present("Template:" + error.template_id,
        "Project template is unavailable",
        error.error_message.empty() ?
            "The selected template cannot be used." : error.error_message,
        "Template: " + error.template_id + path_detail(error.template_root) +
            "\nFormat version: " + std::to_string(error.format_version));
}

const HubPresentedError& HubErrorPresenter::present(
    const EditorLaunchResult& error) {
    const auto code = std::string(editor_launch_error_name(error.error));
    std::string details = code + path_detail(error.editor_executable);
    for (const auto& argument : error.arguments)
        details += "\nArgument: " + argument;
    if (!error.system_error.empty())
        details += "\nSystem error: " + error.system_error;
    return present("EditorLaunch:" + code, "NexusEditor could not be started",
        error.message.empty() ? "Check the local Editor installation." :
            error.message, std::move(details));
}

const HubPresentedError& HubErrorPresenter::present(std::string category,
    std::string title, std::string message, std::string details) {
    HubPresentedError error;
    error.key = std::move(category) + "|" + message;
    error.title = std::move(title);
    error.message = std::move(message);
    error.details = std::move(details);
    error.log_file = log_file_;
    return merge(std::move(error));
}

const HubPresentedError& HubErrorPresenter::merge(HubPresentedError error) {
    const auto duplicate = std::find_if(errors_.begin(), errors_.end(),
        [&](const HubPresentedError& existing) {
            return existing.key == error.key;
        });
    if (duplicate != errors_.end()) {
        ++duplicate->repeat_count;
        duplicate->details = std::move(error.details);
        duplicate->log_file = std::move(error.log_file);
        return *duplicate;
    }
    error.error_id = next_error_id_++;
    errors_.push_back(std::move(error));
    if (errors_.size() > retention_) errors_.erase(errors_.begin());
    return errors_.back();
}

bool HubErrorPresenter::dismiss(uint64_t error_id) {
    const auto previous = errors_.size();
    errors_.erase(std::remove_if(errors_.begin(), errors_.end(),
        [&](const HubPresentedError& error) {
            return error.error_id == error_id;
        }), errors_.end());
    return previous != errors_.size();
}

} // namespace nexus::hub
