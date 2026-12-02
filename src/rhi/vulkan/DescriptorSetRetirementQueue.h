#pragma once

#include <cstdint>
#include <vector>

namespace sentwin::rhi::vulkan {

struct RetiredDescriptorSet {
    uintptr_t handle = 0;
    uint64_t last_use_serial = 0;
};

class DescriptorSetRetirementQueue {
public:
    void retire(uintptr_t handle, uint64_t last_use_serial) {
        if (handle == 0) return;
        retired_.push_back({handle, last_use_serial});
    }

    std::vector<uintptr_t> collect(uint64_t completed_serial) {
        std::vector<uintptr_t> ready;
        auto destination = retired_.begin();
        for (auto current = retired_.begin();
             current != retired_.end();
             ++current) {
            if (current->last_use_serial <= completed_serial) {
                ready.push_back(current->handle);
            } else {
                *destination++ = *current;
            }
        }
        retired_.erase(destination, retired_.end());
        return ready;
    }

    std::vector<uintptr_t> drain() {
        std::vector<uintptr_t> result;
        result.reserve(retired_.size());
        for (const auto& retired : retired_)
            result.push_back(retired.handle);
        retired_.clear();
        return result;
    }

    size_t size() const { return retired_.size(); }

private:
    std::vector<RetiredDescriptorSet> retired_;
};

} // namespace sentwin::rhi::vulkan
