#include "VulkanSpotShadowSystem.h"
#include "GpuTimestampRecorder.h"
#include "SpotShadowGeometry.h"
#include "../../VulkanBufferUtils.h"
#include "../../core/Log.h"
#include <cstring>
#include <algorithm>
namespace sentwin::rhi::vulkan {
bool VulkanSpotShadowSystem::initialize(VkPhysicalDevice physical,VkDevice device,std::size_t images,std::uint32_t frames,
    VkDescriptorSetLayout material,const ShadowMapResources& fallback,const std::filesystem::path& root) {
    cleanup();device_=device;
    try {
        VkPhysicalDeviceProperties properties{};vkGetPhysicalDeviceProperties(physical,&properties);
        if(properties.limits.maxPerStageDescriptorSamplers<16 || properties.limits.maxPerStageDescriptorSampledImages<16)
            throw std::runtime_error("Spot profile needs the Vulkan minimum 16 fragment samplers/images");
        VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};sampler.magFilter=sampler.minFilter=VK_FILTER_NEAREST;
        sampler.mipmapMode=VK_SAMPLER_MIPMAP_MODE_NEAREST;sampler.addressModeU=sampler.addressModeV=sampler.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        check_vk(vkCreateSampler(device,&sampler,nullptr,&sampler_),"Spot shadow nearest sampler");
        for(auto& view:buffers_){view.resize(images);for(auto& b:view){create_vulkan_buffer(physical,device,sizeof(SpotShadowUniform),VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,b.buffer,b.memory);
            check_vk(vkMapMemory(device,b.memory,0,VK_WHOLE_SIZE,0,&b.mapped),"Spot shadow uniform");const SpotShadowUniform empty;std::memcpy(b.mapped,&empty,sizeof(empty));}}
        std::string error;
        ready_=fallback.valid() && pass_.initialize(physical,device,frames,fallback.render_pass,material,root,&error);
        if(!ready_)SENTWIN_WARN("Spot shadow depth unavailable; unshadowed fallback: {}",error);
        return ready_;
    }catch(const std::exception& error){SENTWIN_ERROR("Spot shadow initialization: {}",error.what());cleanup();throw;}
}
void VulkanSpotShadowSystem::record(VkCommandBuffer command,std::uint32_t frame,const SceneRenderData& data,std::uint64_t lifetime,std::uint64_t serial,
    VulkanLocalShadowResources& resources,VulkanTextureSystem& textures,bool enabled,GpuTimestampRecorder* timestamps,ShadowGeometrySnapshot* shared) {
    active_={};scope_=data.extraction_scope;lifetime_=lifetime;content_=data.local_lighting_generation;
    resources.invalidate_ready();resources.record_initialization(command,serial);
    if(!ready_||!enabled)return;pass_.begin_frame(frame);
    ShadowGeometrySnapshot local(data,textures);auto* candidates=shared?shared:&local;
    for(const auto& light:data.local_lights) {
        if(light.kind!=scene::LocalLightKind::Spot)continue;
        const auto token=resources.token(light.game_object_id,light.kind);if(!token || token->slot>=4)continue;
        auto& a=active_[token->slot];a.id=light.game_object_id;a.token=*token;a.settings=light.light.shadow;
        if(token->scope!=data.extraction_scope||token->lifetime!=lifetime||token->content_generation!=data.local_lighting_generation){a.status.state=scene::SpotShadowState::Waiting;continue;}
        a.view=scene::build_spot_shadow_view(light);const auto* target=resources.target(*token);
        a.status.state=target?scene::SpotShadowState::Invalid:resources.status(token->slot)==LocalShadowStatus::AllocationFailed?
            scene::SpotShadowState::AllocationFailed:scene::SpotShadowState::NoBudget;
        if(!target)continue;
        a.status.resolution=target->resolution;a.status.resolution_fallback=target->resolution!=light.light.shadow.resolution;
        a.status.near_plane=a.view.near_plane;a.status.far_plane=a.view.far_plane;
        SpotShadowGeometry geometry;
        if(a.view.depth.valid)geometry=collect_spot_shadow_geometry(data,a.view.depth,textures,ShadowGeometryMode::Local,nullptr,candidates);
        GpuTimestampScope timestamp(timestamps,command,gd::GpuPass::SpotShadow,
            {gd::GpuView::Shared,std::hash<GameObjectId>{}(light.game_object_id),token->generation,content_,0,target->resolution,target->resolution});
        const auto result=pass_.execute(command,a.view.depth.light_view_projection,*target,geometry.draws);
        timestamp.finish(result.success);
        resources.mark_used(*token,serial);
        a.status.casters=result.statistics.caster_count;a.status.draw_calls=result.statistics.shadow_draw_calls;
        if(!a.view.depth.valid)a.status.state=scene::SpotShadowState::Invalid;
        else if(geometry.alpha_incomplete)a.status.state=scene::SpotShadowState::AlphaUnavailable;
        else if(geometry.overflow || !result.success)a.status.state=scene::SpotShadowState::Capacity;
        else if(!result.statistics.shadow_draw_calls)a.status.state=scene::SpotShadowState::NoCasters;
        else if(resources.complete_faces(*token,1))a.status.state=scene::SpotShadowState::Ready;
    }
}
void VulkanSpotShadowSystem::write_view(std::size_t view,std::size_t image,VkDescriptorSet set,const scene::LocalLightStatistics& selected,
    const ShadowMapResources& fallback,VulkanLocalShadowResources& resources,std::uint64_t serial) {
    if(!device_||view>=2||image>=buffers_[view].size()||!fallback.valid())return;
    SpotShadowUniform value;std::array<VkDescriptorImageInfo,4> images;
    images.fill({sampler_,fallback.depth_view,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL});
    for(std::uint32_t slot=0;slot<4;++slot){const auto& a=active_[slot];
        if(a.status.state!=scene::SpotShadowState::Ready || !resources.ready(a.token))continue;
        const auto* target=resources.target(a.token);
        if(!target)continue;
        bool matched=false;
        for(std::uint32_t i=0;i<std::min<std::uint32_t>(selected.uploaded,scene::local_light_upload_limit);++i)
            if(selected.selected_kinds[i]==scene::LocalLightKind::Spot && selected.selected_ids[i]==a.id){
                value.light_slots[i/4][i%4]=slot+1;
                matched=true;
            }
        if(!matched)continue;
        auto& record=value.records[slot];record.world_to_shadow=a.view.depth.world_to_shadow;
        record.parameters={a.settings.strength,a.settings.depth_bias,a.settings.normal_bias,1.f/a.status.resolution};
        record.state={1,a.view.near_plane,a.view.far_plane,0};
        images[slot]={sampler_,target->depth_view,VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
        resources.mark_used(a.token,serial);
    }
    auto& buffer=buffers_[view][image];std::memcpy(buffer.mapped,&value,sizeof(value));
    write_spot_shadow_binding(device_,set,{buffer.buffer,0,sizeof(value)},images);
}
scene::SpotShadowStatus VulkanSpotShadowSystem::status(const scene::LocalLightRenderData& light,std::uint64_t scope,std::uint64_t lifetime) const {
    using S=scene::SpotShadowState;
    if(!light.light.shadow.cast_shadows || light.light.shadow.strength<=0)return {S::Disabled};
    if(!light.active||light.light.intensity<=0)return {S::Inactive};
    if(!scene::build_spot_shadow_view(light).depth.valid)return {S::Invalid};
    if(!ready_)return {S::Unavailable};if(scope!=scope_||lifetime!=lifetime_)return {S::Waiting};
    for(const auto& a:active_)if(a.id==light.game_object_id) {
        if(a.settings!=light.light.shadow)return {S::Waiting};return a.status;
    }
    return {S::NoBudget};
}
std::optional<LocalShadowToken> VulkanSpotShadowSystem::ready_token(const GameObjectId& id) const {
    for(const auto& a:active_)if(a.id==id && a.status.state==scene::SpotShadowState::Ready)return a.token;return {};
}
void VulkanSpotShadowSystem::cleanup(){pass_.cleanup();if(device_){for(auto& view:buffers_)for(auto& b:view){if(b.mapped)vkUnmapMemory(device_,b.memory);if(b.buffer)vkDestroyBuffer(device_,b.buffer,nullptr);if(b.memory)vkFreeMemory(device_,b.memory,nullptr);}if(sampler_)vkDestroySampler(device_,sampler_,nullptr);}
    buffers_={};active_={};sampler_={};device_={};ready_=false;scope_=lifetime_=content_=0;}
}
