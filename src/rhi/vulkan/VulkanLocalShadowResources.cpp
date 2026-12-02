#include "VulkanLocalShadowResources.h"
#include "../../scene/LocalLightViewBuilder.h"
#include <algorithm>
#include <limits>

namespace sentwin::rhi::vulkan {
VulkanLocalShadowResources::VulkanLocalShadowResources(std::unique_ptr<IDirectionalShadowResourceBackend> backend)
    :backend_(backend?std::move(backend):make_shadow_resource_backend()){}
VulkanLocalShadowResources::~VulkanLocalShadowResources(){shutdown(false);}
bool VulkanLocalShadowResources::initialize(VkPhysicalDevice physical,VkDevice device,std::uint32_t frames) {
    if(device_ || !frames)return false;physical_=physical;device_=device;frames_=frames;
    auto result=backend_->create_bounded(physical,device,256,frames,kCurrentBudget,fallback_.resource);
    if(!result.success() || !fallback_.resource.valid() || !fallback_.resource.allocated_bytes || fallback_.resource.allocated_bytes>kCurrentBudget) {
        backend_->destroy(device_,fallback_.resource);return false;
    }
    statistics_.allocated_bytes=fallback_.resource.allocated_bytes;statistics_.images=1;return true;
}
void VulkanLocalShadowResources::destroy(Map& map) {
    if(!map.resource.valid())return;
    statistics_.allocated_bytes-=map.resource.allocated_bytes;--statistics_.images;
    backend_->destroy(device_,map.resource);map={};
}
void VulkanLocalShadowResources::retire(std::vector<Map> maps,std::uint64_t serial) {
    if(maps.empty())return;
    for(const auto& m:maps){serial=std::max(serial,m.last_use);statistics_.retired_bytes+=m.resource.allocated_bytes;++statistics_.retired_images;}
    retired_.push_back({std::move(maps),serial});
}
void VulkanLocalShadowResources::collect(std::uint64_t completed) {
    for(auto i=retired_.begin();i!=retired_.end();) {
        if(i->serial>completed){++i;continue;}
        for(auto& m:i->maps){statistics_.retired_bytes-=m.resource.allocated_bytes;--statistics_.retired_images;destroy(m);}
        i=retired_.erase(i);
    }
}
void VulkanLocalShadowResources::reset(std::uint64_t serial) {
    for(auto& s:slots_){retire(std::move(s.maps),serial);s={};}
    scope_=lifetime_=source_generation_=0;statistics_.selected=statistics_.faces=statistics_.budget_dropped=0;
}
void VulkanLocalShadowResources::allocate(Slot& slot) {
    if(!fallback_.resource.valid() || !slot.id.valid())return;
    if(!slot.maps.empty() && slot.maps[0].resource.resolution==slot.resolution) {
        slot.status=LocalShadowStatus::Allocated;slot.attempted_resolution=0;return;
    }
    if(slot.attempted_resolution==slot.resolution && slot.status==LocalShadowStatus::AllocationFailed)return;
    if(slot.status==LocalShadowStatus::WaitingBudget && slot.blocked_bytes==statistics_.allocated_bytes-statistics_.retired_bytes &&
        slot.blocked_images==statistics_.images && slot.blocked_resolution==slot.resolution)return;
    const auto waiting=[&]{slot.status=LocalShadowStatus::WaitingBudget;slot.blocked_bytes=statistics_.allocated_bytes-statistics_.retired_bytes;
        slot.blocked_images=statistics_.images;slot.blocked_resolution=slot.resolution;};
    const std::size_t faces=slot.kind==scene::LocalLightKind::Point?6:1;
    const auto current=statistics_.allocated_bytes-statistics_.retired_bytes;
    // Candidates coexist with all current maps until publication, and retired
    // allocations keep consuming the hard total/image cap until completion.
    if(current>=kCurrentBudget || statistics_.allocated_bytes>=kTotalBudget || statistics_.images+faces>kMaxImages){waiting();return;}
    auto available=std::min(kCurrentBudget-current,kTotalBudget-statistics_.allocated_bytes);
    std::vector<Map> candidate;candidate.reserve(faces);
    for(std::size_t face=0;face<faces;++face) {
        Map map;++statistics_.allocation_attempts;
        const auto result=backend_->create_bounded(physical_,device_,slot.resolution,frames_,available,map.resource);
        if(!result.success()) {
            for(auto& m:candidate)destroy(m);
            slot.status=result.status==ShadowMapResourceStatus::BudgetExceeded?LocalShadowStatus::WaitingBudget:LocalShadowStatus::AllocationFailed;
            if(slot.status==LocalShadowStatus::WaitingBudget)waiting();
            if(slot.status==LocalShadowStatus::AllocationFailed){slot.attempted_resolution=slot.resolution;++statistics_.allocation_failures;}
            return;
        }
        if(!map.resource.valid() || !map.resource.allocated_bytes || map.resource.allocated_bytes>available) {
            backend_->destroy(device_,map.resource);for(auto& m:candidate)destroy(m);
            slot.status=LocalShadowStatus::AllocationFailed;slot.attempted_resolution=slot.resolution;++statistics_.allocation_failures;return;
        }
        available-=map.resource.allocated_bytes;statistics_.allocated_bytes+=map.resource.allocated_bytes;++statistics_.images;
        candidate.push_back(std::move(map));
    }
    retire(std::move(slot.maps),0);slot.maps=std::move(candidate);slot.ready=false;
    slot.generation=++next_generation_;slot.status=LocalShadowStatus::Allocated;slot.attempted_resolution=0;
}
void VulkanLocalShadowResources::update(std::span<const scene::LocalLightRenderData> lights,std::uint64_t scope,std::uint64_t lifetime,
    std::uint64_t generation,std::uint64_t submission,std::uint64_t completed,bool allow_point) {
    collect(completed);if(!device_ || !fallback_.resource.valid())return;
    if(!scope || !lifetime){reset(submission);return;}
    if(scope_!=scope || lifetime_!=lifetime){reset(submission);scope_=scope;lifetime_=lifetime;}
    if(source_generation_!=generation || !generation || allow_point_!=allow_point) {
        allow_point_=allow_point;
        source_generation_=generation;
        std::array<const scene::LocalLightRenderData*,kSlots> chosen{};
        statistics_.selected=statistics_.faces=statistics_.budget_dropped=0;
        // The extraction source is already capped at 1024; also cap direct
        // callers so preparation cannot grow with historical Scene resources.
        for(const auto& light:lights.first(std::min(lights.size(),scene::local_light_source_limit))) {
            if(!light.active || !light.game_object_id.valid() || !light.component_identity || !scene::valid_local_light(light) ||
                !light.light.shadow.cast_shadows ||
                (light.kind==scene::LocalLightKind::Point?!allow_point:(light.light.shadow.strength<=0 || light.light.intensity<=0)) ||
                !scene::valid_local_light_transform(light.world_transform))continue;
            const auto first=light.kind==scene::LocalLightKind::Point?kSpotSlots:0;
            const auto last=light.kind==scene::LocalLightKind::Point?kSlots:kSpotSlots;
            auto* candidate=&light;
            for(auto i=first;i<last && candidate;++i)if(!chosen[i] || scene::local_light_key_less(*candidate,*chosen[i]))std::swap(candidate,chosen[i]);
            if(candidate)++statistics_.budget_dropped;
        }
        // Keep existing winning keys in their physical slots despite a newly
        // inserted lower ID. Only new winners take a vacated slot.
        auto pending=chosen;
        for(std::size_t i=0;i<kSlots;++i) {
            auto& s=slots_[i];const scene::LocalLightRenderData* found=nullptr;
            for(auto& p:pending)if(p && p->game_object_id==s.id && p->kind==s.kind && p->component_identity==s.component){found=p;p=nullptr;break;}
            if(found){s.resolution=found->light.shadow.resolution;s.content=generation;s.ready=false;continue;}
            retire(std::move(s.maps),submission);s={};
        }
        for(const auto* light:pending)if(light) {
            const auto first=light->kind==scene::LocalLightKind::Point?kSpotSlots:0;
            const auto last=light->kind==scene::LocalLightKind::Point?kSlots:kSpotSlots;
            for(auto i=first;i<last;++i)if(!slots_[i].id.valid()) {
                auto& s=slots_[i];s.id=light->game_object_id;s.kind=light->kind;s.component=light->component_identity;
                s.generation=++next_generation_;s.content=generation;s.resolution=light->light.shadow.resolution;break;
            }
        }
        for(const auto& s:slots_)if(s.id.valid()){++statistics_.selected;statistics_.faces+=s.kind==scene::LocalLightKind::Point?6:1;}
    }
    for(auto& s:slots_)allocate(s);
}
void VulkanLocalShadowResources::record_initialization(VkCommandBuffer command,std::uint64_t serial) {
    const auto clear=[&](Map& m){if(!m.resource.valid() || m.initialized)return;
        const VkClearValue value{.depthStencil={1,0}};VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        begin.renderPass=m.resource.render_pass;begin.framebuffer=m.resource.framebuffer;
        begin.renderArea.extent={m.resource.resolution,m.resource.resolution};begin.clearValueCount=1;begin.pClearValues=&value;
        vkCmdBeginRenderPass(command,&begin,VK_SUBPASS_CONTENTS_INLINE);vkCmdEndRenderPass(command);m.initialized=true;m.last_use=serial;
    };
    clear(fallback_);for(auto& slot:slots_)for(auto& map:slot.maps)clear(map);
}
bool VulkanLocalShadowResources::matches(const LocalShadowToken& t) const {
    return t.owner==owner_ && t.slot<kSlots && scope_==t.scope && lifetime_==t.lifetime && slots_[t.slot].id.valid() &&
        slots_[t.slot].generation==t.generation && slots_[t.slot].content==t.content_generation;
}
std::optional<LocalShadowToken> VulkanLocalShadowResources::token(const GameObjectId& id,scene::LocalLightKind kind) const {
    for(std::uint32_t i=0;i<kSlots;++i)if(slots_[i].id==id && slots_[i].kind==kind && id.valid())return LocalShadowToken{scope_,lifetime_,slots_[i].generation,slots_[i].content,i,owner_};
    return {};
}
const VkDescriptorImageInfo* VulkanLocalShadowResources::descriptor(const LocalShadowToken& token,std::size_t face) const {
    if(matches(token)){const auto& s=slots_[token.slot];if(s.ready && face<s.maps.size() && s.maps[face].initialized)return &s.maps[face].resource.descriptor;}
    return fallback_.initialized?&fallback_.resource.descriptor:nullptr;
}
bool VulkanLocalShadowResources::complete_faces(const LocalShadowToken& token,std::uint32_t mask) {
    if(!matches(token)){++statistics_.stale_results;return false;}
    auto& s=slots_[token.slot];const auto count=s.kind==scene::LocalLightKind::Point?6u:1u;
    if(s.maps.size()!=count || mask!=((1u<<count)-1) || !std::all_of(s.maps.begin(),s.maps.end(),[](const auto& m){return m.initialized;}))return false;
    s.ready=true;return true;
}
void VulkanLocalShadowResources::mark_used(const LocalShadowToken& token,std::uint64_t serial) {
    if(matches(token))for(auto& map:slots_[token.slot].maps)map.last_use=std::max(map.last_use,serial);
}
void VulkanLocalShadowResources::shutdown(bool idle) {
    reset(0);
    if(!idle)return; // Caller must retain this owner until original GPU drain.
    collect(UINT64_MAX);destroy(fallback_);device_={};physical_={};frames_=0;
}
}
