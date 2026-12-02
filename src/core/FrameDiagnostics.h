#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include "FrameDiagnosticsTasks.h"
#include "FrameDiagnosticsResources.h"
#include "GpuPassDiagnostics.h"

namespace sentwin::core::diagnostics {

enum class Stage : size_t {
    Events, GpuWait, ResourceCleanup, TextureMaintenance, AssetCommit,
    UploadMaintenance, DemandLod, SceneUpdate, TransformBounds,
    SceneExtract, EditorUi, References, CommandRecord, Shadow,
    Visibility, BatchPreparation, InstanceUpdate, SubmitPresent,
    Tail, InFlightReferences, MaterialBinding, DescriptorLookup, DescriptorCreate,
    DrawGuardPreparation, CullCommandRecord, DrawTraversal, IndexedCommandRecord,
    LegacyCommandRecord, PipelineBufferBind, SceneModelRecord, GameModelRecord,
    DemandSources, DemandCandidates, DemandPriority, DemandHistorySort,
    DemandResidency, DemandBudget, DemandRestore, VisibilityKey,
    VisibilityCandidates, PriorityFrustum, PriorityProjection, PriorityHistory,
    ResidencyState, ResidencyRange, ResidencyPoolLock, ResidencyAllocatorLock,
    ResidencyPageLookup, ResidencyAllocationCheck, ResidencyHistory,
    BudgetSort, HierarchyPrepare, HierarchyDraw, DiagnosticsOutput, StaticBatchBuild,
    MeshStatistics, MeshBudgetMaintenance, MeshRetirement, TextureHistoryMaintenance,
    TextureStatistics, TextureUploadPolling, ResourceDiagnosticSnapshot, PreviewStatistics,
    PreviewQuery, PreviewMaintenance, PreviewDispatch, PreviewGpuSubmit,
    Input, Script, Physics, Hierarchy, Inspector, Project, UiEditor, Viewports,
    Console, BackgroundTasks, OtherPanels, FrameFenceWait, ImageFenceWait, Acquire,
    QueueSubmit, Present, IntentionalThrottle, Unattributed,
    CpuCacheStatistics, CpuCacheMaintenance, RegistryMaintenance, ShadowCasterCollect,
    ShadowGeometryPrepare, ShadowDrawResolve, ShadowDepthRecord, PointShadowCompare, Count
};
inline constexpr size_t stage_count = static_cast<size_t>(Stage::Count);
inline constexpr std::array<const char*, stage_count> stage_names{
    "Events", "GpuWaitCPU", "ResourceCleanup", "TextureMaintenance", "AssetCommit",
    "UploadMaintenance", "DemandLod", "SceneUpdate", "TransformBounds",
    "SceneExtract", "EditorUi", "References", "CommandRecordExclusive", "Shadow",
    "Visibility", "BatchPreparation", "InstanceUpdate", "SubmitPresentCPU",
    "Tail", "InFlightReferences", "MaterialBinding", "DescriptorLookup", "DescriptorCreate",
    "DrawGuardPreparation", "CullCommandRecord", "DrawTraversal", "IndexedCommandRecord",
    "LegacyCommandRecord", "PipelineBufferBind", "SceneModelRecordExclusive", "GameModelRecordExclusive",
    "DemandSources", "DemandCandidates", "DemandPriority", "DemandHistorySort",
    "DemandResidency", "DemandBudget", "DemandRestore", "VisibilityKey",
    "VisibilityCandidates", "PriorityFrustum", "PriorityProjection", "PriorityHistory",
    "ResidencyState", "ResidencyRange", "ResidencyPoolLock", "ResidencyAllocatorLock",
    "ResidencyPageLookup", "ResidencyAllocationCheck", "ResidencyHistory", "BudgetSort",
    "HierarchyPrepare", "HierarchyDraw", "DiagnosticsOutput", "StaticBatchBuild",
    "MeshStatistics", "MeshBudgetMaintenance", "MeshRetirement", "TextureHistoryMaintenance",
    "TextureStatistics", "TextureUploadPolling", "ResourceDiagnosticSnapshot", "PreviewStatistics",
    "PreviewQuery", "PreviewMaintenance", "PreviewDispatch", "PreviewGpuSubmit",
    "Input", "Script", "Physics", "Hierarchy", "Inspector", "Project", "UiEditor", "Viewports",
    "Console", "BackgroundTasks", "OtherPanels", "FrameFenceWait", "ImageFenceWait", "Acquire",
    "QueueSubmit", "Present", "IntentionalThrottle", "Unattributed",
    "CpuCacheStatistics", "CpuCacheMaintenance", "RegistryMaintenance", "ShadowCasterCollect",
    "ShadowGeometryPrepare", "ShadowDrawResolve", "ShadowDepthRecord", "PointShadowCompare"};
enum class Counter : size_t {
    ExtractHit, ExtractRebuild, VisibilityHit, VisibilityMiss,
    DemandHit, DemandMiss, BatchHit, BatchMiss, InstanceReuse, InstanceUpdate, ModelReadyFrame,
    ReferenceRebuild, ReferenceReuse, SceneModelPass, GameModelPass,
    DrawLayoutCheck, VisibleChunkVisit, CachedBatchTouch, GuardBatchVisit,
    CullBatchVisit, SubmitBatchVisit, IndexedBatchVisit, LegacySubmeshVisit,
    MaterialLookup, DescriptorHit, DescriptorMiss, DescriptorUpdate,
    ModelPipelineBind, ModelDescriptorBind, ModelVertexBind, ModelIndexBind,
    ModelDrawCalls, ModelIndirectCommands, DeferredCollectionBatches, SkippedBindingCalls,
    DemandSourceVisit, DemandCandidateCopy, DemandPriorityEvaluate, DemandSortItems,
    DemandResidencyChecks, DemandRestoreCalls, VisibilityKeyChunkVisit,
    PriorityFrustumBuild, PriorityGeometryReuse, DemandWorkingSetReuse,
    DemandGeometryHit, DemandGeometryMiss, DemandMembershipMiss, DemandCameraMiss,
    DemandTransformMiss, DemandLodMetadataMiss, DemandResidentReuse, DemandOrderReuse,
    DemandViewportMiss, ResidencyRangeChecks, ResidencyPageProbes, ResidencyStateChanges,
    ResidencyPageMissing, ResidencyAllocationStale, ResidencyRangeMismatch,
    VisibilityMaterialReuse, VisibilityMaterialRebuild, VisibilityMaterialVisit,
    ModelTransformVisit, ModelWorldRecompute, ModelBoundsRecompute,
    ProxyNodeUpdate, ProxyChunkBoundsRecompute, VisibilityLodStateReuse,
    DemandCandidateReset, DemandWorkingSetRebuild, DemandSourceReuse, DemandSourceRebuild,
    ResidencyLockCount, ResidencyResidentVisit, ResidencyPendingVisit,
    ResidencyFailedVisit, ResidencyUnloadedVisit, ResidencyAllocationReuse,
    BudgetInputVisit, BudgetInputChanged, BudgetPlanRebuild, BudgetPlanReuse,
    BudgetSortItems, BudgetDecisionVisit, BudgetCooldownMiss, BudgetPolicyMiss, BudgetDesiredApply,
    DynamicInstanceUpdated, DynamicInstanceReused, InstanceUploadBytes, InstanceCpuCopyBytes,
    IndirectLayoutBuild, IndirectLayoutReuse, IndirectCommandChanged, IndirectUploadBytes,
    CullPrepareExecuted, CullPrepareSkipped, GpuOcclusionCandidates, GpuOcclusionDispatch,
    GpuCompactDispatch,
    MeshStatisticsCalls, MeshStatisticsVisit, MeshBudgetVisit, MeshRetirementVisit,
    MeshSnapshotVisit, MeshUploadCompleteCalls, MeshUploadChunkVisit,
    TextureResetVisit, TextureUpdateVisit, TextureReadyVisit, TextureBudgetVisit,
    TextureStatisticsVisit, TextureLookupVisit, TextureDescriptorVisit,
    TextureUploadVisit, TextureRetirementVisit, CpuStatisticsVisit, CpuBudgetVisit,
    ActualAssetJobs, ActualModelUploads, ActualQueueUploads, PendingCleanupChunks,
    LiveModelOwners, WarmMeshOwners, WarmTextureOwners, DiagnosticMeshVisit,
    PreviewStatisticsCalls, PreviewStatisticsVisit, ModelPreparationOverrun,
    ResourceCommitMicroseconds, ResourceCommitSteps, ResourceCommitOverruns,
    DiagnosticCpuVisit, PreviewBudgetVisit, PreviewLiveWorkVisit,
    RegistrySnapshotVisit, RegistryChangeVisit, ShadowCollectCalls, ShadowMeshVisit,
    ShadowModelVisit, ShadowRangeVisit, ShadowChunkVisit, ShadowResidencyVisit,
    PendingCleanupVisit, ShadowGeometryCollectCalls, ShadowPreparationModelVisit,
    ShadowPreparationRangeVisit, ShadowPreparationChunkVisit, ShadowLookupVisit,
    ShadowDrawResolveVisit, ShadowFrustumTests, PointShadowCompareCalls,
    PointShadowDependencyVisit, DirectionalShadowFaces, LocalShadowFaces, ShadowDepthDrawCalls,
    ShadowCandidateFilterVisit, ShadowSnapshotBuilds, ShadowDependencyCandidateVisit, PointShadowEarlyReuse,
    ShadowMaterialResolve, ShadowMaterialBinding, ShadowGeometryReadyQuery, ShadowAlphaReadyQuery,
    ShadowOwningCasterCopy, ShadowKeyedResolveLookup, Count
};
inline constexpr size_t counter_count = static_cast<size_t>(Counter::Count);
inline constexpr std::array<const char*, counter_count - static_cast<size_t>(Counter::SceneModelPass)> record_counter_names{
    "SceneModelPass", "GameModelPass", "DrawLayoutCheck", "VisibleChunkVisit",
    "CachedBatchTouch", "GuardBatchVisit", "CullBatchVisit", "SubmitBatchVisit",
    "IndexedBatchVisit", "LegacySubmeshVisit", "MaterialLookup", "DescriptorHit",
    "DescriptorMiss", "DescriptorUpdate", "ModelPipelineBind", "ModelDescriptorBind",
    "ModelVertexBind", "ModelIndexBind", "ModelDrawCalls", "ModelIndirectCommands",
    "DeferredCollectionBatches", "SkippedBindingCalls", "DemandSourceVisit",
    "DemandCandidateCopy", "DemandPriorityEvaluate", "DemandSortItems",
    "DemandResidencyChecks", "DemandRestoreCalls", "VisibilityKeyChunkVisit",
    "PriorityFrustumBuild", "PriorityGeometryReuse", "DemandWorkingSetReuse",
    "DemandGeometryHit", "DemandGeometryMiss", "DemandMembershipMiss", "DemandCameraMiss",
    "DemandTransformMiss", "DemandLodMetadataMiss", "DemandResidentReuse", "DemandOrderReuse",
    "DemandViewportMiss", "ResidencyRangeChecks", "ResidencyPageProbes", "ResidencyStateChanges",
    "ResidencyPageMissing", "ResidencyAllocationStale", "ResidencyRangeMismatch",
    "VisibilityMaterialReuse", "VisibilityMaterialRebuild", "VisibilityMaterialVisit",
    "ModelTransformVisit", "ModelWorldRecompute", "ModelBoundsRecompute",
    "ProxyNodeUpdate", "ProxyChunkBoundsRecompute", "VisibilityLodStateReuse",
    "DemandCandidateReset", "DemandWorkingSetRebuild", "DemandSourceReuse", "DemandSourceRebuild",
    "ResidencyLockCount", "ResidencyResidentVisit", "ResidencyPendingVisit",
    "ResidencyFailedVisit", "ResidencyUnloadedVisit", "ResidencyAllocationReuse",
    "BudgetInputVisit", "BudgetInputChanged", "BudgetPlanRebuild", "BudgetPlanReuse",
    "BudgetSortItems", "BudgetDecisionVisit", "BudgetCooldownMiss", "BudgetPolicyMiss", "BudgetDesiredApply",
    "DynamicInstanceUpdated", "DynamicInstanceReused", "InstanceUploadBytes", "InstanceCpuCopyBytes",
    "IndirectLayoutBuild", "IndirectLayoutReuse", "IndirectCommandChanged", "IndirectUploadBytes",
    "CullPrepareExecuted", "CullPrepareSkipped", "GpuOcclusionCandidates", "GpuOcclusionDispatch", "GpuCompactDispatch",
    "MeshStatisticsCalls", "MeshStatisticsVisit", "MeshBudgetVisit", "MeshRetirementVisit",
    "MeshSnapshotVisit", "MeshUploadCompleteCalls", "MeshUploadChunkVisit",
    "TextureResetVisit", "TextureUpdateVisit", "TextureReadyVisit", "TextureBudgetVisit",
    "TextureStatisticsVisit", "TextureLookupVisit", "TextureDescriptorVisit",
    "TextureUploadVisit", "TextureRetirementVisit", "CpuStatisticsVisit", "CpuBudgetVisit",
    "ActualAssetJobs", "ActualModelUploads", "ActualQueueUploads", "PendingCleanupChunks",
    "LiveModelOwners", "WarmMeshOwners", "WarmTextureOwners", "DiagnosticMeshVisit",
    "PreviewStatisticsCalls", "PreviewStatisticsVisit", "ModelPreparationOverrun",
    "ResourceCommitMicroseconds", "ResourceCommitSteps", "ResourceCommitOverruns",
    "DiagnosticCpuVisit", "PreviewBudgetVisit", "PreviewLiveWorkVisit",
    "RegistrySnapshotVisit", "RegistryChangeVisit", "ShadowCollectCalls", "ShadowMeshVisit",
    "ShadowModelVisit", "ShadowRangeVisit", "ShadowChunkVisit", "ShadowResidencyVisit",
    "PendingCleanupVisit", "ShadowGeometryCollectCalls", "ShadowPreparationModelVisit",
    "ShadowPreparationRangeVisit", "ShadowPreparationChunkVisit", "ShadowLookupVisit",
    "ShadowDrawResolveVisit", "ShadowFrustumTests", "PointShadowCompareCalls",
    "PointShadowDependencyVisit", "DirectionalShadowFaces", "LocalShadowFaces", "ShadowDepthDrawCalls",
    "ShadowCandidateFilterVisit", "ShadowSnapshotBuilds", "ShadowDependencyCandidateVisit", "PointShadowEarlyReuse",
    "ShadowMaterialResolve", "ShadowMaterialBinding", "ShadowGeometryReadyQuery", "ShadowAlphaReadyQuery",
    "ShadowOwningCasterCopy", "ShadowKeyedResolveLookup"};
struct Summary { double p50 = 0, p95 = 0, maximum = 0; size_t samples = 0; bool valid = false; };
enum FrameFlags : unsigned { Stable = 0, Loading = 1, Resize = 2 };
// Timestamp counters may wrap; do not assume 64 valid bits on every queue.

// Fixed rolling storage; no per-frame allocation or formatted strings.
struct Window {
    static constexpr size_t capacity = 1024;
    std::array<std::array<double, stage_count + 1>, capacity> samples{};
    std::array<uint64_t, capacity> frame_ids{};
    std::array<unsigned, capacity> flags{};
    std::array<uint64_t, counter_count> counters{};
    size_t size = 0, cursor = 0;
    uint64_t frames = 0;
    double elapsed_ms = 0, maximum_ms = 0;
    void record(double total, const std::array<double, stage_count>& stages,
                const std::array<uint64_t, counter_count>& counts,
                uint64_t frame_id = 0, unsigned frame_flags = Stable) {
        auto& sample = samples[cursor];
        frame_ids[cursor] = frame_id;
        flags[cursor] = frame_flags;
        elapsed_ms += total;
        maximum_ms = std::max(maximum_ms, total);
        sample[0] = total;
        double accounted = 0;
        const auto residual = static_cast<size_t>(Stage::Unattributed);
        for (size_t i = 0; i < stage_count; ++i) {
            if (i == residual) continue;
            sample[i + 1] = stages[i];
            accounted += stages[i];
        }
        sample[residual + 1] = std::max(0.0, total - accounted);
        for (size_t i = 0; i < counter_count; ++i) counters[i] += counts[i];
        cursor = (cursor + 1) % capacity;
        size = std::min(size + 1, capacity);
        ++frames;
    }
    Summary summary(size_t column) const {
        if (size == 0 || column > stage_count) return {};
        std::array<double, capacity> values{};
        for (size_t i = 0; i < size; ++i) values[i] = samples[i][column];
        std::sort(values.begin(), values.begin() + size);
        return {values[static_cast<size_t>(std::ceil(size * .50)) - 1],
                values[static_cast<size_t>(std::ceil(size * .95)) - 1], values[size - 1], size, true};
    }
    template<size_t N>
    Summary summary_stages(const std::array<Stage, N>& stages) const {
        if (!size) return {};
        std::array<double, capacity> values{};
        for (size_t i = 0; i < size; ++i)
            for (const auto stage : stages)
                values[i] += samples[i][static_cast<size_t>(stage) + 1];
        std::sort(values.begin(), values.begin() + size);
        return {values[static_cast<size_t>(std::ceil(size * .50)) - 1],
                values[static_cast<size_t>(std::ceil(size * .95)) - 1], values[size - 1], size, true};
    }
    Summary summary_sum(size_t first, size_t second) const {
        if (!size || first > stage_count || second > stage_count) return {};
        std::array<double, capacity> values{};
        for (size_t i = 0; i < size; ++i) values[i] = samples[i][first] + samples[i][second];
        std::sort(values.begin(), values.begin() + size);
        return {values[static_cast<size_t>(std::ceil(size * .50)) - 1],
                values[static_cast<size_t>(std::ceil(size * .95)) - 1], values[size - 1], size, true};
    }
    double fps() const { return elapsed_ms > 0 ? 1000.0 * frames / elapsed_ms : 0; }
    void reset() { size = cursor = 0; frames = 0; elapsed_ms = maximum_ms = 0; counters.fill(0); }
};
using Reporter = void (*)(unsigned context, const Window&);
struct FrameSample {
    uint64_t id = 0, capture = 0, begin_ns = 0;
    double host_span_ms = 0, host_interval_ms = 0;
    unsigned context = 0, flags = 0;
    bool valid = false, interval_valid = false, detailed = false;
    std::array<double, stage_count> exclusive{}, inclusive{};
    std::array<bool, stage_count> recorded{};
    std::array<uint64_t, counter_count> counters{};
};
template<class T, size_t Capacity> struct History {
    std::array<T, Capacity> values{};
    size_t size = 0, cursor = 0;
    uint64_t overwritten = 0;
    void push(const T& value) noexcept {
        values[cursor] = value; cursor = (cursor + 1) % Capacity;
        if (size == Capacity) ++overwritten; else ++size;
    }
    const T& at(size_t oldest_index) const noexcept { return values[(cursor + Capacity - size + oldest_index) % Capacity]; }
};
struct CaptureSnapshot {
    static constexpr unsigned schema_version = 3;
    uint64_t capture = 0, scope_faults = 0, captured_ns = 0;
    History<FrameSample, 1024> frames;
    History<TaskEvent, 4096> tasks;
    TaskLightMetrics task_metrics;
    History<GpuFrameSample,128> gpu;
    ResourceSample resources;
    // Invalid/missing stages are excluded, never silently replaced by zero.
    Summary summary(Stage stage, bool inclusive = false) const noexcept {
        std::array<double, 1024> samples{}; size_t count = 0;
        const auto index = static_cast<size_t>(stage);
        if (index >= stage_count) return {};
        for (size_t i = 0; i < frames.size; ++i) {
            const auto& frame = frames.at(i);
            if (!frame.valid || frame.capture != capture || !frame.recorded[index]) continue;
            const double value = inclusive ? frame.inclusive[index] : frame.exclusive[index];
            if (std::isfinite(value) && value >= 0) samples[count++] = value;
        }
        if (!count) return {};
        std::sort(samples.begin(), samples.begin() + count);
        return {samples[size_t(std::ceil(count * .50)) - 1], samples[size_t(std::ceil(count * .95)) - 1], samples[count - 1], count, true};
    }
    Summary host_summary(bool interval = false) const noexcept {
        std::array<double,1024> samples{}; size_t count = 0;
        for (size_t i=0;i<frames.size;++i) { const auto& f=frames.at(i);
            const auto value=interval?f.host_interval_ms:f.host_span_ms;
            if (f.valid && f.capture == capture && (!interval || f.interval_valid) && std::isfinite(value) && value>=0) samples[count++]=value;
        }
        if (!count) return {};
        std::sort(samples.begin(),samples.begin()+count);
        return {samples[size_t(std::ceil(count*.5))-1],samples[size_t(std::ceil(count*.95))-1],samples[count-1],count,true};
    }
};
// One host owns the large histories. Worker TLS contains only small scope
// state, not another 16 windows/1024-frame history for every async thread.
inline std::array<Window, 16> host_windows{};
inline History<FrameSample, 1024> host_history;
inline History<TaskEvent, 4096> host_task_history;
inline History<GpuFrameSample,128> host_gpu_history;
inline ResourceSample host_resource_sample;
inline std::atomic_bool pending_history_clear{false};
inline void request_history_clear()noexcept{pending_history_clear.store(true);}
static_assert(sizeof(host_windows) + sizeof(host_history) + sizeof(host_task_history) +
    sizeof(host_gpu_history) + sizeof(host_resource_sample) + sizeof(task_detail::producers) +
    sizeof(task_detail::counts) + sizeof(task_detail::type_counts) + 3 * sizeof(CaptureSnapshot) < 32u * 1024u * 1024u);
struct State {
    bool active = false;
    unsigned context = 0; // view bits 0..3, camera changed bit 4, model present bit 8
    unsigned flags = Stable;
    uint64_t frame_id = 0;
    size_t depth = 0;
    std::array<double, 64> children{};
    std::array<double, stage_count> stages{};
    std::array<double, stage_count> inclusive{};
    std::array<bool, stage_count> recorded{};
    std::array<uint64_t, counter_count> counters{};
    std::array<Window, 16>& windows = host_windows;
    Clock::time_point last_report{};
    double report_ms = 0;
    History<FrameSample, 1024>& history = host_history;
    History<TaskEvent, 4096>& task_history = host_task_history;
    uint64_t scope_faults = 0, capture = 0;
    Clock::time_point previous_begin{};
    bool invalid_scope = false, detailed = false;
};
inline thread_local State state;
inline std::atomic<uint64_t> diagnostic_thread_sequence{1}, capture_host_thread{0};
inline thread_local const uint64_t diagnostic_thread_id = diagnostic_thread_sequence.fetch_add(1);
inline bool capture_host() noexcept {
    auto expected = uint64_t{0};
    return capture_host_thread.compare_exchange_strong(expected, diagnostic_thread_id) || expected == diagnostic_thread_id;
}
// Host-thread freeze only: a bounded copy, with no worker joins or resource
// lookups. Publish the returned immutable value to any UI/export consumer.
inline std::shared_ptr<const CaptureSnapshot> freeze_capture() noexcept {
    try {
        if (!capture_host()) { ++task_detail::faults; return {}; }
        drain_task_events([](const TaskEvent& event) noexcept { state.task_history.push(event); });
        auto result = std::make_shared<CaptureSnapshot>();
        result->capture = state.history.size ? state.history.at(state.history.size - 1).capture : capture_generation.load();
        result->captured_ns = monotonic_nanoseconds();
        result->frames = state.history; result->tasks = state.task_history;
        result->scope_faults = state.scope_faults; result->task_metrics = task_light_metrics();
        result->gpu=host_gpu_history;
        result->resources=host_resource_sample;
        return result;
    } catch (...) { ++task_detail::faults; return {}; }
}
inline void clear_capture_history() noexcept {
    // Host safe point only, never called while a scope is open.
    if (state.active) return;
    if (!capture_host()) return;
    state.history.size = state.history.cursor = 0; state.history.overwritten = 0;
    state.task_history.size = state.task_history.cursor = 0; state.task_history.overwritten = 0;
    state.previous_begin = {};
    host_gpu_history.size=host_gpu_history.cursor=0;host_gpu_history.overwritten=0;
    host_resource_sample={};
    capture_generation.fetch_add(1); // pending old GPU results keep the old capture identity
    drain_task_events([](const TaskEvent&) noexcept {});
}
// Detail timings are restricted to the DemandResidency traversal. Other callers
// still validate ranges but remain attributed to their own parent stage.
inline thread_local bool residency_details = false;
class ResidencyDetails {
public:
    ResidencyDetails() : previous_(residency_details) { residency_details = state.active; }
    ~ResidencyDetails() { residency_details = previous_; }
private:
    bool previous_;
};
inline void count(Counter counter, uint64_t amount = 1) {
    if (state.active) state.counters[static_cast<size_t>(counter)] += amount;
}
inline void context(unsigned views, bool moving, bool models) {
    if (state.active) state.context = (views & 3) | (moving ? 4 : 0) | (models ? 8 : 0);
}

// Child durations are subtracted from their parent: columns are exclusive and
// sum to the frame total, rather than adding nested measurements twice.
class Scope {
public:
    explicit Scope(Stage stage, bool requested = true) noexcept : stage_(stage) {
        enabled_ = requested && state.active && static_cast<size_t>(stage) < stage_count && state.depth < state.children.size();
        if (requested && state.active && !enabled_) { ++state.scope_faults; state.invalid_scope = true; }
        if (enabled_) {
            frame_ = state.frame_id;
            depth_ = state.depth++;
            state.children[depth_] = 0;
            started_ = Clock::now();
        }
    }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;
    ~Scope() { finish(); }
    void finish() noexcept {
        if (!enabled_) return;
        enabled_ = false;
        if (!state.active || frame_ != state.frame_id || state.depth != depth_ + 1) {
            ++state.scope_faults;
            if (state.active && frame_ == state.frame_id) state.invalid_scope = true;
            return;
        }
        const double elapsed = std::chrono::duration<double, std::milli>(Clock::now() - started_).count();
        state.stages[static_cast<size_t>(stage_)] += std::max(0.0, elapsed - state.children[depth_]);
        state.inclusive[static_cast<size_t>(stage_)] += elapsed;
        state.recorded[static_cast<size_t>(stage_)] = true;
        --state.depth;
        if (depth_ != 0) state.children[depth_ - 1] += elapsed;
    }
private:
    Stage stage_;
    bool enabled_ = false;
    size_t depth_ = 0;
    uint64_t frame_ = 0;
    Clock::time_point started_{};
};
// Only optional panel/callback details use this gate. Parent scopes continue
// receiving their exclusive time when detailed collection is disabled.
class DetailScope : public Scope {
public: explicit DetailScope(Stage stage) noexcept : Scope(stage, state.detailed) {}
};
class Frame {
public:
    Frame(bool enabled, Reporter reporter) noexcept : enabled_(begin_host_capture(enabled) && !state.active && capture_host()), reporter_(reporter) {
        if(!state.active&&pending_history_clear.exchange(false))clear_capture_history();
        if (!enabled_) return;
        state.active = true;
        state.context = 0;
        state.flags = Stable;
        ++state.frame_id;
        state.depth = 0;
        state.stages.fill(0);
        state.inclusive.fill(0); state.recorded.fill(false);
        state.invalid_scope = false; state.detailed = detailed_capture_enabled.load();
        const auto generation = capture_generation.load();
        if (state.capture != generation) state.previous_begin = {};
        state.capture = generation;
        state.stages[static_cast<size_t>(Stage::DiagnosticsOutput)] = state.report_ms;
        state.counters.fill(0);
        started_ = Clock::now();
        interval_ms_ = state.previous_begin == Clock::time_point{} ? -1 : std::chrono::duration<double, std::milli>(started_ - state.previous_begin).count();
        state.previous_begin = started_;
        if (state.last_report == Clock::time_point{}) state.last_report = started_;
    }
    ~Frame() noexcept {
        if (!enabled_) return;
        const auto now = Clock::now();
        FrameSample sample;
        sample.id = state.frame_id; sample.capture = state.capture;
        sample.begin_ns = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(started_.time_since_epoch()).count());
        sample.host_span_ms = std::chrono::duration<double, std::milli>(now - started_).count();
        sample.interval_valid = interval_ms_ >= 0; sample.host_interval_ms = std::max(0.0, interval_ms_);
        sample.context = state.context; sample.flags = state.flags; sample.detailed = state.detailed;
        sample.exclusive = state.stages; sample.inclusive = state.inclusive; sample.recorded = state.recorded;
        // Legacy log windows retain their report-cost carry. New frame history
        // records actual frame boundaries; the interval includes that gap.
        sample.exclusive[size_t(Stage::DiagnosticsOutput)] = 0;
        double accounted = 0;
        for (const auto value : sample.exclusive) accounted += value;
        const auto residual = size_t(Stage::Unattributed);
        sample.exclusive[residual] = sample.inclusive[residual] = std::max(0.0, sample.host_span_ms - accounted);
        sample.recorded[residual] = true; sample.counters = state.counters;
        sample.valid = !state.invalid_scope && !state.depth && std::isfinite(sample.host_span_ms) && accounted <= sample.host_span_ms + .001;
        if (state.depth) ++state.scope_faults;
        state.history.push(sample);
        drain_task_events([](const TaskEvent& event) noexcept { state.task_history.push(event); });
        state.active = false;
        state.windows[state.context].record(
            std::chrono::duration<double, std::milli>(now - started_).count() + state.report_ms,
            state.stages, state.counters, state.frame_id, state.flags);
        state.report_ms = 0;
        // Flush before the bounded buffer would overwrite evidence at high FPS.
        if (now - state.last_report < std::chrono::seconds(5) &&
            state.windows[state.context].size < Window::capacity) return;
        for (unsigned i = 0; i < state.windows.size(); ++i) {
            if (state.windows[i].size && reporter_) {
                try { reporter_(i, state.windows[i]); } catch (...) { ++task_detail::faults; }
            }
            state.windows[i].reset();
        }
        state.last_report = Clock::now();
        state.report_ms = std::chrono::duration<double, std::milli>(state.last_report - now).count();
    }
private:
    bool enabled_;
    Reporter reporter_;
    Clock::time_point started_{};
    double interval_ms_ = -1;
};
} // namespace sentwin::core::diagnostics
