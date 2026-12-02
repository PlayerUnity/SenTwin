#include "editor/preview/AssetPreviewApplicationSession.h"
#include "editor/preview/InspectorAssetPreviewPolicy.h"
#include <cassert>
#include <chrono>
#include <thread>
#include <future>
#include <atomic>

using namespace sentwin::editor::preview;

class TestProvider final : public IAssetPreviewProvider {
public:
    AssetPreviewType preview_type() const noexcept override { return AssetPreviewType::Material; }
    std::string_view provider_name() const noexcept override { return "Lifecycle test"; }
    AssetPreviewCpuResult prepare_cpu(const AssetPreviewRequest& request) override {
        AssetPreviewCpuResult result;
        result.key = request.key;
        result.request_generation = request.request_generation;
        result.state = AssetPreviewState::ReadyForGpu;
        result.rgba8_pixels.resize(4);
        return result;
    }
};

struct WorkerState { std::atomic<bool> started=false, release=false, finished=false; };
class BlockingProvider final:public IAssetPreviewProvider {
public:
    explicit BlockingProvider(std::shared_ptr<WorkerState> state):state_(std::move(state)){}
    AssetPreviewType preview_type()const noexcept override{return AssetPreviewType::Material;}
    std::string_view provider_name()const noexcept override{return "Shutdown join fixture";}
    AssetPreviewCpuResult prepare_cpu(const AssetPreviewRequest& request)override {
        state_->started=true;
        while(!state_->release)std::this_thread::yield();
        state_->finished=true;
        AssetPreviewCpuResult result;result.key=request.key;result.request_generation=request.request_generation;
        result.state=AssetPreviewState::ReadyForGpu;return result;
    }
private:
    std::shared_ptr<WorkerState> state_;
};

AssetPreviewRequest request(std::string project, std::uint64_t token) {
    AssetPreviewRequest value;
    value.key = {project, "material", 1, AssetPreviewType::Material, 64, 64, 1};
    value.asset_type = sentwin::assets::AssetType::Material;
    value.request_generation = 1;
    value.project_lifecycle_operation_token = token;
    value.priority = AssetPreviewPriority::Inspector;
    return value;
}

int main() {
    {
        auto state=std::make_shared<WorkerState>();
        auto providers=std::make_shared<AssetPreviewRegistry>();
        providers->register_provider(sentwin::assets::AssetType::Material,std::make_shared<BlockingProvider>(state));
        AssetPreviewApplicationSession closing;closing.open("closing",1,providers);
        closing.query(request("closing",1));
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
        while(!state->started && std::chrono::steady_clock::now()<deadline)std::this_thread::yield();
        assert(state->started);
        auto close=std::async(std::launch::async,[&]{closing.close();});
        assert(close.wait_for(std::chrono::milliseconds(30))==std::future_status::timeout);
        state->release=true;close.get();
        assert(state->finished && !closing.service()); // project teardown cannot outrun a provider
        assert(closing.query(request("closing",1)).state==AssetPreviewState::Cancelled);
    }
    assert(inspector_preview_size(300,400)==256);
    assert(inspector_preview_size(160,400)==128);
    assert(inspector_preview_size(600,600)==512);
    assert(inspector_preview_size(127,400)==0);
    assert(inspector_preview_size(300,0)==0);
    assert(inspector_preview_size(300,400,false)==0);
    assert(inspector_preview_size(300,400,true,false)==0);
    InspectorPreviewBinding binding;AssetPreviewKey a;a.project_uuid="a";a.asset_uuid="texture";a.width=a.height=256;
    binding.select(a);assert(binding.accepts(a));auto b=a;b.asset_uuid="model";
    binding.select(b);assert(!binding.accepts(a) && binding.accepts(b));
    auto resized=b;resized.width=resized.height=512;binding.select(resized);assert(!binding.accepts(b));
    binding.clear();assert(!binding.accepts(resized)); // hidden or deleted selection
    auto registry = std::make_shared<AssetPreviewRegistry>();
    registry->register_provider(sentwin::assets::AssetType::Material,
        std::make_shared<TestProvider>());
    AssetPreviewApplicationSession session;
    assert(session.query(request("a", 1)).state == AssetPreviewState::Cancelled);
    session.open("a", 1, registry);
    assert(session.service());
    auto first = request("a", 1);
    session.query(first);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (session.query(first).state != AssetPreviewState::ReadyForGpu &&
        std::chrono::steady_clock::now() < deadline) {
        session.begin_frame();
        std::this_thread::yield();
    }
    assert(session.query(first).state == AssetPreviewState::ReadyForGpu);
    // No GPU consumer: the result stays ReadyForGpu, never fake Ready/Rendering.
    session.begin_frame();
    assert(session.query(first).state == AssetPreviewState::ReadyForGpu);
    int handed_off = 0;
    session.begin_frame([&](AssetPreviewCpuResult result) {
        ++handed_off;
        assert(result.key.asset_uuid == "material");
    });
    assert(handed_off == 1);
    assert(session.frame_count() > 0);
    auto texture = first;
    texture.asset_type = sentwin::assets::AssetType::Texture;
    texture.key.preview_type = AssetPreviewType::Texture;
    assert(session.query(texture).error.type == AssetPreviewErrorType::UnsupportedType);
    session.close();
    session.close();
    assert(!session.service());
    assert(session.query(first).state == AssetPreviewState::Cancelled);
    session.open("a", 2, registry);
    assert(session.query(first).state == AssetPreviewState::Stale);
    assert(session.service()->stats().cache_entries == 0);
    {
        auto providers=std::make_shared<AssetPreviewRegistry>();
        providers->register_provider(sentwin::assets::AssetType::Texture,std::make_shared<TestProvider>());
        providers->register_provider(sentwin::assets::AssetType::Model,std::make_shared<TestProvider>());
        AssetPreviewServiceConfig config;config.maximum_offscreen_renders_per_frame=1;
        AssetPreviewApplicationSession inspector;inspector.open("inspector",4,providers,config);
        auto thumbnail=request("inspector",4);thumbnail.asset_type=sentwin::assets::AssetType::Texture;
        thumbnail.key.preview_type=AssetPreviewType::Texture;thumbnail.priority=AssetPreviewPriority::ProjectVisible;
        auto large=thumbnail;large.key.asset_uuid="model";large.key.preview_type=AssetPreviewType::Model;
        large.asset_type=sentwin::assets::AssetType::Model;large.priority=AssetPreviewPriority::Inspector;
        large.key.width=large.key.height=256;
        inspector.query(thumbnail);inspector.query(large);
        assert(inspector.service()->wait_for_idle(std::chrono::seconds(2)));
        int submitted=0;inspector.begin_frame([&](AssetPreviewCpuResult result){
            ++submitted;assert(result.key==large.key); // priority across types, not Texture-first
        });assert(submitted==1);
        inspector.service()->invalidate_asset("inspector","model",AssetPreviewInvalidationReason::Deleted);
        assert(!inspector.service()->publish_ready(large.key,1,{100,1}));
        const auto before=inspector.service()->stats().cache_entries;
        if(inspector_preview_size(300,400,false))inspector.query(large);
        assert(inspector.service()->stats().cache_entries==before);
        inspector.close();
    }
    {
        auto providers=std::make_shared<AssetPreviewRegistry>();
        providers->register_provider(sentwin::assets::AssetType::Material,std::make_shared<TestProvider>());
        providers->register_provider(sentwin::assets::AssetType::Model,std::make_shared<TestProvider>());
        AssetPreviewApplicationSession shared;shared.open("shared",7,providers);
        auto* same_service=shared.service();
        auto small=request("shared",7);small.priority=AssetPreviewPriority::ProjectVisible;small.consumer_id=project_preview_consumer;
        shared.query(small);assert(same_service->wait_for_idle(std::chrono::seconds(2)));
        shared.begin_frame();auto gpu=same_service->take_ready_for_gpu(8);assert(gpu.size()==1);
        assert(same_service->publish_ready(small.key,gpu[0].request_generation,{500,1},4));
        auto big=small;big.key.width=big.key.height=256;
        big.key.preview_settings_generation=InspectorPreviewSettingsGeneration;big.priority=AssetPreviewPriority::Inspector;
        auto pending=shared.query(big);
        assert(shared.service()==same_service && big.key!=small.key && !pending.handle.valid());
        assert(same_service->wait_for_idle(std::chrono::seconds(2)));shared.begin_frame();
        gpu=same_service->take_ready_for_gpu(8);assert(gpu.size()==1 && gpu[0].key==big.key);
        assert(same_service->publish_ready(big.key,gpu[0].request_generation,{501,1},4));
        assert(shared.query(small).handle.id==500 && shared.query(big).handle.id==501);
        // Scene rebinding refreshes immutable providers, not the Project session.
        const auto same_session=same_service->gpu_session_id();shared.replace_registry(providers);
        same_service->activate_project("shared",7);shared.begin_frame();
        assert(shared.service()==same_service && same_service->gpu_session_id()==same_session && shared.query(small).handle.id==500);
        auto same_size=small;same_size.key.preview_settings_generation=InspectorPreviewSettingsGeneration;
        assert(!shared.query(same_size).handle.valid()); // never borrow Project's camera/display image
        InspectorPreviewBinding current;current.select(big.key);
        auto next=big;next.key.asset_uuid="next";current.select(next.key);
        assert(!current.accepts(big.key));current.clear();assert(!current.accepts(next.key));
        auto model=big;model.key.asset_uuid="model-hidden";model.key.preview_type=AssetPreviewType::Model;
        model.asset_type=sentwin::assets::AssetType::Model;model.realtime=true;model.model_camera.enabled=true;
        shared.query(model);assert(same_service->wait_for_idle(std::chrono::seconds(2)));
        shared.begin_frame();same_service->set_model_preview_visible(model.key,false);
        gpu=same_service->take_ready_for_gpu(8);
        for(const auto& result:gpu)assert(result.key!=model.key);
        const auto count=same_service->stats().cache_entries;
        if(inspector_preview_size(300,300,false))shared.query(model);
        assert(same_service->stats().cache_entries==count);
        shared.query(model);shared.begin_frame();gpu=same_service->take_ready_for_gpu(8);
        assert(gpu.size()==1 && gpu[0].key==model.key);
    }
    auto reopened = request("a", 2);
    session.query(reopened);
    session.close(); // queued/active work is cancelled or joined before reset
    session.open("b", 3, registry);
    assert(session.query(reopened).state == AssetPreviewState::Stale);
    assert(session.service()->stats().cache_entries == 0);
}
