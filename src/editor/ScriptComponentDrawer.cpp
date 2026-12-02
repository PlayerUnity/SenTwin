#include "ScriptComponentDrawer.h"
#include "EditorTheme.h"
#include "EditorI18n.h"
#include "ProjectDragPayloads.h"
#include <imgui.h>
#include <algorithm>
#include <array>
#include <cstdio>
namespace sentwin::editor {
namespace {
InspectorPropertyItemEvent field_event(bool changed) {
    const bool active=ImGui::IsItemActive();
    return {ImGui::IsItemActivated(),ImGui::IsItemDeactivated(),
        active&&(ImGui::IsKeyPressed(ImGuiKey_Enter)||ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)),
        active&&ImGui::IsKeyPressed(ImGuiKey_Escape),changed};
}
}
std::optional<std::filesystem::path> accept_script_asset_drop() {
    std::optional<std::filesystem::path> result;
    if(!ImGui::BeginDragDropTarget())return result;
    if(const auto* payload=ImGui::AcceptDragDropPayload(project_drag_payload::asset)) {
        if(payload->IsDelivery() && payload->Data && payload->DataSize>0) {
            const auto* bytes=static_cast<const char*>(payload->Data);
            if(bytes[payload->DataSize-1]=='\0' && std::find(bytes,bytes+payload->DataSize-1,'\0')==bytes+payload->DataSize-1)
                result=std::filesystem::path(bytes);
        }
    }
    ImGui::EndDragDropTarget();return result;
}
ScriptDrawerResult draw_script_component_fields(const ScriptDrawerData& data,EditorPickerState& picker,
    const std::string& scope,bool read_only) {
    ScriptDrawerResult result;
    const auto& before=data.snapshot;
    const auto* selected_type=data.selected_type?&*data.selected_type:nullptr;
    const bool compiling=data.compile_state==ScriptCompileJobState::Queued || data.compile_state==ScriptCompileJobState::CollectingSources ||
        data.compile_state==ScriptCompileJobState::Compiling || data.compile_state==ScriptCompileJobState::Publishing;
    const char* selection_label=selected_type?selected_type->type_name.c_str():before.script_type_id.empty()
        ?compiling?i18n::text("Compiling..."):data.compilation.latest_failed?i18n::text("Compile Failed"):i18n::text("Select a script...")
        :before.script_type_id.c_str();
    if(read_only)ImGui::BeginDisabled();
    if(ImGui::Button((std::string("Script: ")+selection_label+"###SelectScriptType").c_str(),ImVec2(-1,0)))
        picker.open("ScriptTypePicker",scope,data.choices,before.script_type_id.empty()?"action:none":before.script_type_id+"|"+before.script_asset_uuid);
    result.choice=draw_editor_picker("ScriptTypePicker","C# Script",picker,scope);
    if(!read_only)result.drop=accept_script_asset_drop();
    if(selected_type && !data.source_path.empty()) {
        ImGui::TextDisabled("Source: %s",data.source_path.c_str());
        if(ImGui::SmallButton("Open Source"))result.sources.push_back({before.script_asset_uuid,{}});
        ImGui::TextDisabled("File rename preserves class name and ScriptTypeId; rename code using your IDE.");
    }
    if(compiling)ImGui::TextDisabled("Compiling scripts. New types appear after a successful build.");
    else if(data.compilation.latest_failed && before.script_type_id.empty())
        ImGui::TextColored(EditorTheme::color(EditorTheme::ColorToken::Warning),"Script compilation failed. Fix the diagnostics below before selecting the new type.");
    ImGui::TextDisabled("Asset UUID: %s",before.script_asset_uuid.empty()?"Unassigned":before.script_asset_uuid.c_str());
    ImGui::TextDisabled("Script Type: %s",before.script_type_id.empty()?"Unassigned":before.script_type_id.c_str());
    auto enabled=before.enabled;
    if(ImGui::Checkbox("Enabled",&enabled) && !read_only) {
        auto after=before;after.enabled=enabled;
        result.edits.push_back({data.target,"enabled",after,{.changed=true,.discrete=true}});
    }
    if(read_only)ImGui::EndDisabled();
    ImGui::Text("Compile State: %s",script_compile_job_state_name(data.compile_state));
    ImGui::Text("Runtime State: %s",data.runtime_state.c_str());
    if(data.feedback.busy || data.feedback.failed || data.feedback.retry_play) {
        ImGui::TextDisabled("%s",data.feedback.label);
        if(!data.feedback.detail.empty())ImGui::TextWrapped("%s",data.feedback.detail.c_str());
    }
    if(data.missing)ImGui::TextColored(EditorTheme::color(EditorTheme::ColorToken::Warning),"Missing Script. The UUID and serialized data are preserved.");
    if(data.compilation.latest_failed || data.runtime_failed) {
        ImGui::TextColored(EditorTheme::color(EditorTheme::ColorToken::Warning),"Script compile or runtime failed.");
        const auto& diagnostic=data.runtime_diagnostic.empty()?data.compilation.latest_diagnostic:data.runtime_diagnostic;
        if(!diagnostic.empty())ImGui::TextWrapped("%s",diagnostic.c_str());
    }
    if(!data.manifest_error.empty())ImGui::TextColored(EditorTheme::color(EditorTheme::ColorToken::Warning),"Manifest: %s",data.manifest_error.c_str());
    for(const auto& diagnostic:data.diagnostics) {
        if(!before.script_asset_uuid.empty() && diagnostic.asset_uuid!=before.script_asset_uuid)continue;
        ImGui::PushID((diagnostic.error_code+diagnostic.path.string()).c_str());
        ImGui::TextWrapped("%s(%d,%d) %s: %s",diagnostic.path.string().c_str(),diagnostic.line,diagnostic.column,diagnostic.error_code.c_str(),diagnostic.message.c_str());
        if(ImGui::Button("Open Source"))result.sources.push_back({diagnostic.asset_uuid,diagnostic.path});
        ImGui::SameLine();
        if(ImGui::Button("Copy Error"))ImGui::SetClipboardText((diagnostic.error_code+": "+diagnostic.message).c_str());
        ImGui::PopID();
    }
    if (!selected_type) return result;
    ImGui::SeparatorText("Serialized Properties");
    for (const auto& declared : selected_type->properties) {
        const auto stored = std::find_if(before.serialized_properties.begin(),
            before.serialized_properties.end(), [&](const auto& property) {
                return property.property_id == declared.property_id;
            });
        const auto& value = stored == before.serialized_properties.end()
            ? declared.default_value : stored->value;
        if (value.index() != declared.default_value.index()) {
            ImGui::TextColored(EditorTheme::color(EditorTheme::ColorToken::Warning),
                "%s: type changed; old value retained",
                declared.display_name.c_str());
            continue;
        }
        auto after = before;
        auto target = std::find_if(after.serialized_properties.begin(),
            after.serialized_properties.end(), [&](const auto& property) {
                return property.property_id == declared.property_id;
            });
        if (target == after.serialized_properties.end()) {
            after.serialized_properties.push_back(
                {declared.property_id, declared.default_value});
            target = std::prev(after.serialized_properties.end());
        }
        bool changed = false;
        if (read_only) ImGui::BeginDisabled();
        if (auto* item = std::get_if<bool>(&target->value))
            changed = ImGui::Checkbox(declared.display_name.c_str(), item);
        else if (auto* item = std::get_if<std::int32_t>(&target->value))
            changed = ImGui::DragInt(declared.display_name.c_str(), item, 1.0f);
        else if (auto* item = std::get_if<float>(&target->value))
            changed = ImGui::DragFloat(declared.display_name.c_str(), item, 0.05f);
        else if (auto* item = std::get_if<glm::vec2>(&target->value))
            changed = ImGui::DragFloat2(declared.display_name.c_str(), &item->x, 0.05f);
        else if (auto* item = std::get_if<glm::vec3>(&target->value))
            changed = ImGui::DragFloat3(declared.display_name.c_str(), &item->x, 0.05f);
        else if (auto* item = std::get_if<glm::vec4>(&target->value)) {
            changed = declared.type == sentwin::editor::ScriptInspectorPropertyType::Color
                ? ImGui::ColorEdit4(declared.display_name.c_str(), &item->x)
                : ImGui::DragFloat4(declared.display_name.c_str(), &item->x, 0.05f);
        } else {
            std::string text;
            if (const auto* item = std::get_if<std::string>(&target->value)) text = *item;
            else if (const auto* item = std::get_if<GameObjectId>(&target->value))
                text = item->value();
            else if (const auto* item =
                         std::get_if<sentwin::scene::BehaviorAssetUuid>(&target->value))
                text = item->value;
            std::array<char, 512> buffer{};
            std::snprintf(buffer.data(), buffer.size(), "%s", text.c_str());
            changed = ImGui::InputText(declared.display_name.c_str(),
                buffer.data(), buffer.size());
            if (changed) {
                if (std::holds_alternative<std::string>(target->value))
                    target->value = std::string(buffer.data());
                else if (std::holds_alternative<GameObjectId>(target->value))
                    target->value = GameObjectId::from_string(buffer.data());
                else target->value = sentwin::scene::BehaviorAssetUuid{buffer.data()};
            }
        }
        result.edits.push_back({data.target, declared.property_id, after,
            field_event(changed && !read_only)});
        if (read_only) ImGui::EndDisabled();
        if (!declared.tooltip.empty() && ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", declared.tooltip.c_str());
    }
    for (const auto& warning : selected_type->warnings)
        ImGui::TextColored(EditorTheme::color(EditorTheme::ColorToken::Warning),
            "%s", warning.c_str());
    return result;
}
}
