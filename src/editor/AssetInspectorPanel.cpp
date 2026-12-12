#include "AssetInspectorPanel.h"
#include "EditorTheme.h"
#include "EditorI18n.h"
#include "InspectorResourceSlot.h"
#include "LinearColorEdit.h"
#include "ProjectDragPayloads.h"
#include "../assets/MaterialAssetSerializer.h"
#include "preview/AssetPreviewService.h"
#include "preview/PreviewStatusText.h"
#include "preview/ModelPreviewProvider.h"
#include "preview/TexturePreviewProvider.h"
#include "preview/MaterialPreviewProvider.h"
#include "../core/Utf8Path.h"
#include <imgui.h>
#include <imgui_internal.h>
#include <array>
#include <cstdio>
#include <cmath>
#include <algorithm>
#include <utility>
namespace sentwin::editor {
void AssetInspectorPanel::clear_material_input() {
    if(!material_inputs_||!ImGui::GetCurrentContext()||!GImGui->WithinFrameScope)return;
    auto* window=ImGui::FindWindowByID(window_id_);
    if(!window)return;
    const auto name=window->GetID(i18n::text("Name")),slot=window->GetID("Texture Slot");
    const auto color=window->GetID(i18n::text("Base Color"));
    for(int i=0;i<GImGui->OpenPopupStack.Size;++i)
        if(GImGui->OpenPopupStack[i].OpenParentId==color) {
            ImGui::ClosePopupToLevel(i,true);break;
        }
    ImGuiID released=0;
    if(GImGui->ActiveIdWindow&&(GImGui->ActiveIdWindow==window||ImGui::IsWindowChildOf(GImGui->ActiveIdWindow,window,true,false))) {
        released=ImGui::GetActiveID();
        ImGui::ClearActiveID();
    }
    if(GImGui->InputTextDeactivatedState.ID==name||GImGui->InputTextDeactivatedState.ID==slot||
        (released&&GImGui->InputTextDeactivatedState.ID==released))
        GImGui->InputTextDeactivatedState.ClearFreeMemory();
    // ClearActiveID records a deactivation. It belongs to the previous asset,
    // not the identically named widget about to be submitted for the new one.
    if(GImGui->DeactivatedItemData.ID==name||GImGui->DeactivatedItemData.ID==slot||
        (released&&GImGui->DeactivatedItemData.ID==released))
        GImGui->DeactivatedItemData={};
    for(auto id:{name,slot,released})if(id)if(auto* text=ImGui::GetInputTextState(id))text->ClearText();
    material_inputs_=false;
}
void AssetInspectorPanel::deactivate(preview::AssetPreviewService* service) {
    if(active_control_ && last_material_target_) {
        deactivation_edit_=*last_material_target_;deactivation_edit_->cancel=true;
        deactivation_edit_->changed=false;deactivation_edit_->commit=false;active_control_=0;
    }
    texture_picker_.cancel();pending_texture_.reset();
    hide(service);input_reset_pending_=true;clear_material_input();
}
std::optional<AssetInspectorMaterialEdit> AssetInspectorPanel::take_deactivation_edit() {
    return std::exchange(deactivation_edit_,std::nullopt);
}
void AssetInspectorPanel::hide(preview::AssetPreviewService* service) {
    if(service)service->release_consumer(preview::inspector_preview_consumer);
    binding_.clear();dragging_=false;
}
bool AssetInspectorPanel::material_shortcuts_blocked() const {
    if(!material_inputs_||!ImGui::GetCurrentContext())return false;
    auto* window=ImGui::FindWindowByID(window_id_);
    auto* focused=GImGui->NavWindow;
    return active_control_ || (window&&focused&&(focused==window||ImGui::IsWindowChildOf(focused,window,true,false)));
}
std::optional<AssetInspectorMaterialEdit> AssetInspectorPanel::material(const AssetInspectorFrame& frame) {
    using Semantic=assets::MaterialTextureSemantic;
    window_id_=ImGui::GetCurrentWindow()->ID;material_inputs_=true;
    auto value=*frame.material;
    AssetInspectorMaterialEdit edit{frame.preview_request->key,frame.project_token,frame.path,value};
    edit.selection_token=frame.material_selection_token;
    const bool escape=ImGui::IsKeyPressed(ImGuiKey_Escape,false);
    const auto capture=[&](uint32_t control,bool changed,bool rename=false) {
        const bool activated=ImGui::IsItemActivated();
        const bool finished=ImGui::IsItemDeactivated();
        if(activated){edit.activated_control=control;active_control_=control;}
        if(changed){edit.changed=true;edit.changed_control=control;edit.finish_renaming|=rename;}
        if(escape && active_control_==control){edit.cancel_control=control;active_control_=0;}
        else if(finished){edit.commit=true;edit.commit_control=control;edit.finish_renaming|=rename;if(active_control_==control)active_control_=0;}
    };
    const auto discrete=[&](uint32_t control){edit.activated_control=edit.changed_control=edit.commit_control=control;edit.changed=edit.commit=true;active_control_=0;};
    ImGui::Text("Material: %s",value.name.c_str());
    ImGui::TextDisabled("UUID: %s",value.handle.uuid.c_str());
    ImGui::TextDisabled("%s",i18n::text(frame.material_conflicted?"External Material Conflict":assets::material_resource_state_label(
        frame.material_save_error.empty()?frame.material_status.state:assets::MaterialResourceState::SaveFailed)));
    if(!frame.material_status.diagnostic.empty())ImGui::TextWrapped("%s",frame.material_status.diagnostic.c_str());
    ImGui::TextWrapped("Path: %s",core::path_to_utf8(frame.path).c_str());
    if(!frame.material_save_error.empty())ImGui::TextWrapped("%s: %s",i18n::text("Material save failed"),frame.material_save_error.c_str());
    if(frame.material_conflicted){
        return {};
    }
    std::array<char,128> name{};std::snprintf(name.data(),name.size(),"%s",value.name.c_str());
    bool changed=ImGui::InputText(i18n::text("Name"),name.data(),name.size());if(changed)value.name=name.data();capture(1,changed,true);
    float color[4]{value.material.base_color.r,value.material.base_color.g,value.material.base_color.b,value.opacity};
    changed=linear_color_edit4(i18n::text("Base Color"),color);if(changed){value.material.base_color={color[0],color[1],color[2]};value.opacity=color[3];}capture(2,changed);
    if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",i18n::text("Base Color is linear; opacity affects Mask/Blend. Color maps are sRGB, data maps Linear."));
    changed=ImGui::SliderFloat(i18n::text("Metallic"),&value.material.metallic,0,1,"%.3f",ImGuiSliderFlags_AlwaysClamp);capture(3,changed);
    if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",i18n::text("0: dielectric F0=0.04; 1: metal, Base Color tints specular and removes diffuse."));
    changed=ImGui::SliderFloat(i18n::text("Roughness"),&value.material.roughness,0,1,"%.3f",ImGuiSliderFlags_AlwaysClamp);capture(4,changed);
    if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",i18n::text("Perceptual roughness; Shader clamps to 0.04..1, GGX alpha = roughness squared."));
    changed=ImGui::DragFloat(i18n::text("Normal Strength"),&value.normal_scale,.02f,0,0,"%.3f");
    if(changed)value.normal_scale=std::max(0.f,value.normal_scale);
    capture(11,changed);
    if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",i18n::text("0 ignores the normal map; 1 uses the original; above 1 amplifies XY. Requires a normal map."));
    changed=ImGui::SliderFloat(i18n::text("AO Strength"),&value.occlusion_strength,0,1,"%.3f",ImGuiSliderFlags_AlwaysClamp);capture(12,changed);
    if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",i18n::text("0 ignores AO; 1 uses the full map. Only indirect diffuse is affected."));
    changed=ImGui::ColorEdit3(i18n::text("Emissive Color"),&value.emissive_color.x,linear_color_edit_flags|ImGuiColorEditFlags_HDR);capture(9,changed);
    changed=ImGui::DragFloat(i18n::text("Emissive Intensity"),&value.emissive_intensity,.05f,0,65504,"%.3f",ImGuiSliderFlags_AlwaysClamp);capture(10,changed);
    if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",i18n::text("Linear radiance = color x intensity x optional sRGB map. Zero disables emission; no Bloom or GI."));
    int mode=static_cast<int>(value.alpha_mode);
    const char* alpha_modes[]{i18n::text("Opaque"),i18n::text("Mask"),i18n::text("Blend")};
    changed=ImGui::Combo(i18n::text("Alpha Mode"),&mode,alpha_modes,3);
    if(changed){value.alpha_mode=static_cast<assets::AlphaMode>(mode);discrete(5);}
    if(value.alpha_mode==assets::AlphaMode::Mask){changed=ImGui::SliderFloat(i18n::text("Cutoff"),&value.alpha_cutoff,0,1,"%.3f",ImGuiSliderFlags_AlwaysClamp);capture(6,changed);}
    changed=ImGui::Checkbox(i18n::text("Double Sided"),&value.double_sided);if(changed)discrete(7);
    if(!value.material.texture_slot.empty())ImGui::TextDisabled("%s",i18n::text("Legacy Texture Slot is not a TextureRef; it is retained but not interpreted."));
    const auto find_binding=[&](Semantic semantic){return std::find_if(value.textures.begin(),value.textures.end(),[&](const auto& b){return b.semantic==semantic;});};
    const auto remove=[&](Semantic semantic){std::erase_if(value.textures,[&](const auto& b){return b.semantic==semantic;});};
    const auto assign=[&](Semantic semantic,const std::string& uuid) {
        auto found=find_binding(semantic);
        if(found==value.textures.end()){assets::MaterialTextureBinding binding;binding.semantic=semantic;value.textures.push_back(binding);found=std::prev(value.textures.end());}
        found->texture_ref.uuid=uuid;discrete(100+static_cast<unsigned>(semantic)*8);
    };
    const auto choice_for=[&](const std::string& uuid)->const MaterialTextureChoice* {
        const auto i=std::find_if(frame.texture_choices.begin(),frame.texture_choices.end(),[&](const auto& c){return c.uuid==uuid;});
        return i==frame.texture_choices.end()?nullptr:&*i;
    };
    const auto query=[&](const MaterialTextureChoice* c)->std::optional<preview::AssetPreviewQueryResult>{
        if(!c || !c->preview || !frame.previews || c->project_uuid!=frame.project_uuid || c->project_token!=frame.project_token)return {};
        auto request=*c->preview;request.consumer_id=preview::inspector_preview_consumer;
        request.priority=preview::AssetPreviewPriority::Inspector;
        return frame.previews->query_or_schedule(std::move(request));
    };
    if(find_binding(Semantic::MetallicRoughness)!=value.textures.end())show_packed_=true;
    else if(find_binding(Semantic::Metallic)!=value.textures.end()||find_binding(Semantic::Roughness)!=value.textures.end())show_packed_=false;
    int packing=show_packed_?1:0;
    const char* packing_modes[]{i18n::text("Separate (R)"),i18n::text("Packed MR (B/G)")};
    if(ImGui::Combo(i18n::text("Metallic / Roughness Maps"),&packing,packing_modes,2)){
        pending_texture_.reset();texture_picker_.cancel();
        show_packed_=packing==1;
        if(show_packed_){remove(Semantic::Metallic);remove(Semantic::Roughness);}else remove(Semantic::MetallicRoughness);
        discrete(8);
    }
    if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",i18n::text("Linear data. Unity metallic (R) / smoothness (A) must be repacked: B = R, G = 1 - A."));
    if(escape)pending_texture_.reset();
    const auto scope=[&](Semantic semantic){return frame.project_uuid+":"+std::to_string(frame.project_token)+":"+value.handle.uuid+":"+std::to_string(static_cast<unsigned>(semantic));};
    const std::pair<Semantic,const char*> slots[]{
        {Semantic::BaseColor,"Base Color Texture"},{Semantic::Normal,"Normal Texture"},{Semantic::Metallic,"Metallic Texture"},
        {Semantic::Roughness,"Roughness Texture"},{Semantic::MetallicRoughness,"Metallic / Roughness Texture"},
        {Semantic::Occlusion,"AO Texture"},{Semantic::Emissive,"Emissive Texture"}};
    for(const auto& [semantic,label]:slots) {
        if((show_packed_ && (semantic==Semantic::Metallic||semantic==Semantic::Roughness))||(!show_packed_ && semantic==Semantic::MetallicRoughness))continue;
        const auto slot=static_cast<unsigned>(semantic);const uint32_t control=100+slot*8;
        ImGui::PushID(static_cast<int>(slot));
        auto binding=find_binding(semantic);const auto uuid=binding==value.textures.end()?std::string{}:binding->texture_ref.uuid;
        const auto choice=choice_for(uuid);const auto state_query=uuid.empty()?std::nullopt:query(choice);
        const auto status=uuid.empty()?MaterialTextureStatus{}:material_texture_status(frame.project_uuid,frame.project_token,semantic,choice,state_query);
        static constexpr const char* states[]{"Unbound","Loading","Bound","Texture Missing","Load Failed"};
        const auto metadata=state_query?std::dynamic_pointer_cast<const preview::TexturePreviewMetadata>(state_query->metadata_payload):nullptr;
        const std::string_view display_name=metadata && !metadata->asset_name.empty()?metadata->asset_name:
            choice?std::string_view(choice->name):std::string_view{};
        const uint64_t image=status.state==MaterialTextureState::Ready && state_query &&
            state_query->handle.valid() && frame.texture_resolver?frame.texture_resolver(state_query->handle):0;
        const auto tone = status.state == MaterialTextureState::Missing ? InspectorSlotTone::Missing :
            status.state == MaterialTextureState::Failed ? InspectorSlotTone::Failed : InspectorSlotTone::Neutral;
        inspector_slot_summary(label, display_name, states[static_cast<int>(status.state)], tone,
            status.state == MaterialTextureState::Missing, false, static_cast<ImTextureID>(image));
        if(ImGui::BeginDragDropTarget()) {
            if(const auto* payload=ImGui::AcceptDragDropPayload(project_drag_payload::asset)) {
                const auto dropped=material_texture_drop(payload->Data,payload->DataSize,payload->SourceId,
                    frame.texture_drag?&*frame.texture_drag:nullptr,frame.project_uuid,frame.project_token);
                if(dropped)pending_texture_=PendingTexture{semantic,*dropped};else slot_errors_[slot]="Texture drag Scope or type is invalid";
            }
            ImGui::EndDragDropTarget();
        }
        const bool pending = pending_texture_ && pending_texture_->semantic == semantic;
        const auto action = inspector_slot_actions(i18n::text("Select Texture..."), i18n::text("Clear Texture"),
            true, !uuid.empty() || pending || !slot_errors_[slot].empty());
        if(action == InspectorResourceAction::Kind::Select) {
            std::vector<PickerItem> items;
            for(const auto& c:frame.texture_choices)items.push_back({c.uuid,c.name,c.path,{},c.project_uuid==frame.project_uuid&&c.project_token==frame.project_token&&c.type==assets::AssetType::Texture&&!c.missing&&c.runtime_artifact,
                c.runtime_artifact?"Missing Texture":"Runtime Texture Artifact required"});
            picker_semantic_=semantic;texture_picker_.open("MaterialTexturePicker",scope(semantic),std::move(items),uuid);
        }
        if(action == InspectorResourceAction::Kind::Clear) {
            if(!uuid.empty()){remove(semantic);discrete(control);}
            slot_errors_[slot].clear();pending_texture_.reset();
        }
        if(pending_texture_&&pending_texture_->semantic==semantic)ImGui::TextDisabled("%s",i18n::text("Loading texture metadata..."));
        if(!slot_errors_[slot].empty())ImGui::TextColored(EditorTheme::color(EditorTheme::ColorToken::Error),
            "%s",i18n::text("Texture selection failed"));
        if (inspector_slot_details("InspectorTextureDetails")) {
            const EditorTheme::InspectorRows rows;
            inspector_slot_detail("Path", choice ? std::string_view(choice->path) : std::string_view{});
            inspector_slot_detail("Reason", status.diagnostic);
            inspector_slot_detail("Selection error", slot_errors_[slot]);
            if (status.state == MaterialTextureState::Missing || status.state == MaterialTextureState::Failed)
                inspector_slot_detail("Fallback", i18n::text(semantic == Semantic::Normal ? "Flat normal" : "Default for this texture slot"));
            if (semantic == Semantic::Normal)
                ImGui::TextWrapped("%s", i18n::text("Linear tangent normal, green +Y. Uses its own UV transform. Missing uses a flat normal."));
            auto& buffer=uuid_buffers_[slot];
            if(ImGui::GetActiveID()!=ImGui::GetID("TextureRef UUID"))std::snprintf(buffer.data(),buffer.size(),"%s",uuid.c_str());
            const bool enter=ImGui::InputText(rows.field(i18n::text("TextureRef UUID"), "TextureRef UUID").c_str(),
                buffer.data(),buffer.size(),ImGuiInputTextFlags_EnterReturnsTrue);
            const bool ended=ImGui::IsItemDeactivatedAfterEdit();
            capture(control,false);
            if((enter||ended)&&!escape){if(buffer[0])pending_texture_=PendingTexture{semantic,buffer.data()};else if(!uuid.empty()){remove(semantic);discrete(control);}}
            if(escape && ImGui::IsItemDeactivated())std::snprintf(buffer.data(),buffer.size(),"%s",uuid.c_str());
            binding=find_binding(semantic);
            if(binding!=value.textures.end()) {
                int uv=static_cast<int>(binding->texcoord_set);
                changed=ImGui::Combo(rows.field(i18n::text("UV Set")).c_str(),&uv,"UV0\0UV1\0");if(changed){binding->texcoord_set=static_cast<unsigned>(uv);discrete(control+1);}
                for(int row=0;row<2;++row) {
                    float affine[3]{binding->uv_transform[0][row],binding->uv_transform[1][row],binding->uv_transform[2][row]};
                    changed=ImGui::DragFloat3(rows.field(i18n::text(row==0?"UV Transform X":"UV Transform Y")).c_str(),affine,.01f);
                    if(changed)for(int c=0;c<3;++c)binding->uv_transform[c][row]=affine[c];capture(control+2+row,changed);
                }
                ImGui::TextWrapped("%s",i18n::text("UV rows preserve rotation/shear; last column is offset. Fixed channels: MR B/G, scalar maps R."));
            }
        }
        ImGui::Separator();
        ImGui::PopID();
    }
    if(texture_picker_.model.active()) {
        ImGui::PushID(static_cast<int>(picker_semantic_));
        const auto picker_scope=scope(picker_semantic_);
        texture_picker_.validate(picker_scope);
        if(const auto chosen=draw_editor_picker("MaterialTexturePicker",i18n::text("Select Texture"),texture_picker_,picker_scope))
            pending_texture_=PendingTexture{picker_semantic_,*chosen};
        ImGui::PopID();
    }
    // An async Texture choice is a separate transaction, even when it
    // becomes Ready in the same frame as a field deactivates.
    if(pending_texture_&&!active_control_&&!edit.changed&&!edit.commit&&!edit.activated_control&&!escape) {
        const auto candidate=choice_for(pending_texture_->uuid);
        const auto status=material_texture_status(frame.project_uuid,frame.project_token,pending_texture_->semantic,candidate,query(candidate));
        const auto slot=static_cast<unsigned>(pending_texture_->semantic);
        if(status.assignable()){assign(pending_texture_->semantic,pending_texture_->uuid);slot_errors_[slot].clear();pending_texture_.reset();}
        else if(status.state!=MaterialTextureState::Loading){slot_errors_[slot]=status.diagnostic;pending_texture_.reset();}
    }
    ImGui::TextWrapped("%s",i18n::text("AO affects diffuse indirect only. Source images require runtime Artifacts."));
    edit.value=std::move(value);
    last_material_target_=edit;last_material_target_->changed=last_material_target_->commit=false;
    if(edit.cancel_control)edit.cancel=true;
    if(!edit.changed && !edit.commit && !edit.activated_control && !edit.cancel)return {};
    return edit;
}
std::optional<AssetInspectorMaterialEdit> AssetInspectorPanel::draw(const AssetInspectorFrame& frame,
    std::string* variant_base) {
    const bool switched=last_material_target_ && (last_material_target_->identity.project_uuid!=frame.project_uuid ||
        last_material_target_->project_token!=frame.project_token || last_material_target_->selection_token!=frame.material_selection_token || !frame.material ||
        last_material_target_->value.handle.uuid!=frame.material->handle.uuid);
    if(switched) {
        deactivate(frame.previews);last_material_target_.reset();
        for(auto& buffer:uuid_buffers_)buffer={};for(auto& error:slot_errors_)error.clear();show_packed_=false;
    }
    if(!frame.editable)deactivate(frame.previews);
    if(auto cancelled=take_deactivation_edit())return cancelled;
    if(input_reset_pending_){clear_material_input();input_reset_pending_=false;}
    if(!frame.editable)clear_material_input();
    if(frame.material&&frame.editable) {
        auto action=MaterialHistoryAction::None;
        ImGui::BeginDisabled(!frame.material_undo || active_control_);
        if(ImGui::Button(i18n::text("Undo Material")))action=MaterialHistoryAction::Undo;
        ImGui::EndDisabled();ImGui::SameLine();
        ImGui::BeginDisabled(!frame.material_redo || active_control_);
        if(ImGui::Button(i18n::text("Redo Material")))action=MaterialHistoryAction::Redo;
        ImGui::EndDisabled();
        ImGui::TextDisabled("%s",i18n::text("Material history is separate from Scene Undo."));
        bool retry=false;
        if(frame.material_pending)ImGui::TextDisabled("%s",i18n::text("Material has unsaved changes."));
        if(frame.material_conflicted) {
            ImGui::TextWrapped("%s",i18n::text("Disk changed. The draft is retained and cannot overwrite the file."));
            ImGui::PushID(frame.material->handle.uuid.c_str());
            ImGui::PushID(static_cast<int>(frame.material_selection_token));
            if(ImGui::Button(i18n::text("Reload Material from Disk")))ImGui::OpenPopup("##ReloadMaterialConfirmation");
            if(ImGui::BeginPopup("##ReloadMaterialConfirmation")) {
                ImGui::TextWrapped("%s",i18n::text("Discard this draft and its Undo/Redo history? This does not write the file."));
                if(ImGui::Button(i18n::text("Reload and Discard Draft"))) {action=MaterialHistoryAction::ReloadDisk;ImGui::CloseCurrentPopup();}
                ImGui::SameLine();
                if(ImGui::Button(i18n::text("Keep Material Draft")))ImGui::CloseCurrentPopup();
                ImGui::EndPopup();
            }
            ImGui::PopID();ImGui::PopID();
        } else if(frame.material_pending) {
            ImGui::BeginDisabled(active_control_!=0);
            retry=ImGui::Button(i18n::text("Save Material"));
            ImGui::EndDisabled();
        }
        if(action!=MaterialHistoryAction::None||retry) {
            texture_picker_.cancel();pending_texture_.reset();
            for(auto& error:slot_errors_)error.clear();
            show_packed_=false;
            AssetInspectorMaterialEdit edit;
            edit.identity.project_uuid=frame.project_uuid;edit.identity.asset_uuid=frame.material->handle.uuid;
            edit.project_token=frame.project_token;edit.path=frame.path;edit.value=*frame.material;
            edit.history_action=action;edit.history_revision=frame.material_history_revision;
            edit.selection_token=frame.material_selection_token;
            edit.explicit_save=edit.commit=retry;
            return edit;
        }
    }
    if(!frame.preview_request) {
        if(frame.material)ImGui::TextDisabled("UUID: %s",frame.material->handle.uuid.c_str());
        if(frame.material_pending&&(!frame.material||!frame.editable))ImGui::TextWrapped("%s",i18n::text("Material has unsaved changes."));
        if(!frame.material_save_error.empty())ImGui::TextWrapped("%s: %s",i18n::text("Save Failed"),frame.material_save_error.c_str());
        if(!frame.material_status.diagnostic.empty())ImGui::TextWrapped("%s: %s",
            i18n::text(assets::material_resource_state_label(frame.material_status.state)),frame.material_status.diagnostic.c_str());
    }
    if (frame.model_prefab) {
        const auto& summary = *frame.model_prefab;
        ImGui::SeparatorText(i18n::text("Generated Model Prefab"));
        if (!summary.uuid.empty()) {
            ImGui::TextDisabled("%s", i18n::text("Read only · Reimport to update"));
            const char* labels[]{"Nodes", "Meshes", "Materials", "Material Slots"};
            for (size_t i = 0; i < summary.counts.size(); ++i)
                ImGui::Text("%s  %zu", i18n::text(labels[i]), summary.counts[i]);
            if (ImGui::TreeNode("##ModelPrefabIdentity", "%s", i18n::text("Template UUID"))) {
                ImGui::TextWrapped("%s", summary.uuid.c_str());
                ImGui::TreePop();
            }
            if (variant_base) {
                ImGui::BeginDisabled(!frame.editable);
                if (ImGui::Button(i18n::text("Create Prefab Variant…"))) *variant_base = summary.uuid;
                ImGui::EndDisabled();
            }
        } else {
            ImGui::TextWrapped("%s", i18n::text(summary.diagnostic.empty()
                ? "No generated template. Reimport a supported static model."
                : summary.diagnostic.c_str()));
        }
        if (!frame.model_import_diagnostic.empty() &&
            ImGui::TreeNode("##ModelImportDiagnostic", "%s", i18n::text("Model import failed"))) {
            ImGui::TextWrapped("%s", frame.model_import_diagnostic.c_str());
            ImGui::TreePop();
        }
    }
    if(draw_preview(frame))return {};
    if(frame.material && frame.editable && frame.preview_request)return material(frame);
    if(!frame.material_status.diagnostic.empty())ImGui::TextWrapped("%s: %s",
        i18n::text(assets::material_resource_state_label(frame.material_status.state)),frame.material_status.diagnostic.c_str());
    ImGui::TextUnformatted(i18n::text("Project Asset"));
    ImGui::TextDisabled("Path: %s",frame.path.string().c_str());
    ImGui::TextDisabled("No editable asset drawer available.");
    return {};
}
bool AssetInspectorPanel::draw_preview(const AssetInspectorFrame& frame) {
    const auto& asset_path=frame.path;
    const auto uuid=frame.preview_request?frame.preview_request->key.asset_uuid:frame.material?frame.material->handle.uuid:std::string{};
    if (project_!=frame.project_uuid || project_token_!=frame.project_token || asset_path != path_ || asset_uuid_!=uuid) {
        clear_material_input();asset_uuid_=uuid;
        project_=frame.project_uuid;project_token_=frame.project_token;
        hide(frame.previews);
        path_ = asset_path;
        yaw_ = 25.0f;
        pitch_ = 15.0f;
        zoom_ = 1.0f;
        dragging_=false;
    }

    const bool material_path=asset_path.extension()==".mat" || asset_path.extension()==".nmat" ||
        asset_path.extension()==".nmaterial";
    if(!EditorTheme::section_header("Asset Preview",ImGuiTreeNodeFlags_DefaultOpen)) {
        dragging_=false;
        hide(frame.previews);return !material_path;
    }
    const auto available = ImGui::GetContentRegionAvail();
    const std::uint32_t preview_size=sentwin::editor::preview::inspector_preview_size(available.x,available.y);
    if(!preview_size || !ImGui::IsRectVisible(ImVec2(float(preview_size),float(preview_size)))) {
        dragging_=false;
        hide(frame.previews);ImGui::TextDisabled("Preview hidden or size unavailable.");return !material_path;
    }
    auto request=frame.preview_request;
    if(request && (request->key.project_uuid!=frame.project_uuid || request->project_lifecycle_operation_token!=frame.project_token))request.reset();
    if(request){request->key.width=preview_size;request->key.height=preview_size;}
    if (!request) {
        hide(frame.previews);ImGui::TextColored(EditorTheme::color(EditorTheme::ColorToken::Warning),"%s",i18n::text("Preview missing"));
        ImGui::TextWrapped("%s",preview::preview_recovery_text(preview::AssetPreviewRecovery::ResourceChangeOrRetry));
        ImGui::TextWrapped("%s",sentwin::core::path_to_utf8(asset_path.filename()).c_str());
        ImGui::BeginChild("##AssetPreviewPlaceholder",ImVec2(float(preview_size),float(preview_size)),true);
        ImGui::TextDisabled("No preview available");ImGui::EndChild();return true;
    }

    const auto type = request->key.preview_type;
    const bool material =
        type == sentwin::editor::preview::AssetPreviewType::Material;
    const bool model = type == sentwin::editor::preview::AssetPreviewType::Model;
    const bool texture =
        type == sentwin::editor::preview::AssetPreviewType::Texture;
    if (!material && !model && !texture) return false;

    ImGui::Text("%s: %s",
        sentwin::editor::preview::asset_preview_type_name(type),
        sentwin::core::path_to_utf8(asset_path.filename()).c_str());
    ImGui::TextDisabled("UUID: %s", request->key.asset_uuid.c_str());
    ImGui::Separator();

    request->realtime=model;
    request->consumer_id=preview::inspector_preview_consumer;
    request->priority=preview::AssetPreviewPriority::Inspector;
    if(model)request->model_camera={true,yaw_,pitch_,zoom_};
    const auto current_key=request->key;
    auto interactive_request=*request;
    if(binding_.key() && *binding_.key()!=current_key)hide(frame.previews);
    binding_.select(current_key);
    const auto query=frame.previews?std::optional{frame.previews->query_or_schedule(std::move(*request))}:std::nullopt;
    if(query) {
        ImGui::TextDisabled("%s",preview::preview_status_text(*query));
        if(query->error.type!=preview::AssetPreviewErrorType::None) {
            ImGui::TextWrapped("%s",preview::preview_reason_text(query->error));
            ImGui::TextWrapped("%s",preview::preview_recovery_text(query->error.recovery));
        }
        if(preview::preview_request_retryable(*query) && frame.previews) {
            const auto label=std::string(i18n::text("Retry Preview"))+"###RetryAssetPreview";
            if(ImGui::Button(label.c_str()))frame.previews->retry(interactive_request,query->generation);
        }
        if((!query->error.trace_detail.empty() || !query->error.user_message.empty()) && ImGui::TreeNode("##PreviewDiagnostic","%s",i18n::text("Preview diagnostic"))) {
            ImGui::TextWrapped("%s",query->error.trace_detail.empty()?query->error.user_message.c_str():query->error.trace_detail.c_str()); // raw diagnostics are not translation keys
            ImGui::TreePop();
        }
    }
    if(material) {
        const bool gpu=query && std::dynamic_pointer_cast<const preview::MaterialPreviewPayload>(query->metadata_payload)!=nullptr;
        ImGui::TextDisabled("%s",gpu?i18n::text("Material preview: fixed neutral IBL, light and camera; 0 EV / FilmicFit. Shared Shader, not current Scene lighting."):
            i18n::text("Material preview: CPU approximation or preparation pending; not verified Shader output."));
        if(query && query->showing_stale_preview)ImGui::TextDisabled("Updating preview (previous completed image shown).");
    }
    std::uint64_t texture_id = 0;
    if (query && binding_.accepts(current_key) && query->handle.valid() &&
        (query->state==sentwin::editor::preview::AssetPreviewState::Ready || query->showing_stale_preview) && !query->error.failed())
        texture_id = frame.texture_resolver ? frame.texture_resolver(query->handle) : 0;

    const ImVec2 image_size{
        static_cast<float>(preview_size), static_cast<float>(preview_size)};
    if (preview_size == 0) {
        ImGui::TextDisabled("Preview hidden: Inspector is too narrow.");
    } else if (texture_id != 0) {
        const auto fit=sentwin::editor::preview::fit_texture_preview_thumbnail(query->gpu_publication.width,query->gpu_publication.height,float(preview_size));
        ImGui::Image(static_cast<ImTextureID>(texture_id), ImVec2(fit.first,fit.second));
        if(model) {
            const bool hovered=ImGui::IsItemHovered();
            auto& io=ImGui::GetIO();
            if(hovered)ImGui::SetKeyOwner(ImGuiKey_MouseWheelY,ImGui::GetID("##ModelOrbitInput"));
            if(hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))dragging_=true;
            if(!ImGui::IsMouseDown(ImGuiMouseButton_Left))dragging_=false;
            if(hovered && dragging_ && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                yaw_=std::fmod(yaw_+io.MouseDelta.x*.5f,360.f);
                pitch_=std::clamp(pitch_-io.MouseDelta.y*.5f,-85.f,85.f);
            }
            if(hovered && io.MouseWheel!=0)zoom_=std::clamp(
                zoom_*std::exp(-io.MouseWheel*.15f),.35f,4.f);
            const sentwin::editor::preview::ModelPreviewCameraSettings camera{
                true,yaw_,pitch_,zoom_};
            if(camera!=interactive_request.model_camera) {
                interactive_request.model_camera=camera;
                if(frame.previews)frame.previews->query_or_schedule(std::move(interactive_request));
            }
        }
    } else {
        ImGui::BeginChild("##AssetPreviewPlaceholder", image_size, true);
        const char* status = query?preview::preview_status_text(*query):i18n::text("Preview not requested");
        if (query && query->error.failed()) {
            ImGui::TextColored(
                EditorTheme::color(EditorTheme::ColorToken::Warning),
                "%s",preview::preview_status_text(*query));
            ImGui::TextWrapped("%s",preview::preview_reason_text(query->error));
        } else {
            ImGui::TextDisabled("%s",status);
        }
        ImGui::EndChild();
    }

    if (texture) {
        ImGui::TextDisabled(
            "Dimensions, mip count, format and color space are loaded "
            "asynchronously with the preview.");
    } else if (model) {
        ImGui::TextDisabled("Drag to orbit; wheel to zoom (lowest complete LOD)");
        if(ImGui::Button(sentwin::editor::i18n::text("Reset View"))) {
            yaw_=25.f;pitch_=15.f;zoom_=1.f;
            dragging_=false;
        }
        const auto payload = query
            ? std::dynamic_pointer_cast<const
                  sentwin::editor::preview::ModelPreviewPayload>(
                  query->metadata_payload)
            : nullptr;
        if (payload) {
            ImGui::SeparatorText("Model Statistics");
            ImGui::Text("Nodes: %u", payload->node_count);
            ImGui::Text("Meshes: %u", payload->mesh_count);
            ImGui::Text("Materials: %u", payload->material_count);
            ImGui::Text("Chunks: %u", payload->chunk_count);
            ImGui::Text("LODs: %u", payload->lod_count);
            ImGui::Text("Meshlets: %u", payload->meshlet_count);
        } else {
            ImGui::TextDisabled("Model statistics are preparing asynchronously.");
        }
    }

    // Material keeps its existing editable property drawer below the preview.
    // Texture and Model previews never touch Scene history or revision state.
    return !material;
}
}
