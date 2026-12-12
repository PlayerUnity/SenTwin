#pragma once
#include "SetViewDisplayCommand.h"
#include "EditorTransaction.h"
#include "EditorI18n.h"
#include "EditorPicker.h"
#include "EnvironmentImportCoordinator.h"
#include "../assets/AssetManager.h"
#include "../core/Utf8Path.h"
#include <imgui.h>
#include <cstring>
#include <string_view>

namespace sentwin::editor {
// Panel contains widgets only; mutations/Undo go through the one EditSession.
inline void draw_view_display_settings(const sentwin::scene::ViewDisplaySettings& current,
    EditorCommandContext& context, EditorCommandStack& stack, EditorEditSession& session, bool editable,
    bool& override_enabled, float& override_ev, AssetManager* assets=nullptr,
    EnvironmentImportCoordinator* imports=nullptr,const char* runtime_state="",const char* runtime_error="",bool* retry_runtime=nullptr,bool previous_environment=false) {
    using namespace sentwin::scene;
    const auto text=i18n::text;
    ImGui::TextUnformatted(text("Environment lighting"));
    ImGui::BeginDisabled(!editable);
    // Registry values only. Preparation/publication run in the Project pump.
    static EditorPickerState picker;static bool import_picker=false;
    const auto picker_scope=context.project_id+":"+context.scene_id+":"+std::to_string(context.scene_generation);
    const auto set_environment=[&](const std::string& uuid){if(session.active())session.commit_edit(stack,context);
        auto next=current;next.environment.environment_uuid=uuid;
        if(next!=current)stack.execute(std::make_unique<SetViewDisplayCommand>(context.command_scope(),current,next),context);};
    if(assets&&imports) {
        if(ImGui::Button(text("Select Environment..."))) {
            std::vector<PickerItem> items;
            for(const auto& row:assets->artifact_registry().entries())if(row.type==assets::AssetType::Environment)
                items.push_back({row.handle.uuid,core::path_to_utf8(row.relative_path.stem()),core::path_to_utf8(row.relative_path),{},!row.missing,"Missing"});
            import_picker=false;picker.open("EnvironmentPicker",picker_scope,std::move(items),current.environment.environment_uuid);
        }
        ImGui::SameLine();if(ImGui::Button(text("Clear Environment")))set_environment({});
        ImGui::BeginDisabled(imports->busy());
        if(ImGui::Button(text("Import HDR Environment..."))) {
            std::vector<PickerItem> items;
            for(const auto& row:assets->asset_registry().entries())if(row.type==assets::AssetType::Texture&&row.relative_path.extension()==".hdr")
                items.push_back({row.handle.uuid,core::path_to_utf8(row.relative_path.stem()),core::path_to_utf8(row.relative_path),{},!row.missing,"Missing"});
            import_picker=true;picker.open("EnvironmentPicker",picker_scope,std::move(items));
        }
        ImGui::EndDisabled();
        picker.validate(picker_scope);
        if(auto selected=draw_editor_picker("EnvironmentPicker",text(import_picker?"Import HDR Environment":"Select Environment"),picker,picker_scope)) {
            if(import_picker){if(const auto* row=assets->asset_registry().find_by_uuid(*selected))imports->request(*row);}
            else if(const auto* row=assets->artifact_registry().find_by_uuid(*selected);row&&!row->missing&&row->type==assets::AssetType::Environment)set_environment(*selected);
        }
        static constexpr const char* states[]{"None","Queued","Preparing","Publishing","Resolved","Failed","Cancelled"};
        ImGui::Text("%s: %s",text("Environment import"),text(states[static_cast<unsigned>(imports->state())]));
        if(!imports->error().empty())ImGui::TextWrapped("%s",imports->error().c_str());
        if(imports->state()==EnvironmentImportCoordinator::State::Failed && ImGui::Button(text("Retry Environment Import")))imports->retry();
        if(imports->state()==EnvironmentImportCoordinator::State::Ready && ImGui::Button(text("Use Imported Environment")))set_environment(imports->environment_uuid());
        ImGui::TextWrapped("%s",text("Import uses registered Radiance RGBE HDR sources in this Project. It does not assign automatically."));
    }
    if (!current.environment.environment_uuid.empty() && runtime_state && *runtime_state)
        ImGui::Text("%s: %s", text("Environment GPU"), text(runtime_state));
    if(runtime_error&&*runtime_error)ImGui::TextWrapped("%s",runtime_error);
    const std::string_view state=runtime_state?runtime_state:"";
    if(previous_environment)ImGui::TextWrapped("%s",text("Using the previous complete IBL while the selected environment loads."));
    else if(!current.environment.environment_uuid.empty() && state!="Ready")
        ImGui::TextWrapped("%s",text(current.environment.procedural_sky_lighting ?
            "Using procedural sky lighting until the HDR environment is ready." :
            "No complete IBL is bound; using simple diffuse fallback."));
    if(retry_runtime && (state=="Missing"||state=="Failed") && ImGui::Button(text("Retry Environment Binding")))*retry_runtime=true;
    static char draft[129]{};static bool editing=false;static EditorCommandScope draft_scope;
    if(ImGui::IsWindowAppearing())editing=false;
    const bool scope_changed=draft_scope.project_uuid!=context.project_id||draft_scope.scene_identity!=context.scene_id||draft_scope.scene_generation!=context.scene_generation;
    if(!editing || scope_changed) {std::memset(draft,0,sizeof(draft));std::memcpy(draft,current.environment.environment_uuid.data(),current.environment.environment_uuid.size());
        if(scope_changed)draft_scope=context.command_scope();editing=false;}
    ImGui::InputText(text("Environment UUID"),draft,sizeof(draft));
    if(ImGui::IsItemActivated()){if(session.active())session.commit_edit(stack,context);editing=true;}
    if(editing && ImGui::IsItemDeactivated()) {
        if(!ImGui::IsKeyPressed(ImGuiKey_Escape) && current.environment.environment_uuid!=draft){auto next=current;next.environment.environment_uuid=draft;
            stack.execute(std::make_unique<SetViewDisplayCommand>(context.command_scope(),current,next),context);}
        editing=false;
    }
    bool daylight = current.environment.procedural_sky_lighting;
    if (ImGui::Checkbox(text("Sky lighting without HDR"), &daylight)) {
        if (session.active()) session.commit_edit(stack, context);
        auto next = current;
        next.environment.procedural_sky_lighting = daylight;
        stack.execute(std::make_unique<SetViewDisplayCommand>(context.command_scope(), current, next), context);
    }
    ImGui::SetItemTooltip("%s", text("The sky lights shaded surfaces and provides approximate metal reflections."));
    auto env_drag=[&](const char* label,bool rotation) {
        float parameter=rotation?current.environment.rotation_degrees:current.environment.intensity;
        const char* key=rotation?"environment-rotation":"environment-intensity";
        const bool changed=ImGui::DragFloat(text(label),&parameter,rotation?.25f:.02f,rotation?-360.f:0.f,rotation?360.f:65504.f,"%.2f",ImGuiSliderFlags_AlwaysClamp);
        if(ImGui::IsItemActivated()){if(session.active())session.commit_edit(stack,context);EditorEditDescriptor d;d.before_value=current;d.merge_key=key;
            session.begin_edit(std::move(d),std::make_unique<SetViewDisplayCommand>(context.command_scope(),current,current),context);}
        const bool owns=session.active()&&session.descriptor().merge_key==key;
        if(owns&&changed){auto next=current;(rotation?next.environment.rotation_degrees:next.environment.intensity)=parameter;
            session.preview_update(next,std::make_unique<SetViewDisplayCommand>(context.command_scope(),current,next),context);}
        if(owns&&ImGui::IsKeyPressed(ImGuiKey_Escape))session.cancel_edit(context);
        else if(owns&&ImGui::IsItemDeactivated())session.commit_edit(stack,context);
    };
    env_drag("Environment intensity",false);env_drag("Environment rotation (Y degrees)",true);
    int background=int(current.environment.background);const char* names[]{text("Procedural background"),text("Environment background"),text("Black background")};
    if(ImGui::Combo(text("Background"),&background,names,3)){if(session.active())session.commit_edit(stack,context);auto next=current;next.environment.background=static_cast<EnvironmentBackground>(background);
        stack.execute(std::make_unique<SetViewDisplayCommand>(context.command_scope(),current,next),context);}
    ImGui::EndDisabled();
    if(current.environment.background==EnvironmentBackground::Environment && state!="Ready" && !previous_environment)
        ImGui::TextWrapped("%s",text("The environment background falls back to the procedural sky until IBL is ready."));
    ImGui::Separator();
    ImGui::TextUnformatted(text("Scene display (Game / Player)"));
    ImGui::BeginDisabled(!editable);
    int tone=current.tone_mapping==ToneMapping::FilmicFit?1:0;
    const char* tone_names[]{text("Legacy Clamp"),text("FilmicFit (ACES approximation)")};
    if(ImGui::Combo(text("Tone Mapping"),&tone,tone_names,2)) {
        if(session.active())session.commit_edit(stack,context);
        auto next=current;next.tone_mapping=tone==1?ToneMapping::FilmicFit:ToneMapping::LegacyClamp;
        stack.execute(std::make_unique<SetViewDisplayCommand>(context.command_scope(),current,next),context);
    }
    float exposure=current.exposure_ev;
    const bool changed=ImGui::DragFloat(text("Exposure EV"),&exposure,.05f,-16,16,"%.2f EV",ImGuiSliderFlags_AlwaysClamp);
    if(ImGui::IsItemActivated() && !session.active()) {
        EditorEditDescriptor descriptor;descriptor.before_value=current;descriptor.merge_key="scene-display";
        session.begin_edit(std::move(descriptor),std::make_unique<SetViewDisplayCommand>(context.command_scope(),current,current),context);
    }
    const bool owns=session.active() && session.descriptor().merge_key=="scene-display";
    if(owns && changed){auto value=current;value.exposure_ev=exposure;session.preview_update(value,std::make_unique<SetViewDisplayCommand>(context.command_scope(),current,value),context);}
    if(owns && ImGui::IsKeyPressed(ImGuiKey_Escape))session.cancel_edit(context);
    else if(owns && ImGui::IsItemDeactivated())session.commit_edit(stack,context);
    ImGui::SameLine();
    if(ImGui::Button(text("Reset Exposure")) && current.exposure_ev!=0) {
        if(session.active())session.commit_edit(stack,context);
        auto next=current;next.exposure_ev=0;
        stack.execute(std::make_unique<SetViewDisplayCommand>(context.command_scope(),current,next),context);
    }
    ImGui::EndDisabled();
    ImGui::TextWrapped("%s",text("0 EV = x1; +1 EV = x2. Manual only; no automatic exposure."));
    ImGui::Separator();
    ImGui::Checkbox(text("Scene View exposure override (not saved)"),&override_enabled);
    if(override_enabled) ImGui::DragFloat(text("Viewing EV"),&override_ev,.05f,-16,16,"%.2f EV",ImGuiSliderFlags_AlwaysClamp);
    ImGui::TextWrapped("%s",text("UI, Grid and selection are not exposed. FilmicFit is not full ACES."));
}
}
