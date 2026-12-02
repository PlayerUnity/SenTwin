#pragma once
#include "../../VulkanCommon.h"
#include <array>
#include <glm/glm.hpp>
namespace sentwin::rhi::vulkan {
struct alignas(16) SpotShadowRecord {
    glm::mat4 world_to_shadow{1};
    glm::vec4 parameters{}; // strength, projected bias, world normal bias, texel size
    glm::vec4 state{}; // valid, near, far, reserved
};
struct alignas(16) SpotShadowUniform {
    std::array<SpotShadowRecord,4> records;
    std::array<glm::uvec4,8> light_slots{}; // 0=unshadowed, 1..4 stable shadow slot
};
static_assert(sizeof(SpotShadowRecord)==96 && sizeof(SpotShadowUniform)==512);
inline std::array<VkDescriptorSetLayoutBinding,5> spot_shadow_bindings() {
    std::array<VkDescriptorSetLayoutBinding,5> out{};
    for(std::uint32_t i=0;i<5;++i)out[i]={9+i,i?VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
    return out;
}
inline void write_spot_shadow_binding(VkDevice device,VkDescriptorSet set,VkDescriptorBufferInfo buffer,const std::array<VkDescriptorImageInfo,4>& images) {
    std::array<VkWriteDescriptorSet,5> writes{};
    for(std::uint32_t i=0;i<5;++i){auto& w=writes[i];w={VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};w.dstSet=set;w.dstBinding=9+i;w.descriptorCount=1;
        w.descriptorType=i?VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;w.pBufferInfo=&buffer;if(i)w.pImageInfo=&images[i-1];}
    vkUpdateDescriptorSets(device,5,writes.data(),0,nullptr);
}
}
