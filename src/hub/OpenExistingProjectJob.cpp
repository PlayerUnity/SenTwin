#include "OpenExistingProjectJob.h"

#include <chrono>

namespace sentwin::hub {

OpenExistingProjectJob::~OpenExistingProjectJob() {
    if (future_.valid()) future_.wait();
}

bool OpenExistingProjectJob::start(
    const std::filesystem::path& project_file) {
    if (future_.valid()) return false;
    future_ = std::async(std::launch::async,
        &OpenExistingProjectJob::run, project_file);
    return true;
}

std::optional<OpenExistingProjectResult>
OpenExistingProjectJob::take_ready_result() {
    if (!future_.valid() ||
        future_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return std::nullopt;
    return future_.get();
}

OpenExistingProjectResult OpenExistingProjectJob::run(
    std::filesystem::path project_file) {
    OpenExistingProjectResult result;
    try {
        std::error_code error;
        const auto absolute = std::filesystem::absolute(project_file, error);
        if (error) {
            result.load_result.error = core::ProjectLoadError::ProjectFileInvalid;
            result.load_result.message = "Cannot normalize Project file path";
            result.load_result.related_path = std::move(project_file);
            result.load_result.underlying_error = error.message();
        } else {
            const auto normalized = absolute.lexically_normal();
            result.load_result = core::ProjectLoader::validate_read_only(
                normalized);
            if (result.load_result.success)
                result.load_result = core::ProjectLoader::load(normalized);
        }
    } catch (const std::exception& exception) {
        result.load_result.error = core::ProjectLoadError::ProjectFileInvalid;
        result.load_result.message = "Project loading failed unexpectedly";
        result.load_result.related_path = std::move(project_file);
        result.load_result.underlying_error = exception.what();
    }
    result.state = result.load_result.success
        ? OpenExistingProjectState::Completed
        : OpenExistingProjectState::Failed;
    return result;
}

} // namespace sentwin::hub
