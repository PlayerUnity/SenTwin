#include "../../src/core/FrameDiagnosticsExport.h"
#include <nlohmann/json.hpp>
#include <iostream>
#include <sstream>
#include <limits>
using namespace sentwin::core::diagnostics;
namespace {int failures=0;void check(bool v,const char* text){if(!v){std::cerr<<text<<'\n';++failures;}}
std::array<uint64_t,gpu_instance_capacity*4> ready(){std::array<uint64_t,gpu_instance_capacity*4> v{};
    for(uint32_t i=0;i<gpu_instance_capacity;++i){v[i*4]=250;v[i*4+1]=1;v[i*4+2]=4;v[i*4+3]=1;}return v;}}
int main(){
    check(timestamp_milliseconds(250,4,8,1e6)==10,"8-bit wrap");
    check(timestamp_milliseconds(UINT64_MAX-2,3,64,1e6)==6,"64-bit wrap");
    check(timestamp_milliseconds(0,4,64,.5)==.000002,"period conversion");
    for(auto p:{0.,-1.,std::numeric_limits<double>::infinity(),std::numeric_limits<double>::quiet_NaN()})
        check(timestamp_milliseconds(0,1,64,p)<0,"invalid period accepted");
    check(timestamp_milliseconds(0,1,65,1)<0 && timestamp_milliseconds(0,1,0,1)<0,"invalid bits accepted");
    GpuFrameIdentity id;id.renderer=4;id.render_frame=17;id.host_frame=9;id.capture=5;id.scene_lifetime=6;id.swapchain_generation=2;
    GpuFrameLedger a,b;auto values=ready();
    check(a.begin(id,8,1e6,GpuSampleState::Valid),"begin");
    auto root=a.open(GpuPass::Frame);auto face=a.open(GpuPass::PointShadow,{GpuView::Shared,77,6,9,2,512,512});
    check(b.begin(id,8,1e6,GpuSampleState::Valid),"other slot begin");auto other=b.open(GpuPass::Frame);
    check(!a.close(other),"cross-slot/renderer token accepted");
    check(a.close(face)&&a.close(root)&&a.seal(),"close/seal");
    check(!a.resolve(true,19,11,12,values,GpuSampleState::Valid),"recording mistaken for submission");
    check(a.submit(42,100)&&!a.submit(43,101),"submit once");
    check(!a.begin(id,8,1e6,GpuSampleState::Valid)&&!a.cancel(),"unsafe submitted reuse/cancel");
    check(!a.resolve(false,19,11,101,values,GpuSampleState::Valid),"read before fence");
    check(a.resolve(true,19,11,1000,values,GpuSampleState::Valid),"resolve");
    check(a.sample.state==GpuSampleState::Valid&&a.sample.passes[1].milliseconds==10&&a.sample.passes[1].identity.face==2,
        "conversion/instance identity");
    check(a.sample.tag.render_frame==17&&a.sample.tag.completed_render_frame==19&&a.sample.tag.submission==42&&
        a.sample.tag.host_frame==9&&a.sample.tag.scene_lifetime==6&&a.sample.tag.swapchain_generation==2,"completion overwrote submission identity");
    check(a.sample.pass_state(GpuPass::Preview)==GpuSampleState::NotExecuted,"absent pass fabricated");
    check(a.begin(id,8,1e6,GpuSampleState::Valid)&&!a.close(root),"late old token accepted");
    check(a.cancel()&&a.sample.state==GpuSampleState::NotSubmitted,"cancel state");
    check(b.cancel(),"cancel second slot");
    a.begin(id,8,1e6,GpuSampleState::Valid);auto skipped=a.open(GpuPass::Preview);a.close(skipped,false);auto unclosed=a.open(GpuPass::WorldUI);
    (void)unclosed;a.seal();a.submit(43,0);a.resolve(true,20,12,1,values,GpuSampleState::Valid);
    check(a.sample.passes[0].state==GpuSampleState::NotExecuted&&a.sample.passes[1].state==GpuSampleState::InvalidRecording,"empty/invalid recording");
    a.begin(id,8,1e6,GpuSampleState::Valid);root=a.open(GpuPass::Frame);a.close(root);a.seal();a.submit(44,0);
    values[3]=0;a.resolve(true,20,12,1,values,GpuSampleState::NotReady);
    check(a.sample.state==GpuSampleState::NotReady&&a.sample.passes[0].milliseconds<0,"unavailable became zero");values=ready();
    a.begin(id,8,1e6,GpuSampleState::Valid);root=a.open(GpuPass::Frame);a.close(root);a.seal();a.submit(45,0);
    a.resolve(true,20,12,256000000,values,GpuSampleState::Valid);
    check(a.sample.state==GpuSampleState::WrapAmbiguous,"multi-wrap CPU bound ignored");
    a.begin(id,64,1,GpuSampleState::Valid);root=a.open(GpuPass::Frame);a.close(root);a.seal();a.submit(46,0);
    a.resolve(true,20,12,1,values,GpuSampleState::ReadError);
    check(a.sample.state==GpuSampleState::ReadError&&a.sample.passes[0].milliseconds<0,"read error fabricated duration");
    for(auto state:{GpuSampleState::UnsupportedQueue,GpuSampleState::InvalidPeriod,GpuSampleState::PoolUnavailable,GpuSampleState::Disabled}){
        a.begin(id,0,0,state);check(!a.open(GpuPass::Frame).valid(),"unsupported query allocated");a.seal();a.submit(46,0);
        a.resolve(true,20,12,1,values,GpuSampleState::Valid);check(a.sample.pass_state(GpuPass::Frame)==state,"N/A reason lost");}
    a.begin(id,64,1,GpuSampleState::Valid);
    for(uint32_t i=0;i<gpu_instance_capacity;++i){auto token=a.open(GpuPass::SpotShadow,{GpuView::Shared,i,1});check(token.index==i,"instance index reused");a.close(token);}
    check(!a.open(GpuPass::SpotShadow).valid()&&a.sample.dropped==1&&a.sample.count==gpu_instance_capacity,"capacity overflow");
    a.seal();a.submit(47,0);a.resolve(true,20,12,1,values,GpuSampleState::Valid);
    check(a.sample.pass_state(GpuPass::Preview)==GpuSampleState::CapacityExceeded,"overflow reason");
    static CaptureSnapshot snapshot;snapshot.gpu.push(a.sample);std::ostringstream out;
    check(write_capture_json(out,snapshot),"export");auto json=nlohmann::json::parse(out.str());
    check(json["version"]==CaptureSnapshot::schema_version&&json["gpu_frames"][0]["instances"].size()==gpu_instance_capacity&&
        json["gpu_frames"][0]["pass_states"]["Preview"]=="CapacityExceeded","GPU export instance completeness");
    a.begin(id,0,0,GpuSampleState::UnsupportedQueue);a.seal();a.submit(48,0);a.resolve(true,21,12,1,values,GpuSampleState::Valid);
    snapshot.gpu.push(a.sample);std::ostringstream missing;write_capture_json(missing,snapshot);auto j=nlohmann::json::parse(missing.str());
    check(j["gpu_frames"][1]["period_ns"].is_null()&&j["gpu_frames"][1]["pass_states"]["Frame"]=="UnsupportedQueue","N/A export reason");
    snapshot.gpu.values[0].count=gpu_instance_capacity+1;std::ostringstream bad;
    check(!write_capture_json(bad,snapshot),"invalid export size");
    for(uint64_t i=1;i<=130;++i){a.sample.tag.render_frame=i;host_gpu_history.push(a.sample);}
    check(host_gpu_history.size==128&&host_gpu_history.overwritten==2&&host_gpu_history.at(0).tag.render_frame==3&&
        host_gpu_history.at(127).tag.render_frame==130,"GPU ring overwrote wrong frames");
    const auto frozen=freeze_capture();check(frozen&&frozen->gpu.size==128,"GPU freeze omitted history");
    a.sample.tag.render_frame=131;host_gpu_history.push(a.sample);
    check(frozen&&frozen->gpu.at(127).tag.render_frame==130,"published GPU snapshot mutated");
    clear_capture_history();check(host_gpu_history.size==0&&frozen&&frozen->gpu.size==128,"GPU clear changed immutable capture");
    std::cout<<"GPU CPU diagnostics failures="<<failures<<" ledger_storage_bytes="<<sizeof(GpuFrameLedger)*gpu_max_slots<<" snapshot_bytes="<<sizeof(CaptureSnapshot)<<'\n';
    return failures?1:0;
}
