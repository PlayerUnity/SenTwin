#pragma once
#include "../core/FrameDiagnosticsTasks.h"

#include "../assets/import/ModelAssetDeletionService.h"

#include <atomic>
#include <filesystem>
#include <future>
#include <memory>
#include <optional>
#include <string>

enum class ModelDeleteJobState : uint8_t {
    Idle,
    Queued,
    Deleting,
    Completed,
    Failed,
};

const char* model_delete_job_state_name(ModelDeleteJobState state);

struct ModelDeleteJobRequest {
    std::filesystem::path source_path;
    std::filesystem::path artifact_root;
    std::filesystem::path registry_path;
};

struct ModelDeleteJobResult {
    std::filesystem::path source_path;
    sentwin::assets::ModelAssetDeletionResult deletion;
    std::string error;
    double milliseconds = 0.0;
    bool success = false;
};

class ModelDeleteJob {
public:
    ModelDeleteJob();
    ~ModelDeleteJob();

    ModelDeleteJob(const ModelDeleteJob&) = delete;
    ModelDeleteJob& operator=(const ModelDeleteJob&) = delete;

    bool start(ModelDeleteJobRequest request, std::string* error = nullptr,
        sentwin::core::diagnostics::TaskOwner diagnostic_owner = {});
    ModelDeleteJobState state() const;
    bool busy() const;
    bool result_ready() const;
    std::optional<ModelDeleteJobResult> take_result();

private:
    struct Control {
        sentwin::core::diagnostics::TaskTrace diagnostics;
        std::atomic<ModelDeleteJobState> state{ModelDeleteJobState::Idle};
    };

    static ModelDeleteJobResult run(
        std::shared_ptr<Control> control,
        ModelDeleteJobRequest request);

    std::shared_ptr<Control> control_;
    std::future<ModelDeleteJobResult> future_;
};
