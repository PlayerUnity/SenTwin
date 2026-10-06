#pragma once

#include "Component.h"
#include "../runtime/ui/RuntimeUiTypes.h"

#include <memory>
#include <cmath>

// Persistent Screen Space Overlay settings. Runtime layout/render state is not stored here.
class UICanvasComponent final : public Component {
public:
    static constexpr std::uint32_t kDataVersion = 1;

    UICanvasComponent() : Component(ComponentType::UICanvas) {}

    const nexus::runtime::ui::UiCanvasData& data() const noexcept { return data_; }
    bool set_data(const nexus::runtime::ui::UiCanvasData& value) noexcept {
        if (value.scale_mode != nexus::runtime::ui::UiCanvasScaleMode::ConstantPixelSize &&
            value.scale_mode != nexus::runtime::ui::UiCanvasScaleMode::ScaleWithScreenSize)
            return false;
        if (!std::isfinite(value.reference_resolution.x) ||
            !std::isfinite(value.reference_resolution.y) ||
            value.reference_resolution.x < 1.0f || value.reference_resolution.y < 1.0f ||
            !std::isfinite(value.match_width_or_height) ||
            value.match_width_or_height < 0.0f || value.match_width_or_height > 1.0f)
            return false;
        data_ = value;
        return true;
    }
    std::unique_ptr<Component> clone() const override {
        auto result = std::make_unique<UICanvasComponent>();
        result->data_ = data_;
        return result;
    }

private:
    nexus::runtime::ui::UiCanvasData data_{};
};
