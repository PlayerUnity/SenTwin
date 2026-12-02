#pragma once
#include <vulkan/vulkan.h>
#include "../../core/GpuPassDiagnostics.h"
#include <optional>
#include <vector>
#include <algorithm>

namespace sentwin::rhi::vulkan {
namespace gd=sentwin::core::diagnostics;
struct TimestampSupport {
    unsigned bits=0; double period=0; gd::GpuSampleState state=gd::GpuSampleState::UnsupportedQueue;
};
inline TimestampSupport timestamp_support(VkPhysicalDevice physical,uint32_t family) {
    TimestampSupport result;uint32_t count=0;vkGetPhysicalDeviceQueueFamilyProperties(physical,&count,nullptr);
    if(family>=count)return result;
    std::vector<VkQueueFamilyProperties> properties(count);vkGetPhysicalDeviceQueueFamilyProperties(physical,&count,properties.data());
    VkPhysicalDeviceProperties device{};vkGetPhysicalDeviceProperties(physical,&device);
    result.bits=properties[family].timestampValidBits;result.period=device.limits.timestampPeriod;
    if(!result.bits||result.bits>64)return result;
    result.state=std::isfinite(result.period)&&result.period>0?gd::GpuSampleState::Valid:gd::GpuSampleState::InvalidPeriod;return result;
}
// Non-owning adapter: Renderer still owns its original QueryPool/Fence/slots.
class GpuTimestampRecorder {
public:
    void configure(VkDevice device,VkQueryPool pool,uint32_t slots,TimestampSupport support) noexcept {
        device_=device;pool_=pool;slots_=std::min(slots,gd::gpu_max_slots);support_=support;
        if(support_.state==gd::GpuSampleState::Valid&&!pool_)support_.state=gd::GpuSampleState::PoolUnavailable;
    }
    bool begin_frame(VkCommandBuffer command,uint32_t slot,gd::GpuFrameIdentity identity,bool enabled) noexcept {
        if(active_){++frames_[slot_].sample.faults;return false;}
        if(slot>=slots_||!enabled)return false;
        identity.frame_slot=slot;
        if(!frames_[slot].begin(identity,support_.bits,support_.period,support_.state))return false;
        slot_=slot;active_=true;
        if(support_.state==gd::GpuSampleState::Valid)vkCmdResetQueryPool(command,pool_,slot*gd::gpu_query_stride,gd::gpu_query_stride);
        return true;
    }
    gd::GpuQueryToken begin(VkCommandBuffer command,gd::GpuPass pass,gd::GpuPassIdentity identity={}) noexcept {
        if(!active_)return {};
        const auto token=frames_[slot_].open(pass,identity);
        if(token.valid())vkCmdWriteTimestamp(command,pass==gd::GpuPass::Frame?VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT:VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
            pool_,slot_*gd::gpu_query_stride+token.index*2);
        return token;
    }
    void end(VkCommandBuffer command,gd::GpuQueryToken token,bool executed=true) noexcept {
        if(!active_||!token.valid())return;
        if(frames_[slot_].close(token,executed))vkCmdWriteTimestamp(command,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,pool_,slot_*gd::gpu_query_stride+token.index*2+1);
    }
    void seal() noexcept {if(active_)frames_[slot_].seal();active_=false;}
    void context(unsigned context,unsigned flags) noexcept {if(active_){frames_[slot_].sample.tag.context=context;frames_[slot_].sample.tag.flags=flags;}}
    void submitted(uint32_t slot,uint64_t serial,uint64_t now) noexcept {if(slot<slots_)frames_[slot].submit(serial,now);}
    bool recorded(uint32_t slot) const noexcept {return slot<slots_&&frames_[slot].phase==gd::GpuSlotPhase::Recorded;}
    bool pending(uint32_t slot) const noexcept {return slot<slots_&&frames_[slot].phase==gd::GpuSlotPhase::Submitted;}
    std::optional<gd::GpuFrameSample> collect(uint32_t slot,bool fence_complete,uint64_t render_frame,uint64_t host_frame,uint64_t now) noexcept {
        if(slot>=slots_||!fence_complete||frames_[slot].phase!=gd::GpuSlotPhase::Submitted)return {};
        auto& frame=frames_[slot]; std::array<uint64_t,gd::gpu_instance_capacity*4> values{};
        auto read_state=gd::GpuSampleState::Valid;
        if(pool_ && frame.sample.state==gd::GpuSampleState::Valid && frame.sample.count) {
            const auto result=vkGetQueryPoolResults(device_,pool_,slot*gd::gpu_query_stride,frame.sample.count*2,
                frame.sample.count*4*sizeof(uint64_t),values.data(),2*sizeof(uint64_t),VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
            if(result==VK_NOT_READY)read_state=gd::GpuSampleState::NotReady;
            else if(result!=VK_SUCCESS)read_state=gd::GpuSampleState::ReadError;
        }
        frame.resolve(true,render_frame,host_frame,now,values,read_state);return frame.sample;
    }
    std::optional<gd::GpuFrameSample> cancel(uint32_t slot) noexcept {
        if(slot<slots_&&frames_[slot].cancel()){active_=false;return frames_[slot].sample;}return {};
    }
    uint32_t count() const noexcept {return active_?frames_[slot_].sample.count:0;}
private:
    VkDevice device_{};VkQueryPool pool_{};uint32_t slots_=0,slot_=0;bool active_=false;TimestampSupport support_{};
    std::array<gd::GpuFrameLedger,gd::gpu_max_slots> frames_{};
};
class GpuTimestampScope {
public:
    GpuTimestampScope(const GpuTimestampScope&)=delete;
    GpuTimestampScope& operator=(const GpuTimestampScope&)=delete;
    GpuTimestampScope(GpuTimestampRecorder* recorder,VkCommandBuffer command,gd::GpuPass pass,gd::GpuPassIdentity identity={}) noexcept
        :recorder_(recorder),command_(command) {if(recorder_)token_=recorder_->begin(command_,pass,identity);}
    ~GpuTimestampScope(){finish();}
    void finish(bool executed=true) noexcept {if(recorder_){recorder_->end(command_,token_,executed);recorder_=nullptr;}}
private:GpuTimestampRecorder* recorder_{};VkCommandBuffer command_{};gd::GpuQueryToken token_{};
};
} // namespace sentwin::rhi::vulkan
