#pragma once

#include "InputActionRuntime.h"
#include "InputRouter.h"
#include "PlatformInputBackend.h"

namespace sentwin::input {

// Foundation coordinator. It is intentionally not installed into EditorLayer yet.
class InputSystem {
public:
    explicit InputSystem(IPlatformInputBackend& backend) : backend_(backend) {}

    void begin_input_frame();
    void poll_platform_input();
    void publish_device_snapshot();
    void evaluate_actions(InputRoutingContext context);
    const RoutedInputFrame& evaluate_player_actions(PlayerInputRoutingContext context);
    const RoutedInputFrame& route_player_input(PlayerInputRoutingContext context);
    void publish_device_snapshot(const InputDeviceState& snapshot) { snapshot_ = snapshot; }
    void release_runtime_capture();
    void end_input_frame();
    void reset();

    [[nodiscard]] const InputDeviceState& device_snapshot() const noexcept { return snapshot_; }
    [[nodiscard]] InputRouter& router() noexcept { return router_; }
    ITextEditingPlatform* text_editing_platform() noexcept { return backend_.text_editing_platform(); }
    [[nodiscard]] InputActionRuntime& actions() noexcept { return actions_; }

private:
    IPlatformInputBackend& backend_;
    InputDeviceState snapshot_;
    InputRouter router_;
    InputActionRuntime actions_;
    bool frame_open_ = false;
};

} // namespace sentwin::input
