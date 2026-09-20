#include "editor/preview/ModelPreviewProvider.h"

#include <cassert>
#include <memory>

namespace {

using namespace nexus::editor::preview;

class FakeSource final : public IModelPreviewAssetSource {
public:
    std::optional<ModelPreviewIndex> read_index(
        std::string_view uuid, std::string& error) override {
        if (deleted || uuid != index.model_uuid) {
            error = "model deleted";
            return std::nullopt;
        }
        return index;
    }
    ModelPreviewLoadResult read_lowest_complete_lod(
        const ModelPreviewIndex&) override {
        if (loading) return {ModelPreviewLoadStatus::Loading, {}, "loading"};
        if (deleted) return {ModelPreviewLoadStatus::Deleted, {}, "deleted"};
        return {ModelPreviewLoadStatus::Ready,
            std::make_shared<ModelPreviewPayload>(payload), {}};
    }

    ModelPreviewIndex index;
    ModelPreviewPayload payload;
    bool loading = false;
    bool deleted = false;
};

AssetPreviewRequest request() {
    AssetPreviewRequest value;
    value.key.project_uuid = "project";
    value.key.asset_uuid = "model";
    value.key.artifact_generation = 4;
    value.key.preview_type = AssetPreviewType::Model;
    value.key.width = value.key.height = 128;
    value.key.preview_settings_generation = 1;
    value.asset_type = nexus::assets::AssetType::Model;
    value.request_generation = 7;
    return value;
}

ModelPreviewDrawItem draw(std::string mesh, std::uint32_t chunk,
    std::uint32_t lod) {
    ModelPreviewDrawItem value;
    value.mesh_uuid = std::move(mesh);
    value.chunk_index = chunk;
    value.lod = lod;
    value.vertices.resize(3);
    value.indices = {0, 1, 2};
    value.vertices[0].position={-1.f,-1.f,0.f};
    value.vertices[1].position={1.f,-1.f,0.f};
    value.vertices[2].position={0.f,1.f,0.f};
    return value;
}

std::shared_ptr<FakeSource> source(std::uint32_t chunks) {
    auto value = std::make_shared<FakeSource>();
    value->index.model_uuid = "model";
    value->index.bounds = Aabb(glm::vec3(-2.0f), glm::vec3(2.0f));
    value->index.chunk_count = chunks;
    value->index.mesh_count = chunks > 1 ? 2 : 1;
    value->payload.bounds = value->index.bounds;
    value->payload.complete_outline = true;
    for (std::uint32_t i = 0; i < chunks; ++i)
        value->payload.draws.push_back(draw(
            i % 2 ? "mesh-b" : "mesh-a", i, 3));
    return value;
}

void test_small_and_large_complete_low_lod() {
    for (const auto count : {1u, 80u}) {
        auto data = source(count);
        ModelPreviewProvider provider(data);
        const auto result = provider.prepare_cpu(request());
        assert(result.ready_for_gpu());
        auto payload = std::dynamic_pointer_cast<const ModelPreviewPayload>(
            result.render_payload);
        assert(payload && payload->draws.size() == count);
        assert(payload->complete_outline);
        assert(payload->preview_bytes > 0);
        for (const auto& item : payload->draws) assert(item.lod == 3);
    }
}

void test_multi_mesh_and_missing_material_fallback() {
    auto data = source(2);
    data->payload.draws[0].material_uuid = "missing-material";
    data->payload.draws[0].material_missing = true;
    data->payload.draws[0].double_sided = true;
    data->payload.draws[1].mirrored = true;
    ModelPreviewProvider provider(data);
    const auto result = provider.prepare_cpu(request());
    assert(result.ready_for_gpu());
    const auto payload = std::dynamic_pointer_cast<const ModelPreviewPayload>(
        result.render_payload);
    assert(payload->draws[0].material_missing);
    assert(payload->draws[0].double_sided);
    assert(payload->draws[1].mirrored);
}

void test_partial_loading_deleted_and_duplicate_rejected() {
    auto data = source(3);
    ModelPreviewProvider provider(data);
    data->loading = true;
    assert(provider.prepare_cpu(request()).state == AssetPreviewState::Cancelled);
    data->loading = false;
    data->payload.complete_outline = false;
    assert(provider.prepare_cpu(request()).state == AssetPreviewState::Failed);
    data->payload.complete_outline = true;
    data->payload.draws[2].mesh_uuid = data->payload.draws[0].mesh_uuid;
    data->payload.draws[2].chunk_index = data->payload.draws[0].chunk_index;
    assert(provider.prepare_cpu(request()).state == AssetPreviewState::Failed);
    data->deleted = true;
    const auto deleted = provider.prepare_cpu(request());
    assert(deleted.state == AssetPreviewState::Failed);
    assert(deleted.error.type == AssetPreviewErrorType::ArtifactMissing);
}

} // namespace

int main() {
    test_small_and_large_complete_low_lod();
    test_multi_mesh_and_missing_material_fallback();
    test_partial_loading_deleted_and_duplicate_rejected();
    auto data=source(2);ModelPreviewProvider provider(data);
    data->payload.draws[0].indices[0]=999;
    assert(provider.prepare_cpu(request()).state==AssetPreviewState::Failed);
    data->payload.draws[0].indices={0,1};
    assert(provider.prepare_cpu(request()).state==AssetPreviewState::Failed);
    data->payload.draws[0].indices={0,1,2};data->payload.draws.pop_back();
    assert(provider.prepare_cpu(request()).state==AssetPreviewState::Failed);
    return 0;
}
