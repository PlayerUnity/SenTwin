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
#include <limits>

namespace sentwin::assets { struct ModelContainerIndex; }
namespace sentwin::editor::preview {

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

struct ModelPreviewPayload : IAssetPreviewCpuPayload {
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
    std::size_t estimated_bytes() const noexcept override;
    std::size_t gpu_upload_bytes() const noexcept override;
};

// Owns moved immutable geometry, not a pointer-address validation cache.
// Slicing to the editable base deliberately loses this certificate.
class PreparedModelPreviewPayload final : public ModelPreviewPayload {
public:
    PreparedModelPreviewPayload(const PreparedModelPreviewPayload&) = delete;
    size_t gpu_upload_bytes() const noexcept override { return size_t(preview_bytes); }
    size_t estimated_bytes() const noexcept override {
        return ModelPreviewPayload::estimated_bytes()+sizeof(*this)-sizeof(ModelPreviewPayload)+key_.project_uuid.capacity()+key_.asset_uuid.capacity()+2;
    }
    bool validated_for(const AssetPreviewKey& key,uint64_t generation) const {
        return key==key_ && generation>=preparation_generation_ && preparation_generation_!=0;
    }
private:
    friend class ModelPreviewProvider;
    PreparedModelPreviewPayload(ModelPreviewPayload&& payload,AssetPreviewKey key,uint64_t generation)
        : ModelPreviewPayload(std::move(payload)),key_(std::move(key)),preparation_generation_(generation) {}
    AssetPreviewKey key_;
    uint64_t preparation_generation_;
};
struct ModelPreviewSizes { size_t geometry_bytes=0,retained_bytes=0; bool valid=true; };
inline ModelPreviewSizes model_preview_sizes(const ModelPreviewPayload& payload) noexcept {
    ModelPreviewSizes out;out.retained_bytes=sizeof(ModelPreviewPayload);
    const auto add=[&](size_t& total,size_t count,size_t element) {
        if(count>(std::numeric_limits<size_t>::max()-total)/element){out.valid=false;return;}
        total+=count*element;
    };
    add(out.retained_bytes,payload.draws.capacity(),sizeof(ModelPreviewDrawItem));
    for(const auto& d:payload.draws) {
        add(out.geometry_bytes,d.vertices.size(),sizeof(ModelPreviewVertex));add(out.geometry_bytes,d.indices.size(),sizeof(uint32_t));
        add(out.retained_bytes,d.vertices.capacity(),sizeof(ModelPreviewVertex));add(out.retained_bytes,d.indices.capacity(),sizeof(uint32_t));
        add(out.retained_bytes,d.mesh_uuid.capacity()+1,1);add(out.retained_bytes,d.material_uuid.capacity()+1,1);
    }
    return out;
}
inline size_t ModelPreviewPayload::estimated_bytes() const noexcept {
    const auto sizes=model_preview_sizes(*this);return sizes.valid?sizes.retained_bytes:std::numeric_limits<size_t>::max();
}
inline size_t ModelPreviewPayload::gpu_upload_bytes() const noexcept {
    const auto sizes=model_preview_sizes(*this);return sizes.valid?sizes.geometry_bytes:std::numeric_limits<size_t>::max();
}

struct ModelPreviewIndex {
    std::string model_uuid;
    Aabb bounds = Aabb::invalid();
    std::uint32_t node_count = 0;
    std::uint32_t mesh_count = 0;
    std::uint32_t chunk_count = 0;
    std::vector<std::string> material_uuids;
    uint64_t minimum_geometry_bytes=0;
    std::shared_ptr<const assets::ModelContainerIndex> container_index;
    std::optional<std::filesystem::file_time_type> source_write_time;
    std::optional<uint64_t> source_file_size;
};

// Shared pre-submit validation; no Vulkan/Scene access and no partial coverage.
bool validate_model_preview_payload(const ModelPreviewPayload&, std::string& diagnostic, const std::atomic<bool>* cancelled=nullptr);

enum class ModelPreviewLoadStatus : std::uint8_t {
    Ready,
    Loading,
    Missing,
    Deleted,
    Failed,
    BudgetExceeded,
    Cancelled,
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
    virtual std::optional<ModelPreviewIndex> read_index(std::string_view uuid,std::string& error,
        const PreviewPreparationLimits&) { return read_index(uuid,error); }
    virtual ModelPreviewLoadResult read_lowest_complete_lod(const ModelPreviewIndex& index,
        const PreviewPreparationLimits&) { return read_lowest_complete_lod(index); }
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

} // namespace sentwin::editor::preview
