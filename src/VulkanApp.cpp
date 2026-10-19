#include "VulkanApp.h"
#include "core/Log.h"
#include "core/FrameDiagnostics.h"
#include "platform/window/GlfwWindow.h"
#include "rhi/null/NullRhiRenderer.h"
#include "rhi/vulkan/VulkanRhiRenderer.h"
#include "input/PlatformInputBackend.h"

#include <cstdlib>
#include <string>

VulkanApp::VulkanApp(
    nexus::core::EditorRuntimeContext editor_context,
    nexus::core::ProjectContext project_context,
    nexus::editor::EditorProjectLifecycle* project_lifecycle)
    : editor_context_(std::move(editor_context)),
      project_context_(std::move(project_context)),
      project_lifecycle_(project_lifecycle) {}

VulkanApp::~VulkanApp() { cleanup(); }

void VulkanApp::run() {
    init_window();
    init_vulkan();
    main_loop();
    cleanup();
}

void VulkanApp::init_window() {
    const char* rhi_env = std::getenv("NEXUS_RHI");
    bool use_null_rhi = rhi_env != nullptr && std::string(rhi_env) == "null";
    WindowDesc desc{}; 
    desc.title = "SenTwin";
    desc.width = kWindowWidth;
    desc.height = kWindowHeight;
    desc.resizable = true;
    desc.start_maximized = true;
    desc.require_vulkan = !use_null_rhi;
    desc.use_opengl = false;

    window_ = std::make_unique<GlfwWindow>();
    window_->create(desc);
    window_->set_user_data(this);
    window_->set_resize_callback(VulkanApp::framebuffer_resize_callback);
    window_->set_refresh_callback(VulkanApp::window_refresh_callback);
}

void VulkanApp::init_vulkan() {
    const char* rhi_env = std::getenv("NEXUS_RHI");
    bool use_null_rhi = rhi_env != nullptr && std::string(rhi_env) == "null";

    if (use_null_rhi) {
        renderer_ = std::make_unique<NullRhiRenderer>();
    } else {
        renderer_ = std::make_unique<VulkanRhiRenderer>(
            editor_context_, project_context_, project_lifecycle_);
    }

    renderer_->init(window_->native_handle());

    if (project_lifecycle_ != nullptr) {
        std::string lifecycle_error;
        if (!project_lifecycle_->mark_initialized(
                nexus::editor::EditorProjectInitializationStage::Renderer,
                &lifecycle_error))
            throw std::runtime_error(lifecycle_error);
    }

    renderer_ready_ = true;
    NEXUS_INFO("Close the window to exit");
}

void VulkanApp::main_loop() {
    const char* frame_diagnostics = std::getenv("NEXUS_FRAME_DIAGNOSTICS");
    const bool profile_frames = frame_diagnostics && std::string(frame_diagnostics) == "1";
    using namespace nexus::core::diagnostics;
    const auto report = +[](unsigned context, const nexus::core::diagnostics::Window& window) {
        const auto total = window.summary(0);
        NEXUS_TRACE("FRAME_PROFILE Context={} Views={} ViewProjectionChanged={} ModelReferenced={} Frames={} RollingSamples={} TotalP50Ms={} TotalP95Ms={} TotalMaxMs={}",
            context, context & 3, (context & 4) != 0, (context & 8) != 0,
            window.frames, window.size, total.p50, total.p95, total.maximum);
        for (size_t i = 0; i < stage_count; ++i) {
            const auto summary = window.summary(i + 1);
            NEXUS_TRACE("FRAME_STAGE Context={} Stage={} P50Ms={} P95Ms={} MaxMs={}",
                context, stage_names[i], summary.p50, summary.p95, summary.maximum);
        }
        const auto& c = window.counters;
        const auto references = window.summary_sum(static_cast<size_t>(Stage::References) + 1,
            static_cast<size_t>(Stage::InFlightReferences) + 1);
        NEXUS_TRACE("FRAME_REFERENCES Context={} P50Ms={} P95Ms={} MaxMs={}",
            context, references.p50, references.p95, references.maximum);
        const auto demand = window.summary_stages(std::array{
            Stage::DemandLod, Stage::DemandSources, Stage::DemandCandidates,
            Stage::DemandPriority, Stage::DemandHistorySort, Stage::DemandResidency,
            Stage::DemandBudget, Stage::DemandRestore, Stage::PriorityFrustum,
            Stage::PriorityProjection, Stage::PriorityHistory,
            Stage::ResidencyState, Stage::ResidencyRange, Stage::ResidencyPoolLock,
            Stage::ResidencyAllocatorLock, Stage::ResidencyPageLookup,
            Stage::ResidencyAllocationCheck, Stage::ResidencyHistory, Stage::BudgetSort});
        NEXUS_TRACE("FRAME_DEMAND_TOTAL Context={} P50Ms={} P95Ms={} MaxMs={}",
            context, demand.p50, demand.p95, demand.maximum);
        const auto residency = window.summary_stages(std::array{
            Stage::DemandResidency, Stage::ResidencyState, Stage::ResidencyRange,
            Stage::ResidencyPoolLock, Stage::ResidencyAllocatorLock,
            Stage::ResidencyPageLookup, Stage::ResidencyAllocationCheck, Stage::ResidencyHistory});
        NEXUS_TRACE("FRAME_RESIDENCY_TOTAL Context={} P50Ms={} P95Ms={} MaxMs={}",
            context, residency.p50, residency.p95, residency.maximum);
        const auto budget = window.summary_stages(std::array{Stage::DemandBudget, Stage::BudgetSort});
        NEXUS_TRACE("FRAME_BUDGET_TOTAL Context={} P50Ms={} P95Ms={} MaxMs={}",
            context, budget.p50, budget.p95, budget.maximum);
        const auto visibility = window.summary_stages(std::array{
            Stage::Visibility, Stage::VisibilityKey, Stage::VisibilityCandidates});
        NEXUS_TRACE("FRAME_VISIBILITY_TOTAL Context={} P50Ms={} P95Ms={} MaxMs={}",
            context, visibility.p50, visibility.p95, visibility.maximum);
        NEXUS_TRACE("FRAME_COUNTER Context={} ExtractHit={} ExtractRebuild={} VisibilityHit={} VisibilityMiss={} DemandHit={} DemandMiss={} BatchHit={} BatchMiss={} InstanceReuse={} InstanceUpdate={} ModelReadyFrames={} ReferenceRebuild={} ReferenceReuse={}",
            context, c[0], c[1], c[2], c[3], c[4], c[5], c[6], c[7], c[8], c[9], c[10], c[11], c[12]);
        for (size_t i = 0; i < record_counter_names.size(); ++i) {
            const auto value = c[static_cast<size_t>(Counter::SceneModelPass) + i];
            NEXUS_TRACE("FRAME_RECORD_COUNTER Context={} Name={} Count={} PerFrame={}",
                context, record_counter_names[i], value,
                window.frames ? static_cast<double>(value) / window.frames : 0.0);
        }
    };
    while (!window_->should_close()) {
        Frame diagnostic_frame(profile_frames, report);
        Scope events(Stage::Events);
        if (auto* input = window_->input_backend()) input->begin_frame();
        window_->poll_events();
        events.finish();
        draw_frame();
        if (auto* input = window_->input_backend()) input->end_frame();
    }

    if (project_lifecycle_ != nullptr) {
        std::string lifecycle_error;
        if (!project_lifecycle_->begin_close(&lifecycle_error))
            throw std::runtime_error(lifecycle_error);
    }
    if (renderer_) {
        renderer_->begin_project_close();
        renderer_->prepare_shutdown_ui();
        draw_frame();
        renderer_->wait_idle();
    }
}

void VulkanApp::cleanup() {
    renderer_ready_ = false;

    if (renderer_) {
        renderer_->cleanup();
        renderer_.reset();
    }

    if (window_) {
        window_->destroy();
        window_.reset();
    }
}

void VulkanApp::draw_frame() {
    if (!renderer_ready_) {
        return;
    }

    renderer_->draw_frame(framebuffer_resized_);
}

void VulkanApp::framebuffer_resize_callback(void* user_data, uint32_t, uint32_t) {
    auto* app = static_cast<VulkanApp*>(user_data);
    if (app != nullptr) {
        app->framebuffer_resized_ = true;
    }
}

void VulkanApp::window_refresh_callback(void* user_data) {
    auto* app = static_cast<VulkanApp*>(user_data);
    if (app != nullptr) {
        app->draw_frame();
    }
}
