#pragma once

#include "../assets/import/ModelImportService.h"
#include "../assets/import/ModelImportTransaction.h"

#include <atomic>
#include <future>
#include <memory>
#include <optional>
#include <string>

enum class ModelImportJobState : uint8_t {
    Idle,
    Queued,
    Importing,
    CancelRequested,
    Committing,
    Completed,
    Failed,
    Canceled,
};

const char* model_import_job_state_name(ModelImportJobState state);

struct ModelImportJobResult {
    nexus::assets::ModelImportServiceResult import;
    nexus::assets::ModelImportCommitResult commit;
    double import_service_milliseconds = 0.0;
    std::string error;
    bool success = false;
    bool canceled = false;
    bool skipped_unchanged = false;
    bool dependencies_only = false;
};

class ModelImportJob {
public:
    ModelImportJob();
    ~ModelImportJob();

    ModelImportJob(const ModelImportJob&) = delete;
    ModelImportJob& operator=(const ModelImportJob&) = delete;

    bool start(
        nexus::assets::ModelImportRequest request,
        std::string* error = nullptr);
    void request_cancel();
    ModelImportJobState state() const;
    bool busy() const;
    bool result_ready() const;
    std::optional<ModelImportJobResult> take_result();

private:
    struct Control {
        std::atomic<ModelImportJobState> state{
            ModelImportJobState::Idle};
        std::atomic_bool cancel_requested{false};
    };

    static ModelImportJobResult run(
        std::shared_ptr<Control> control,
        nexus::assets::ModelImportRequest request);

    std::shared_ptr<Control> control_;
    std::future<ModelImportJobResult> future_;
};
