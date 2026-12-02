#include "VulkanPointShadowSystem.h"
#include "GpuTimestampRecorder.h"
#include "SpotShadowGeometry.h"
#include "../../core/FrameDiagnostics.h"
#include <algorithm>
#include "../../VulkanBufferUtils.h"
#include <cstring>
#include <stdexcept>

namespace sentwin::rhi::vulkan {
bool VulkanPointShadowSystem::initialize(VkPhysicalDevice physical,VkDevice device,std::uint32_t frames,
    VkDescriptorSetLayout material,const ShadowMapResources& fallback,const std::filesystem::path& shaders,std::string* error) {
    cleanup();
    if(!frames || limits_.faces>6 || limits_.instances>VulkanSpotShadowDepthPass::kMaxInstances || !fallback.valid()) {
        if(error)*error="Invalid bounded Point shadow generation profile or fallback";return false;
    }
    initialized_=pass_.initialize(physical,device,frames,fallback.render_pass,material,shaders,error);
    if(initialized_)frames_=frames;
    return initialized_;
}
void VulkanPointShadowSystem::cancel(VulkanLocalShadowResources& resources) {
    if(token_)resources.invalidate_ready(*token_);
    token_.reset();view_={};statistics_={};cache_valid_=false;depth_token_.reset();dependencies_={};candidate_dependencies_.clear();
}
void VulkanPointShadowSystem::cleanup() {
    if(device_){for(auto& view:buffers_)for(auto& b:view){if(b.mapped)vkUnmapMemory(device_,b.memory);if(b.buffer)vkDestroyBuffer(device_,b.buffer,nullptr);if(b.memory)vkFreeMemory(device_,b.memory,nullptr);}
        if(sampler_)vkDestroySampler(device_,sampler_,nullptr);}
    buffers_={};device_={};sampler_={};receiver_supported_=false;cache_valid_=false;depth_token_.reset();dependencies_={};candidate_dependencies_.clear();redraws_=cache_hits_=0;
    pass_.cleanup();initialized_=false;frames_=0;token_.reset();view_={};statistics_={};
}
void VulkanPointShadowSystem::record(VkCommandBuffer command,std::uint32_t frame,const SceneRenderData& data,
    std::uint64_t lifetime,std::uint64_t serial,VulkanLocalShadowResources& resources,VulkanTextureSystem& textures,bool enabled,GpuTimestampRecorder* timestamps,ShadowGeometrySnapshot* shared) {
    if(token_)resources.invalidate_ready(*token_);
    token_.reset();view_={};statistics_={};statistics_.serial=serial;statistics_.caster_generation=data.generation;
    statistics_.redraws=redraws_;statistics_.cache_hits=cache_hits_;
    using S=PointShadowGenerationState;
    // Pool owns complete six-map bundles and their serial retirement.
    for(const auto& light:data.local_lights)if(light.kind==scene::LocalLightKind::Point) {
        if(auto t=resources.token(light.game_object_id,light.kind)){token_=t;break;}
    }
    if(token_)resources.invalidate_ready(*token_);
    if(!enabled)return;
    if(!initialized_){statistics_.state=S::Unavailable;return;}
    if(frame>=frames_){statistics_.state=S::Invalid;return;}
    if(!token_){statistics_.state=S::NoBudget;return;}
    if(token_->scope!=data.extraction_scope||token_->lifetime!=lifetime||token_->content_generation!=data.local_lighting_generation) {
        statistics_.state=S::Waiting;return;
    }
    const auto found=std::find_if(data.local_lights.begin(),data.local_lights.end(),[&](const auto& l){
        return l.kind==scene::LocalLightKind::Point&&resources.token(l.game_object_id,l.kind)==token_;});
    if(found==data.local_lights.end() || !found->active || !found->light.shadow.cast_shadows) {
        statistics_.state=S::Disabled;return;
    }
    current_light_=*found;
    view_=scene::build_point_shadow_view(*found);
    if(!view_.valid){statistics_.state=S::Invalid;return;}
    if(limits_.faces<6){statistics_.state=S::Capacity;return;}
    for(std::size_t f=0;f<6;++f)if(!resources.target(*token_,f)){
        statistics_.state=resources.status(token_->slot)==LocalShadowStatus::AllocationFailed?S::AllocationFailed:S::NoBudget;return;
    }
    statistics_.resolution=resources.target(*token_)->resolution;
    // Admit the ENTIRE group before GPU recording. No partial set is carried
    // across frames, even when the instance/alpha/face budget is exhausted.
    std::array<SpotShadowGeometry,6> geometry;
    std::array<std::vector<PointShadowCasterDependency>,6> dependencies;
    ShadowGeometrySnapshot local(data,textures);auto* candidates=shared?shared:&local;
    bool same_view=cache_valid_&&depth_token_&&depth_token_->owner==token_->owner&&depth_token_->scope==token_->scope&&
        depth_token_->lifetime==token_->lifetime&&depth_token_->generation==token_->generation&&depth_token_->slot==token_->slot;
    if(same_view)for(unsigned f=0;f<6;++f)if(depth_view_.faces[f].light_view_projection!=view_.faces[f].light_view_projection)same_view=false;
    // One current-value pass, not six filtered lists. The padded axis cube
    // encloses ALL conservative 90.02-degree face frusta, including corners.
    // Disjoint changes are harmless; unknown/changed values conservatively miss.
    std::vector<PointShadowCandidateDependency> candidate_dependencies;
    candidate_dependencies.reserve(std::min(candidates->candidates().casters.size(),size_t(limits_.instances)));
    bool same_candidates=false;
    const glm::vec3 radius(view_.far_plane*1.001f);
    const Aabb influence(view_.position-radius,view_.position+radius);
    // At extreme world-coordinate/Range ratios the float frusta cannot prove
    // this tight spatial exclusion. Fall back to ALL current candidates.
    const bool reliable_influence=influence.valid()&&
        glm::all(glm::lessThanEqual(glm::abs(view_.position),glm::vec3(view_.far_plane*1024.f)));
    {
        core::diagnostics::DetailScope compare(core::diagnostics::Stage::PointShadowCompare);
        const auto& current=candidates->candidates().casters;
        for(std::size_t i=0;i<current.size();++i){
            const auto& caster=current[i];
            core::diagnostics::count(core::diagnostics::Counter::ShadowDependencyCandidateVisit);
            if(reliable_influence&&(glm::any(glm::lessThan(caster.world_bounds.max,influence.min))||
                glm::any(glm::greaterThan(caster.world_bounds.min,influence.max))))continue;
            bool ready;const auto* draw=candidates->resolve(i,ShadowGeometryMode::Local,ready);
            if(!ready){statistics_.state=S::AlphaUnavailable;return;}
            if(!draw)continue;
            if(candidate_dependencies.size()>=limits_.instances){statistics_.state=S::Capacity;return;}
            core::diagnostics::count(core::diagnostics::Counter::PointShadowDependencyVisit);
            candidate_dependencies.push_back({point_shadow_dependency(*draw),caster.world_bounds.min,caster.world_bounds.max});
        }
        core::diagnostics::count(core::diagnostics::Counter::PointShadowCompareCalls);
        same_candidates=same_view&&candidate_dependencies==candidate_dependencies_;
    }
    auto reuse=[&]{
        statistics_.depth_reused=true;statistics_.cache_hits=++cache_hits_;statistics_.complete_mask=63;statistics_.face_casters=cached_casters_;
        for(auto count:cached_casters_)statistics_.casters+=count;
        if(cache_empty_)statistics_.state=S::NoCasters;
        else statistics_.state=resources.complete_faces(*token_,63)?S::Ready:S::Waiting;
        resources.mark_used(*token_,serial);
    };
    if(same_candidates){
        core::diagnostics::count(core::diagnostics::Counter::PointShadowEarlyReuse);reuse();return;
    }
    std::size_t instances=0;
    for(std::size_t f=0;f<6;++f) {
        geometry[f]=collect_spot_shadow_geometry(data,view_.faces[f],textures,ShadowGeometryMode::Local,nullptr,candidates);
        if(geometry[f].alpha_incomplete){statistics_.state=S::AlphaUnavailable;return;}
        if(geometry[f].overflow || geometry[f].draws.size()>limits_.instances-instances) {
            statistics_.state=S::Capacity;return;
        }
        instances+=geometry[f].draws.size();
        dependencies[f].reserve(geometry[f].draws.size());
        for(const auto& item:geometry[f].draws){core::diagnostics::count(core::diagnostics::Counter::PointShadowDependencyVisit);dependencies[f].push_back(point_shadow_dependency(item));}
    }
    // Color/intensity/receiver bias/strength and broad Scene revisions are NOT
    // depth dependencies. Compare exact draw provenance, residency/ranges,
    // transforms and Mask content, rather than a hash or a pointer alone.
    bool same_depth=false;
    {core::diagnostics::DetailScope compare(core::diagnostics::Stage::PointShadowCompare);
    core::diagnostics::count(core::diagnostics::Counter::PointShadowCompareCalls);
    same_depth=same_view && dependencies==dependencies_;}
    if(same_depth) {
        candidate_dependencies_=std::move(candidate_dependencies);reuse();return;
    }
    cache_valid_=false; // no old cache may survive a partial overwrite
    resources.record_initialization(command,serial);pass_.begin_frame(frame);
    statistics_.redraws=++redraws_;
    bool success=true;
    for(std::size_t f=0;f<6;++f) {
        GpuTimestampScope timestamp(timestamps,command,gd::GpuPass::PointShadow,
            {gd::GpuView::Shared,std::hash<GameObjectId>{}(found->game_object_id),token_->generation,data.generation,uint32_t(f),statistics_.resolution,statistics_.resolution});
        const auto result=pass_.execute(command,view_.faces[f].light_view_projection,*resources.target(*token_,f),geometry[f].draws);
        timestamp.finish(result.success);
        resources.mark_used(*token_,serial);++statistics_.faces_recorded;
        statistics_.face_casters[f]=result.statistics.caster_count;
        statistics_.casters+=result.statistics.caster_count;statistics_.draw_calls+=result.statistics.shadow_draw_calls;
        if(result.success)statistics_.complete_mask|=1u<<f;else success=false;
    }
    if(!success || statistics_.complete_mask!=63){statistics_.state=S::Capacity;return;}
    dependencies_=std::move(dependencies);depth_token_=token_;depth_view_=view_;cached_casters_=statistics_.face_casters;
    candidate_dependencies_=std::move(candidate_dependencies);
    cache_empty_=statistics_.draw_calls==0;cache_valid_=true;
    if(cache_empty_){statistics_.state=S::NoCasters;return;}
    statistics_.state=resources.complete_faces(*token_,63)?S::Ready:S::Waiting;
}
void VulkanPointShadowSystem::initialize_receiver(VkPhysicalDevice physical,VkDevice device,std::size_t images,bool supported) {
    if(device_)throw std::logic_error("Point shadow receiver must be cleaned up before reinitialization");
    receiver_supported_=supported;if(!supported)return;
    device_=device;
    try {
        VkPhysicalDeviceProperties properties{};vkGetPhysicalDeviceProperties(physical,&properties);
        if(!supports_point_shadow_sampling(properties.limits))throw std::runtime_error("Point shadow receiver profile exceeds device limits");
        VkSamplerCreateInfo s{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};s.magFilter=s.minFilter=VK_FILTER_NEAREST;
        s.mipmapMode=VK_SAMPLER_MIPMAP_MODE_NEAREST;s.addressModeU=s.addressModeV=s.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        check_vk(vkCreateSampler(device,&s,nullptr,&sampler_),"Point shadow nearest sampler");
        for(auto& view:buffers_){view.resize(images);for(auto& b:view){create_vulkan_buffer(physical,device,sizeof(PointShadowUniform),VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,b.buffer,b.memory);
            check_vk(vkMapMemory(device,b.memory,0,VK_WHOLE_SIZE,0,&b.mapped),"Point shadow uniform");const PointShadowUniform empty;std::memcpy(b.mapped,&empty,sizeof(empty));}}
    }catch(...){cleanup();throw;}
}
void VulkanPointShadowSystem::write_view(std::size_t view,std::size_t image,VkDescriptorSet set,const scene::LocalLightStatistics& lights,
    const ShadowMapResources& fallback,VulkanLocalShadowResources& resources,uint64_t serial) {
    if(!receiver_supported_||!device_||view>=2||image>=buffers_[view].size()||!fallback.valid())return;
    PointShadowUniform u;std::array<VkDescriptorImageInfo,6> images;
    images.fill({sampler_,fallback.depth_view,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL});
    if(statistics_.state==PointShadowGenerationState::Ready&&token_&&resources.ready(*token_)) {
        bool complete=true;for(unsigned f=0;f<6;++f)if(!resources.target(*token_,f))complete=false;
        if(complete)for(uint32_t i=0;i<std::min<uint32_t>(lights.uploaded,scene::local_light_upload_limit);++i) {
            if(lights.selected_kinds[i]!=scene::LocalLightKind::Point||lights.selected_ids[i]!=current_light_.game_object_id)continue;
            for(unsigned f=0;f<6;++f){u.world_to_shadow[f]=view_.faces[f].world_to_shadow;
                images[f]={sampler_,resources.target(*token_,f)->depth_view,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};}
            const auto& settings=current_light_.light.shadow;u.position_range={view_.position,current_light_.light.range};
            u.parameters={settings.strength,settings.depth_bias,settings.normal_bias,1.f/statistics_.resolution};
            u.state={view_.near_plane,view_.far_plane,1,float(i+1)};resources.mark_used(*token_,serial);break;
        }
    }
    auto& buffer=buffers_[view][image];std::memcpy(buffer.mapped,&u,sizeof(u));
    write_point_shadow_binding(device_,set,{buffer.buffer,0,sizeof(u)},images);
}
scene::PointShadowStatus VulkanPointShadowSystem::status(const scene::LocalLightRenderData& light,uint64_t scope,uint64_t lifetime) const {
    using S=scene::PointShadowState;using G=PointShadowGenerationState;
    if(!light.light.shadow.cast_shadows||light.light.shadow.strength<=0)return {S::Disabled};
    if(!light.active||light.light.intensity<=0)return {S::Inactive};
    if(!scene::build_point_shadow_view(light).valid)return {S::Invalid};
    if(!receiver_supported_)return {S::Unsupported};if(!initialized_)return {S::Unavailable};
    if(!token_||current_light_.game_object_id!=light.game_object_id)return {S::NoBudget};
    if(token_->scope!=scope||token_->lifetime!=lifetime||current_light_.component_identity!=light.component_identity ||
       current_light_.world_transform[3]!=light.world_transform[3] || current_light_.light.range!=light.light.range || current_light_.light.shadow!=light.light.shadow)return {S::Waiting};
    S state=S::Unavailable;
    switch(statistics_.state){
    case G::Ready:state=S::Ready;break;case G::Disabled:state=S::Disabled;break;case G::Waiting:state=S::Waiting;break;
    case G::NoBudget:state=S::NoBudget;break;case G::AllocationFailed:state=S::AllocationFailed;break;case G::Invalid:state=S::Invalid;break;
    case G::AlphaUnavailable:state=S::AlphaUnavailable;break;case G::Capacity:state=S::Capacity;break;case G::NoCasters:state=S::NoCasters;break;
    default:break;
    }
    return {state,statistics_.resolution,statistics_.faces_recorded,statistics_.casters,statistics_.draw_calls,view_.near_plane,view_.far_plane,
        statistics_.depth_reused,statistics_.resolution && statistics_.resolution!=light.light.shadow.resolution};
}
} // namespace sentwin::rhi::vulkan
