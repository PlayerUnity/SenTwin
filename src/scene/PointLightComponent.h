#pragma once

#include "Component.h"
#include "LocalLightData.h"
#include <atomic>

namespace sentwin::scene {

class PointLightComponent final : public Component {
public:
    PointLightComponent() : Component(ComponentType::PointLight), identity_(++next_identity_) {}
    std::uint64_t instance_identity() const noexcept { return identity_; }
    const PointLightData& data() const noexcept { return data_; }
    bool set_data(const PointLightData& value) noexcept {
        if (!valid_local_light(value)) return false;
        data_ = value;
        return true;
    }
    std::unique_ptr<Component> clone() const override {
        auto result = std::make_unique<PointLightComponent>();
        result->data_ = data_;
        return result;
    }
private:
    inline static std::atomic<std::uint64_t> next_identity_{0};
    std::uint64_t identity_;
    PointLightData data_;
};

} // namespace sentwin::scene
