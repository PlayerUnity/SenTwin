#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace nexus::core::diagnostics {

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
    BudgetSort, Unattributed, Count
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
    "ResidencyPageLookup", "ResidencyAllocationCheck", "ResidencyHistory", "BudgetSort", "Unattributed"};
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
    ProxyNodeUpdate, ProxyChunkBoundsRecompute, VisibilityLodStateReuse, Count
};
inline constexpr size_t counter_count = static_cast<size_t>(Counter::Count);
inline constexpr std::array<const char*, 56> record_counter_names{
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
    "ProxyNodeUpdate", "ProxyChunkBoundsRecompute", "VisibilityLodStateReuse"};
struct Summary { double p50 = 0, p95 = 0, maximum = 0; };

// Fixed rolling storage; no per-frame allocation or formatted strings.
struct Window {
    static constexpr size_t capacity = 256;
    std::array<std::array<double, stage_count + 1>, capacity> samples{};
    std::array<uint64_t, counter_count> counters{};
    size_t size = 0, cursor = 0;
    uint64_t frames = 0;
    void record(double total, const std::array<double, stage_count>& stages,
                const std::array<uint64_t, counter_count>& counts) {
        auto& sample = samples[cursor];
        sample[0] = total;
        double accounted = 0;
        for (size_t i = 0; i < stage_count - 1; ++i) {
            sample[i + 1] = stages[i];
            accounted += stages[i];
        }
        sample[stage_count] = std::max(0.0, total - accounted);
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
                values[static_cast<size_t>(std::ceil(size * .95)) - 1], values[size - 1]};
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
                values[static_cast<size_t>(std::ceil(size * .95)) - 1], values[size - 1]};
    }
    Summary summary_sum(size_t first, size_t second) const {
        if (!size || first > stage_count || second > stage_count) return {};
        std::array<double, capacity> values{};
        for (size_t i = 0; i < size; ++i) values[i] = samples[i][first] + samples[i][second];
        std::sort(values.begin(), values.begin() + size);
        return {values[static_cast<size_t>(std::ceil(size * .50)) - 1],
                values[static_cast<size_t>(std::ceil(size * .95)) - 1], values[size - 1]};
    }
    void reset() { size = cursor = 0; frames = 0; counters.fill(0); }
};
using Clock = std::chrono::steady_clock;
using Reporter = void (*)(unsigned context, const Window&);
struct State {
    bool active = false;
    unsigned context = 0; // view bits 0..3, camera changed bit 4, model present bit 8
    size_t depth = 0;
    std::array<double, 64> children{};
    std::array<double, stage_count> stages{};
    std::array<uint64_t, counter_count> counters{};
    std::array<Window, 16> windows{};
    Clock::time_point last_report{};
};
inline thread_local State state;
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
    explicit Scope(Stage stage, bool requested = true) : stage_(stage) {
        enabled_ = requested && state.active && state.depth < state.children.size();
        if (enabled_) {
            depth_ = state.depth++;
            state.children[depth_] = 0;
            started_ = Clock::now();
        }
    }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;
    ~Scope() { finish(); }
    void finish() {
        if (!enabled_) return;
        const double elapsed = std::chrono::duration<double, std::milli>(Clock::now() - started_).count();
        state.stages[static_cast<size_t>(stage_)] += std::max(0.0, elapsed - state.children[depth_]);
        --state.depth;
        if (depth_ != 0) state.children[depth_ - 1] += elapsed;
        enabled_ = false;
    }
private:
    Stage stage_;
    bool enabled_ = false;
    size_t depth_ = 0;
    Clock::time_point started_{};
};
class Frame {
public:
    Frame(bool enabled, Reporter reporter) : enabled_(enabled && !state.active), reporter_(reporter) {
        if (!enabled_) return;
        state.active = true;
        state.context = 0;
        state.depth = 0;
        state.stages.fill(0);
        state.counters.fill(0);
        started_ = Clock::now();
        if (state.last_report == Clock::time_point{}) state.last_report = started_;
    }
    ~Frame() {
        if (!enabled_) return;
        const auto now = Clock::now();
        state.active = false;
        state.windows[state.context].record(
            std::chrono::duration<double, std::milli>(now - started_).count(), state.stages, state.counters);
        if (now - state.last_report < std::chrono::seconds(5)) return;
        for (unsigned i = 0; i < state.windows.size(); ++i) {
            if (state.windows[i].size && reporter_) reporter_(i, state.windows[i]);
            state.windows[i].reset();
        }
        state.last_report = Clock::now();
    }
private:
    bool enabled_;
    Reporter reporter_;
    Clock::time_point started_{};
};
} // namespace nexus::core::diagnostics
