#pragma once
#include "../../VulkanCommon.h"
#include <array>
#include <glm/glm.hpp>
namespace sentwin::rhi::vulkan {
// Full profile: material6 + direction2 + environment4 + Spot4 + Point6.
inline bool supports_point_shadow_sampling(const VkPhysicalDeviceLimits& l) {
    return l.maxPerStageDescriptorSamplers>=22 && l.maxPerStageDescriptorSampledImages>=22 &&
        l.maxDescriptorSetSamplers>=22 && l.maxDescriptorSetSampledImages>=22 &&
        l.maxPerStageDescriptorUniformBuffers>=6 && l.maxDescriptorSetUniformBuffers>=6 && l.maxPerStageResources>=28;
}
struct alignas(16) PointShadowUniform {
    std::array<glm::mat4,6> world_to_shadow{glm::mat4(1),glm::mat4(1),glm::mat4(1),glm::mat4(1),glm::mat4(1),glm::mat4(1)};
    glm::vec4 position_range{};
    glm::vec4 parameters{}; // strength, projected ZO bias, world normal bias, 1/res
    glm::vec4 state{}; // near, far, valid, current view's light index + 1
};
static_assert(sizeof(PointShadowUniform)==432);
inline std::array<VkDescriptorSetLayoutBinding,7> point_shadow_bindings() {
    std::array<VkDescriptorSetLayoutBinding,7> b{};
    for(uint32_t i=0;i<7;++i)b[i]={14+i,i?VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
    return b;
}
inline void write_point_shadow_binding(VkDevice device,VkDescriptorSet set,VkDescriptorBufferInfo buffer,const std::array<VkDescriptorImageInfo,6>& images) {
    std::array<VkWriteDescriptorSet,7> w{};
    for(uint32_t i=0;i<7;++i){w[i]={VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};w[i].dstSet=set;w[i].dstBinding=14+i;
        w[i].descriptorCount=1;w[i].descriptorType=i?VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        if(i)w[i].pImageInfo=&images[i-1];else w[i].pBufferInfo=&buffer;}
    vkUpdateDescriptorSets(device,7,w.data(),0,nullptr);
}
}
