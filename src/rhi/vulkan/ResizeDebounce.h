#pragma once

#include <cstdint>
#include <optional>

namespace sentwin::rhi::vulkan {

struct DebouncedExtent {
    uint32_t width = 0;
    uint32_t height = 0;

    bool valid() const { return width > 1 && height > 1; }
    bool operator==(const DebouncedExtent&) const = default;
};

class ResizeDebounce {
public:
    explicit ResizeDebounce(uint64_t stable_milliseconds = 125)
        : stable_milliseconds_(stable_milliseconds) {}

    std::optional<DebouncedExtent> update(
        DebouncedExtent requested,
        DebouncedExtent current,
        uint64_t now_milliseconds) {
        if (!requested.valid()) {
            pending_.reset();
            return std::nullopt;
        }
        if (requested == current) {
            pending_.reset();
            return std::nullopt;
        }
        // Interactive viewports commit the latest request at each safe frame
        // boundary. A zero delay must also accept the first changed sample.
        if (stable_milliseconds_ == 0) {
            pending_.reset();
            return requested;
        }
        if (!pending_ || *pending_ != requested) {
            pending_ = requested;
            last_change_milliseconds_ = now_milliseconds;
            return std::nullopt;
        }
        if (now_milliseconds < last_change_milliseconds_ ||
            now_milliseconds - last_change_milliseconds_ <
                stable_milliseconds_)
            return std::nullopt;
        const DebouncedExtent ready = *pending_;
        pending_.reset();
        return ready;
    }

    void reset() { pending_.reset(); }
    const std::optional<DebouncedExtent>& pending() const {
        return pending_;
    }

private:
    uint64_t stable_milliseconds_ = 125;
    uint64_t last_change_milliseconds_ = 0;
    std::optional<DebouncedExtent> pending_;
};

struct RenderTargetPipelineCompatibility {
    uint32_t color_format = 0;
    uint32_t depth_format = 0;
    uint32_t sample_count = 1;
    uint32_t render_pass_layout_version = 1;

    bool operator==(
        const RenderTargetPipelineCompatibility&) const = default;
};

} // namespace sentwin::rhi::vulkan
