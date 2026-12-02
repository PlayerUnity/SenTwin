#pragma once

#include "UITextComponent.h"
#include <atomic>

// Configuration only; no current value, focus, cursor or platform subscription.
class UIInputFieldComponent final : public Component {
public:
    static constexpr std::uint32_t kDataVersion = 2;
    UIInputFieldComponent() : Component(ComponentType::UIInputField), identity_(++next_identity_) {}
    const sentwin::runtime::ui::UiInputFieldData& data() const noexcept { return data_; }
    std::uint64_t instance_identity() const noexcept { return identity_; }
    bool set_data(const sentwin::runtime::ui::UiInputFieldData& value) {
        if (value.max_graphemes > 65536 || !std::isfinite(value.padding) ||
            value.padding < 0 || value.padding > 256 || value.placeholder.size() > 65536 ||
            value.initial_text.size() > 65536 || (value.password && !value.initial_text.empty()) ||
            value.initial_text.find('\0') != std::string::npos ||
            value.placeholder.find('\0') != std::string::npos) return false;
        UITextComponent probe;
        sentwin::runtime::ui::UiTextData text;
        text.font_size = value.font_size;
        text.color = value.text_color;
        if (!probe.set_data(text)) return false;
        text.color = value.background_color;
        if (!probe.set_data(text)) return false;
        data_ = value;
        return true;
    }
    std::unique_ptr<Component> clone() const override {
        auto result = std::make_unique<UIInputFieldComponent>();
        result->data_ = data_;
        return result;
    }
private:
    inline static std::atomic<std::uint64_t> next_identity_{0};
    const std::uint64_t identity_;
    sentwin::runtime::ui::UiInputFieldData data_;
};
