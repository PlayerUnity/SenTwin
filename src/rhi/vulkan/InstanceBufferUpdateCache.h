#pragma once

#include <glm/glm.hpp>

#include <cassert>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <type_traits>
#include <vector>

namespace sentwin::rhi::vulkan {

// Transform Generation is a coarse fast path. On a miss compare the actual
// RenderProxy matrix, so one dirty object does not recompute every normal matrix.
template<class Instance>
bool update_instance_transform(Instance& data, const glm::mat4& transform) {
    if (data.model == transform) return false;
    data.model = transform;
    data.normal_matrix = glm::transpose(glm::inverse(transform));
    return true;
}

// Layout misses can move a draw item between batches. Keep normal matrices and
// the value revision when the stable draw identity and all GPU fields agree;
// a new material template must not accidentally inherit the old value revision.
template<class Instance>
bool prepare_instance_value(Instance& data, const glm::mat4& transform,
                            const Instance* previous) {
    const bool same_transform = previous && previous->model == transform;
    if (same_transform) {
        data.model = previous->model;
        data.normal_matrix = previous->normal_matrix;
    } else {
        update_instance_transform(data, transform);
    }
    return same_transform && data.base_color == previous->base_color &&
        data.material_factors == previous->material_factors;
}

// CPU metadata for the EXISTING persistently mapped buffers, not another buffer
// or resource owner. Revisions identify exact immutable instance values across
// both views. Each image slot remembers its own last writes, including offsets
// overwritten by a different view on an intervening frame.
class InstanceBufferUpdateCache {
public:
    void reset(size_t slots) {
        written_.assign(slots, {});
        writable_slot_ = invalid_slot;
        // Do not recycle revisions while CPU layout caches might still exist.
    }
    // Caller must have waited the fence for this swapchain image. This does not
    // wait or infer completion; VulkanRenderer owns synchronization.
    void begin_writable_slot(size_t slot) {
        assert(slot < written_.size());
        writable_slot_ = slot;
    }
    uint64_t new_revision() {
        assert(next_revision_ != std::numeric_limits<uint64_t>::max());
        return ++next_revision_;
    }
    template<class Instance>
    size_t write(size_t slot, size_t first, std::span<const Instance> values,
                 std::span<const uint64_t> revisions, Instance* mapped) {
        static_assert(std::is_trivially_copyable_v<Instance>);
        assert(slot == writable_slot_ && slot < written_.size());
        assert(values.size() == revisions.size());
        auto& stamps = written_[slot];
        if (stamps.size() < first + values.size())
            stamps.resize(first + values.size(), 0);
        size_t copied = 0;
        size_t i = 0;
        while (i < values.size()) {
            assert(revisions[i] != 0);
            if (stamps[first + i] == revisions[i]) { ++i; continue; }
            const size_t begin = i;
            do {
                stamps[first + i] = revisions[i];
                ++i;
            } while (i < values.size() && stamps[first + i] != revisions[i]);
            const size_t bytes = (i - begin) * sizeof(Instance);
            std::memcpy(mapped + first + begin, values.data() + begin, bytes);
            copied += bytes;
        }
        return copied;
    }
private:
    static constexpr size_t invalid_slot = std::numeric_limits<size_t>::max();
    size_t writable_slot_ = invalid_slot;
    uint64_t next_revision_ = 0;
    std::vector<std::vector<uint64_t>> written_;
};

} // namespace sentwin::rhi::vulkan
