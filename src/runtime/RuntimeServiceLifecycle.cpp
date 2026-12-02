#include "RuntimeServiceLifecycle.h"
#include <exception>

namespace sentwin::runtime {
RuntimeServiceLifecycle::RuntimeServiceLifecycle(std::vector<std::unique_ptr<IRuntimeService>> services)
    : services_(std::move(services)) { shutdown_errors_.reserve(RuntimeStartupOrder.size()); }
RuntimeServiceLifecycle::~RuntimeServiceLifecycle() { (void)stop(); }
RuntimeServiceResult RuntimeServiceLifecycle::start(const RuntimeInitializationContext& context) {
    if (running_ || started_) return {RuntimeServiceStatus::AlreadyRunning, RuntimeServiceKind::PlatformInput, "Runtime services are already active."};
    std::string project_error;
    if (!context.project.valid(&project_error) || !context.session.valid_for_play() ||
        !context.resources.installation_root.is_absolute() || !context.resources.shader_root.is_absolute())
        return {RuntimeServiceStatus::InvalidContext, RuntimeServiceKind::PlatformInput,
            "Runtime requires a valid Project, Scene/session identity and absolute resource paths. " + project_error};
    if (services_.size() != RuntimeStartupOrder.size())
        return {RuntimeServiceStatus::InvalidOrder, RuntimeServiceKind::PlatformInput, "Every runtime service adapter must be supplied; no implicit Editor fallback."};
    for (std::size_t index = 0; index < services_.size(); ++index)
        if (!services_[index] || services_[index]->kind() != RuntimeStartupOrder[index])
            return {RuntimeServiceStatus::InvalidOrder, RuntimeStartupOrder[index], "Runtime service order/dependency mismatch."};
    shutdown_errors_.clear();
    for (std::size_t index = 0; index < services_.size(); ++index) {
        RuntimeServiceResult result;
        // Count the current adapter too: start failure may own partial resources.
        started_ = index + 1;
        try { result = services_[index]->start(context); }
        catch (const std::exception& error) { result = {RuntimeServiceStatus::InitializationFailed, RuntimeStartupOrder[index], error.what()}; }
        catch (...) { result = {RuntimeServiceStatus::InitializationFailed, RuntimeStartupOrder[index], "Unexpected runtime initialization exception."}; }
        result.service = RuntimeStartupOrder[index];
        if (!result.success()) { (void)stop(); return result; }
    }
    running_ = true;
    return {};
}
RuntimeServiceResult RuntimeServiceLifecycle::stop() noexcept {
    running_ = false;
    RuntimeServiceResult result;
    while (started_) {
        const auto index = --started_;
        auto stopped = services_[index]->stop();
        stopped.service = RuntimeStartupOrder[index];
        if (!stopped.success()) {
            if (result.success()) { result.status = stopped.status; result.service = stopped.service; }
            shutdown_errors_.push_back(std::move(stopped));
        }
    }
    return result;
}
} // namespace sentwin::runtime
