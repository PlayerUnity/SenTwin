#pragma once

#include "Component.h"
#include "LocalLightData.h"
#include <atomic>

namespace sentwin::scene {

class SpotLightComponent final : public Component {
public:
    SpotLightComponent() : Component(ComponentType::SpotLight), identity_(++next_identity_) {}
    std::uint64_t instance_identity() const noexcept { return identity_; }
    const SpotLightData& data() const noexcept { return data_; }
    // Validate the entire cone before publishing either angle.
    bool set_data(const SpotLightData& value) noexcept {
        if (!valid_local_light(value)) return false;
        data_ = value;
        return true;
    }
    std::unique_ptr<Component> clone() const override {
        auto result = std::make_unique<SpotLightComponent>();
        result->data_ = data_;
        return result;
    }
private:
    inline static std::atomic<std::uint64_t> next_identity_{0};
    std::uint64_t identity_;
    SpotLightData data_;
};

} // namespace sentwin::scene
