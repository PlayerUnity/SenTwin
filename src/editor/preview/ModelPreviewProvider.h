#pragma once

#include "IAssetPreviewProvider.h"
#include "../../assets/core/AssetBounds.h"

#include <glm/glm.hpp>

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace nexus::editor::preview {

struct ModelPreviewVertex {
    glm::vec3 position{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    glm::vec2 uv{0.0f};
};

struct ModelPreviewDrawItem {
    std::string mesh_uuid;
    std::string material_uuid;
    std::uint32_t chunk_index = 0;
    std::uint32_t lod = 0;
    glm::mat4 transform{1.0f};
    std::vector<ModelPreviewVertex> vertices;
    std::vector<std::uint32_t> indices;
    bool material_missing = false;
    bool double_sided = false;
    bool mirrored = false;
    glm::vec4 base_color{0.7f,0.7f,0.7f,1.f};
    float metallic=0.f, roughness=0.5f;
};

struct ModelPreviewPayload final : IAssetPreviewCpuPayload {
    Aabb bounds = Aabb::invalid();
    std::vector<ModelPreviewDrawItem> draws;
    bool complete_outline = false;
    bool cache_hit = false;
    double model_preview_header_ms = 0.0;
    double low_lod_read_ms = 0.0;
    std::uint64_t preview_bytes = 0;
    std::uint32_t node_count = 0;
    std::uint32_t mesh_count = 0;
    std::uint32_t material_count = 0;
    std::uint32_t chunk_count = 0;
    std::uint32_t lod_count = 0;
    std::uint32_t meshlet_count = 0;
    std::size_t estimated_bytes() const noexcept override {
        return static_cast<std::size_t>(preview_bytes);
    }
};

struct ModelPreviewIndex {
    std::string model_uuid;
    Aabb bounds = Aabb::invalid();
    std::uint32_t node_count = 0;
    std::uint32_t mesh_count = 0;
    std::uint32_t chunk_count = 0;
    std::vector<std::string> material_uuids;
};

// Shared pre-submit validation; no Vulkan/Scene access and no partial coverage.
bool validate_model_preview_payload(const ModelPreviewPayload&, std::string& diagnostic);

enum class ModelPreviewLoadStatus : std::uint8_t {
    Ready,
    Loading,
    Missing,
    Deleted,
    Failed,
};

struct ModelPreviewLoadResult {
    ModelPreviewLoadStatus status = ModelPreviewLoadStatus::Failed;
    std::shared_ptr<ModelPreviewPayload> payload;
    std::string diagnostic;
};

class IModelPreviewAssetSource {
public:
    virtual ~IModelPreviewAssetSource() = default;
    virtual std::optional<ModelPreviewIndex> read_index(
        std::string_view model_uuid, std::string& error) = 0;
    // Must return exactly one lowest complete outline LOD per model chunk.
    // Implementations may satisfy this from the CPU/GPU cache, but must not
    // load LOD0 or Meshlet streams merely for preview generation.
    virtual ModelPreviewLoadResult read_lowest_complete_lod(
        const ModelPreviewIndex& index) = 0;
};

class ModelPreviewProvider final : public IAssetPreviewProvider {
public:
    explicit ModelPreviewProvider(
        std::shared_ptr<IModelPreviewAssetSource> source);
    AssetPreviewType preview_type() const noexcept override;
    std::string_view provider_name() const noexcept override;
    AssetPreviewCpuResult prepare_cpu(
        const AssetPreviewRequest& request) override;

private:
    std::shared_ptr<IModelPreviewAssetSource> source_;
};

} // namespace nexus::editor::preview
