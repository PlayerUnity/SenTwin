#pragma once

namespace nexus::rhi::vulkan {

struct MultiDrawIndirectCapability {
    bool supported = false;
    bool enabled = false;
};

constexpr MultiDrawIndirectCapability resolve_multi_draw_indirect_capability(
    bool supported,
    bool requested) {
    return {supported, supported && requested};
}

using DrawIndirectCountCapability = MultiDrawIndirectCapability;

constexpr DrawIndirectCountCapability resolve_draw_indirect_count_capability(
    bool core_supported,
    bool extension_supported,
    bool requested) {
    const bool supported = core_supported || extension_supported;
    return {supported, supported && requested};
}

} // namespace nexus::rhi::vulkan
