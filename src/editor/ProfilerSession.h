#pragma once
#include "ProfilerModel.h"
#include "../core/FrameDiagnosticsExport.h"
#include <functional>
namespace sentwin::editor {
enum class ProfilerExportStatus { Idle, Requested, Writing, Saved, IoError, InvalidSnapshot, NoDestination };
// Host pump, not a task/resource scheduler. draw() only sends intents.
class ProfilerSession {
public:
    using Resources=std::function<prof::ResourceSample()>;
    using Freeze=std::function<std::shared_ptr<const prof::CaptureSnapshot>()>;
    ProfilerModel model;
    bool open=false,contents_visible=false;
    ProfilerExportStatus export_status=ProfilerExportStatus::Idle;
    bool snapshot_error=false;
    uint64_t snapshots=0;
    bool sampling()const{return prof::capture_enabled.load();}
    bool details()const{return prof::detailed_capture_enabled.load();}
    void sampling(bool on,bool detailed){prof::request_capture(on,detailed);if(on)model.follow();else model.paused=true;next_refresh_=0;}
    void clear(){prof::request_history_clear();model.snapshot.reset();model.frames=model.task_count=model.gpu_frame_count=0;model.selected_frame=0;next_refresh_=0;}
    void export_once(){if(export_status!=ProfilerExportStatus::Writing){export_status=ProfilerExportStatus::Requested;open=true;}}
    void tick(uint64_t now,const std::filesystem::path& logs,const Resources& resources,const Freeze& freeze=prof::freeze_capture)noexcept{
        try{tick_impl(now,logs,resources,freeze);}catch(...){snapshot_error=true;model.detail_events.clear();next_refresh_=now+250'000'000;
            if(export_status==ProfilerExportStatus::Requested)export_status=ProfilerExportStatus::InvalidSnapshot;}
    }
private:
    void tick_impl(uint64_t now,const std::filesystem::path& logs,const Resources& resources,const Freeze& freeze){
        if(auto result=exporter_.poll())export_status=*result==prof::CaptureExportResult::Saved?ProfilerExportStatus::Saved:ProfilerExportStatus::IoError;
        const bool exporting=export_status==ProfilerExportStatus::Requested;
        const bool refresh=open&&contents_visible&&!model.paused&&(now>=next_refresh_);
        if(refresh||(exporting&&!model.snapshot)){
            if(prof::pending_history_clear.load())return; // host will clear at the next frame boundary
            prof::host_resource_sample=model.lightweight&&resources?resources():prof::ResourceSample{};
            auto snapshot=freeze();if(snapshot){const auto before=model.rebuilds;model.consume(std::move(snapshot));snapshot_error=model.rebuilds==before;if(!snapshot_error)++snapshots;}else snapshot_error=true;next_refresh_=now+250'000'000;
        }
        if(!exporting)return;
        if(logs.empty()){export_status=ProfilerExportStatus::NoDestination;return;}
        if(!model.snapshot){export_status=ProfilerExportStatus::InvalidSnapshot;return;}
        const auto path=logs/("profiler-capture-"+std::to_string(now)+".json");
        export_status=exporter_.start(path,model.snapshot)?ProfilerExportStatus::Writing:ProfilerExportStatus::IoError;
    }
    uint64_t next_refresh_=0;
    prof::CaptureExporter exporter_;
};
}
