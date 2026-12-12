#pragma once
#include <memory>
class VulkanRenderer;
namespace sentwin::tests {
// Explicitly opted-in integration driver. No service/cache/policy ownership.
class ResourceMaintenanceAcceptance {
public:
    static std::unique_ptr<ResourceMaintenanceAcceptance> create(VulkanRenderer&);
    ~ResourceMaintenanceAcceptance();
    void tick();
private:
    struct State;
    void tick_model_prefab();
    explicit ResourceMaintenanceAcceptance(std::unique_ptr<State>);
    std::unique_ptr<State> state_;
};
}
