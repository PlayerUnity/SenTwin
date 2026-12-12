#pragma once
#include "GpuTexture.h"
#include "../../scene/ViewDisplaySettings.h"
#include <array>
#include <glm/glm.hpp>
#include <vector>

namespace sentwin::rhi::vulkan {
struct alignas(16) EnvironmentUniform {
    glm::vec4 state{0,1,0,0}; // lighting mode, gain, specular maximum LOD, background policy
    glm::vec4 rotation{1,0,0,0}; // cosine, sine of inverse lookup yaw, neutral Scene preview flag
};
static_assert(sizeof(EnvironmentUniform)==32);
inline std::array<VkDescriptorSetLayoutBinding,5> environment_bindings() {
    std::array<VkDescriptorSetLayoutBinding,5> out{};
    for(uint32_t i=0;i<5;++i)out[i]={4+i,i==0?VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
    return out;
}
inline void write_environment_binding(VkDevice device,VkDescriptorSet set,VkDescriptorBufferInfo buffer,
    const std::array<VkDescriptorImageInfo,4>& images) {
    std::array<VkWriteDescriptorSet,5> writes{};
    for(uint32_t i=0;i<5;++i){auto& w=writes[i];w={VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};w.dstSet=set;w.dstBinding=4+i;w.descriptorCount=1;
        w.descriptorType=i?VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;w.pBufferInfo=&buffer;if(i)w.pImageInfo=&images[i-1];}
    vkUpdateDescriptorSets(device,5,writes.data(),0,nullptr);
}
struct EnvironmentImages {
    // Shader order: diffuse E/PI, prefiltered specular, BRDF LUT, radiance.
    std::array<std::shared_ptr<GpuTexture>,4> textures;
    uint32_t specular_mips=1;
    bool complete() const {for(const auto& t:textures)if(!t||!t->valid())return false;return true;}
    std::array<VkDescriptorImageInfo,4> descriptors() const {
        std::array<VkDescriptorImageInfo,4> out{};
        for(size_t i=0;i<4;++i)out[i]={textures[i]->sampler(),textures[i]->image_view(),VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        return out;
    }
};
inline EnvironmentUniform environment_uniform(const scene::EnvironmentLightingSettings& settings,bool complete,uint32_t mips,
    bool neutral_scene_preview = false) {
    EnvironmentUniform out;const float angle=glm::radians(settings.rotation_degrees);
    const float lighting_mode = complete ? 1.f : (settings.procedural_sky_lighting ? 2.f : 0.f);
    out.state={lighting_mode,settings.intensity,float(mips-1),float(settings.background)};
    out.rotation={std::cos(angle),std::sin(angle),neutral_scene_preview ? 1.f : 0.f,0};return out;
}
} // namespace sentwin::rhi::vulkan
