#pragma once

#include "Component.h"
#include "../runtime/ui/RuntimeUiTypes.h"

#include <memory>
#include <cmath>
#include <atomic>

// Persistent configuration only; pointer state and click counts are runtime values.
class UIButtonComponent final : public Component {
public:
    static constexpr std::uint32_t kDataVersion = 1;
    UIButtonComponent() : Component(ComponentType::UIButton), identity_(++next_identity_) {}
    std::uint64_t instance_identity() const noexcept { return identity_; }

    const sentwin::runtime::ui::UiButtonData& data() const noexcept { return data_; }
    bool set_data(const sentwin::runtime::ui::UiButtonData& value) noexcept {
        for (const auto& color : value.state_colors) {
            if (!std::isfinite(color.r) || !std::isfinite(color.g) ||
                !std::isfinite(color.b) || !std::isfinite(color.a) ||
                color.r < 0.0f || color.r > 1.0f ||
                color.g < 0.0f || color.g > 1.0f ||
                color.b < 0.0f || color.b > 1.0f ||
                color.a < 0.0f || color.a > 1.0f) return false;
        }
        data_ = value;
        return true;
    }
    std::unique_ptr<Component> clone() const override {
        auto copy = std::make_unique<UIButtonComponent>();
        copy->data_ = data_;
        return copy;
    }
private:
    inline static std::atomic<std::uint64_t> next_identity_{0};
    std::uint64_t identity_;
    sentwin::runtime::ui::UiButtonData data_{};
};
