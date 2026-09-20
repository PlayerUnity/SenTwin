#include "PreviewRenderTarget.h"

#include "../../../VulkanBufferUtils.h"

#include <array>
#include <exception>

namespace nexus::rhi::vulkan::preview {

std::uint32_t normalize_preview_size(std::uint32_t requested) noexcept {
    if (requested == 0 || requested > 512) return 0;
    if (requested <= 64) return 64;
    if (requested <= 128) return 128;
    if (requested <= 256) return 256;
    return 512;
}

} // namespace nexus::rhi::vulkan::preview
