#pragma once

#include "RuntimeIdentity.h"
#include "RuntimeResourcePaths.h"
#include "../core/ProjectContext.h"
#include <array>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace sentwin::runtime {

enum class RuntimeServiceKind {
    PlatformInput, Graphics, Assets, Scene, ScriptHost, Physics, RuntimeUI, Behaviors, Count
};
inline constexpr std::array RuntimeStartupOrder{
    RuntimeServiceKind::PlatformInput, RuntimeServiceKind::Graphics, RuntimeServiceKind::Assets,
    RuntimeServiceKind::Scene, RuntimeServiceKind::ScriptHost, RuntimeServiceKind::Physics,
    RuntimeServiceKind::RuntimeUI, RuntimeServiceKind::Behaviors};

struct RuntimeInitializationContext {
    core::ProjectContext project;
    RuntimeResourcePaths resources;
    RuntimeSceneIdentity session;
};
enum class RuntimeServiceStatus { Success, InvalidContext, InvalidOrder, AlreadyRunning, InitializationFailed, ShutdownFailed };
struct RuntimeServiceResult {
    RuntimeServiceStatus status = RuntimeServiceStatus::Success;
    RuntimeServiceKind service = RuntimeServiceKind::PlatformInput;
    std::string diagnostic;
    bool success() const noexcept { return status == RuntimeServiceStatus::Success; }
};

// Implementations own real services. This boundary neither supplies dummy
// implementations nor initializes Editor/ImGui. No asynchronous borrowed context.
class IRuntimeService {
public:
    virtual ~IRuntimeService() = default;
    virtual RuntimeServiceKind kind() const noexcept = 0;
    virtual RuntimeServiceResult start(const RuntimeInitializationContext&) = 0;
    // Must release partially initialized state and remain idempotent.
    virtual RuntimeServiceResult stop() noexcept = 0;
};

// All adapters must exist, in canonical order, before any initialization starts.
// Failed startup unwinds the failed service and every started predecessor.
// Graphics::stop owns GPU drain/retirement BEFORE device destruction;
// PlatformInput::stop closes the window last. No Vulkan object is held here.
class RuntimeServiceLifecycle {
public:
    explicit RuntimeServiceLifecycle(std::vector<std::unique_ptr<IRuntimeService>> services);
    ~RuntimeServiceLifecycle();
    RuntimeServiceLifecycle(const RuntimeServiceLifecycle&) = delete;
    RuntimeServiceLifecycle& operator=(const RuntimeServiceLifecycle&) = delete;
    RuntimeServiceResult start(const RuntimeInitializationContext& context);
    RuntimeServiceResult stop() noexcept;
    bool running() const noexcept { return running_; }
    std::span<const RuntimeServiceResult> shutdown_errors() const noexcept { return shutdown_errors_; }
private:
    std::vector<std::unique_ptr<IRuntimeService>> services_;
    std::vector<RuntimeServiceResult> shutdown_errors_;
    std::size_t started_ = 0;
    bool running_ = false;
};
} // namespace sentwin::runtime
