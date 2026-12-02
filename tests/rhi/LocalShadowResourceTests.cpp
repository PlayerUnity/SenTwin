#include "rhi/vulkan/VulkanLocalShadowResources.h"
#include "rhi/vulkan/PointShadowBinding.h"
#include "rhi/vulkan/PointShadowDepthDependency.h"
#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <set>
using namespace sentwin::rhi::vulkan;
using namespace sentwin::scene;
namespace {
void check(bool b){if(!b)throw std::runtime_error("Local shadow resource check failed");}
template<class T>T handle(std::uintptr_t n){return reinterpret_cast<T>(n);}
struct Backend:IDirectionalShadowResourceBackend {
    std::uint64_t attempts=0,destroyed=0,fail_at=0,bytes_override=0;std::set<VkImage> live;
    ShadowMapResourceResult create(VkPhysicalDevice p,VkDevice d,std::uint32_t r,std::uint32_t f,ShadowMapResources& out)override{return create_bounded(p,d,r,f,UINT64_MAX,out);}
    ShadowMapResourceResult create_bounded(VkPhysicalDevice,VkDevice,std::uint32_t r,std::uint32_t f,std::uint64_t remaining,ShadowMapResources& out)override {
        ++attempts;if(attempts==fail_at)return {ShadowMapResourceStatus::CreationFailed,"Injected failure"};
        const auto bytes=bytes_override?bytes_override:std::uint64_t(r)*r*4;
        if(bytes>remaining)return {ShadowMapResourceStatus::BudgetExceeded,"Actual requirement over budget"};
        auto base=attempts*16;out.depth_image=handle<VkImage>(base+1);out.depth_memory=handle<VkDeviceMemory>(base+2);
        out.depth_view=handle<VkImageView>(base+3);out.sampler=handle<VkSampler>(base+4);out.raw_sampler=handle<VkSampler>(base+5);
        out.render_pass=handle<VkRenderPass>(base+6);out.framebuffer=handle<VkFramebuffer>(base+7);out.resolution=r;out.allocated_bytes=bytes;
        out.frame_last_use_serial.assign(f,0);out.descriptor={out.sampler,out.depth_view,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
        live.insert(out.depth_image);return {};
    }
    void destroy(VkDevice,ShadowMapResources& out)override {if(out.valid()){check(live.erase(out.depth_image)==1);++destroyed;}out={};}
};
LocalLightRenderData light(std::string id,LocalLightKind kind=LocalLightKind::Spot) {
    LocalLightRenderData out;out.game_object_id=GameObjectId(id);out.kind=kind;out.component_identity=1;
    out.light.shadow.cast_shadows=true;return out;
}
void arbitration() {
    auto backend=std::make_unique<Backend>();auto* b=backend.get();VulkanLocalShadowResources pool(std::move(backend));
    check(pool.initialize(handle<VkPhysicalDevice>(1),handle<VkDevice>(2),2));
    std::vector<LocalLightRenderData> lights;
    for(int i=6;i>=0;--i)lights.push_back(light("spot:"+std::to_string(i)));
    lights.push_back(light("point:b",LocalLightKind::Point));lights.push_back(light("point:a",LocalLightKind::Point));
    pool.update(lights,1,1,1,1,0);check(pool.statistics().selected==5 && pool.statistics().faces==10 && pool.statistics().budget_dropped==4);
    auto first=*pool.token(GameObjectId("spot:0"),LocalLightKind::Spot);
    check(!pool.token(GameObjectId("spot:6"),LocalLightKind::Spot) && pool.token(GameObjectId("point:a"),LocalLightKind::Point));
    check(pool.statistics().images==11 && !pool.descriptor(first)); // no uninitialized image publication
    check(!pool.complete_faces(first,1));
    const auto attempts=b->attempts;std::reverse(lights.begin(),lights.end());pool.update(lights,1,1,2,2,0);
    auto stable=*pool.token(GameObjectId("spot:0"),LocalLightKind::Spot);check(stable.slot==first.slot && stable.generation==first.generation && b->attempts==attempts);
    check(!pool.complete_faces(first,1)); // old content generation
    for(auto& l:lights)if(l.game_object_id==GameObjectId("spot:0"))l.active=false;
    pool.update(lights,1,1,3,3,0);check(!pool.token(GameObjectId("spot:0"),LocalLightKind::Spot));
    check(pool.statistics().retired_images==1 && pool.statistics().images==12);
    pool.collect(2);check(pool.statistics().retired_images==1);pool.collect(3);check(pool.statistics().retired_images==0);
    pool.update(lights,2,2,3,4,3);check(!pool.complete_faces(stable,1));
    pool.reset(5);pool.collect(4);check(pool.statistics().selected==0 && pool.statistics().images>1);
    pool.collect(5);check(pool.statistics().images==1);pool.shutdown(true);check(b->live.empty() && pool.statistics().allocated_bytes==0);
    pool.shutdown(true);check(pool.statistics().images==0); // duplicate cleanup
}
void failure_and_bounds() {
    auto backend=std::make_unique<Backend>();auto* b=backend.get();VulkanLocalShadowResources pool(std::move(backend));
    check(pool.initialize(handle<VkPhysicalDevice>(1),handle<VkDevice>(2),2));
    std::vector lights{light("point",LocalLightKind::Point)};pool.update(lights,1,1,1,1,0);
    const auto old=*pool.token(GameObjectId("point"),LocalLightKind::Point);pool.mark_used(old,10);
    b->fail_at=b->attempts+3;lights[0].light.shadow.resolution=1024;pool.update(lights,1,1,2,2,0);
    check(pool.status(old.slot)==LocalShadowStatus::AllocationFailed && pool.statistics().images==7 && pool.statistics().retired_images==0);
    const auto attempts=b->attempts;for(int i=0;i<2000;++i)pool.update(lights,1,1,2,3,0);check(b->attempts==attempts);
    lights[0].light.shadow.resolution=256;pool.update(lights,1,1,3,4,0);check(pool.statistics().retired_images==6);
    pool.collect(9);check(pool.statistics().retired_images==6);pool.collect(10);check(pool.statistics().retired_images==0);
    for(int n=0;n<50;++n) {
        lights[0].game_object_id=GameObjectId("point:"+std::to_string(n));pool.update(lights,1,1,4+n,11+n,10);
        check(pool.statistics().images<=pool.kMaxImages && pool.statistics().allocated_bytes<=pool.kTotalBudget);
    }
    pool.collect(1000);pool.update(lights,1,1,54,1001,1000);check(pool.statistics().selected==1 && pool.statistics().images==7);
    const auto stable_attempts=b->attempts;
    for(std::uint64_t i=0;i<1000;++i){lights[0].light.shadow.strength=.5f+float(i)*.0001f;pool.update(lights,1,1,55+i,1002+i,1000);}
    check(b->attempts==stable_attempts && pool.statistics().images==7); // parameter drags do not allocate maps
    pool.shutdown(true);check(b->live.empty());
    auto oversized=std::make_unique<Backend>();auto* over=oversized.get();over->bytes_override=8ull<<20;
    VulkanLocalShadowResources limited(std::move(oversized));check(limited.initialize(handle<VkPhysicalDevice>(1),handle<VkDevice>(2),2));
    std::vector many{light("a"),light("b"),light("c"),light("d"),light("p",LocalLightKind::Point)};
    limited.update(many,1,1,1,1,0);const auto before=over->attempts;
    for(int n=0;n<2000;++n)limited.update(many,1,1,1,2,0);
    check(over->attempts==before && limited.statistics().allocated_bytes<=limited.kCurrentBudget && limited.statistics().images<=limited.kMaxImages);
    for(int i=0;i<3;++i)many[i].active=false;
    limited.update(many,1,1,2,3,0); // Current room freed, but retired allocations not yet released.
    check(limited.status(4)==LocalShadowStatus::Allocated && limited.statistics().selected==2 &&
        limited.statistics().allocated_bytes-limited.statistics().retired_bytes<=limited.kCurrentBudget);
    limited.shutdown(true);check(over->live.empty());
    auto broken=std::make_unique<Backend>();auto* broken_state=broken.get();broken_state->fail_at=1;
    VulkanLocalShadowResources unavailable(std::move(broken));
    check(!unavailable.initialize(handle<VkPhysicalDevice>(1),handle<VkDevice>(2),2) && unavailable.statistics().images==0);
    unavailable.update(many,1,1,1,1,0);unavailable.shutdown(true);check(broken_state->live.empty());
}
void component_replacement() {
    auto backend=std::make_unique<Backend>();auto* b=backend.get();VulkanLocalShadowResources pool(std::move(backend));
    check(pool.initialize(handle<VkPhysicalDevice>(1),handle<VkDevice>(2),2));
    std::vector lights{light("same-object")};pool.update(lights,1,1,1,1,0);
    const auto old=*pool.token(lights[0].game_object_id,LocalLightKind::Spot);
    auto another=std::make_unique<Backend>();VulkanLocalShadowResources twin(std::move(another));
    check(twin.initialize(handle<VkPhysicalDevice>(1),handle<VkDevice>(2),2));twin.update(lights,1,1,1,1,0);
    check(twin.token(lights[0].game_object_id,LocalLightKind::Spot)->owner!=old.owner && !twin.complete_faces(old,1) && twin.statistics().stale_results==1);
    twin.shutdown(true);
    lights[0].component_identity=2;pool.update(lights,1,1,2,2,0);
    const auto fresh=*pool.token(lights[0].game_object_id,LocalLightKind::Spot);
    check(fresh.generation!=old.generation && !pool.complete_faces(old,1) && pool.statistics().retired_images==1);
    pool.collect(1);check(pool.statistics().retired_images==1);pool.collect(2);check(pool.statistics().retired_images==0);
    lights[0].light.shadow.cast_shadows=false;pool.update(lights,1,1,3,3,2);
    check(!pool.token(lights[0].game_object_id,LocalLightKind::Spot) && pool.statistics().selected==0);
    pool.shutdown(true);check(b->live.empty());
}
void resolution_retry() {
    auto backend=std::make_unique<Backend>();auto* b=backend.get();VulkanLocalShadowResources pool(std::move(backend));
    check(pool.initialize(handle<VkPhysicalDevice>(1),handle<VkDevice>(2),2));std::vector lights{light("retry")};
    pool.update(lights,1,1,1,1,0);b->fail_at=b->attempts+1;
    lights[0].light.shadow.resolution=1024;pool.update(lights,1,1,2,2,0);
    const auto attempts=b->attempts;check(pool.status(0)==LocalShadowStatus::AllocationFailed);
    lights[0].light.shadow.resolution=512;pool.update(lights,1,1,3,3,0);
    check(pool.status(0)==LocalShadowStatus::Allocated && b->attempts==attempts);
    lights[0].light.shadow.resolution=1024;pool.update(lights,1,1,4,4,0);
    check(pool.status(0)==LocalShadowStatus::Allocated && b->attempts==attempts+1);
    pool.shutdown(true);check(b->live.empty());
}
}
int main()try{
    VkPhysicalDeviceLimits l{};l.maxPerStageDescriptorSamplers=l.maxPerStageDescriptorSampledImages=l.maxDescriptorSetSamplers=l.maxDescriptorSetSampledImages=22;
    l.maxPerStageDescriptorUniformBuffers=l.maxDescriptorSetUniformBuffers=6;l.maxPerStageResources=28;
    check(supports_point_shadow_sampling(l));l.maxPerStageDescriptorSamplers=21;check(!supports_point_shadow_sampling(l));l.maxPerStageDescriptorSamplers=22;
    l.maxPerStageDescriptorSampledImages=16;check(!supports_point_shadow_sampling(l));
    SpotShadowDrawItem item;item.geometry_identity=1;auto original=point_shadow_dependency(item);
    item.material.base_color={.1f,.2f,.3f,.4f};item.material.roughness=.2f;item.material.emissive={9,8,7};check(point_shadow_dependency(item)==original);
    item.geometry_identity=2;check(point_shadow_dependency(item)!=original);item.geometry_identity=1;
    item.material.alpha_mode=sentwin::assets::AlphaMode::Mask;original=point_shadow_dependency(item);item.material.alpha_cutoff=.1f;check(point_shadow_dependency(item)!=original);
    item.material.base_color_texture_ref.uuid="alpha";item.alpha_generation=1;original=point_shadow_dependency(item);item.alpha_generation=2;check(point_shadow_dependency(item)!=original);
    PointShadowCandidateDependency a{point_shadow_dependency(item),glm::vec3(-1),glm::vec3(1)},b=a;
    b.maximum.x=2;check(a!=b);b=a;b.draw.lod++;check(a!=b);
    b=a;b.draw.model[3].x+=1;check(a!=b);b=a;b.draw.uv_set++;check(a!=b);
    b=a;b.draw.key.game_object_id=GameObjectId("different-caster");check(a!=b);
    {
        auto backend=std::make_unique<Backend>();auto* b=backend.get();VulkanLocalShadowResources pool(std::move(backend));
        check(pool.initialize(handle<VkPhysicalDevice>(1),handle<VkDevice>(2),2));auto p=light("point",LocalLightKind::Point);
        pool.update({&p,1},1,1,1,1,0);const auto before=*pool.token(p.game_object_id,p.kind);const auto attempts=b->attempts;
        p.light.intensity=0;p.light.color={0,1,0};p.light.shadow.strength=0;p.light.shadow.depth_bias=.01f;
        pool.update({&p,1},1,1,2,2,0);const auto after=*pool.token(p.game_object_id,p.kind);
        check(after.generation==before.generation&&b->attempts==attempts);
        pool.update({&p,1},1,1,2,3,0,false);check(!pool.token(p.game_object_id,p.kind));pool.collect(3);check(pool.statistics().images==1);pool.shutdown(true);
    }
    arbitration();failure_and_bounds();component_replacement();resolution_retry();std::cout<<"Local shadow stable slots/budgets/atomic bundle/failure/serial retirement, receiver profile and precise depth dependencies passed\n";return 0;}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
