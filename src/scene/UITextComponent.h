#pragma once

#include "Component.h"
#include "../runtime/ui/RuntimeUiTypes.h"

#include <memory>
#include <cmath>

// Persistent text values only; glyphs and GPU resources belong to Runtime UI.
class UITextComponent final : public Component {
public:
    static constexpr std::uint32_t kDataVersion = 1;
    UITextComponent() : Component(ComponentType::UIText) {}
    const sentwin::runtime::ui::UiTextData& data() const noexcept { return data_; }
    bool set_data(const sentwin::runtime::ui::UiTextData& value) {
        const auto c = value.color;
        if (value.utf8_text.size() > 65536 || value.font_ref.uuid.size() > 256 ||
            !std::isfinite(value.font_size) || value.font_size < 1.0f ||
            value.font_size > 256.0f || !std::isfinite(c.r) ||
            !std::isfinite(c.g) || !std::isfinite(c.b) || !std::isfinite(c.a) ||
            c.r < 0 || c.r > 1 || c.g < 0 || c.g > 1 ||
            c.b < 0 || c.b > 1 || c.a < 0 || c.a > 1 ||
            static_cast<int>(value.horizontal_align) > 2 ||
            static_cast<int>(value.vertical_align) > 2) return false;
        data_ = value;
        return true;
    }
    std::unique_ptr<Component> clone() const override {
        auto result = std::make_unique<UITextComponent>();
        result->data_ = data_;
        return result;
    }
private:
    sentwin::runtime::ui::UiTextData data_{};
};
