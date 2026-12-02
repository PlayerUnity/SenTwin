#pragma once

#include "Component.h"
#include "../runtime/ui/RuntimeUiTypes.h"

#include <cmath>
#include <memory>

// Persistent solid-color graphic. Layout is supplied by a UIRectComponent.
class UIImageComponent final : public Component {
public:
    static constexpr std::uint32_t kDataVersion = 1;

    UIImageComponent() : Component(ComponentType::UIImage) {}

    const sentwin::runtime::ui::UiImageData& data() const noexcept { return data_; }
    bool set_data(const sentwin::runtime::ui::UiImageData& value) noexcept {
        const auto& c = value.color;
        if (!std::isfinite(c.r) || !std::isfinite(c.g) ||
            !std::isfinite(c.b) || !std::isfinite(c.a) ||
            c.r < 0.0f || c.r > 1.0f || c.g < 0.0f || c.g > 1.0f ||
            c.b < 0.0f || c.b > 1.0f || c.a < 0.0f || c.a > 1.0f ||
            !std::isfinite(value.opacity) || value.opacity < 0.0f ||
            value.opacity > 1.0f) return false;
        data_ = value;
        return true;
    }
    std::unique_ptr<Component> clone() const override {
        auto result = std::make_unique<UIImageComponent>();
        result->data_ = data_;
        return result;
    }

private:
    sentwin::runtime::ui::UiImageData data_{};
};
