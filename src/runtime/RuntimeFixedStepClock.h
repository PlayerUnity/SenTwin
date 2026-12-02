#pragma once
#include <cstdint>

namespace sentwin::runtime {
class RuntimeFixedStepClock {
public:
    explicit RuntimeFixedStepClock(float fixed_delta = 1.0f / 60.0f,
        std::uint32_t maximum_steps = 8) noexcept
        : fixed_delta_(fixed_delta), maximum_steps_(maximum_steps) {}
    std::uint32_t consume_frame(float delta_time) noexcept;
    std::uint32_t consume_step() const noexcept { return 1; }
    void reset() noexcept { accumulator_ = 0.0; dropped_seconds_ = 0.0; }
    float fixed_delta() const noexcept { return fixed_delta_; }
    double accumulator() const noexcept { return accumulator_; }
    double take_dropped_seconds() noexcept {
        const double value = dropped_seconds_;
        dropped_seconds_ = 0.0;
        return value;
    }

private:
    float fixed_delta_ = 1.0f / 60.0f;
    std::uint32_t maximum_steps_ = 8;
    double accumulator_ = 0.0;
    double dropped_seconds_ = 0.0;
};
} // namespace sentwin::runtime
