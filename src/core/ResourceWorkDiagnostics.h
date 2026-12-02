#pragma once
#include "FrameDiagnosticsResources.h"
#include "ResourceWorkAdmission.h"
namespace sentwin::core::diagnostics {
// Low-frequency observation only; no task/asset pointers enter the snapshot.
inline void observe_resource_admission(ResourceSample& sample,const ResourceWorkStatistics& stats,const ResourceWorkLimits& limits){
    using M=ResourceMetric;
    auto& global=sample.add(ResourceKind::ResourceAdmission);
    global[M::Workers]=limits.total;global[M::Running]=stats.running;global[M::Granted]=stats.granted;
    global[M::Queued]=stats.queued;global[M::Outstanding]=stats.outstanding;
    global[M::CpuSlots]=stats.cpu;global[M::IoSlots]=stats.io;global[M::UnknownEstimates]=stats.unknown_working;
    global[M::EstimatedWorkingBytes]=stats.reserved_working_bytes;global[M::EstimatedWorkingLimit]=limits.total_working_bytes;
    global[M::DescriptorBytes]=stats.descriptor_bytes;global[M::DescriptorByteLimit]=limits.total_descriptor_bytes;
    global[M::Cancelled]=stats.cancelled_queued+stats.cancelled_running;global[M::Rejected]=stats.rejected;
    constexpr std::array kinds{ResourceKind::ModelReadAdmission,ResourceKind::TextureDecodeAdmission,ResourceKind::PreviewPrepareAdmission};
    constexpr std::array tasks{TaskType::ModelLoad,TaskType::TextureDecode,TaskType::PreviewCpu};
    for(size_t k=0;k<kinds.size();++k){auto& row=sample.add(kinds[k]);
        row[M::Workers]=limits.concurrent[k];row[M::Running]=stats.category_running[k];row[M::Granted]=stats.category_active[k]-stats.category_running[k];
        row[M::Queued]=stats.category_queued[k];row[M::Outstanding]=stats.category_outstanding[k];row[M::OutstandingLimit]=limits.outstanding[k];
        row[M::DescriptorBytes]=stats.category_descriptors[k];row[M::DescriptorByteLimit]=limits.descriptor_bytes[k];
        row[M::EstimatedWorkingBytes]=stats.category_working[k];row[M::EstimatedWorkingLimit]=limits.working_bytes[k];
        // Do not pretend that the model Scene-intent list or Preview's original
        // 256-entry queue became this gate's (smaller) outstanding-token queue.
        sample.task_limits[size_t(tasks[k])].concurrency=limits.concurrent[k];
        if(tasks[k]==TaskType::TextureDecode)sample.task_limits[size_t(tasks[k])].queue=limits.outstanding[k];
    }
}
}
