#pragma once
#include "FrameDiagnostics.h"
#include <filesystem>
#include <fstream>
#include <future>
#include <locale>
#include <optional>

namespace sentwin::core::diagnostics {
// Schema v3 adds observed owner budgets and per-type light gauges; v1/v2 fields remain.
// All names/reasons come from registered enums; no exception text,
// paths, script values, passwords, component or asset data enter this file.
inline bool write_capture_json(std::ostream& out, const CaptureSnapshot& snapshot) noexcept {
    try {
        if (snapshot.frames.size > 1024 || snapshot.tasks.size > 4096 || snapshot.gpu.size>128) return false;
        for(size_t i=0;i<snapshot.gpu.size;++i)if(snapshot.gpu.at(i).count>gpu_instance_capacity)return false;
        if(snapshot.resources.count>snapshot.resources.rows.size())return false;
        static_assert(1024 * (stage_count * 2 + counter_count) * 32 + 4096 * 2048 < 64 * 1024 * 1024);
        out.imbue(std::locale::classic()); out.precision(12);
        const auto number = [&](double value, bool valid = true) {
            if (valid && std::isfinite(value) && value >= 0) out << value; else out << "null";
        };
        out << "{\"schema\":\"sentwin.cpu-capture\",\"version\":" << CaptureSnapshot::schema_version << ",\"clock\":\"steady_clock\",\"capture\":" << snapshot.capture
            << ",\"captured_ns\":" << snapshot.captured_ns << ",\"dropped\":" << snapshot.task_metrics.dropped
            << ",\"producer_overflow\":" << snapshot.task_metrics.producer_overflow << ",\"recorder_faults\":" << snapshot.task_metrics.faults
            << ",\"scope_faults\":" << snapshot.scope_faults << ",\"overwritten_frames\":" << snapshot.frames.overwritten
            << ",\"overwritten_task_events\":" << snapshot.tasks.overwritten << ",\"stage_names\":[";
        for (size_t i = 0; i < stage_count; ++i) { if (i) out << ','; out << '"' << stage_names[i] << '"'; }
        constexpr std::array initial_counter_names{"ExtractHit","ExtractRebuild","VisibilityHit","VisibilityMiss","DemandHit","DemandMiss",
            "BatchHit","BatchMiss","InstanceReuse","InstanceUpdate","ModelReadyFrame","ReferenceRebuild","ReferenceReuse"};
        static_assert(initial_counter_names.size()+record_counter_names.size()==counter_count);
        out << "],\"counter_names\":[";
        for(size_t i=0;i<counter_count;++i) { if(i)out<<',';
            out << '"' << (i<initial_counter_names.size()?initial_counter_names[i]:record_counter_names[i-initial_counter_names.size()]) << '"'; }
        out << "],\"task_state_names\":[";
        for(size_t i=0;i<task_state_names.size();++i) { if(i)out<<','; out<<'"'<<task_state_names[i]<<'"'; }
        out << "],\"units\":{\"timestamps\":\"monotonic nanoseconds\",\"durations\":\"milliseconds\",\"memory\":\"payload bytes; null means unmeasured\"},\"frames\":[";
        for (size_t i = 0; i < snapshot.frames.size; ++i) {
            if (i) out << ','; const auto& f = snapshot.frames.at(i);
            out << "{\"id\":" << f.id << ",\"capture\":" << f.capture << ",\"begin_ns\":" << f.begin_ns
                << ",\"context\":" << f.context << ",\"flags\":" << f.flags << ",\"valid\":" << (f.valid ? "true" : "false")
                << ",\"detailed\":" << (f.detailed ? "true" : "false") << ",\"host_span_ms\":";
            number(f.host_span_ms, f.valid); out << ",\"host_interval_ms\":"; number(f.host_interval_ms, f.interval_valid);
            out << ",\"exclusive_ms\":[";
            for (size_t s = 0; s < stage_count; ++s) { if (s) out << ','; number(f.exclusive[s], f.valid && f.recorded[s]); }
            out << "],\"inclusive_ms\":[";
            for (size_t s = 0; s < stage_count; ++s) { if (s) out << ','; number(f.inclusive[s], f.valid && f.recorded[s]); }
            out << "],\"counters\":[";
            for (size_t c = 0; c < counter_count; ++c) { if (c) out << ','; out << f.counters[c]; }
            out << "]}";
        }
        out << "],\"task_states\":[";
        for (size_t i = 0; i < snapshot.task_metrics.states.size(); ++i) { if (i) out << ','; out << snapshot.task_metrics.states[i]; }
        out << "],\"task_events\":[";
        for (size_t i = 0; i < snapshot.tasks.size; ++i) {
            if (i) out << ','; const auto& t = snapshot.tasks.at(i);
            const bool time_valid = t.born_capture == t.capture && t.queued_ns && t.started_ns >= t.queued_ns;
            out << "{\"id\":" << t.id << ",\"capture\":" << t.capture << ",\"born_capture\":" << t.born_capture << ",\"time_ns\":" << t.time_ns
                << ",\"producer\":" << t.producer << ",\"kind\":" << unsigned(t.kind) << ",\"type\":\"" << (size_t(t.type) < task_type_names.size() ? task_type_names[size_t(t.type)] : "Unknown")
                << "\",\"state\":\"" << (size_t(t.state) < task_state_names.size() ? task_state_names[size_t(t.state)] : "Unknown") << "\",\"reason\":\"" << (size_t(t.reason) < task_reason_names.size() ? task_reason_names[size_t(t.reason)] : "Unknown")
                << "\",\"project\":" << t.owner.project << ",\"scene\":" << t.owner.scene << ",\"operation\":" << t.owner.operation
                << ",\"generation\":" << t.owner.generation << ",\"queued_ns\":" << t.queued_ns << ",\"started_ns\":" << t.started_ns
                << ",\"execution_end_ns\":" << t.execution_end_ns << ",\"queue_wait_ms\":";
            number(double(t.started_ns - (time_valid ? t.queued_ns : t.started_ns)) / 1e6, time_valid);
            out << ",\"execution_ms\":";
            number(double(t.execution_ns) / 1e6,
                time_valid && t.execution_end_ns >= t.started_ns);
            out << ",\"commit_ms\":"; number(double(t.commit_ns) / 1e6, time_valid && t.first_commit_ns && (t.kind == TaskEventKind::CommitEnd || t.kind == TaskEventKind::Terminal));
            out << ",\"first_commit_ns\":" << t.first_commit_ns << ",\"awaiting_commit_ms\":";
            number(t.first_commit_ns >= t.execution_end_ns ? double(t.first_commit_ns - t.execution_end_ns) / 1e6 : 0,
                time_valid && t.execution_end_ns && t.first_commit_ns >= t.execution_end_ns);
            const auto bytes = [&](uint64_t value) { if (value == UINT64_MAX) out << "null"; else out << value; };
            out << ",\"estimated_bytes\":"; bytes(t.estimated_bytes);
            out << ",\"actual_bytes\":"; bytes(t.actual_bytes);
            out << ",\"result_bytes\":"; bytes(t.result_bytes); out << '}';
        }
        const auto gpu_state=[](GpuSampleState s){return size_t(s)<gpu_state_names.size()?gpu_state_names[size_t(s)]:"Unknown";};
        out << "],\"gpu_clock\":\"queue-local ticks; not CPU clock or cross-queue absolute time\",\"gpu_intervals\":\"inclusive; may overlap; do not sum\",\"overwritten_gpu_frames\":" << snapshot.gpu.overwritten << ",\"gpu_frames\":[";
        for(size_t i=0;i<snapshot.gpu.size;++i) {
            if(i)out<<',';const auto& f=snapshot.gpu.at(i);const auto& t=f.tag;
            out<<"{\"renderer\":"<<t.renderer<<",\"host_frame\":"<<t.host_frame<<",\"render_frame\":"<<t.render_frame<<",\"capture\":"<<t.capture
                <<",\"project\":"<<t.project<<",\"operation\":"<<t.operation<<",\"scene_scope\":"<<t.scene_scope<<",\"scene_lifetime\":"<<t.scene_lifetime
                <<",\"scene_revision\":"<<t.scene_revision<<",\"swapchain_generation\":"<<t.swapchain_generation<<",\"submission\":"<<t.submission
                <<",\"submitted_ns\":"<<t.submitted_ns<<",\"completed_render_frame\":"<<t.completed_render_frame<<",\"completed_host_frame\":"<<t.completed_host_frame
                <<",\"completed_ns\":"<<t.completed_ns<<",\"latency_render_frames\":";
            if(t.submission&&t.completed_render_frame>=t.render_frame)out<<t.completed_render_frame-t.render_frame;else out<<"null";
            out<<",\"frame_slot\":"<<t.frame_slot<<",\"queue_family\":"<<t.queue_family<<",\"queue_index\":"<<t.queue_index
                <<",\"context\":"<<t.context<<",\"flags\":"<<t.flags<<",\"valid_bits\":"<<f.valid_bits<<",\"period_ns\":";
            number(f.period_ns,f.period_ns>0);out<<",\"state\":\""<<gpu_state(f.state)<<"\",\"dropped\":"<<f.dropped<<",\"faults\":"<<f.faults<<",\"pass_states\":{";
            for(size_t p=0;p<gpu_pass_count;++p){if(p)out<<',';out<<'"'<<gpu_pass_names[p]<<"\":\""<<gpu_state(f.pass_state(GpuPass(p)))<<'"';}
            out<<"},\"instances\":[";
            for(uint32_t p=0;p<f.count;++p){if(p)out<<',';const auto& row=f.passes[p];const auto& id=row.identity;
                out<<"{\"index\":"<<p<<",\"pass\":\""<<(size_t(row.pass)<gpu_pass_count?gpu_pass_names[size_t(row.pass)]:"Unknown")
                    <<"\",\"view\":\""<<(size_t(id.view)<gpu_view_names.size()?gpu_view_names[size_t(id.view)]:"Unknown")
                    <<"\",\"owner\":"<<id.owner<<",\"generation\":"<<id.generation<<",\"view_revision\":"<<id.view_revision<<",\"face\":";
                if(id.face==UINT32_MAX)out<<"null";else out<<id.face;
                out<<",\"width\":"<<id.width<<",\"height\":"<<id.height<<",\"state\":\""<<gpu_state(row.state)<<"\",\"begin_tick\":"<<row.begin_tick
                    <<",\"end_tick\":"<<row.end_tick<<",\"milliseconds\":";number(row.milliseconds,row.state==GpuSampleState::Valid);out<<'}';
            }out<<"]}";
        }
        out<<"],\"task_type_names\":[";
        for(size_t t=0;t<task_type_names.size();++t){if(t)out<<',';out<<'"'<<task_type_names[t]<<'"';}
        out<<"],\"task_type_states\":[";
        for(size_t t=0;t<snapshot.task_metrics.types.size();++t){if(t)out<<',';out<<'[';
            for(size_t s=0;s<snapshot.task_metrics.states.size();++s){if(s)out<<',';out<<snapshot.task_metrics.types[t][s];}out<<']';}
        const auto& r=snapshot.resources;
        const auto integer=[&](uint64_t v){if(v==UINT64_MAX)out<<"null";else out<<v;};
        out<<"],\"publication_rejections\":"<<snapshot.task_metrics.publication_rejections<<",\"resources\":{\"observed_ns\":"<<r.observed_ns<<",\"dropped\":"<<r.dropped
            <<",\"host_frame\":"<<r.host_frame<<",\"project\":"<<r.project<<",\"operation\":"<<r.operation<<",\"task_limits\":[";
        for(size_t t=0;t<r.task_limits.size();++t){if(t)out<<',';out<<"{\"concurrency\":";integer(r.task_limits[t].concurrency);out<<",\"queue\":";integer(r.task_limits[t].queue);out<<'}';}
        out<<"],\"owners\":[";
        for(size_t i=0;i<r.count;++i){if(i)out<<',';const auto& row=r.rows[i];
            out<<"{\"owner\":\""<<(size_t(row.kind)<resource_names.size()?resource_names[size_t(row.kind)]:"Unknown")<<"\",\"cpu_ms\":";number(row.cpu_ms);
            out<<",\"cpu_budget_ms\":";number(row.cpu_budget_ms);
            out<<",\"source_render_frame\":"<<row.source_render_frame<<",\"overrun_reason\":";integer(row.overrun_reason==UINT32_MAX?UINT64_MAX:row.overrun_reason);
            for(size_t m=0;m<row.values.size();++m){out<<",\""<<resource_metric_names[m]<<"\":";integer(row.values[m]);}out<<'}';}
        out<<"]}}"; return bool(out);
    } catch (...) { return false; }
}
enum class CaptureExportResult { Saved, IoError, InvalidSnapshot };
class CaptureExporter {
public:
    // At most one frozen snapshot/writer. Destruction joins only at host
    // shutdown; UI polls never wait. No per-frame disk or Console activity.
    bool busy() const noexcept { return job_.valid() && job_.wait_for(std::chrono::seconds(0)) != std::future_status::ready; }
    bool start(std::filesystem::path destination, std::shared_ptr<const CaptureSnapshot> snapshot) noexcept {
        if (job_.valid() || !snapshot) return false;
        try {
            job_ = std::async(std::launch::async, [destination = std::move(destination), snapshot = std::move(snapshot)] {
                auto temporary = destination; temporary += ".tmp";
                struct RemoveTemporary { std::filesystem::path path; ~RemoveTemporary() { if (!path.empty()) { std::error_code error; std::filesystem::remove(path,error); } } } cleanup;
                try {
                    // A failed export must not leave a half-written JSON named
                    // as a successful capture or overwrite an existing capture.
                    if (std::filesystem::exists(destination) || std::filesystem::exists(temporary)) return CaptureExportResult::IoError;
                    std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
                    if (!out) return CaptureExportResult::IoError;
                    cleanup.path=temporary;
                    if (!write_capture_json(out, *snapshot)) return CaptureExportResult::IoError;
                    out.flush(); if (!out) return CaptureExportResult::IoError;
                    out.close(); if (!out) return CaptureExportResult::IoError;
                    std::filesystem::rename(temporary,destination);
                    return CaptureExportResult::Saved;
                } catch (...) { return CaptureExportResult::IoError; }
            }); return true;
        } catch (...) { return false; }
    }
    std::optional<CaptureExportResult> poll() noexcept {
        if (!job_.valid() || busy()) return {};
        try { return job_.get(); } catch (...) { return CaptureExportResult::IoError; }
    }
private: std::future<CaptureExportResult> job_;
};
} // namespace sentwin::core::diagnostics
