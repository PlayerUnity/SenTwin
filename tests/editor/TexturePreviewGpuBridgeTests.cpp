#include "editor/preview/TexturePreviewGpuBridge.h"
#include <stdexcept>
#include <iostream>
#include <source_location>
using namespace sentwin::editor::preview;
void check(bool value, std::source_location where=std::source_location::current()) {
 if(!value) {std::cerr<<"GPU preview check failed at "<<where.line()<<std::endl;std::exit(1);}
}
class Provider final:public IAssetPreviewProvider {
public:
 explicit Provider(AssetPreviewType type=AssetPreviewType::Texture):type_(type){}
 AssetPreviewType preview_type()const noexcept override{return type_;}
 std::string_view provider_name()const noexcept override{return "test";}
 AssetPreviewCpuResult prepare_cpu(const AssetPreviewRequest& r)override {
    AssetPreviewCpuResult out;out.key=r.key;out.request_generation=r.request_generation;
    out.width=out.height=2;out.rgba8_pixels.resize(16);out.state=AssetPreviewState::ReadyForGpu;return out;
 }
 AssetPreviewType type_;
};
struct State {bool complete=false,failed=false;};
int main() {
 auto registry=std::make_shared<AssetPreviewRegistry>();
 registry->register_provider(sentwin::assets::AssetType::Texture,std::make_shared<Provider>());
 AssetPreviewService service(registry);service.activate_project("p",1);
 AssetPreviewRequest r;r.key.project_uuid="p";r.key.asset_uuid="a";r.key.preview_type=AssetPreviewType::Texture;
 r.key.width=r.key.height=2;r.asset_type=sentwin::assets::AssetType::Texture;r.project_lifecycle_operation_token=1;r.request_generation=1;
 auto state=std::make_shared<State>();int bound=0,unbound=0,uploads=0;
 TexturePreviewGpuBridge bridge({
  [&](auto,std::string&)->PreviewGpuUpload{++uploads;return {state,[s=state]{return s->complete;},[s=state]{return s->failed;}};},
  [&](const auto&){return uint64_t(++bound);},[&](uint64_t){++unbound;}});
 for(auto invalid:{AssetPreviewState::Failed,AssetPreviewState::Cancelled,AssetPreviewState::Stale}) {
    AssetPreviewCpuResult result;result.key=r.key;result.request_generation=1;result.state=invalid;
    bridge.enqueue(std::move(result),service.gpu_session_id());
 }
 check(uploads==0);
 auto enqueue=[&] {
    service.query_or_schedule(r);check(service.wait_for_idle(std::chrono::seconds(2)));
    service.begin_frame();service.pump_cpu_completions();
    auto results=service.take_ready_for_gpu(4,AssetPreviewType::Texture);check(results.size()==1);
    bridge.enqueue(std::move(results[0]),service.gpu_session_id());
 };
 enqueue();bridge.pump(&service,service.gpu_session_id(),0);check(bound==0);
 state->complete=true;bridge.pump(&service,service.gpu_session_id(),0);
 auto first=service.query_or_schedule(r);check(first.state==AssetPreviewState::Ready);
 check(first.gpu_publication.width==2 && first.gpu_publication.height==2 &&
    first.gpu_publication.ticket_id>0 && first.gpu_publication.upload_complete && first.gpu_publication.published);
 check(bridge.resolve(first.handle,10)==1);
 check(!service.publish_ready(r.key,first.ready_generation,first.handle)); // Duplicate publication rejected.
 service.invalidate_asset("p","a",AssetPreviewInvalidationReason::Modified);
 state=std::make_shared<State>();enqueue();bridge.pump(&service,service.gpu_session_id(),9);
 check(service.query_or_schedule(r).handle==first.handle); // Old image survives upload.
 state->complete=true;bridge.pump(&service,service.gpu_session_id(),9);
 check(unbound==0 && service.query_or_schedule(r).handle!=first.handle);
 bridge.pump(&service,service.gpu_session_id(),10);check(unbound==1 && bridge.resolve(first.handle,11)==0);
 service.invalidate_asset("p","a",AssetPreviewInvalidationReason::Modified);
 state=std::make_shared<State>();enqueue();
 service.invalidate_asset("p","a",AssetPreviewInvalidationReason::Deleted);
 bridge.pump(&service,service.gpu_session_id(),10);check(bound==2);
 state->complete=true;bridge.pump(&service,service.gpu_session_id(),10);check(bound==2);
 service.activate_project("other",2);bridge.pump(&service,service.gpu_session_id(),20);
 check(unbound==2);
 service.activate_project("p",3);r.project_lifecycle_operation_token=3;
 state=std::make_shared<State>();enqueue();state->failed=true;
 bridge.pump(&service,service.gpu_session_id(),20);
 check(service.query_or_schedule(r).state==AssetPreviewState::Waiting &&
     service.query_or_schedule(r).error.type==AssetPreviewErrorType::ResourcePending); // Failed submitted work is still in flight, not terminal.
 state->complete=true;bridge.pump(&service,service.gpu_session_id(),20);
 check(service.query_or_schedule(r).state==AssetPreviewState::Failed && bound==2);
 service.invalidate_asset("p","a",AssetPreviewInvalidationReason::Modified);
 state=std::make_shared<State>();enqueue();const auto old_session=service.gpu_session_id();
 service.activate_project("p",4);r.project_lifecycle_operation_token=4;
 check(service.gpu_session_id()!=old_session);
 state->complete=true;bridge.pump(&service,service.gpu_session_id(),20);check(bound==2);
 registry->register_provider(sentwin::assets::AssetType::Material,std::make_shared<Provider>(AssetPreviewType::Material));
 r.key.asset_uuid="material";r.key.preview_type=AssetPreviewType::Material;r.asset_type=sentwin::assets::AssetType::Material;
 state=std::make_shared<State>();service.query_or_schedule(r);
 check(service.wait_for_idle(std::chrono::seconds(2)));service.begin_frame();service.pump_cpu_completions();
 auto material_results=service.take_ready_for_gpu(4,AssetPreviewType::Material);check(material_results.size()==1);
 bridge.enqueue(std::move(material_results[0]),service.gpu_session_id());
 bridge.pump(&service,service.gpu_session_id(),20);check(service.query_or_schedule(r).state==AssetPreviewState::Waiting &&
     service.query_or_schedule(r).error.recovery==AssetPreviewRecovery::ExistingGpuRequest);
 state->complete=true;bridge.pump(&service,service.gpu_session_id(),20);
 auto sphere=service.query_or_schedule(r);check(sphere.state==AssetPreviewState::Ready && sphere.gpu_publication.published);
 check(bridge.resolve(sphere.handle,21)!=0);
 // Reimport during a Material update must never replace the previous valid sphere.
 service.invalidate_asset("p","material",AssetPreviewInvalidationReason::Modified);
 state=std::make_shared<State>();service.query_or_schedule(r);
 check(service.wait_for_idle(std::chrono::seconds(2)));service.begin_frame();service.pump_cpu_completions();
 material_results=service.take_ready_for_gpu(4,AssetPreviewType::Material);check(material_results.size()==1);
 const auto stale_generation=material_results[0].request_generation;
 bridge.enqueue(std::move(material_results[0]),service.gpu_session_id());
 service.invalidate_asset("p","material",AssetPreviewInvalidationReason::Reimported);
 state->complete=true;bridge.pump(&service,service.gpu_session_id(),20);
 check(bound==3 && !service.publish_ready(r.key,stale_generation,{900,stale_generation}));
 check(service.query_or_schedule(r).handle==sphere.handle);
 // Closing while GPU work is pending: no old service access and no early resource release.
 check(service.wait_for_idle(std::chrono::seconds(2)));service.begin_frame();service.pump_cpu_completions();
 material_results=service.take_ready_for_gpu(4,AssetPreviewType::Material);check(material_results.size()==1);
 state=std::make_shared<State>();std::weak_ptr<State> retained=state;
 bridge.enqueue(std::move(material_results[0]),service.gpu_session_id());
 service.begin_project_close("p");service.shutdown();
 bridge.pump(nullptr,0,20);check(unbound==2 && !retained.expired()); // sphere was last used at 21
 state->complete=true;state.reset();bridge.pump(nullptr,0,21);
 check(retained.expired() && unbound==3 && bound==3);
 bridge.shutdown_after_gpu_idle();service.shutdown();
 {
  AssetPreviewService failed_service(registry);failed_service.activate_project("p",4);
  r.key.asset_uuid="failed-binding";failed_service.query_or_schedule(r);
  check(failed_service.wait_for_idle(std::chrono::seconds(2)));failed_service.begin_frame();failed_service.pump_cpu_completions();
  auto failed_binding=failed_service.take_ready_for_gpu(4);check(failed_binding.size()==1);
  std::vector<std::string> reports;
  auto finished=std::make_shared<State>();finished->complete=true;
  TexturePreviewGpuBridge no_binding({
   [finished](auto,std::string&)->PreviewGpuUpload{return {finished,[finished]{return finished->complete;},[finished]{return finished->failed;}};},
   [](const auto&){return uint64_t(0);},[](uint64_t){},
   [&](const auto&,auto,auto,auto,std::string_view event,std::string_view){reports.emplace_back(event);}});
  no_binding.enqueue(std::move(failed_binding[0]),failed_service.gpu_session_id());
  no_binding.pump(&failed_service,failed_service.gpu_session_id(),100);
  check(failed_service.query_or_schedule(r).state==AssetPreviewState::Failed);
  check(reports==std::vector<std::string>{"Submitted","Failed"});
  no_binding.shutdown_after_gpu_idle();
 }
 std::cout<<"Texture preview GPU state tests passed\n";
 {
  auto clock=std::chrono::steady_clock::now();AssetPreviewServiceConfig cfg;cfg.demand_grace=std::chrono::milliseconds(100);
  cfg.admission_clock=[&]{return clock;};AssetPreviewService demand_service(registry,cfg);demand_service.activate_project("p",1);
  auto asset=r;asset.key.preview_type=AssetPreviewType::Texture;asset.asset_type=sentwin::assets::AssetType::Texture;
  asset.key.asset_uuid="demand-upload";asset.project_lifecycle_operation_token=1;asset.consumer_id=project_preview_consumer;
  demand_service.query_or_schedule(asset);check(demand_service.wait_for_idle(std::chrono::seconds(2)));
  demand_service.pump_cpu_completions();auto work=demand_service.take_ready_for_gpu(1);check(work.size()==1);
  const auto generation=work[0].request_generation;auto submitted=std::make_shared<State>();std::weak_ptr<State> retained=submitted;int binds=0;
  TexturePreviewGpuBridge cancelled_bridge({
   [&](auto,std::string&)->PreviewGpuUpload{return {submitted,[s=submitted]{return s->complete;},[s=submitted]{return s->failed;}};},
   [&](const auto&){++binds;return uint64_t(1);},[](uint64_t){}});
  cancelled_bridge.enqueue(std::move(work[0]),demand_service.gpu_session_id());work.clear();submitted.reset();
  clock+=cfg.demand_grace;demand_service.begin_frame();cancelled_bridge.pump(&demand_service,demand_service.gpu_session_id(),100);
  check(!retained.expired() && binds==0 && !demand_service.gpu_request_current(asset.key,generation));
  check(demand_service.stats().no_consumer_gpu_work==1);
  retained.lock()->complete=true;cancelled_bridge.pump(&demand_service,demand_service.gpu_session_id(),100);
  check(retained.expired() && binds==0 && demand_service.stats().gpu_work_items==0);
  check(demand_service.peek_cached(asset.key).state==AssetPreviewState::Cancelled);
  cancelled_bridge.shutdown_after_gpu_idle();
 }
 {
  AssetPreviewService bounded(registry);bounded.activate_project("budget",1);
  std::vector<AssetPreviewRequest> requests;
  for(int i=0;i<40;++i) {
   auto asset=r;asset.key.project_uuid="budget";asset.key.asset_uuid="retire-"+std::to_string(i);
   asset.key.preview_type=AssetPreviewType::Texture;asset.asset_type=sentwin::assets::AssetType::Texture;
   asset.project_lifecycle_operation_token=1;bounded.query_or_schedule(asset);requests.push_back(asset);
  }
  check(bounded.wait_for_idle(std::chrono::seconds(2)));bounded.pump_cpu_completions(64);
  auto done=std::make_shared<State>();done->complete=true;int allocated=0,released=0;
  TexturePreviewGpuBridge batched({
   [done](auto,std::string&)->PreviewGpuUpload{return {done,[done]{return done->complete;},[done]{return done->failed;}};},
   [&](const auto&){return uint64_t(++allocated);},[&](uint64_t){++released;}});
  for(int i=0;i<10;++i) {
   bounded.begin_frame();for(auto& result:bounded.take_ready_for_gpu(4))batched.enqueue(std::move(result),bounded.gpu_session_id());
   batched.pump(&bounded,bounded.gpu_session_id(),0);
  }
  check(allocated==40);
  for(const auto& asset:requests)check(batched.resolve(bounded.query_or_schedule(asset).handle,100)!=0);
  bounded.begin_project_close("budget");batched.pump(nullptr,0,99);check(released==0);
  batched.pump(nullptr,0,100);check(released==32);
  batched.pump(nullptr,0,100);check(released==40);batched.shutdown_after_gpu_idle();
 }
}
