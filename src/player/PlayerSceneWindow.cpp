#include "PlayerSceneSession.h"
#include "../VulkanRenderer.h"
#include "../platform/window/GlfwWindow.h"
#include "../input/InputSystem.h"
#include <chrono>
#include <thread>
#include "../core/FrameDiagnostics.h"
#include "../core/FrameDiagnosticsExport.h"
#include "../core/Log.h"
#include "../core/Utf8Path.h"
#include <cstdlib>
#include "../core/ResourceWorkAdmission.h"
#include <fstream>
#include <nlohmann/json.hpp>

namespace sentwin::player {
namespace {
using Observation=VulkanRenderer::PlayerResourceObservation;
constexpr std::pair<const char*,std::uint64_t Observation::*> observation_fields[]{
    {"asset_jobs",&Observation::asset_jobs},{"model_plans",&Observation::model_plans},{"queue_uploads",&Observation::queue_uploads},
    {"cleanup_chunks",&Observation::cleanup_chunks},{"cpu_payload_bytes",&Observation::cpu_payload_bytes},
    {"mesh_estimated_bytes",&Observation::mesh_estimated_bytes},{"retired_mesh_estimated_bytes",&Observation::retired_mesh_estimated_bytes},
    {"texture_payload_bytes",&Observation::texture_payload_bytes},{"buffer_page_bytes",&Observation::buffer_page_bytes},{"staging_bytes",&Observation::staging_bytes},
    {"texture_entries",&Observation::texture_entries},{"texture_references",&Observation::texture_references},{"retired_textures",&Observation::retired_textures},
    {"mesh_entries",&Observation::mesh_entries},{"mesh_uploads",&Observation::mesh_uploads},{"instance_owners",&Observation::instance_owners},
    {"pending_owners",&Observation::pending_owners},{"in_flight_owners",&Observation::in_flight_owners},
    {"warm_mesh_owners",&Observation::warm_mesh_owners},{"warm_texture_owners",&Observation::warm_texture_owners}};
nlohmann::json observation_json(const Observation& value) {
    nlohmann::json out=nlohmann::json::object();for(const auto& [name,member]:observation_fields)out[name]=value.*member;
    out["accounting_valid"]=value.accounting_valid;return out;
}
class SceneWindow final {
public:
    ~SceneWindow() {
        if (context_.device()) (void)vkDeviceWaitIdle(context_.device());
        if (session_) session_->stop_runtime();
        if (renderer_) { renderer_->cleanup(); renderer_.reset(); }
        if (session_) session_->shutdown();
        if (swapchain_started_) swapchain_.cleanup();
        context_.cleanup();
        if(diagnostics_.is_open())try {
            const auto work=core::resource_work_admission()->statistics();
            diagnostics_<<nlohmann::json{{"schema",1},{"type","closed"},{"validation_enabled",context_.validation_enabled()},
                {"validation_errors",context_.validation_error_count()},{"resource_peaks",observation_json(peaks_)},
                {"observed_frames",observed_frames_},{"admission_outstanding",work.outstanding},{"admission_running",work.running},
                {"record_limit",256},{"records_dropped",dropped_records_}}.dump()<<'\n';diagnostics_.flush();
        }catch(...){SENTWIN_ERROR("Cannot finish Player scene diagnostic report");}
    }
    void run(const PlayerRuntimeContext& runtime, PlayerSceneSession& session) {
        session_ = &session;
        if(const auto* option=std::getenv("SENTWIN_SCENE_DIAGNOSTICS");option&&*option) {
            const auto path=core::path_from_utf8(option);
            const auto absolute=std::filesystem::weakly_canonical(path);
            const auto relative=absolute.lexically_relative(std::filesystem::weakly_canonical(runtime.content_root));
            if(!path.is_absolute()||(!relative.empty()&&!relative.is_absolute()&&*relative.begin()!=".."))
                throw std::runtime_error("SENTWIN_SCENE_DIAGNOSTICS requires an absolute path outside the Player package");
            std::filesystem::create_directories(path.parent_path());diagnostics_.open(path,std::ios::binary);
            if(!diagnostics_)throw std::runtime_error("Cannot open Player scene diagnostic report");
        }
        WindowDesc desc; desc.title = runtime.product_name.c_str();
        desc.width = runtime.window_width; desc.height = runtime.window_height;
        window_.create(desc);
        input_ = std::make_unique<sentwin::input::InputSystem>(*window_.input_backend());
        window_.set_user_data(this);
        window_.set_resize_callback([](void* host, uint32_t, uint32_t) { static_cast<SceneWindow*>(host)->resized_ = true; });
        context_.init(window_.native_handle(), "SenTwin Player");
        swapchain_started_ = true; swapchain_.init(&context_, window_.native_handle());
        sentwin::runtime::RuntimeResourcePaths resources;
        resources.installation_root = runtime.content_root;
        resources.shader_root = runtime.shader_root;
        resources.font_root = runtime.data_root / "Fonts";
        resources.builtin_resource_root = runtime.data_root;
        renderer_ = std::make_unique<VulkanRenderer>(session.render_scene());
        renderer_->init_player(window_.native_handle(), &context_, &swapchain_, resources, session.data_context());
        renderer_->set_player_scene_frame_boundary([this, &session] {
            session.advance_scene_switch_at_frame_boundary([this] { renderer_->retire_player_scene_publication(); });
            if (session.scene_switch_failed_after_commit()) throw std::runtime_error(session.scene_switch_status().message);
        });
        renderer_->set_player_frame_presented([&session](auto scope) { session.notify_scene_frame_presented(scope); });
        const auto initial_extent=renderer_->game_output_extent();
        session.publish_camera_output(initial_extent.width,initial_extent.height,renderer_->game_output_ready());
        const auto start = session.start(*input_);
        if (!start.success()) throw std::runtime_error(start.message);
        auto previous = std::chrono::steady_clock::now();
        namespace fd = sentwin::core::diagnostics;
        if (const auto* option = std::getenv("SENTWIN_CPU_CAPTURE"))
            fd::set_capture(std::string_view(option) == "1", std::getenv("SENTWIN_CPU_CAPTURE_DETAILS") != nullptr);
        // Explicit diagnostics only: reuse the same recorder and bounded async
        // exporter as Editor. No new timer authority, frame wait or package write.
        fd::CaptureExporter capture_exporter;
        std::filesystem::path capture_destination;
        if (const auto* option = std::getenv("SENTWIN_CPU_CAPTURE_EXPORT"); option && *option) {
            capture_destination = core::path_from_utf8(option);
            if (!capture_destination.is_absolute()) throw std::runtime_error("SENTWIN_CPU_CAPTURE_EXPORT requires an absolute destination");
            if (!fd::capture_enabled.load()) throw std::runtime_error("SENTWIN_CPU_CAPTURE_EXPORT requires CPU capture");
        }
        const auto capture_started = previous;
        bool export_requested = false, export_finished = false;
        while (!window_.should_close()) {
            if (!capture_destination.empty()) {
                // Three seconds of warm-up + ten seconds of running work. The
                // snapshot remains bounded (1024 CPU / 128 GPU frames), so a
                // high-FPS window can be shorter; timestamps expose its extent.
                if (!export_requested && std::chrono::steady_clock::now()-capture_started >= std::chrono::seconds(13)) {
                    export_requested = true;
                    if (!capture_exporter.start(capture_destination,fd::freeze_capture())) {
                        export_finished = true;SENTWIN_ERROR("Player profiler export could not start");
                    }
                }
                if (export_requested && !export_finished) if (const auto result = capture_exporter.poll()) {
                    export_finished = true;
                    if (*result == fd::CaptureExportResult::Saved) SENTWIN_INFO("Player profiler capture saved: {}",core::path_to_utf8(capture_destination));
                    else SENTWIN_ERROR("Player profiler export failed: {}",int(*result));
                }
            }
            fd::Frame diagnostic_frame(false, nullptr);
            fd::Scope input_scope(fd::Stage::Events);
            input_->begin_input_frame(); input_->poll_platform_input(); input_->publish_device_snapshot();
            input_scope.finish();
            if (window_.should_close()) { input_->end_input_frame(); break; }
            uint32_t width = 0, height = 0; window_.framebuffer_size(width, height);
            const auto now = std::chrono::steady_clock::now();
            const float delta = std::chrono::duration<float>(now - previous).count(); previous = now;
            auto device = input_->device_snapshot();
            int logical_width = 0, logical_height = 0; glfwGetWindowSize(window_.native_handle(), &logical_width, &logical_height);
            const auto mouse = device.mouse_window_position();
            if (auto* text=input_->text_editing_platform()) text->set_text_input_viewport({
                {0,0,float(logical_width),float(logical_height)},float(width),float(height)});
            device.set_mouse_game_view_position({logical_width > 0 ? mouse.x * width / logical_width : 0,
                logical_height > 0 ? mouse.y * height / logical_height : 0});
            const auto actual=renderer_->game_output_extent();
            session.publish_camera_output(actual.width,actual.height,renderer_->game_output_ready() &&
                actual.width==width && actual.height==height && !resized_ &&
                renderer_->last_presented_scene_scope()==session.render_scene().runtime_scene_scope());
            { fd::Scope update(fd::Stage::SceneUpdate);
              session.tick(device, delta, width, height); } // One Runtime update, never inside Renderer.
            if (width && height) renderer_->draw_frame(resized_);
            observe_scene(session);
            { fd::Scope input_end(fd::Stage::Input); input_->end_input_frame(); }
            if (!width || !height) {
                fd::Scope throttle(fd::Stage::IntentionalThrottle);
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }
    }
private:
    void observe_scene(PlayerSceneSession& session) {
        if(!diagnostics_.is_open()||!renderer_||!session.running())return;
        const auto resources=renderer_->player_resource_observation();++observed_frames_;
        for(const auto& [name,member]:observation_fields)peaks_.*member=std::max(peaks_.*member,resources.*member);
        peaks_.accounting_valid &= resources.accounting_valid;
        const auto now=std::chrono::steady_clock::now();const auto& scene=session.render_scene();
        const auto scope=scene.runtime_scene_scope();const auto identity=session.runtime_identity();
        const bool ready=identity.consistent&&renderer_->last_presented_scene_scope()==scope&&scene.game_object_for_camera()&&
            session.completed_physics_steps()>0&&renderer_->player_environment_uuid()==scene.display_settings().environment.environment_uuid;
        const bool new_ready=ready&&scope!=last_ready_scope_;
        if(!new_ready&&now<next_observation_)return;
        if(new_ready)last_ready_scope_=scope;
        next_observation_=now+std::chrono::seconds(1);
        if(diagnostic_records_++>=255){++dropped_records_;return;}
        const auto work=core::resource_work_admission()->statistics();const auto request=session.scene_switch_status();
        diagnostics_<<nlohmann::json{{"schema",1},{"type",new_ready?"scene_ready":"sample"},
            {"elapsed_ms",std::chrono::duration<double,std::milli>(now-diagnostics_started_).count()},
            {"active_scene_uuid",identity.active_scene_uuid},{"behavior_scene_uuid",identity.behavior_scene_uuid},
            {"physics_scene_uuid",identity.physics_scene_uuid},{"ui_scene_uuid",identity.ui_scene_uuid},
            {"play",identity.play},{"epoch",identity.epoch},{"physics_generation",identity.physics_generation},
            {"identity_consistent",identity.consistent},{"render_scope",scope},{"presented_scope",renderer_->last_presented_scene_scope()},
            {"camera_id",scene.game_object_for_camera()?scene.game_object_for_camera()->id().value():""},
            {"environment_uuid",renderer_->player_environment_uuid()},{"expected_environment_uuid",scene.display_settings().environment.environment_uuid},
            {"physics_steps",session.completed_physics_steps()},{"contacts",session.contact_event_count()},
            {"request_id",request.request_id.value},{"request_phase",std::string(scene_switch_phase_name(request.phase))},
            {"resources",observation_json(resources)},{"resource_peaks",observation_json(peaks_)},
            {"admission_outstanding",work.outstanding},{"admission_running",work.running},{"admission_queued",work.queued},
            {"admission_reserved_estimate_bytes",work.reserved_working_bytes},{"validation_errors",context_.validation_error_count()},
            {"total_vram_bytes",nullptr},{"process_rss_bytes",nullptr}}.dump()<<'\n';diagnostics_.flush();
        if(new_ready)SENTWIN_INFO("SCENE_RUNTIME_READY Scene={} Play={} Epoch={} PhysicsGeneration={} RenderScope={} Environment={}",
            identity.active_scene_uuid,identity.play,identity.epoch,identity.physics_generation,scope,renderer_->player_environment_uuid());
    }
    std::ofstream diagnostics_;
    Observation peaks_;
    std::chrono::steady_clock::time_point diagnostics_started_=std::chrono::steady_clock::now(),next_observation_{};
    std::uint64_t last_ready_scope_=0,observed_frames_=0,diagnostic_records_=0,dropped_records_=0;
    GlfwWindow window_;
    std::unique_ptr<sentwin::input::InputSystem> input_;
    PlayerSceneSession* session_ = nullptr; // Synchronous host binding, no deferred task captures.
    VulkanContext context_;
    VulkanSwapchain swapchain_;
    std::unique_ptr<VulkanRenderer> renderer_;
    bool resized_ = false, swapchain_started_ = false;
};
}
void run_player_scene_window(const PlayerRuntimeContext& context, PlayerSceneSession& session) { SceneWindow{}.run(context, session); }
}
