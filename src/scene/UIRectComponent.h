#pragma once

#include "Component.h"
#include "../runtime/ui/RuntimeUiTypes.h"

#include <cmath>
#include <cstdint>
#include <memory>

// Persistent Rect values only. Cached layout is never serialized.
class UIRectComponent final : public Component {
public:
    static constexpr std::uint32_t kDataVersion = 1;

    UIRectComponent() : Component(ComponentType::UIRect) {}

    const sentwin::runtime::ui::UiRectData& data() const noexcept { return data_; }
    bool set_data(const sentwin::runtime::ui::UiRectData& value) noexcept {
        const auto finite = [](sentwin::runtime::ui::UiVec2 v) {
            return std::isfinite(v.x) && std::isfinite(v.y);
        };
        const auto normalized = [&](sentwin::runtime::ui::UiVec2 v) {
            return finite(v) && v.x >= 0.0f && v.x <= 1.0f &&
                v.y >= 0.0f && v.y <= 1.0f;
        };
        if (!normalized(value.anchor_min) || !normalized(value.anchor_max) ||
            !normalized(value.pivot) || !finite(value.anchored_position) ||
            !finite(value.size_delta) || !finite(value.minimum_size) || !std::isfinite(value.rotation_degrees) ||
            value.anchor_min.x > value.anchor_max.x ||
            value.anchor_min.y > value.anchor_max.y ||
            value.minimum_size.x < 0.0f || value.minimum_size.y < 0.0f)
            return false;
        if (data_.enabled == value.enabled && data_.anchor_min == value.anchor_min &&
            data_.anchor_max == value.anchor_max && data_.pivot == value.pivot &&
            data_.anchored_position == value.anchored_position &&
            data_.size_delta == value.size_delta &&
            data_.minimum_size == value.minimum_size && data_.rotation_degrees == value.rotation_degrees)
            return true;
        data_ = value;
        dirty_ = true;
        ++layout_generation_;
        return true;
    }
    bool layout_dirty() const noexcept { return dirty_; }
    std::uint64_t layout_generation() const noexcept { return layout_generation_; }
    void clear_layout_dirty() noexcept { dirty_ = false; }

    std::unique_ptr<Component> clone() const override {
        auto result = std::make_unique<UIRectComponent>();
        result->data_ = data_;
        return result;
    }

private:
    sentwin::runtime::ui::UiRectData data_{};
    bool dirty_ = true;
    std::uint64_t layout_generation_ = 1;
};
