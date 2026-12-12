#include "rhi/vulkan/VulkanDirectionalShadowSystem.h"
#include "rhi/vulkan/VulkanDirectionalShadowDepthPass.h"

#include <iostream>
#include <glm/gtc/matrix_transform.hpp>

using namespace sentwin::rhi::vulkan;

namespace {

template <typename T>
T handle(std::uintptr_t value) {
    return reinterpret_cast<T>(value);
}

class FakeBackend final : public IDirectionalShadowResourceBackend {
public:
    ShadowMapResourceResult create(
        VkPhysicalDevice, VkDevice, std::uint32_t resolution,
        std::uint32_t frames, ShadowMapResources& output) override {
        ++create_count;
        if (fail_next) {
            fail_next = false;
            return {ShadowMapResourceStatus::CreationFailed,
                    "Injected allocation failure"};
        }
        const auto base = static_cast<std::uintptr_t>(create_count * 16);
        output.depth_image = handle<VkImage>(base + 1);
        output.depth_memory = handle<VkDeviceMemory>(base + 2);
        output.depth_view = handle<VkImageView>(base + 3);
        output.sampler = handle<VkSampler>(base + 4);
        output.raw_sampler = handle<VkSampler>(base + 7);
        output.render_pass = handle<VkRenderPass>(base + 5);
        output.framebuffer = handle<VkFramebuffer>(base + 6);
        output.depth_format = VK_FORMAT_D32_SFLOAT;
        output.resolution = resolution;
        output.hardware_compare = compare_supported;
        output.frame_last_use_serial.assign(frames, 0);
        output.descriptor = {output.sampler, output.depth_view,
            VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
        output.raw_descriptor = {output.raw_sampler, output.depth_view,
            VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
        return {};
    }

    void destroy(VkDevice, ShadowMapResources& resources) override {
        if (resources.valid()) ++destroy_count;
        resources = {};
    }

    int create_count = 0;
    int destroy_count = 0;
    bool fail_next = false;
    bool compare_supported = true;
};

bool require(bool value, const char* message) {
    if (!value) std::cerr << "FAILED: " << message << '\n';
    return value;
}

} // namespace

int main() {
    bool passed = true;
    {
        auto fallback_backend = std::make_unique<FakeBackend>();
        FakeBackend* fallback_observed = fallback_backend.get();
        fallback_observed->fail_next = true;
        VulkanDirectionalShadowSystem fallback_system(
            std::move(fallback_backend));
        const auto fallback_result = fallback_system.initialize(
            VK_NULL_HANDLE, VK_NULL_HANDLE, 4096, 2);
        passed &= require(fallback_result.success() &&
            fallback_system.enabled() &&
            fallback_system.resources().resolution == 1024 &&
            fallback_system.descriptor_image_info() != nullptr,
            "initial allocation failure did not create a descriptor-safe fallback");
        fallback_system.shutdown(true);
    }
    auto backend = std::make_unique<FakeBackend>();
    FakeBackend* observed = backend.get();
    VulkanDirectionalShadowSystem system(std::move(backend));

    auto result = system.initialize(
        VK_NULL_HANDLE, VK_NULL_HANDLE, 2048, 2);
    passed &= require(result.success() && system.enabled(),
        "initial resource description is committed");
    passed &= require(system.resources().resolution == 2048 &&
        system.resources().frame_last_use_serial.size() == 2 &&
        system.descriptor_image_info() != nullptr,
        "resolution, per-frame state and descriptor are exposed");

    system.mark_used(0, 7);
    passed &= require(system.request_resolution(4096).success() &&
        system.commit_pending(5).success(),
        "resolution request commits a complete replacement");
    passed &= require(system.resources().resolution == 4096 &&
        system.retired_count() == 1,
        "old image enters the retired queue");
    passed &= require(system.collect_retired(6) == 0 &&
        system.collect_retired(7) == 1,
        "last use serial protects old descriptors and images");

    observed->fail_next = true;
    passed &= require(system.request_resolution(1024).success() &&
        system.commit_pending(9).status ==
            ShadowMapResourceStatus::CreationFailed,
        "allocation failure is structured");
    passed &= require(system.enabled() &&
        system.resources().resolution == 4096 &&
        system.retired_count() == 0,
        "creation failure preserves the last descriptor-safe resource");
    passed &= require(system.collect_retired(9) == 0,
        "failed replacement does not retire a descriptor still in use");

    passed &= require(system.request_resolution(1234).status ==
        ShadowMapResourceStatus::InvalidResolution,
        "unsupported resolution is rejected without allocation");
    system.shutdown(true);
    system.shutdown(true);
    passed &= require(observed->destroy_count == 2,
        "shutdown is idempotent and destroys each resource once");

    sentwin::scene::ShadowCasterList casters;
    const auto key_a = sentwin::scene::ShadowCasterKey{
        GameObjectId::from_string("primitive"), "mesh:primitive:cube",
        sentwin::scene::kWholeMeshShadowChunkIndex};
    const auto key_b = sentwin::scene::ShadowCasterKey{
        GameObjectId::from_string("chunk-instance"), "mesh:model", 3};
    casters.casters.push_back({key_a});
    casters.casters.push_back({key_b});
    const VkBuffer vertex = handle<VkBuffer>(101);
    const VkBuffer index = handle<VkBuffer>(102);
    ShadowGpuDrawItem primitive{key_a, vertex, 0, index, 0,
        VK_INDEX_TYPE_UINT16, 0, 36, 0, glm::mat4(1.0f)};
    ShadowGpuDrawItem chunk{key_b, vertex, 0, index, 0,
        VK_INDEX_TYPE_UINT16, 0, 36, 0,
        glm::scale(glm::mat4(1.0f), glm::vec3(-1.0f, 1.0f, 1.0f))};
    chunk.double_sided = true;
    ShadowGpuDrawItem duplicate = chunk;
    ShadowGpuDrawItem missing = primitive;
    missing.caster_key = key_b;
    missing.vertex_buffer = VK_NULL_HANDLE;
    const std::vector<ShadowGpuDrawItem> draw_items{
        primitive, chunk, duplicate, missing};
    ShadowDepthPassStatistics statistics;
    const auto batches = VulkanDirectionalShadowDepthPass::build_batches(
        casters, draw_items, statistics);
    passed &= require(batches.size() == 2 &&
        batches[0].raster_profile == 0 && batches[1].raster_profile == 2,
        "Single-sided and double-sided instances sharing geometry need distinct raster batches");
    passed &= require(statistics.shadow_draw_batches == 2 &&
        statistics.duplicate_items == 1 &&
        statistics.rejected_items == 1 &&
        statistics.triangle_estimate == 24,
        "duplicate items are rejected and triangle estimates include instances");
    chunk.double_sided = false;
    const std::array mirrored_items{primitive, chunk};
    const auto mirrored_batches = VulkanDirectionalShadowDepthPass::build_batches(casters, mirrored_items, statistics);
    passed &= require(mirrored_batches.size() == 2 && mirrored_batches[1].raster_profile == 1,
        "Mirrored single-sided geometry must keep its authored front face");
    return passed ? 0 : 1;
}
