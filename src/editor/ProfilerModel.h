#pragma once
#include "../core/FrameDiagnostics.h"
#include <limits>
#include <vector>
#include <numeric>
namespace sentwin::editor {
namespace prof=core::diagnostics;
// Bounded projections of the published diagnostics, never Scene/Asset objects.
class ProfilerModel {
public:
    static constexpr size_t frame_capacity=1024, task_capacity=512, detail_capacity=64;
    std::shared_ptr<const prof::CaptureSnapshot> snapshot;
    std::array<float,frame_capacity> cpu{},gpu{};
    std::array<uint64_t,frame_capacity> frame_ids{};
    std::array<prof::TaskEvent,task_capacity> tasks{};
    std::array<size_t,128> gpu_frames{};
    size_t frames=0,task_count=0,gpu_frame_count=0,selected_gpu=0;
    prof::Summary host_summary{},gpu_summary{};
    double window_ms=-1,gpu_window_ms=-1;
    uint64_t selected_frame=0,selected_task=0,rebuilds=0;
    bool paused=false,lightweight=true;
    std::vector<prof::TaskEvent> detail_events;
    void consume(std::shared_ptr<const prof::CaptureSnapshot> value){
        if(!value||value->frames.size>frame_capacity||value->gpu.size>128||value->tasks.size>4096||value->resources.count>value->resources.rows.size())return;
        for(size_t i=0;i<value->gpu.size;++i){const auto& g=value->gpu.at(i);if(g.count>prof::gpu_instance_capacity)return;
            for(size_t p=0;p<g.count;++p)if(size_t(g.passes[p].pass)>=prof::gpu_pass_count||size_t(g.passes[p].identity.view)>=prof::gpu_view_names.size())return;}
        for(size_t i=0;i<value->tasks.size;++i){const auto& t=value->tasks.at(i);if(size_t(t.type)>=size_t(prof::TaskType::Count)||size_t(t.state)>=size_t(prof::TaskState::Count)||size_t(t.reason)>=size_t(prof::TaskReason::Count))return;}
        for(size_t i=0;i<value->resources.count;++i)if(size_t(value->resources.rows[i].kind)>=prof::resource_names.size())return;
        snapshot=std::move(value);++rebuilds;frames=0;task_count=0;window_ms=-1;
        host_summary=snapshot->host_summary();
        std::array<double,128> timings{};size_t n=0;uint64_t gpu_first=UINT64_MAX,gpu_last=0;
        for(size_t i=0;i<snapshot->gpu.size;++i){const auto& g=snapshot->gpu.at(i);
            if(g.tag.capture==snapshot->capture&&g.state==prof::GpuSampleState::Valid&&g.count&&g.passes[0].pass==prof::GpuPass::Frame&&
                std::isfinite(g.passes[0].milliseconds)&&g.passes[0].milliseconds>=0){timings[n++]=g.passes[0].milliseconds;
                    if(g.tag.submitted_ns){gpu_first=std::min(gpu_first,g.tag.submitted_ns);gpu_last=std::max(gpu_last,g.tag.submitted_ns);}}}
        gpu_window_ms=gpu_first!=UINT64_MAX?double(gpu_last-gpu_first)/1e6:-1;
        gpu_summary={};if(n){std::sort(timings.begin(),timings.begin()+n);gpu_summary={timings[size_t(std::ceil(n*.5))-1],timings[size_t(std::ceil(n*.95))-1],timings[n-1],n,true};}
        uint64_t first=0,last=0;double last_span=0;
        for(size_t i=0;i<snapshot->frames.size;++i){const auto& f=snapshot->frames.at(i);if(f.capture!=snapshot->capture)continue;
            frame_ids[frames]=f.id;cpu[frames]=f.valid&&std::isfinite(f.host_span_ms)&&f.host_span_ms>=0?float(f.host_span_ms):std::numeric_limits<float>::quiet_NaN();
            gpu[frames]=std::numeric_limits<float>::quiet_NaN();size_t matches=0;
            for(size_t j=0;j<snapshot->gpu.size;++j){const auto& g=snapshot->gpu.at(j);if(g.tag.host_frame==f.id&&g.tag.capture==f.capture){++matches;
                if(g.state==prof::GpuSampleState::Valid&&g.count&&g.passes[0].pass==prof::GpuPass::Frame&&std::isfinite(g.passes[0].milliseconds)&&g.passes[0].milliseconds>=0)gpu[frames]=float(g.passes[0].milliseconds);}}
            if(matches!=1)gpu[frames]=std::numeric_limits<float>::quiet_NaN(); // never add multiple submissions
            if(f.valid&&f.begin_ns&&std::isfinite(f.host_span_ms)&&f.host_span_ms>=0){if(!first)first=f.begin_ns;last=f.begin_ns;last_span=f.host_span_ms;}++frames;
        }
        if(first&&last>=first)window_ms=double(last-first)/1e6+last_span;
        std::array<size_t,4096> order{};std::iota(order.begin(),order.begin()+snapshot->tasks.size,0);
        std::sort(order.begin(),order.begin()+snapshot->tasks.size,[&](size_t a,size_t b){return snapshot->tasks.at(a).time_ns>snapshot->tasks.at(b).time_ns;});
        for(size_t i=0;i<snapshot->tasks.size&&task_count<task_capacity;++i){const auto& event=snapshot->tasks.at(order[i]);
            if(event.capture!=snapshot->capture)continue;bool exists=false;
            for(size_t j=0;j<task_count;++j)if(tasks[j].id==event.id){exists=true;break;}
            if(!exists)tasks[task_count++]=event;
        }
        associate_gpu();
        detail_events=task_details();
    }
    const prof::FrameSample* frame()const{
        if(!snapshot)return nullptr;const auto wanted=selected_frame?selected_frame:(frames?frame_ids[frames-1]:0);
        for(size_t i=0;i<snapshot->frames.size;++i){const auto& f=snapshot->frames.at(i);if(f.id==wanted&&f.capture==snapshot->capture)return &f;}return nullptr;
    }
    void associate_gpu(){gpu_frame_count=0;selected_gpu=0;const auto* f=frame();if(!f)return;
        for(size_t i=0;i<snapshot->gpu.size;++i)if(snapshot->gpu.at(i).tag.host_frame==f->id&&snapshot->gpu.at(i).tag.capture==f->capture)gpu_frames[gpu_frame_count++]=i;
    }
    void select(size_t index){if(index<frames){selected_frame=frame_ids[index];paused=true;associate_gpu();}}
    void spike(){size_t best=frames;for(size_t i=0;i<frames;++i)if(std::isfinite(cpu[i])&&(best==frames||cpu[i]>cpu[best]))best=i;if(best<frames)select(best);}
    void follow(){selected_frame=0;paused=false;associate_gpu();}
    void select_task(uint64_t id){selected_task=id;detail_events=task_details();}
    const prof::GpuFrameSample* gpu_frame()const{return snapshot&&selected_gpu<gpu_frame_count?&snapshot->gpu.at(gpu_frames[selected_gpu]):nullptr;}
    static double stage(const prof::FrameSample& f,prof::Stage s){const auto i=size_t(s);return f.valid&&f.recorded[i]&&std::isfinite(f.exclusive[i])&&f.exclusive[i]>=0?f.exclusive[i]:-1;}
    static double waits(const prof::FrameSample& f){if(!f.valid)return -1;double ms=0;
        for(auto s:{prof::Stage::GpuWait,prof::Stage::FrameFenceWait,prof::Stage::ImageFenceWait,prof::Stage::Acquire,prof::Stage::Present}){const auto v=stage(f,s);if(v>=0)ms+=v;}return ms;}
    std::vector<prof::TaskEvent> task_details()const{
        std::vector<prof::TaskEvent> out;out.reserve(detail_capacity);if(!snapshot||!selected_task)return out;
        for(size_t i=0;i<snapshot->tasks.size;++i){const auto& t=snapshot->tasks.at(i);if(t.id!=selected_task||t.capture!=snapshot->capture)continue;
            if(out.size()==detail_capacity){auto old=std::min_element(out.begin(),out.end(),[](const auto& a,const auto& b){return a.time_ns<b.time_ns;});if(t.time_ns>old->time_ns)*old=t;}
            else out.push_back(t);}
        std::sort(out.begin(),out.end(),[](const auto& a,const auto& b){return a.time_ns<b.time_ns;});return out;
    }
};
static_assert(sizeof(ProfilerModel)<256u*1024u); // fixed UI projection; detail vector is separately capped at 64
}
