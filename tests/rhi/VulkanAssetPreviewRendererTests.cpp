#include "rhi/vulkan/preview/VulkanAssetPreviewRenderer.h"

#include <cassert>
#include <cmath>
#include <memory>

namespace {

using namespace nexus::rhi::vulkan::preview;

template <typename T>
T fake_handle(std::uintptr_t value) {
    return reinterpret_cast<T>(value);
}

class FakeBackend final : public IPreviewRenderTargetBackend {
public:
    PreviewRenderResult create(VkPhysicalDevice, VkDevice,
        std::uint32_t size, PreviewRenderTarget& target) override {
        ++created;
        if (fail) return {PreviewRenderStatus::CreationFailed, "injected"};
        const auto base = static_cast<std::uintptr_t>(created * 32);
        target.color_image = fake_handle<VkImage>(base + 1);
        target.color_memory = fake_handle<VkDeviceMemory>(base + 2);
        target.color_view = fake_handle<VkImageView>(base + 3);
        target.depth_image = fake_handle<VkImage>(base + 4);
        target.depth_memory = fake_handle<VkDeviceMemory>(base + 5);
        target.depth_view = fake_handle<VkImageView>(base + 6);
        target.sampler = fake_handle<VkSampler>(base + 7);
        target.render_pass = fake_handle<VkRenderPass>(base + 8);
        target.framebuffer = fake_handle<VkFramebuffer>(base + 9);
        target.descriptor_set = fake_handle<VkDescriptorSet>(base + 10);
        target.size = size;
        target.descriptor = {target.sampler, target.color_view,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        return {};
    }
    void destroy(VkDevice, PreviewRenderTarget& target) override {
        ++destroyed;
        target = {};
    }

    int created = 0;
    int destroyed = 0;
    bool fail = false;
};

void test_bounds_fit_camera() {
    const Aabb bounds(glm::vec3(-2.0f, -1.0f, -0.5f),
        glm::vec3(2.0f, 1.0f, 0.5f));
    const auto camera = fit_preview_camera(bounds);
    assert(camera.valid);
    assert(camera.near_plane > 0.0f);
    assert(camera.far_plane > camera.near_plane);
    assert(camera.position.z > bounds.max.z);
    for (int column = 0; column < 4; ++column)
        for (int row = 0; row < 4; ++row) {
            assert(std::isfinite(camera.view[column][row]));
            assert(std::isfinite(camera.projection[column][row]));
        }
    assert(!fit_preview_camera(Aabb::invalid()).valid);
    nexus::editor::preview::ModelPreviewCameraSettings orbit{true,45,15,1};
    const auto rotated=orbit_preview_camera(bounds,orbit);assert(rotated.valid && rotated.position!=camera.position);
    orbit.distance_scale=.5f;const auto zoomed=orbit_preview_camera(bounds,orbit);
    assert(glm::length(zoomed.position-zoomed.target)<glm::length(rotated.position-rotated.target));
    orbit.pitch_degrees=999;assert(orbit_preview_camera(bounds,orbit).valid);
    orbit.distance_scale=0;assert(!orbit_preview_camera(bounds,orbit).valid);
    assert(!orbit_preview_camera(Aabb::invalid(),orbit).valid);
    assert(!fit_preview_camera(Aabb(glm::vec3(1.0f), glm::vec3(1.0f))).valid);
}

void test_size_classes_reuse_and_delayed_retirement() {
    auto backend = std::make_unique<FakeBackend>();
    auto* observed = backend.get();
    VulkanAssetPreviewRenderer renderer(std::move(backend));
    assert(renderer.initialize(fake_handle<VkPhysicalDevice>(1),
        fake_handle<VkDevice>(2)).success());
    assert(normalize_preview_size(1) == 64);
    assert(normalize_preview_size(65) == 128);
    assert(normalize_preview_size(200) == 256);
    assert(normalize_preview_size(500) == 512);
    assert(normalize_preview_size(513) == 0);

    PreviewGpuOutput first;
    assert(renderer.acquire(100, false, first).success());
    assert(first.size == 128 && first.descriptor_set);
    assert(observed->created == 1);
    renderer.mark_used(first.handle, 8);
    assert(renderer.retire(first.handle, 5));
    assert(renderer.collect_retired(7) == 0);
    assert(renderer.retired_count() == 1);
    assert(renderer.collect_retired(8) == 1);
    assert(observed->destroyed == 0);

    PreviewGpuOutput second;
    const auto reused = renderer.acquire(128, true, second);
    assert(reused.status == PreviewRenderStatus::NoChange);
    assert(observed->created == 1);
    assert(second.realtime);
    assert(second.handle != first.handle);
    renderer.shutdown(true);
    assert(observed->destroyed == 1);
}

void test_failure_is_structured_and_shutdown_idempotent() {
    auto backend = std::make_unique<FakeBackend>();
    auto* observed = backend.get();
    observed->fail = true;
    VulkanAssetPreviewRenderer renderer(std::move(backend));
    renderer.initialize(fake_handle<VkPhysicalDevice>(1),
        fake_handle<VkDevice>(2));
    PreviewGpuOutput output;
    const auto result = renderer.acquire(64, false, output);
    assert(result.status == PreviewRenderStatus::CreationFailed);
    assert(!result.diagnostic.empty());
    assert(!output.handle.valid());
    renderer.shutdown(true);
    renderer.shutdown(true);
}

void test_gpu_work_and_image_budgets() {
    auto backend = std::make_unique<FakeBackend>();
    VulkanAssetPreviewBudget budget;
    budget.maximum_gpu_image_bytes = 64u * 64u * 8u;
    budget.maximum_upload_bytes_per_frame = 128;
    budget.maximum_offscreen_renders_per_frame = 1;
    VulkanAssetPreviewRenderer renderer(std::move(backend), budget);
    renderer.initialize(fake_handle<VkPhysicalDevice>(1),
        fake_handle<VkDevice>(2));
    renderer.begin_frame();
    assert(renderer.reserve_gpu_work(128, 1));
    assert(!renderer.reserve_gpu_work(1, 0));
    assert(!renderer.reserve_gpu_work(0, 1));
    renderer.record_gpu_work(0.25, 0.5);
    PreviewGpuOutput first;
    assert(renderer.acquire(64, false, first).success());
    PreviewGpuOutput second;
    assert(renderer.acquire(64, false, second).status ==
        PreviewRenderStatus::BudgetExceeded);
    const auto stats = renderer.statistics();
    assert(stats.gpu_image_bytes == budget.maximum_gpu_image_bytes);
    assert(stats.upload_ms == 0.25 && stats.render_ms == 0.5);
    renderer.shutdown(true);
}

} // namespace

int main() {
    {
        VulkanAssetPreviewRenderer renderer(std::make_unique<FakeBackend>());
        assert(renderer.initialize(fake_handle<VkPhysicalDevice>(1),fake_handle<VkDevice>(2)).success());
        std::vector<PreviewGpuOutput> outputs;
        for(int i=0;i<35;++i) {
            PreviewGpuOutput output;assert(renderer.acquire(64,false,output).success());
            renderer.mark_used(output.handle,100);outputs.push_back(output);
        }
        for(const auto& output:outputs)assert(renderer.retire(output.handle,1));
        assert(renderer.collect_retired(99)==0);
        assert(renderer.collect_retired(100)==32 && renderer.retired_count()==3);
        assert(renderer.collect_retired(100)==3 && renderer.retired_count()==0);
        renderer.shutdown(true);
    }
    test_bounds_fit_camera();
    test_size_classes_reuse_and_delayed_retirement();
    test_failure_is_structured_and_shutdown_idempotent();
    test_gpu_work_and_image_budgets();
    return 0;
}
