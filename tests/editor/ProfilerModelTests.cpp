#include "editor/ProfilerSession.h"
#include "core/ResourceCommitDiagnostics.h"
#include <nlohmann/json.hpp>
#include <iostream>
#include <sstream>
#include <thread>
using namespace sentwin::editor;
void check(bool v,const char* message){if(!v)throw std::runtime_error(message);}
int main()try{
    auto data=std::make_shared<prof::CaptureSnapshot>();data->capture=9;data->captured_ns=200000000;
    for(uint64_t i=1;i<=100;++i){prof::FrameSample f;f.id=i;f.capture=9;f.valid=true;f.begin_ns=i*1000000;f.host_span_ms=double(i);
        f.recorded[size_t(prof::Stage::EditorUi)]=true;f.exclusive[size_t(prof::Stage::EditorUi)]=double(i)/2;f.inclusive[size_t(prof::Stage::EditorUi)]=double(i);
        data->frames.push(f);}
    prof::GpuFrameSample g;g.state=prof::GpuSampleState::Valid;g.tag.capture=9;g.tag.host_frame=50;g.tag.render_frame=51;g.tag.completed_render_frame=53;g.count=1;
    g.passes[0].pass=prof::GpuPass::Frame;g.passes[0].state=prof::GpuSampleState::Valid;g.passes[0].milliseconds=3;data->gpu.push(g);
    ProfilerModel m;m.consume(data);check(m.frames==100&&m.host_summary.samples==100&&m.host_summary.p50==50&&m.host_summary.p95==95,"Host summary");
    check(m.gpu_summary.samples==1&&m.gpu[49]==3&&std::isnan(m.gpu[48]),"GPU matched wrong CPU frame / invented zeros");
    check(m.gpu_window_ms<0,"invented missing submission window");
    m.select(49);check(m.paused&&m.frame()->id==50&&m.gpu_frame_count==1&&m.gpu_frame()->tag.render_frame==51,"selection/latency identity");
    data->gpu.push(g);m.consume(data);check(std::isnan(m.gpu[49])&&m.gpu_frame_count==2,"summed multiple GPU submissions");
    m.spike();check(m.frame()->id==100,"spike selection");m.follow();check(!m.paused&&m.selected_frame==0,"follow");
    for(uint64_t i=0;i<4096;++i){prof::TaskEvent t;t.id=i%700+1;t.capture=t.born_capture=9;t.time_ns=(i%2?9000-i:i+1);data->tasks.push(t);}
    m.consume(data);check(m.task_count==m.task_capacity,"task capacity");
    for(size_t i=0;i<m.task_count;++i)for(size_t j=i+1;j<m.task_count;++j)check(m.tasks[i].id!=m.tasks[j].id,"duplicate TaskId rows");
    for(uint64_t i=0;i<100;++i){prof::TaskEvent t;t.id=9999;t.capture=t.born_capture=9;t.time_ns=10000+i;data->tasks.push(t);}
    m.consume(data);m.select_task(9999);check(m.detail_events.size()==64&&m.detail_events.front().time_ns==10036,"detail capacity/order");
    m.select_task(UINT64_MAX);check(m.detail_events.empty(),"invented missing task");
    auto wrong=std::make_shared<prof::CaptureSnapshot>(*data);wrong->frames.size=1025;const auto before=m.rebuilds;m.consume(wrong);check(m.rebuilds==before,"invalid snapshot accepted");
    auto old=std::make_shared<prof::CaptureSnapshot>();old->capture=10;old->gpu.push(g);m.consume(old);check(!m.gpu_summary.valid&&!m.frame(),"old GPU crossed capture identity");
    auto ring=std::make_shared<prof::CaptureSnapshot>();ring->capture=1;for(uint64_t i=1;i<=1200;++i){prof::FrameSample f;f.id=i;f.capture=1;f.valid=true;f.host_span_ms=1;ring->frames.push(f);}
    m.consume(ring);check(m.frames==1024&&m.frame_ids[0]==177,"curve capacity");
    prof::set_capture(false,false);const auto start=prof::task_light_metrics();{
        prof::TaskTrace t;t.queue(prof::TaskType::ModelLoad);t.start();auto live=prof::task_light_metrics();
        check(live.types[0][size_t(prof::TaskState::Running)]==start.types[0][size_t(prof::TaskState::Running)]+1,"type gauges require detailed events");
        t.awaiting_commit();t.finish(prof::TaskState::Cancelled,prof::TaskReason::PublicationRejected);t.finish(prof::TaskState::Cancelled,prof::TaskReason::PublicationRejected);
    }
    check(prof::task_light_metrics().publication_rejections==start.publication_rejections+1,"duplicate terminal rejection");
    ProfilerSession session;uint64_t reads=0,freezes=0;const auto resources=[&]{++reads;prof::ResourceSample r;r.observed_ns=1;return r;};
    const auto freeze=[&]()->std::shared_ptr<const prof::CaptureSnapshot>{++freezes;return data;};
    session.tick(1,{},resources,freeze);check(!reads&&!freezes,"hidden capture");session.open=true;
    session.tick(2,{},resources,freeze);check(!reads,"collapsed capture");session.contents_visible=true;
    session.tick(3,{},resources,freeze);session.tick(1000,{},resources,freeze);check(reads==1&&freezes==1,"refresh rate");
    session.model.paused=true;session.tick(1000000000,{},resources,freeze);check(reads==1,"pause is not display-only");
    session.export_once();session.tick(1000000001,{},resources,freeze);check(session.export_status==ProfilerExportStatus::NoDestination,"export failure not structured");
    session.model.follow();session.model.lightweight=false;session.tick(2000000000,{},resources,freeze);check(reads==1&&freezes==2,"light status off still reads owners");
    session.model.lightweight=true;const auto preserved=session.model.snapshot;
    int failing_reads=0;const auto broken=[&]{++failing_reads;throw std::runtime_error("test only");return prof::ResourceSample{};};
    session.tick(2500000000,{},broken,freeze);
    for(uint64_t i=1;i<1000;++i)session.tick(2500000000+i,{},broken,freeze);
    check(failing_reads==1,"failed observation retried every UI frame");
    check(session.snapshot_error&&session.model.snapshot==preserved,"observer failure escaped or lost last snapshot");
    session.clear();check(prof::pending_history_clear.load(),"clear ran inline during UI");const auto epoch=prof::capture_generation.load();
    {prof::Frame boundary(false,nullptr);}check(!prof::pending_history_clear.load()&&prof::host_history.size==0&&prof::capture_generation.load()>epoch,"clear failed at disabled host boundary");
    const auto temp=std::filesystem::temp_directory_path()/("SenTwin-Profiler-"+std::to_string(prof::monotonic_nanoseconds()));std::filesystem::create_directories(temp);
    struct Cleanup{std::filesystem::path path;~Cleanup(){std::error_code e;std::filesystem::remove_all(path,e);}}cleanup{temp};
    session.model.consume(data);session.model.paused=true;session.export_once();session.tick(3000000000,temp,resources,freeze);
    check(session.export_status==ProfilerExportStatus::Writing,"export did not start");const auto deadline=prof::Clock::now()+std::chrono::seconds(5);
    while(session.export_status==ProfilerExportStatus::Writing){session.tick(3000000001,temp,resources,freeze);check(prof::Clock::now()<deadline,"export blocked");std::this_thread::yield();}
    check(session.export_status==ProfilerExportStatus::Saved,"export failed");
    const auto path=temp/"profiler-capture-3000000000.json";std::ifstream input(path);auto json=nlohmann::json::parse(input);
    check(json["version"]==3&&json["resources"]["owners"].is_array()&&json["task_type_states"].size()==size_t(prof::TaskType::Count),"schema v3 missing budgets/types");
    sentwin::core::ResourceCommitBudget commit;commit.begin_frame(89);
    commit.finish(sentwin::core::CommitLane::Model,sentwin::core::CommitReason::ModelPublish,0,23);
    commit.observe(sentwin::core::CommitLane::Preview,2,4096,125,3);
    prof::observe_resource_commits(data->resources,commit.sample());
    std::ostringstream commit_json;check(prof::write_capture_json(commit_json,*data),"commit export failed");
    const auto exported_commit=nlohmann::json::parse(commit_json.str());
    const auto& owners=exported_commit["resources"]["owners"];
    check(owners[0]["source_render_frame"]==89&&owners[0]["cpu_ms"]==23&&owners[0]["Overruns"]==1,"Complete-frame identity/actual cost lost");
    check(owners[2]["MaxStepUs"]==23000&&owners[2]["overrun_reason"]==size_t(sentwin::core::CommitReason::ModelPublish),"Atomic overrun reason missing");
    check(owners[3]["AwaitingCommit"]==2&&owners[3]["AwaitingBytes"]==4096&&owners[3]["OldestWaitUs"]==125000&&owners[3]["Backpressured"]==3,"Commit queue gauges missing");
    prof::ResourceSample other_project;other_project.project=2;auto old_commit=commit.sample();old_commit.project=1;
    prof::observe_resource_commits(other_project,old_commit);check(other_project.count==0,"Old Project commit gauges leaked into new Project");
    prof::ResourceSample bounded;for(size_t i=0;i<prof::resource_names.size()+4;++i)bounded.add(prof::ResourceKind::CpuAssetCache);
    check(bounded.count==bounded.rows.size()&&bounded.dropped==4,"resource row overflow");
    session.export_once();session.tick(4000000000,temp/"missing-directory",resources,freeze);
    while(session.export_status==ProfilerExportStatus::Writing){session.tick(4000000001,temp,resources,freeze);check(prof::Clock::now()<deadline,"failed export blocked");std::this_thread::yield();}
    check(session.export_status==ProfilerExportStatus::IoError,"I/O failure not reported");
    std::cout<<"Profiler bounded projection, host pump, gauges, clear and export passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
