#pragma once
#include "../EnvironmentBinding.h"

#include "PreviewRenderTarget.h"
#include "../../../assets/core/AssetBounds.h"
#include "../../../editor/preview/AssetPreviewTypes.h"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <vector>
#include <span>
#include "../../../editor/preview/ModelPreviewProvider.h"

namespace sentwin::editor::preview { class AssetPreviewService; }
namespace sentwin::rhi::vulkan { class VulkanViewDisplaySystem; }

namespace sentwin::rhi::vulkan::preview {

struct PreviewCamera {
    glm::vec3 position{0.0f, 0.0f, 3.0f};
    glm::vec3 target{0.0f};
    glm::mat4 view{1.0f};
    glm::mat4 projection{1.0f};
    float near_plane = 0.01f;
    float far_plane = 100.0f;
    bool valid = false;
};

PreviewCamera fit_preview_camera(const Aabb& bounds,
    float vertical_fov_degrees = 35.0f) noexcept;
PreviewCamera orbit_preview_camera(const Aabb&,const editor::preview::ModelPreviewCameraSettings&) noexcept;

struct PreviewLighting {
    glm::vec3 direction{-0.45f, -0.75f, -0.5f};
    glm::vec3 color{1.0f};
    float intensity = 3.5f;
    glm::vec3 ambient{0.12f};
};

struct PreviewGpuOutput {
    editor::preview::AssetPreviewHandle handle;
    VkDescriptorSet descriptor_set = VK_NULL_HANDLE;
    VkDescriptorImageInfo descriptor{};
    std::uint32_t size = 0;
    bool realtime = false;
    bool ready = false;
    VkImage image = VK_NULL_HANDLE; // Renderer-owned, not transferable ownership.
};

struct PreviewDrawReport {
    uint32_t indexed_draw_count=0;
    uint64_t triangle_count=0;
    uint64_t submission_serial=0;
    bool recorded=false;
};
struct PreviewMaterialDraw {
    VkDescriptorSetLayout texture_layout{};
    VkDescriptorSet texture_set{};
    glm::vec4 factors{};
    bool blend=false,double_sided=false;
    std::span<const uint32_t> display_vertex,display_fragment;
    EnvironmentImages environment;
    EnvironmentUniform environment_parameters;
};

struct VulkanAssetPreviewBudget {
    std::size_t maximum_gpu_image_bytes = 128u * 1024u * 1024u;
    std::size_t maximum_upload_bytes_per_frame = 8u * 1024u * 1024u;
    std::size_t maximum_offscreen_renders_per_frame = 4;
    std::size_t maximum_gpu_geometry_bytes = 64u * 1024u * 1024u;
};

struct VulkanAssetPreviewStatistics {
    std::size_t gpu_image_bytes = 0;
    std::size_t in_flight = 0;
    std::uint64_t evicted = 0;
    double upload_ms = 0.0;
    double render_ms = 0.0;
    size_t gpu_geometry_bytes = 0;
    uint64_t full_geometry_validations = 0;
};

class VulkanAssetPreviewRenderer {
public:
    explicit VulkanAssetPreviewRenderer(
        std::unique_ptr<IPreviewRenderTargetBackend> backend = {},
        VulkanAssetPreviewBudget budget = {});
    ~VulkanAssetPreviewRenderer();

    PreviewRenderResult initialize(VkPhysicalDevice physical_device,
        VkDevice device);
    PreviewRenderResult acquire(std::uint32_t requested_size,
        bool realtime, PreviewGpuOutput& output);
    void begin_frame() noexcept;
    // Called outside any Scene render pass, on the rendering thread. Serial is
    // the caller's existing graphics submission/Fence serial; no private wait.
    PreviewRenderResult record_model(VkCommandBuffer, editor::preview::AssetPreviewHandle,
        const editor::preview::ModelPreviewPayload&, std::span<const uint32_t> vertex_spirv,
        std::span<const uint32_t> fragment_spirv, uint64_t submission_serial, PreviewDrawReport&,
        uint64_t gpu_session_id=0,const editor::preview::ModelPreviewCameraSettings& camera={},const PreviewMaterialDraw* material=nullptr,
        const editor::preview::AssetPreviewKey* request_key=nullptr,uint64_t request_generation=0);
    PreviewRenderResult admit_model_geometry(const editor::preview::ModelPreviewPayload&,
        size_t& geometry_bytes,const editor::preview::AssetPreviewKey* = nullptr,uint64_t generation=0);
    static bool allow_deferred_attempt(uint32_t& attempts) noexcept;
    size_t material_pipeline_count() const {return material_pipelines_.size();}
    size_t material_display_pipeline_count() const {return material_display_?1u:0u;}
    PreviewRenderResult completed_output(editor::preview::AssetPreviewHandle,
        uint64_t completed_submission_serial, PreviewGpuOutput&);
    PreviewRenderResult publish_completed_output(editor::preview::AssetPreviewService&,
        const editor::preview::AssetPreviewKey&, uint64_t request_generation,
        editor::preview::AssetPreviewHandle, uint64_t completed_submission_serial);
    bool reserve_gpu_work(std::size_t upload_bytes,
        std::size_t offscreen_render_count = 1) noexcept;
    void record_gpu_work(double upload_ms, double render_ms) noexcept;
    void mark_used(editor::preview::AssetPreviewHandle handle,
        std::uint64_t submission_serial);
    bool retire(editor::preview::AssetPreviewHandle handle,
        std::uint64_t submission_serial);
    std::size_t collect_retired(std::uint64_t completed_serial);
    void shutdown(bool device_idle);

    const PreviewLighting& lighting() const noexcept { return lighting_; }
    std::size_t target_count() const noexcept { return targets_.size(); }
    std::size_t retired_count() const noexcept { return retired_.size(); }
    VulkanAssetPreviewStatistics statistics() const noexcept;

private:
    // Declared first so resource destructors can still use the owned backend.
    std::unique_ptr<IPreviewRenderTargetBackend> backend_;
    struct ModelResources;
    struct MaterialPipeline;
    std::map<unsigned,std::unique_ptr<MaterialPipeline>> material_pipelines_;
    std::map<uint64_t,std::unique_ptr<ModelResources>> model_resources_;
    std::map<uint64_t,uint64_t> submission_sessions_;
    struct RetiredTarget {
        PreviewRenderTarget target;
        std::uint64_t retire_after_serial = 0;
    };

    VkPhysicalDevice physical_device_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    std::map<std::uint64_t, PreviewRenderTarget> targets_;
    std::map<std::uint32_t, std::vector<PreviewRenderTarget>> available_;
    std::vector<RetiredTarget> retired_;
    PreviewLighting lighting_;
    VulkanAssetPreviewBudget budget_;
    std::size_t upload_bytes_this_frame_ = 0;
    std::size_t renders_this_frame_ = 0;
    std::uint64_t evicted_ = 0;
    double upload_ms_ = 0.0;
    double render_ms_ = 0.0;
    // Disjoint from shared RGBA upload handles; never alias a Texture binding.
    std::uint64_t next_handle_id_ = uint64_t{1} << 63;
    bool initialized_ = false;
    size_t geometry_bytes_ = 0;
    size_t material_hdr_bytes_ = 0;
    std::unique_ptr<VulkanViewDisplaySystem> material_display_;
    uint64_t full_geometry_validations_ = 0;
};

} // namespace sentwin::rhi::vulkan::preview
