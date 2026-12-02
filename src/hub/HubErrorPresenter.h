#pragma once

#include "EditorLaunchService.h"
#include "ProjectTemplateCatalog.h"
#include "../core/ProjectCreationService.h"
#include "../core/ProjectLoader.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace sentwin::hub {

struct HubPresentedError {
    uint64_t error_id = 0;
    std::string key;
    std::string title;
    std::string message;
    std::string details;
    std::filesystem::path log_file;
    uint32_t repeat_count = 1;
};

class HubErrorPresenter {
public:
    explicit HubErrorPresenter(size_t retention = 8);
    void set_log_file(std::filesystem::path log_file);
    const HubPresentedError& present(const core::ProjectLoadResult& error);
    const HubPresentedError& present(const core::ProjectCreationResult& error);
    const HubPresentedError& present(const ProjectTemplateInfo& error);
    const HubPresentedError& present(const EditorLaunchResult& error);
    const HubPresentedError& present(std::string category, std::string title,
        std::string message, std::string details = {});
    bool dismiss(uint64_t error_id);
    const std::vector<HubPresentedError>& errors() const { return errors_; }

private:
    const HubPresentedError& merge(HubPresentedError error);
    size_t retention_ = 8;
    uint64_t next_error_id_ = 1;
    std::filesystem::path log_file_;
    std::vector<HubPresentedError> errors_;
};

} // namespace sentwin::hub
