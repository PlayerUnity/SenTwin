#pragma once

#include "Component.h"
#include "../runtime/ui/RuntimeUiTypes.h"

#include <memory>
#include <cmath>

// Persistent Canvas settings. Runtime geometry/render state is not stored here.
class UICanvasComponent final : public Component {
public:
    static constexpr std::uint32_t kDataVersion = 2;

    UICanvasComponent() : Component(ComponentType::UICanvas) {}

    const sentwin::runtime::ui::UiCanvasData& data() const noexcept { return data_; }
    bool set_data(const sentwin::runtime::ui::UiCanvasData& value) noexcept {
        if (!sentwin::runtime::ui::valid_canvas_data(value)) return false;
        data_ = value;
        return true;
    }
    std::unique_ptr<Component> clone() const override {
        auto result = std::make_unique<UICanvasComponent>();
        result->data_ = data_;
        return result;
    }

private:
    sentwin::runtime::ui::UiCanvasData data_{};
};
