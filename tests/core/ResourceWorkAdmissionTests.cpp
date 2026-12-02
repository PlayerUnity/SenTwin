#include "../../src/core/ResourceWorkAdmission.h"
#include "../../src/core/ResourceWorkDiagnostics.h"
#include <iostream>
#include <latch>
#include <stdexcept>
using namespace sentwin::core;
namespace {
void check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
ResourceWorkSpec spec(ResourceWorkKind k=ResourceWorkKind::TextureDecode,ResourceWorkPriority p=ResourceWorkPriority::Foreground){
    ResourceWorkSpec s;s.kind=k;s.priority=p;return s;
}
void limits_and_ownership(){
    ResourceWorkLimits l;l.total=l.cpu=l.io=1;l.outstanding[1]=2;
    auto gate=std::make_shared<ResourceWorkAdmission>(l);
    auto a=gate->request(spec()),b=gate->request(spec());ResourceAdmissionError error;
    check(a&&b&&!gate->request(spec(),&error)&&error==ResourceAdmissionError::QueueCapacity,"count limit");
    auto s=gate->statistics();check(s.granted==1&&s.queued==1&&s.unknown_working==1,"grant is not running; unknown charged");
    auto permit=a->try_start();auto alias=a;a.reset();check(bool(permit)&&alias->phase()==ResourceAdmissionPhase::Running,"shared consumer");
    permit.finish();check(gate->statistics().reserved_working_bytes==2*l.unknown_working[1],"finished output lease retained");
    alias.reset();check(gate->statistics().reserved_working_bytes==l.unknown_working[1],"last output owner releases reservation");
    b->cancel();check(gate->statistics().outstanding==0,"queued/granted cancel releases immediately");
    auto large=spec();large.descriptor_bytes=l.descriptor_bytes[1]+1;
    check(!gate->request(large,&error)&&error==ResourceAdmissionError::DescriptorTooLarge,"descriptor single limit");
    large=spec();large.working_bytes=l.total_working_bytes+1;
    check(!gate->request(large,&error)&&error==ResourceAdmissionError::WorkEstimateTooLarge,"working single limit");
    l.total=0;bool threw=false;try{ResourceWorkAdmission invalid(l);}catch(const std::invalid_argument&){threw=true;}
    check(threw,"zero capacity must not silently queue forever");
    check(ResourceWorkLimits::for_hardware(8).total==4&&ResourceWorkLimits::for_hardware(2).total==1,"CPU headroom");
}
void bytes_fairness_and_head_of_line(){
    ResourceWorkLimits l;l.total=l.cpu=l.io=1;l.fair_burst=3;
    l.descriptor_bytes[1]=3*l.unknown_descriptor_bytes;
    ResourceWorkAdmission gate(l);auto blocker=gate.request(spec());auto p=blocker->try_start();
    auto low=gate.request(spec(ResourceWorkKind::PreviewPrepare,ResourceWorkPriority::Background));
    auto high=gate.request(spec());auto high2=gate.request(spec());ResourceAdmissionError error;
    check(!gate.request(spec(),&error)&&error==ResourceAdmissionError::QueueCapacity,"aggregate descriptor budget");
    p.finish();blocker.reset();int advances=0;
    while(low->phase()==ResourceAdmissionPhase::Queued){
        auto h=high->try_start();check(bool(h),"foreground priority");h.finish();high.reset();high=high2;high2=gate.request(spec());
        check(++advances<=4,"background starvation");
    }
    check(bool(low->try_start()),"background receives permit");
    // A blocked category may not hold other classes at the head of the queue.
    ResourceWorkLimits two;two.total=two.cpu=two.io=2;two.concurrent[1]=1;
    ResourceWorkAdmission g(two);auto t=g.request(spec());auto t2=g.request(spec());
    auto preview=g.request(spec(ResourceWorkKind::PreviewPrepare,ResourceWorkPriority::Background));
    check(t2->phase()==ResourceAdmissionPhase::Queued&&preview->phase()==ResourceAdmissionPhase::Granted,"skip blocked head/category limit");
}
void cancellation_shutdown_nested_and_exceptions(){
    ResourceWorkLimits l;l.total=l.cpu=l.io=1;ResourceWorkAdmission gate(l);
    auto a=spec();a.project=7;a.operation=10;a.generation=1;auto old=gate.request(a);auto p=old->try_start();
    auto queued=gate.request(a);a.operation=11;a.generation=2;auto fresh=gate.request(a);
    gate.cancel_scope(7,10);check(old->cancelled()&&queued->phase()==ResourceAdmissionPhase::Cancelled,"Project operation cancellation");
    check(gate.statistics().running==1,"cooperative running cancellation still occupies slot");
    {ResourceWorkExecution execution(p);ResourceAdmissionError error;
        check(!gate.request(a,&error)&&error==ResourceAdmissionError::Nested&&!fresh->wait(),"nested synchronous resource wait rejected");}
    p.finish();old.reset();check(fresh->phase()==ResourceAdmissionPhase::Granted,"new operation progresses");
    try {auto permit=fresh->try_start();throw std::runtime_error("controlled task failure");}catch(const std::runtime_error&){}
    check(gate.statistics().running==0,"exception releases running permit");fresh.reset();
    auto one=gate.request(a);auto two=gate.request(a);gate.close();
    check(one->cancelled()&&two->cancelled()&&gate.statistics().granted==0,"close cannot grant queued work");
    ResourceAdmissionError error;check(!gate.request(a,&error)&&error==ResourceAdmissionError::Closed,"shutdown stops admission");
}
void controlled_threads(){
    ResourceWorkLimits l;l.total=l.cpu=l.io=2;ResourceWorkAdmission gate(l);
    std::vector<std::shared_ptr<ResourceWorkRequest>> requests;for(int i=0;i<8;++i)requests.push_back(gate.request(spec()));
    std::latch entered(2),release(1);std::atomic<int> running=0,peak=0;
    std::vector<std::thread> workers;
    for(auto r:requests)workers.emplace_back([&,r]{auto p=r->wait();if(!p)return;
        ResourceWorkExecution execution(p);const auto n=++running;int previous=peak;while(previous<n&&!peak.compare_exchange_weak(previous,n)){}
        entered.count_down();release.wait();--running;});
    entered.wait();check(gate.statistics().running==2&&peak==2,"maximum actual concurrency");
    gate.close();release.count_down();for(auto& w:workers)w.join();requests.clear();
    check(gate.statistics().outstanding==0&&gate.statistics().reserved_working_bytes==0,"shutdown drains all RAII reservations");
}
void independent_lanes_and_working_budget(){
    ResourceWorkLimits limits;limits.total=3;limits.cpu=limits.io=1;
    limits.working_bytes[1]=64*resource_mib;
    ResourceWorkAdmission gate(limits);
    auto io=spec(ResourceWorkKind::ModelRead);io.cpu=false;
    auto cpu=spec();cpu.io=false;
    auto read=gate.request(io),decode=gate.request(cpu),waiting=gate.request(cpu);
    auto r=read->try_start(),d=decode->try_start();
    check(r&&d&&waiting->phase()==ResourceAdmissionPhase::Queued,"I/O and CPU quotas were collapsed");
    d.finish();check(waiting->phase()==ResourceAdmissionPhase::Queued,"retained result bypassed byte budget");
    decode.reset();check(waiting->phase()==ResourceAdmissionPhase::Granted,"retained byte owner did not release");
    namespace fd=sentwin::core::diagnostics;fd::ResourceSample snapshot;
    fd::observe_resource_admission(snapshot,gate.statistics(),gate.limits());
    check(snapshot.count==4&&snapshot.rows[0][fd::ResourceMetric::Running]==1&&snapshot.rows[0][fd::ResourceMetric::Granted]==1,
        "snapshot confused running with granted");
    check(snapshot.rows[2][fd::ResourceMetric::DescriptorBytes]>0&&snapshot.rows[2][fd::ResourceMetric::ResidentBytes]==UINT64_MAX,
        "snapshot mislabelled reservation as actual residency");
    check(snapshot.task_limits[size_t(fd::TaskType::ModelLoad)].queue==UINT64_MAX,"invented model upstream queue bound");
}
void large_request_aging(){
    ResourceWorkLimits limits;limits.total=limits.cpu=limits.io=3;limits.concurrent[1]=3;limits.fair_burst=2;
    limits.working_bytes[1]=128*resource_mib;
    ResourceWorkAdmission gate(limits);auto base_spec=spec();base_spec.working_bytes=64*resource_mib;
    auto base=gate.request(base_spec);auto base_permit=base->try_start();base_permit.finish();
    auto small_spec=spec();small_spec.working_bytes=32*resource_mib;
    auto small=gate.request(small_spec);auto p=small->try_start();p.finish();
    auto large_spec=base_spec;large_spec.priority=ResourceWorkPriority::Background;auto large=gate.request(large_spec);
    // Keep one 32MiB result resident while creating the next one. Without aging
    // this pattern permanently prevents the 64MiB request from fitting.
    for(int i=0;i<3;++i){auto next=gate.request(small_spec);
        if(i<2){auto permit=next->try_start();check(bool(permit),"small request should initially advance");permit.finish();small.reset();small=next;}
        else {check(next->phase()==ResourceAdmissionPhase::Queued,"aged request did not reserve byte headroom");small.reset();
            check(large->phase()==ResourceAdmissionPhase::Granted,"large request starved behind continuous small work");}
    }
}
}
int main(){try{limits_and_ownership();bytes_fairness_and_head_of_line();cancellation_shutdown_nested_and_exceptions();controlled_threads();independent_lanes_and_working_budget();large_request_aging();}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}return 0;}
