#pragma once
#include "FrameDiagnosticsTasks.h"
#include <array>
namespace sentwin::core::diagnostics {
// Observation only. Unknown is not zero; no resource/ticket ownership.
enum class ResourceKind { CpuAssetCache, GpuMeshCache, TextureCache, PreviewCpu, PreviewGpu, UploadQueue, ModelPreparation,
    ResourceAdmission,ModelReadAdmission,TextureDecodeAdmission,PreviewPrepareAdmission,
    ResourceCommit,TextureCommit,ModelCommit,PreviewCommit,UploadCommit,Count };
inline constexpr std::array resource_names{"CPU Mesh Cache","GPU Mesh Cache","Texture Cache","Preview CPU","Preview GPU","Upload Queue","Model Preparation",
    "Resource Admission (process estimates)","Model Read Admission (estimates)","Texture Decode Admission (estimates)","Preview Prepare Admission (estimates)",
    "Resource Commit (completed frame)","Texture Commit","Model Commit","Preview Commit","Upload CPU Commit"};
enum class ResourceMetric : size_t { Workers, QueueLimit, Queued, Running, ReadyForGpu, PreparationBytes, QueuedBytes,
    AwaitingBytes, UploadBytes, ResidentBytes, RetiringBytes, PreparationLimit, QueueByteLimit, CacheLimit, SinglePreparationLimit, GeometryLimit, UploadFrameLimit,
    Overruns, Cancelled, Failed, Stale, Granted, CpuSlots, IoSlots, UnknownEstimates, Rejected, Outstanding, OutstandingLimit,
    DescriptorBytes,DescriptorByteLimit,EstimatedWorkingBytes,EstimatedWorkingLimit,
    CommitSteps,AwaitingCommit,OldestWaitUs,MaxStepUs,Backpressured,Deferred,Count };
inline constexpr std::array resource_metric_names{"Workers","QueueLimit","Queued","Running","ReadyForGpu","PreparationBytes","QueuedBytes",
    "AwaitingBytes","UploadBytes","ResidentBytes","RetiringBytes","PreparationLimit","QueueByteLimit","CacheLimit","SinglePreparationLimit","GeometryLimit","UploadFrameLimit","Overruns","Cancelled","Failed","Stale",
    "Granted","CpuSlots","IoSlots","UnknownEstimates","Rejected","Outstanding","OutstandingLimit",
    "DescriptorBytes","DescriptorByteLimit","EstimatedWorkingBytes","EstimatedWorkingLimit",
    "CommitSteps","AwaitingCommit","OldestWaitUs","MaxStepUs","Backpressured","Deferred"};
static_assert(resource_names.size()==size_t(ResourceKind::Count));
static_assert(resource_metric_names.size()==size_t(ResourceMetric::Count));
struct ResourceRow {
    ResourceKind kind{};
    std::array<uint64_t,size_t(ResourceMetric::Count)> values;
    double cpu_ms=-1, cpu_budget_ms=-1;
    uint64_t source_render_frame=0;
    uint32_t overrun_reason=UINT32_MAX;
    ResourceRow(){values.fill(UINT64_MAX);}
    uint64_t& operator[](ResourceMetric m){return values[size_t(m)];}
    uint64_t operator[](ResourceMetric m)const{return values[size_t(m)];}
};
struct TaskLimits {uint64_t concurrency=UINT64_MAX, queue=UINT64_MAX;};
struct ResourceSample {
    uint64_t observed_ns=0, project=0, operation=0, host_frame=0;
    size_t count=0;uint64_t dropped=0;
    std::array<ResourceRow,size_t(ResourceKind::Count)> rows{};
    std::array<TaskLimits,size_t(TaskType::Count)> task_limits{};
    ResourceRow& add(ResourceKind kind){
        if(count>=rows.size()||size_t(kind)>=resource_names.size()){++dropped;discarded_={};return discarded_;}
        auto& row=rows[count++];row={};row.kind=kind;return row;
    }
private:ResourceRow discarded_; // bounded sink; rejected observations never overwrite published rows
};
}
