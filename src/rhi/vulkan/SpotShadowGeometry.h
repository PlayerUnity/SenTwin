#pragma once
#include "VulkanSpotShadowDepthPass.h"
#include "VulkanTextureSystem.h"
#include <map>
namespace sentwin::rhi::vulkan {
struct SpotShadowGeometry {
    std::vector<SpotShadowDrawItem> draws;
    bool alpha_incomplete=false,overflow=false;
};
// Current resident geometry only; no loader/cache acquisition/Chunk demand.
enum class ShadowGeometryMode { Local, DirectionalOpaqueFastPath };
// Reference retains the owning-list/keyed path for A/B and equivalence checks.
enum class ShadowGeometryPath { Indexed, Reference };
// Borrowed source pointers never escape one command-recording operation. No
// leases, residency requests or persistent Scene/Component ownership.
class ShadowGeometrySnapshot {
public:
    static constexpr auto default_path=ShadowGeometryPath::Indexed;
    ShadowGeometrySnapshot(const SceneRenderData& data,VulkanTextureSystem& textures,
        ShadowGeometryPath path=default_path):data_(data),textures_(textures),path_(path){}
    ShadowGeometryPath path() const { return path_; }
    const scene::ShadowCasterList& candidates();
    // Consume the result before the next resolve: the dense storage can grow.
    const SpotShadowDrawItem* resolve(std::size_t candidate_index,ShadowGeometryMode,bool& alpha_ready);
    const SpotShadowDrawItem* resolve(const scene::ShadowCaster&,ShadowGeometryMode,bool& alpha_ready);
private:
    const SceneRenderData& data_;VulkanTextureSystem& textures_;ShadowGeometryPath path_;bool prepared_=false;
    scene::ShadowCasterList candidates_;
    std::map<GameObjectId,const ModelRenderProxy*> models_;
    std::map<GameObjectId,const SceneMeshRenderData*> meshes_;
    using RangeKey=std::tuple<GameObjectId,std::string,uint32_t,uint32_t,uint32_t>;
    std::map<RangeKey,const RenderProxyMeshRange*> ranges_;
    struct Resolved {std::optional<SpotShadowDrawItem> draw;bool bound=false,ready=false;};
    const SpotShadowDrawItem* resolve_entry(const scene::ShadowCaster&,ShadowGeometryMode,bool&,Resolved&,bool first);
    // One cheap slot per candidate, but keep expensive payloads sparse.
    std::vector<std::size_t> resolved_slots_;
    std::vector<Resolved> resolved_draws_;
    std::map<scene::ShadowCasterKey,Resolved> resolved_;
};
SpotShadowGeometry collect_spot_shadow_geometry(const SceneRenderData&,const scene::DirectionalShadowView&,VulkanTextureSystem&,
    ShadowGeometryMode = ShadowGeometryMode::Local,scene::ShadowCasterList* = nullptr,ShadowGeometrySnapshot* = nullptr);
// Same material/geometry resolution as Spot/Point, with the original opaque
// vertex-only Directional path and the existing transient Mask draw contract.
ShadowDepthPassResult record_directional_shadow_geometry(VulkanDirectionalShadowDepthPass&,VkCommandBuffer,uint32_t,
    const SceneRenderData&,const scene::DirectionalShadowView&,const ShadowMapResources&,VulkanTextureSystem&,ShadowGeometrySnapshot* = nullptr);
}
