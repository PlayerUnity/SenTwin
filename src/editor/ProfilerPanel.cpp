#include "ProfilerPanel.h"
#include "../core/ResourceCommitBudget.h"
#include "EditorI18n.h"
#include "EditorTheme.h"
#include <imgui.h>
#include <cstdio>
namespace sentwin::editor {
namespace {
const char* tr(const char* key){return i18n::text(key);}
void time_value(double ms){if(std::isfinite(ms)&&ms>=0)ImGui::Text("%.3f ms",ms);else ImGui::TextDisabled("N/A");}
void integer(uint64_t n,bool bytes=false){if(n==UINT64_MAX)ImGui::TextDisabled("N/A");else if(bytes)ImGui::Text("%.3f MiB",double(n)/1048576.);else ImGui::Text("%llu",static_cast<unsigned long long>(n));}
const char* gpu_reason(prof::GpuSampleState s){constexpr std::array keys{"Valid","Not executed","Capture disabled","Queue timestamps unsupported","Invalid timestamp period",
    "Query pool unavailable","GPU sample not ready","Command buffer not submitted","Query read failed","Incomplete query recording","Query capacity exceeded","Unsafe query reuse","Timestamp wrap ambiguous"};
    return size_t(s)<keys.size()?tr(keys[size_t(s)]):tr("Unknown");}
void summary(const char* label,const prof::Summary& s){ImGui::TextUnformatted(tr(label));ImGui::SameLine();
    if(s.valid)ImGui::Text("P50 %.3f / P95 %.3f / Max %.3f ms  (n=%zu)",s.p50,s.p95,s.maximum,s.samples);else ImGui::TextDisabled("N/A");}
void cell(const char* text){ImGui::TableNextColumn();ImGui::TextUnformatted(text);}
}
void ProfilerPanel::draw(){
    session.contents_visible=false;if(!session.open)return;
    ImGui::SetNextWindowSize(EditorTheme::size(960,680),ImGuiCond_FirstUseEver);
    if(!ImGui::Begin(i18n::window("Profiler"),&session.open)){ImGui::End();return;}
    session.contents_visible=true;
    auto& m=session.model;
    if(session.snapshot_error)ImGui::TextDisabled("%s",tr("Profiler refresh failed; displayed data may be stale."));
    if(!session.sampling()&&prof::state.active)ImGui::TextDisabled("%s",tr("Legacy capture is active independently of interactive sampling."));
    if(ImGui::Button(tr(session.sampling()?"Stop sampling":"Start sampling")))session.sampling(!session.sampling(),session.details());
    ImGui::SameLine();bool detailed=session.details();
    ImGui::BeginDisabled(!session.sampling());if(ImGui::Checkbox(tr("Detailed scopes and task events"),&detailed))session.sampling(session.sampling(),detailed);ImGui::EndDisabled();
    bool light=m.lightweight;if(ImGui::Checkbox(tr("Live task and budget status"),&light))m.lightweight=light;
    ImGui::SameLine();if(ImGui::Button(tr(m.paused?"Resume display":"Pause display"))){if(m.paused)m.follow();else m.paused=true;}
    ImGui::SameLine();if(ImGui::Button(tr("Select spike")))m.spike();
    ImGui::SameLine();if(ImGui::Button(tr("Follow latest")))m.follow();
    if(ImGui::Button(tr("Clear diagnostic history")))session.clear();
    ImGui::SameLine();ImGui::BeginDisabled(session.export_status==ProfilerExportStatus::Writing);
    if(ImGui::Button(tr("Export sample")))session.export_once();ImGui::EndDisabled();
    constexpr std::array status{"Export idle","Export requested","Export writing","Export saved in Logs","Export I/O failed","Export snapshot unavailable","Export destination unavailable"};
    ImGui::SameLine();ImGui::TextDisabled("%s",tr(status[size_t(session.export_status)]));
    ImGui::TextWrapped("%s",tr("Pause freezes this display only. Clear removes diagnostics, not resource caches. Legacy environment capture can remain active."));
    if(!m.snapshot){ImGui::TextDisabled("N/A: %s",tr("No published sample yet"));ImGui::End();return;}
    if(ImGui::BeginTabBar("ProfilerTabs")){
        if(ImGui::BeginTabItem(tr("Frame overview"))){overview();ImGui::EndTabItem();}
        if(ImGui::BeginTabItem(tr("CPU / GPU stages"))){stages();ImGui::EndTabItem();}
        if(ImGui::BeginTabItem(tr("Tasks and budgets"))){tasks();budgets();ImGui::EndTabItem();}
        ImGui::EndTabBar();
    }
    ImGui::End();
}
void ProfilerPanel::plot(){
    auto& m=session.model;
    const auto top=ImGui::GetCursorScreenPos();const ImVec2 size{std::max(1.f,ImGui::GetContentRegionAvail().x),EditorTheme::px(160)};
    ImGui::InvisibleButton("FramePlot",size);auto* draw=ImGui::GetWindowDrawList();
    draw->AddRectFilled(top,{top.x+size.x,top.y+size.y},ImGui::GetColorU32(EditorTheme::color(EditorTheme::ColorToken::Control)));
    float maximum=1;for(size_t i=0;i<m.frames;++i){if(std::isfinite(m.cpu[i]))maximum=std::max(maximum,m.cpu[i]);if(std::isfinite(m.gpu[i]))maximum=std::max(maximum,m.gpu[i]);}
    maximum*=1.1f;
    const auto point=[&](size_t i,float v){return ImVec2(top.x+(m.frames>1?float(i)/float(m.frames-1):0)*size.x,top.y+size.y-std::clamp(v/maximum,0.f,1.f)*size.y);};
    const auto series=[&](const auto& values,EditorTheme::ColorToken token){for(size_t i=1;i<m.frames;++i)if(std::isfinite(values[i-1])&&std::isfinite(values[i]))draw->AddLine(point(i-1,values[i-1]),point(i,values[i]),ImGui::GetColorU32(EditorTheme::color(token)),EditorTheme::px(1.5f));};
    draw->PushClipRect(top,{top.x+size.x,top.y+size.y},true);series(m.cpu,EditorTheme::ColorToken::Accent);series(m.gpu,EditorTheme::ColorToken::Info);
    for(size_t i=0;i<m.frames;++i)if(m.frame_ids[i]==m.selected_frame){const auto p=point(i,0);draw->AddLine({p.x,top.y},{p.x,top.y+size.y},ImGui::GetColorU32(ImGuiCol_Text));}
    draw->PopClipRect();
    if(m.frames&&ImGui::IsItemHovered()){
        const auto index=size_t(std::clamp((ImGui::GetIO().MousePos.x-top.x)/size.x,0.f,1.f)*float(m.frames-1)+.5f);
        ImGui::BeginTooltip();ImGui::Text("%s %llu",tr("Host frame"),static_cast<unsigned long long>(m.frame_ids[index]));
        ImGui::TextUnformatted("CPU Host");ImGui::SameLine();time_value(m.cpu[index]);ImGui::TextUnformatted("GPU");ImGui::SameLine();time_value(m.gpu[index]);ImGui::EndTooltip();
        if(ImGui::IsMouseClicked(ImGuiMouseButton_Left))m.select(index);
    }
    ImGui::Text("0 - %.3f ms | %zu / %zu",maximum,m.frames,m.frame_capacity);
    ImGui::SameLine();ImGui::TextColored(EditorTheme::color(EditorTheme::ColorToken::Accent),"CPU Host");
    ImGui::SameLine();ImGui::TextColored(EditorTheme::color(EditorTheme::ColorToken::Info),"GPU");
    ImGui::TextDisabled("%s",tr("X axis: captured frame order, not equally spaced time."));
}
void ProfilerPanel::overview(){
    auto& m=session.model;summary("CPU Host span",m.host_summary);summary("GPU submitted span",m.gpu_summary);
    ImGui::TextUnformatted(tr("Sample window"));ImGui::SameLine();time_value(m.window_ms);
    ImGui::SameLine();ImGui::Text("| %s: %llu",tr("Capture generation"),static_cast<unsigned long long>(m.snapshot->capture));
    ImGui::TextUnformatted(tr("GPU CPU-submit window"));ImGui::SameLine();time_value(m.gpu_window_ms);
    ImGui::TextWrapped("%s",tr("GPU and CPU have different sample windows. Intervals may overlap: never sum GPU passes or add CPU and GPU time. Gaps mean N/A, not zero."));
    plot();const auto* f=m.frame();if(!f){ImGui::TextDisabled("N/A: %s",tr("Selected frame unavailable or overwritten"));return;}
    ImGui::Text("%s %llu",tr("Host frame"),static_cast<unsigned long long>(f->id));
    ImGui::TextUnformatted(tr("CPU Host span"));ImGui::SameLine();time_value(f->valid?f->host_span_ms:-1);
    ImGui::TextUnformatted(tr("Host interval"));ImGui::SameLine();time_value(f->interval_valid?f->host_interval_ms:-1);
    ImGui::SameLine();if(f->interval_valid&&std::isfinite(f->host_interval_ms)&&f->host_interval_ms>0)ImGui::Text("(%.1f FPS, %s)",1000./f->host_interval_ms,tr("auxiliary"));
    const double waits=ProfilerModel::waits(*f),throttle=ProfilerModel::stage(*f,prof::Stage::IntentionalThrottle);
    ImGui::TextUnformatted(tr("Annotated waits / Present CPU"));ImGui::SameLine();time_value(waits);
    ImGui::TextUnformatted(tr("Intentional throttle"));ImGui::SameLine();time_value(throttle);
    ImGui::TextUnformatted(tr("Non-wait wall time (not CPU occupancy)"));ImGui::SameLine();time_value(f->valid?std::max(0.,f->host_span_ms-std::max(0.,waits)-std::max(0.,throttle)):-1);
    ImGui::TextUnformatted(tr("Asset Commit exclusive"));ImGui::SameLine();time_value(ProfilerModel::stage(*f,prof::Stage::AssetCommit));
    ImGui::TextUnformatted(tr("Model preparation overruns in selected frame"));ImGui::SameLine();integer(f->valid?f->counters[size_t(prof::Counter::ModelPreparationOverrun)]:UINT64_MAX);
    ImGui::TextWrapped("%s",tr("Present CPU is not measured VSync. Uninstrumented stalls may remain in non-wait wall time. Optional stages require detailed capture."));
}
void ProfilerPanel::stages(){
    auto& m=session.model;const auto* f=m.frame();if(!f){ImGui::TextDisabled("N/A: %s",tr("Selected frame unavailable or overwritten"));return;}
    ImGui::Text("%s %llu",tr("Host frame"),static_cast<unsigned long long>(f->id));
    ImGui::TextWrapped("%s",tr("CPU inclusive contains children; exclusive excludes them. Names are stable recorder identifiers. Missing/disabled samples are N/A."));
    if(ImGui::BeginTable("CPUStages",3,ImGuiTableFlags_RowBg|ImGuiTableFlags_ScrollY|ImGuiTableFlags_BordersInnerV,{0,EditorTheme::px(210)})){
        ImGui::TableSetupColumn(tr("Stage"));ImGui::TableSetupColumn(tr("Exclusive"));ImGui::TableSetupColumn(tr("Inclusive"));ImGui::TableHeadersRow();
        ImGuiListClipper clip;clip.Begin(int(prof::stage_count));while(clip.Step())for(int i=clip.DisplayStart;i<clip.DisplayEnd;++i){ImGui::TableNextRow();cell(prof::stage_names[i]);
            ImGui::TableNextColumn();time_value(ProfilerModel::stage(*f,prof::Stage(i)));ImGui::TableNextColumn();time_value(f->valid&&f->recorded[i]?f->inclusive[i]:-1);}
        ImGui::EndTable();
    }
    if(m.gpu_frame_count>1){int selection=int(m.selected_gpu);if(ImGui::SliderInt(tr("GPU submission instance"),&selection,0,int(m.gpu_frame_count-1))){m.selected_gpu=size_t(selection);m.paused=true;m.selected_frame=f->id;}}
    const auto* g=m.gpu_frame();
    if(!g){ImGui::TextDisabled("GPU N/A: %s",tr("No matching completed submission; sample may be pending, disabled or overwritten"));return;}
    ImGui::Text("GPU %s | Render=%llu Submit=%llu Complete=%llu Host=%llu -> %llu Slot=%u Queue=%u:%u",gpu_reason(g->state),
        static_cast<unsigned long long>(g->tag.render_frame),static_cast<unsigned long long>(g->tag.submission),static_cast<unsigned long long>(g->tag.completed_render_frame),
        static_cast<unsigned long long>(g->tag.host_frame),static_cast<unsigned long long>(g->tag.completed_host_frame),g->tag.frame_slot,g->tag.queue_family,g->tag.queue_index);
    ImGui::TextUnformatted(tr("GPU latency (render frames)"));ImGui::SameLine();
    integer(g->state==prof::GpuSampleState::Valid&&g->tag.submission&&g->tag.completed_ns&&g->tag.completed_render_frame>=g->tag.render_frame?g->tag.completed_render_frame-g->tag.render_frame:UINT64_MAX);
    ImGui::SameLine();ImGui::Text("Dropped=%u Faults=%u",g->dropped,g->faults);
    const char* views[]{tr("All views"),"Shared","Scene","Game","Preview","Presentation"};ImGui::Combo(tr("View filter"),&view_filter_,views,6);
    std::array<size_t,prof::gpu_instance_capacity> rows{};size_t count=0;for(size_t i=0;i<g->count;++i)if(!view_filter_||size_t(g->passes[i].identity.view)==size_t(view_filter_-1))rows[count++]=i;
    if(ImGui::BeginTable("GPUStages",6,ImGuiTableFlags_RowBg|ImGuiTableFlags_ScrollY|ImGuiTableFlags_ScrollX,{0,EditorTheme::px(220)})){
        for(const char* name:{"Pass / view","Owner / generation","Face / extent","GPU interval","Sample state","Instance"})ImGui::TableSetupColumn(tr(name));ImGui::TableHeadersRow();
        ImGuiListClipper clip;clip.Begin(int(count));while(clip.Step())for(int n=clip.DisplayStart;n<clip.DisplayEnd;++n){const auto& row=g->passes[rows[n]];const auto& id=row.identity;
            ImGui::TableNextRow();ImGui::TableNextColumn();ImGui::Text("%s / %s",prof::gpu_pass_names[size_t(row.pass)],prof::gpu_view_names[size_t(id.view)]);
            ImGui::TableNextColumn();ImGui::Text("%llu / %llu",static_cast<unsigned long long>(id.owner),static_cast<unsigned long long>(id.generation));
            ImGui::TableNextColumn();if(id.face==UINT32_MAX)ImGui::Text("- / %ux%u",id.width,id.height);else ImGui::Text("%u / %ux%u",id.face,id.width,id.height);
            ImGui::TableNextColumn();time_value(row.state==prof::GpuSampleState::Valid?row.milliseconds:-1);cell(gpu_reason(row.state));ImGui::TableNextColumn();ImGui::Text("%zu",rows[n]);}
        ImGui::EndTable();
    }
    if(ImGui::TreeNode(tr("GPU pass types without instances"))){for(size_t p=0;p<prof::gpu_pass_count;++p){bool present=false;
        for(size_t i=0;i<g->count;++i)present|=g->passes[i].pass==prof::GpuPass(p);
        if(!present)ImGui::Text("%s: N/A (%s)",prof::gpu_pass_names[p],gpu_reason(g->pass_state(prof::GpuPass(p))));}ImGui::TreePop();}
}
void ProfilerPanel::tasks(){
    auto& m=session.model;const auto& s=*m.snapshot;
    if(!m.lightweight){ImGui::TextDisabled("%s",tr("Live task and budget status disabled"));return;}
    ImGui::Text("%s: %zu / %zu",tr("Retained task rows"),m.task_count,m.task_capacity);
    ImGui::TextDisabled("TaskTrace scope=Process | Limits scope=Owner (Project=%llu Operation=%llu)",
        static_cast<unsigned long long>(s.resources.project),static_cast<unsigned long long>(s.resources.operation));
    ImGui::TextWrapped("%s",tr("Gauges use original TaskTrace states; not inferred from disappearing rows. Terminal counters are process cumulative. Event loss or capture toggles mean partial history."));
    ImGui::TextDisabled("%s",tr("Concurrent gauges are approximate observations, not an atomic all-task transaction."));
    ImGui::Text("%s: %llu / %llu / %llu | %s: %llu | Dropped=%llu ProducerOverflow=%llu",tr("Cancelled / failed / completed"),
        static_cast<unsigned long long>(s.task_metrics.states[size_t(prof::TaskState::Cancelled)]),static_cast<unsigned long long>(s.task_metrics.states[size_t(prof::TaskState::Failed)]),
        static_cast<unsigned long long>(s.task_metrics.states[size_t(prof::TaskState::Completed)]),tr("Rejected publications"),static_cast<unsigned long long>(s.task_metrics.publication_rejections),
        static_cast<unsigned long long>(s.task_metrics.dropped),static_cast<unsigned long long>(s.task_metrics.producer_overflow));
    if(ImGui::BeginTable("TaskTypes",6,ImGuiTableFlags_RowBg|ImGuiTableFlags_BordersInnerV)){
        for(auto label:{"Task type","Queued","Running","AwaitingCommit","Admission limit","Queue limit"})ImGui::TableSetupColumn(tr(label));ImGui::TableHeadersRow();
        for(size_t i=0;i<size_t(prof::TaskType::Count);++i){ImGui::TableNextRow();cell(prof::task_type_names[i]);
            for(auto state:{prof::TaskState::Queued,prof::TaskState::Running,prof::TaskState::AwaitingCommit}){ImGui::TableNextColumn();integer(s.task_metrics.types[i][size_t(state)]);}
            ImGui::TableNextColumn();integer(s.resources.task_limits[i].concurrency);ImGui::TableNextColumn();integer(s.resources.task_limits[i].queue);}
        ImGui::EndTable();
    }
    ImGui::TextWrapped("%s",tr("Limits are per original owner, not a new global worker pool. Model admission shares its gate with uploads. N/A means not bounded or not observed."));
    if(ImGui::InputScalar("TaskId",ImGuiDataType_U64,&task_id_))m.select_task(task_id_);
    if(ImGui::BeginTable("TaskRows",5,ImGuiTableFlags_RowBg|ImGuiTableFlags_ScrollY,{0,EditorTheme::px(150)})){
        for(auto label:{"TaskId","Task type","State","Reason","Held / result bytes"})ImGui::TableSetupColumn(tr(label));ImGui::TableHeadersRow();
        ImGuiListClipper clip;clip.Begin(int(m.task_count));while(clip.Step())for(int i=clip.DisplayStart;i<clip.DisplayEnd;++i){const auto& t=m.tasks[i];
            ImGui::TableNextRow();ImGui::TableNextColumn();ImGui::PushID(i);char id[32];std::snprintf(id,sizeof(id),"%llu",static_cast<unsigned long long>(t.id));
            if(ImGui::Selectable(id,t.id==m.selected_task,ImGuiSelectableFlags_SpanAllColumns)){task_id_=t.id;m.select_task(t.id);}ImGui::PopID();
            cell(prof::task_type_names[size_t(t.type)]);cell(tr(prof::task_state_names[size_t(t.state)]));cell(tr(prof::task_reason_names[size_t(t.reason)]));
            ImGui::TableNextColumn();integer(t.actual_bytes,true);ImGui::SameLine();ImGui::TextUnformatted("/");ImGui::SameLine();integer(t.result_bytes,true);}
        ImGui::EndTable();
    }
    if(m.selected_task){ImGui::Text("TaskId=%llu (%zu/%zu)",static_cast<unsigned long long>(m.selected_task),m.detail_events.size(),m.detail_capacity);
        if(m.detail_events.empty())ImGui::TextDisabled("N/A: %s",tr("Task not retained in bounded history"));
        constexpr std::array kinds{"Enqueued","Started","Execution ended","Cancellation requested","Commit began","Commit ended","Terminal","Memory observation","Waiting"};
        for(const auto& t:m.detail_events){ImGui::Text("t=%llu ns | %s / %s | %s",static_cast<unsigned long long>(t.time_ns),tr(prof::task_state_names[size_t(t.state)]),tr(prof::task_reason_names[size_t(t.reason)]),size_t(t.kind)<kinds.size()?tr(kinds[size_t(t.kind)]):tr("Unknown"));}
        if(!m.detail_events.empty()){const auto& t=m.detail_events.back();const bool valid=t.born_capture==t.capture&&t.queued_ns&&t.started_ns>=t.queued_ns;
            ImGui::TextUnformatted(tr("Queue wait / execution / commit"));ImGui::SameLine();time_value(valid?double(t.started_ns-t.queued_ns)/1e6:-1);ImGui::SameLine();time_value(valid&&t.execution_end_ns?double(t.execution_ns)/1e6:-1);ImGui::SameLine();time_value(valid&&t.first_commit_ns&&(t.kind==prof::TaskEventKind::CommitEnd||t.kind==prof::TaskEventKind::Terminal)?double(t.commit_ns)/1e6:-1);
            ImGui::Text("Project=%llu Scene=%llu Operation=%llu Generation=%llu",static_cast<unsigned long long>(t.owner.project),static_cast<unsigned long long>(t.owner.scene),static_cast<unsigned long long>(t.owner.operation),static_cast<unsigned long long>(t.owner.generation));}
    }
}
void ProfilerPanel::budgets(){
    auto& m=session.model;if(!m.lightweight)return;const auto& r=m.snapshot->resources;
    ImGui::SeparatorText(tr("Resource budgets"));
    ImGui::TextWrapped("%s",tr("Owner observations, not engine-wide memory totals. Reserved preparation, shared payloads, residency and retirement are distinct; do not add overlapping owners or phases."));
    if(!r.observed_ns){ImGui::TextDisabled("N/A: %s",tr("No published resource observation"));return;}
    ImGui::Text("Dropped=%llu",static_cast<unsigned long long>(r.dropped));
    ImGui::Text("Host=%llu | Project=%llu Operation=%llu | %s %.3f ms",static_cast<unsigned long long>(r.host_frame),static_cast<unsigned long long>(r.project),static_cast<unsigned long long>(r.operation),tr("Observation age"),
        m.snapshot->captured_ns>=r.observed_ns?double(m.snapshot->captured_ns-r.observed_ns)/1e6:0.);
    for(size_t i=0;i<r.count;++i){const auto& row=r.rows[i];ImGui::PushID(int(i));
        if(ImGui::TreeNode(tr(prof::resource_names[size_t(row.kind)]))){
            ImGui::TextUnformatted(tr("Owner CPU / budget"));ImGui::SameLine();time_value(row.cpu_ms);ImGui::SameLine();time_value(row.cpu_budget_ms);
            if(row.source_render_frame)ImGui::Text("%s %llu",tr("Completed render frame"),static_cast<unsigned long long>(row.source_render_frame));
            if(row.overrun_reason<core::commit_reason_names.size())ImGui::TextWrapped("%s: %s",tr("Overrun step"),tr(core::commit_reason_names[row.overrun_reason]));
            if(ImGui::BeginTable("ResourceValues",2,ImGuiTableFlags_RowBg)){
                for(size_t n=0;n<row.values.size();++n){ImGui::TableNextRow();cell(tr(prof::resource_metric_names[n]));ImGui::TableNextColumn();
                    const bool bytes=(n>=size_t(prof::ResourceMetric::PreparationBytes)&&n<=size_t(prof::ResourceMetric::UploadFrameLimit))||
                        (n>=size_t(prof::ResourceMetric::DescriptorBytes)&&n<=size_t(prof::ResourceMetric::EstimatedWorkingLimit));integer(row.values[n],bytes);}
                ImGui::EndTable();}
            ImGui::TreePop();}ImGui::PopID();
    }
}
}
