#include "InspectorPanel.h"
#include "CameraComponentDrawer.h"
#include "DirectionalLightComponentDrawer.h"
#include "LocalLightComponentDrawer.h"
#include "InspectorPropertyEditCoordinator.h"
#include "InspectorEditController.h"
#include "InspectorSelectionEdit.h"
#include "TransformComponentDrawer.h"
#include "InspectorResourceController.h"
#include "UIComponentDrawers.h"
#include "BehaviorComponentDrawer.h"
#include "InspectorPrefabSection.h"
#include "PrefabApplyCommand.h"
#include "ModelAnimationCommand.h"
#include "../assets/model/AnimationAsset.h"
#include "../runtime/RuntimeBehaviorRegistry.h"
#include "HierarchyController.h"
#include "EditorTransaction.h"
#include "InspectorComponentMenu.h"
#include "EditorTheme.h"
#include "EditorIconAtlas.h"
#include "EditorI18n.h"
#include "../scene/Scene.h"
#include "../scene/ModelComponent.h"
#include "../scene/ScriptComponent.h"
#include "../core/Utf8Path.h"
#include "../core/Log.h"
#include <imgui.h>
#include <imgui_internal.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>

namespace sentwin::editor {
namespace {
std::optional<float> parse_selection_intensity(std::string_view text) {
    if (text.starts_with('+')) text.remove_prefix(1);
    float value = 0.0f;
    const char* end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end || !std::isfinite(value) || value < 0.0f || value > 100.0f)
        return {};
    return value;
}
}
bool InspectorPanel::finish_edit(InspectorPanelFrame& f, InspectorPanelResult& result) {
    if (f.scene && f.names.owns_name_edit(f.edit_session)) {
        bool cancelled_ui_drag = false;
        const auto finished = f.names.prepare_name_edit(*f.scene, f.commands, f.edit_session, f.context, cancelled_ui_drag);
        if (!finished.success && !finished.reported) SENTWIN_WARN("Inspector name finish: {}", finished.error);
        return finished.success;
    }
    const auto finished=InspectorEditController::finish_active(f.scene,f.commands,f.edit_session,f.context);
    if (!f.edit_session.active()) f.names.clear_name_edit();
    result.cancel_ui_drag|=finished.cancelled_ui_drag;
    if(!finished.command.success&&!finished.command.reported)SENTWIN_WARN("Inspector edit finish: {}",finished.command.error);
    return finished.command.success;
}
void InspectorPanel::header(InspectorPanelFrame& f, GameObject& object, InspectorPanelResult& result) {
    const EditorTheme::InspectorRows rows;
    ImGui::TextDisabled("%s", i18n::text(object.has_component(ComponentType::Model)
        ? "Model Instance (GameObject)" : "Scene GameObject"));
    const bool owns_name_edit = f.names.owns_name_edit(f.edit_session) &&
        f.names.name_target() == object.id() && observed_edit_begin_ != 0 &&
        observed_edit_begin_ == f.edit_session.stats().began;
    if (!owns_name_edit && name_object_ != object.id()) {
        name_buffer_.fill('\0');
        std::snprintf(
            name_buffer_.data(), name_buffer_.size(),
            "%s", object.name().c_str());
        name_object_ = object.id();
    } else if (!owns_name_edit) {
        // Keep the persistent buffer synchronized with Undo/Redo and external
        // renames, but never overwrite text while ImGui owns the edit.
        const std::string buffered(name_buffer_.data());
        if (buffered != object.name()) {
            name_buffer_.fill('\0');
            std::snprintf(
                name_buffer_.data(), name_buffer_.size(),
                "%s", object.name().c_str());
        }
    }
    const std::string before_frame = object.name();
    const bool name_changed = ImGui::InputText(
            rows.field(i18n::text("Name"), "##GameObjectName").c_str(),
            name_buffer_.data(),
            name_buffer_.size());
    const bool deactivated = ImGui::IsItemDeactivated() || ImGui::IsItemDeactivatedAfterEdit();
    const bool owns_keyboard = ImGui::IsItemActive() || ImGui::IsItemFocused() || deactivated;
    const bool activated = ImGui::IsItemActivated();
    const HierarchyNameEditEvent event{activated, deactivated,
        owns_keyboard && (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)),
        owns_keyboard && ImGui::IsKeyPressed(ImGuiKey_Escape), name_changed};
    // Hierarchy is drawn first. Its newly activated name field may have
    // replaced our old session before InputText reports our deactivation.
    // That old widget event must never finish the new shared transaction.
    if ((activated || !f.edit_session.active() || owns_name_edit) &&
        (event.any() || owns_name_edit) && (!activated || finish_edit(f,result)) &&
        f.scene && !f.selection.model_node()) {
        const auto result = f.names.edit_name(*f.scene, f.commands, f.edit_session, f.context,
            object.id(), before_frame, name_buffer_.data(), event);
        if (!result.success && !result.reported) SENTWIN_WARN("Object rename failed: {}", result.error);
    }
    const float name_width = ImGui::GetItemRectSize().x - ImGui::GetStyle().FramePadding.x * 2.0f;
    if (!ImGui::IsItemActive() && ImGui::CalcTextSize(object.name().c_str()).x > name_width)
        ImGui::SetItemTooltip("%s", object.name().c_str());
    bool active = object.active();
    if (ImGui::Checkbox(rows.field(i18n::text("Enabled"), "##InspectorObjectActive").c_str(), &active)) {
        const auto edited = InspectorObjectController::set_active(*f.scene, f.commands, f.edit_session,
            f.context, {f.context.command_scope(), object.id()}, active, f.authoring && !f.selection.model_node());
        result.cancel_ui_drag |= edited.cancelled_ui_drag;
        if (!edited.command.success && !edited.command.reported)
            SENTWIN_ERROR("Cannot change GameObject Active: {}", edited.command.error);
    }
    if (f.authoring) {
        const std::string label = object.layer() == 0 ? "Default (0)" :
            "Layer " + std::to_string(object.layer());
        if (ImGui::BeginCombo(rows.field(i18n::text("Physics Layer"), "Physics Layer").c_str(), label.c_str())) {
            for (int layer = 0; layer <= 31; ++layer) {
                const std::string item = layer == 0 ? "Default (0)" :
                    "Layer " + std::to_string(layer);
                if (ImGui::Selectable(item.c_str(), object.layer() == layer)) {
                    const auto edited = InspectorObjectController::set_layer(*f.scene, f.commands,
                        f.edit_session, f.context, {f.context.command_scope(), object.id()},
                        static_cast<std::uint8_t>(layer), f.authoring && !f.selection.model_node());
                    result.cancel_ui_drag |= edited.cancelled_ui_drag;
                    if (!edited.command.success && !edited.command.reported)
                        SENTWIN_ERROR("Cannot change GameObject Layer: {}", edited.command.error);
                }
            }
            ImGui::EndCombo();
        }
    } else {
        ImGui::Text("Physics Layer: %u", static_cast<unsigned>(object.layer()));
    }
}

void InspectorPanel::draw_selection_fields(InspectorPanelFrame& f, InspectorPanelResult& result) {
    using Property = InspectorSelectionProperty;
    const EditorTheme::InspectorRows rows;
    const auto& ids = f.selection.selected_ids();
    ImGui::Text("%zu %s", ids.size(), i18n::text("Objects selected"));
    ImGui::Separator();
    const auto scope = scene_scope_ + "|" + std::to_string(f.selection.change_serial());
    ImGui::PushID(scope.c_str());
    const char* mixed = i18n::text("Mixed values");
    const auto report = [&](const InspectorEditResult& edited) {
        result.cancel_ui_drag |= edited.cancelled_ui_drag;
        if (!edited.command.success && !edited.command.reported)
            SENTWIN_WARN("Inspector selection edit: {}", edited.command.error);
    };
    const auto enabled_label = [](bool value) { return i18n::text(value ? "Enabled" : "Disabled"); };
    const auto active = InspectorSelectionEdit::read(*f.scene, ids, Property::Active);
    if (active.available && ImGui::BeginCombo(rows.field(i18n::text("Enabled"), "SelectionActive").c_str(),
        active.common ? enabled_label(std::get<bool>(*active.common)) : mixed)) {
        for (bool value : {true, false})
            if (ImGui::Selectable(enabled_label(value), active.common == InspectorSelectionValue{value}))
                report(InspectorSelectionEdit::assign(*f.scene, f.selection, f.commands, f.edit_session,
                    f.context, Property::Active, value));
        ImGui::EndCombo();
    }
    const auto layer_name = [](std::uint8_t layer) {
        return layer == 0 ? std::string("Default (0)") : "Layer " + std::to_string(layer);
    };
    const auto layer = InspectorSelectionEdit::read(*f.scene, ids, Property::Layer);
    const auto layer_preview = layer.common ? layer_name(std::get<std::uint8_t>(*layer.common)) : std::string(mixed);
    if (layer.available && ImGui::BeginCombo(rows.field(i18n::text("Physics Layer"), "SelectionLayer").c_str(),
        layer_preview.c_str())) {
        for (std::uint8_t value = 0; value <= 31; ++value)
            if (ImGui::Selectable(layer_name(value).c_str(), layer.common == InspectorSelectionValue{value}))
                report(InspectorSelectionEdit::assign(*f.scene, f.selection, f.commands, f.edit_session,
                    f.context, Property::Layer, value));
        ImGui::EndCombo();
    }
    const auto intensity = InspectorSelectionEdit::read(*f.scene, ids, Property::LightIntensity);
    if (intensity.available) {
        ImGui::SeparatorText(i18n::text("Directional Light"));
        constexpr const char* field_id = "SelectionLightIntensity";
        const auto id = ImGui::GetID(field_id);
        const bool editing = InspectorSelectionEdit::active(f.edit_session);
        if (ImGui::GetActiveID() == id && !editing) ImGui::ClearActiveID();
        auto& buffer = selection_intensity_buffer_;
        if (!editing) {
            buffer.fill('\0');
            if (intensity.common)
                std::to_chars(buffer.data(), buffer.data() + buffer.size() - 1, std::get<float>(*intensity.common));
        }
        const bool enter = ImGui::InputTextWithHint(rows.field(i18n::text("Intensity"), field_id).c_str(),
            intensity.common ? "" : mixed, buffer.data(), buffer.size(),
            ImGuiInputTextFlags_CharsScientific | ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_EnterReturnsTrue);
        const bool changed = ImGui::IsItemEdited();
        const bool activated = ImGui::IsItemActivated();
        const bool deactivated = ImGui::IsItemDeactivated();
        const bool escape = (editing || activated) && ImGui::IsKeyPressed(ImGuiKey_Escape);
        const auto candidate = parse_selection_intensity(buffer.data());
        report(InspectorSelectionEdit::intensity(*f.scene, f.selection, f.commands, f.edit_session, f.context,
            {.activated = activated, .deactivated = deactivated, .enter = enter, .escape = escape, .changed = changed}, candidate));
        if (!candidate && buffer[0] && ImGui::IsItemActive())
            ImGui::SetItemTooltip("%s", i18n::text("Enter an intensity between 0 and 100."));
    }
    ImGui::PopID();
}

bool InspectorPanel::component_header(
    GameObject& object,
    ComponentType component_type,
    const char* label,
    bool default_open, bool structure_locked, bool* reset_clicked) {
    std::vector<ComponentType> existing;
    for (const auto& descriptor : sentwin::editor::component_descriptors())
        if (object.has_component(descriptor.component_type))
            existing.push_back(descriptor.component_type);
    const auto removable = sentwin::editor::can_remove_component(
        existing, component_type);

    ImGui::PushID(static_cast<int>(component_type));
    bool expanded;
    bool open_menu;
    bool inline_reset = false;
    {
        const EditorTheme::InspectorRows rows;
        const auto start = ImGui::GetCursorScreenPos();
        const float available = std::max(1.0f, ImGui::GetContentRegionAvail().x);
        const auto& style = ImGui::GetStyle();
        const float height = ImGui::GetFrameHeight();
        const float menu_width = std::min(available,
            std::max(height, ImGui::CalcTextSize("...").x + style.FramePadding.x * 2.0f));
        const float menu_x = start.x + available - menu_width;
        const float reset_width = ImGui::CalcTextSize("Reset").x + style.FramePadding.x * 2.0f;
        inline_reset = reset_clicked &&
            menu_x - start.x >= height + reset_width + 2.0f * style.ItemInnerSpacing.x;
        const float reset_x = menu_x - style.ItemInnerSpacing.x - reset_width;
        const float title_end = std::max(start.x,
            (inline_reset ? reset_x : menu_x) - style.ItemInnerSpacing.x);
        ImGui::GetWindowDrawList()->AddRectFilled(start, {start.x + available, start.y + height},
            ImGui::GetColorU32(EditorTheme::color(EditorTheme::ColorToken::Raised)), style.FrameRounding);
        // Clip both the header drawing and its hit area before the menu button.
        ImGui::PushClipRect(start, {title_end, start.y + height}, true);
        const auto icon = icons::component(component_type);
        const char* icon_slot = icon.empty() ? "" : "      ";
        const char* title = i18n::text(label);
        const std::string header_label = std::string(icon_slot) + title + "###" + label;
        expanded = EditorTheme::section_header(header_label.c_str(), default_open ? ImGuiTreeNodeFlags_DefaultOpen : 0);
        const float text_end = start.x + ImGui::GetFontSize() + style.FramePadding.x * 3.0f +
            ImGui::CalcTextSize(header_label.c_str(), nullptr, true).x;
        if (!icon.empty()) {
            const float icon_size = std::min(ImGui::GetFontSize(), ImGui::CalcTextSize(icon_slot).x - style.ItemInnerSpacing.x);
            icons::draw(*ImGui::GetWindowDrawList(),
                {start.x + ImGui::GetFontSize() + style.FramePadding.x * 3.0f, start.y + (height - icon_size) * 0.5f},
                icon_size, icon);
        }
        ImGui::PopClipRect();
        if (text_end > title_end && ImGui::GetMousePos().x < title_end)
            ImGui::SetItemTooltip("%s", title);
        if (inline_reset) {
            ImGui::SameLine(0.0f, 0.0f);
            ImGui::SetCursorScreenPos({reset_x, start.y});
            // Keep Reset in its original object scope.
            ImGui::PopID();
            *reset_clicked = ImGui::Button("Reset", {reset_width, height});
            ImGui::PushID(static_cast<int>(component_type));
        }
        ImGui::SameLine(0.0f, 0.0f);
        ImGui::SetCursorScreenPos({menu_x, start.y});
        open_menu = ImGui::Button("...", {menu_width, height});
    }
    if (open_menu) ImGui::OpenPopup("ComponentTitleMenu");
    if (ImGui::BeginPopup("ComponentTitleMenu")) {
        if (reset_clicked && !inline_reset && ImGui::MenuItem("Reset")) *reset_clicked = true;
        const bool can_remove = removable.allowed() && !structure_locked;
        if (ImGui::MenuItem(sentwin::editor::i18n::text("Remove Component"), nullptr, false, can_remove)) {
            remove_ = RemoveRequest{object.id(), component_type};
            ImGui::CloseCurrentPopup();
        }
        if (!can_remove && ImGui::IsItemHovered(
                ImGuiHoveredFlags_AllowWhenDisabled)) {
            const std::string reason = structure_locked ? i18n::text("Unpack the Model Prefab to change its structure.") :
                sentwin::editor::component_constraint_reason(removable);
            ImGui::SetTooltip("%s", reason.c_str());
        }
        ImGui::EndPopup();
    }
    ImGui::PopID();
    return expanded &&
        (!remove_ || remove_->object != object.id() || remove_->type != component_type);
}

std::string InspectorPanel::picker_scope(const EditorCommandContext& context, const GameObjectId& id) {
    return context.project_id + "|" + context.scene_id + "|" +
        std::to_string(context.scene_generation) + "|" + id.value();
}

static std::string component_selection_scope(const InspectorPanelFrame& frame) {
    return InspectorPanel::picker_scope(frame.context, {}) + "|components|" +
        std::to_string(frame.selection.change_serial());
}

const std::array<ComponentType, 18>& InspectorPanel::component_order() {
    static const std::array<ComponentType, 18> order{
        ComponentType::Transform, ComponentType::Model, ComponentType::MeshRenderer,
        ComponentType::Camera, ComponentType::DirectionalLight, ComponentType::PointLight, ComponentType::SpotLight, ComponentType::BoxCollider,
        ComponentType::SphereCollider, ComponentType::Rigidbody, ComponentType::UICanvas,
        ComponentType::UIRect, ComponentType::UIImage, ComponentType::UIText,
        ComponentType::UIButton, ComponentType::UIInputField, ComponentType::Behavior, ComponentType::Script};
    return order;
}

void InspectorPanel::reset() {
    for (auto* picker : {&component_picker_, &model_picker_, &material_picker_,
                         &texture_picker_, &font_picker_, &script_picker_}) picker->cancel();
    name_buffer_.fill('\0'); name_object_ = {}; add_object_ = {}; remove_.reset();
    scene_scope_.clear(); reset_ui_pending_ = true; observed_edit_begin_ = 0;
    model_material_picker_slot_.clear();
    model_materials_ = {};
    embedded_material_picker_target_.reset();
    prefab_apply_root_ = {};
    prefab_apply_preview_.reset();
    prefab_apply_error_.clear();
    conversion_owner_ = {};
    conversion_preview_.reset();
    conversion_error_.clear();
}

void InspectorPanel::validate(const InspectorPanelFrame& f) {
    const auto epoch=f.scripts?f.scripts->epoch():0;
    if(script_epoch_!=epoch) {
        script_epoch_=epoch; script_picker_.cancel(); component_picker_.cancel();
        reset_ui_pending_=true;
    }
    const auto scene_scope = picker_scope(f.context, {});
    if (scene_scope_ != scene_scope) { reset(); scene_scope_ = scene_scope; }
    f.names.validate_selection(f.scene, f.selection);
    const auto* object = f.scene ? f.scene->game_object(f.selection.primary_id()) : nullptr;
    if (name_object_.valid() && (!object || name_object_ != object->id())) {
        name_buffer_.fill('\0'); name_object_ = {}; reset_ui_pending_ = true;
    }
    const auto scope = object && !f.project_asset && f.authoring && !f.selection.model_node()
        ? picker_scope(f.context, object->id()) : std::string{};
    if (scope.empty() || f.selection.size() != 1 || !f.commands.accepting_commands() ||
        f.selection.primary_id() != conversion_owner_ || !object->component<ModelComponent>()) {
        conversion_owner_ = {};
        conversion_preview_.reset();
        conversion_error_.clear();
    }
    if (scope.empty() || f.selection.size() != 1 || f.selection.primary_id() != prefab_apply_root_ ||
        !f.commands.accepting_commands()) {
        prefab_apply_root_ = {};
        prefab_apply_preview_.reset();
        prefab_apply_error_.clear();
    }
    component_picker_.validate(!scope.empty() && f.selection.size() > 1
        ? component_selection_scope(f) : scope);
    for (auto* picker : {&model_picker_, &material_picker_,
                         &texture_picker_, &font_picker_, &script_picker_}) picker->validate(scope);
    if (embedded_material_picker_target_) {
        const auto& target = *embedded_material_picker_target_;
        const auto* renderer = !scope.empty() && f.selection.size() == 1 && object->id() == target.object
            ? f.scene->embedded_model_renderer(target.object) : nullptr;
        if (!renderer || target.scope != f.context.command_scope() ||
            renderer->embedded_request_generation() != target.renderer_generation ||
            f.scene->asset_manager().artifact_registry_generation() != target.artifact_generation) {
            material_picker_.cancel();
            embedded_material_picker_target_.reset();
        }
    }
    if (object) {
        if (!object->has_component(ComponentType::Model)) model_picker_.cancel();
        if (!object->has_component(ComponentType::MeshRenderer)&&!object->has_component(ComponentType::Model)) material_picker_.cancel();
        if (!object->has_component(ComponentType::UIImage)) texture_picker_.cancel();
        if (!object->has_component(ComponentType::UIText)) font_picker_.cancel();
        if (!object->has_component(ComponentType::Script)) script_picker_.cancel();
    }
    // Removal requests are synchronous and consumed at the tail of this draw.
    remove_.reset();
}

bool InspectorPanel::prefab(InspectorPanelFrame& frame, const GameObjectId& root, InspectorPanelResult& result) {
    const auto data = read_inspector_prefab(*frame.scene, root);
    if (!data) return false;
    const auto command_scope = frame.context.command_scope();
    const bool editable = frame.authoring && frame.commands.accepting_commands() && command_scope.valid() &&
        command_scope == frame.commands.current_command_scope() && !frame.commands.dangerous_operations_blocked() &&
        !frame.scene->asset_manager().project_context().runtime_read_only;
    auto* resolver = dynamic_cast<IPrefabApplyCommandResolver*>(frame.context.target_resolver);
    const auto property = sentwin::scene::prefab_component_override_id(
        sentwin::scene::ComponentPropertyId::CameraFieldOfViewDegrees);
    const bool has_camera_override = std::ranges::any_of(data->overrides,
        [&](const auto& row) { return row.entry.property_id == property; });
    std::string blocked;
    std::optional<PrefabApplySourceStamp> source;
    if (data->generated && !data->variant) {
        blocked = i18n::text("Generated Model Prefabs are read-only. Change import settings in Project.");
    } else if (!data->root) {
        blocked = i18n::text("Select the Prefab instance root to apply an override.");
    } else if (!editable || !resolver || resolver->prefab_apply_scene() != frame.scene) {
        blocked = i18n::text("Prefab Apply is unavailable while this Scene is read-only.");
    } else if (data->missing) {
        blocked = i18n::text("The Prefab source is missing. Restore the source asset to enable Apply.");
    } else if (!data->inspectable) {
        blocked = i18n::text("The instance has no source baseline. Reload the Prefab before applying.");
    } else if ((data->variant && !data->overrides.empty()) || has_camera_override) {
        source = inspect_prefab_apply_source(*frame.scene, AssetHandle{data->uuid}, blocked);
        if (!blocked.empty()) blocked = i18n::text(blocked.c_str());
    } else if (!data->overrides.empty()) {
        blocked = i18n::text("Only Camera Field of View overrides support Apply.");
    }
    std::optional<sentwin::scene::PrefabOverrideEntry> preview_field;
    std::optional<sentwin::scene::PrefabOverrideEntry> revert_field;
    const auto action = draw_inspector_prefab_section(*data, editable, blocked, preview_field, revert_field);
    if (action == InspectorPrefabAction::RetrySync) {
        result.retry_model_prefab_sync = true;
        return false;
    }
    if (action != InspectorPrefabAction::None) {
        prefab_apply_preview_.reset();
        prefab_apply_error_.clear();
        const auto applied = apply_inspector_prefab(*frame.scene, frame.commands, frame.edit_session, frame.context,
            frame.context.command_scope(), root, action, frame.authoring && !frame.selection.model_node(), revert_field);
        result.cancel_ui_drag |= applied.edit.cancelled_ui_drag;
        if (!applied.edit.command.success && !applied.edit.command.reported)
            SENTWIN_WARN("Prefab Inspector: {}", applied.edit.command.error);
        return applied.stop_drawing;
    }
    if (preview_field && source && finish_edit(frame, result)) {
        prefab_apply_root_ = root;
        prefab_apply_preview_.reset();
        prefab_apply_error_.clear();
        if (const auto inspection = sentwin::scene::inspect_prefab_overrides(*frame.scene, root)) {
            auto planned = build_prefab_apply_plan(*frame.scene, command_scope, *inspection,
                {command_scope, preview_field->node_id, preview_field->property_id, preview_field->stable_slot_id}, frame.authoring);
            if (!planned.plan) {
                prefab_apply_error_ = std::move(planned.diagnostic);
            } else {
                prefab_apply_preview_.emplace(PrefabApplyPreview{
                    std::move(*planned.plan), *source, data->source_path, frame.scene->content_generation(), {}});
            }
        }
    }
    if (!prefab_apply_error_.empty()) {
        ImGui::TextWrapped("%s · %s", i18n::text("Apply failed"), prefab_apply_error_.c_str());
        ImGui::TextWrapped("%s", i18n::text("Review the source and preview the override again."));
    }
    if (prefab_apply_preview_) {
        auto& preview = *prefab_apply_preview_;
        const auto& plan = preview.plan;
        const auto* link = frame.scene->prefab_instance_link(root);
        const auto selected = std::ranges::find_if(data->overrides, [&](const auto& row) {
            return row.entry.node_id == plan.node_id && row.entry.property_id ==
                sentwin::scene::prefab_component_override_id(plan.property_id) &&
                (!plan.variant || row.entry.stable_slot_id == plan.variant->slot_id);
        });
        if (preview.blocked.empty()) {
            if (!blocked.empty()) {
                preview.blocked = blocked;
            } else if (source != preview.source || !link || link->prefab_asset_uuid != plan.asset_uuid ||
                       link->source_generation != plan.source_generation ||
                       selected == data->overrides.end() || (!plan.variant && (!selected->fov ||
                       selected->fov->template_baseline != plan.template_old_value ||
                       selected->fov->instance_value != plan.proposed_value))) {
                preview.blocked = i18n::text("The Apply preview expired. Preview the override again.");
            } else if (const auto generation = frame.scene->content_generation(); generation != preview.scene_generation) {
                const auto checked = revalidate_prefab_apply_plan(*frame.scene, command_scope, plan);
                if (!checked.plan) preview.blocked = checked.diagnostic;
                preview.scene_generation = generation;
            }
        }
        const auto inherits = std::ranges::count(plan.current_scene_impact, PrefabApplyImpactKind::Inherits,
            &PrefabApplyImpact::kind);
        ImGui::Separator();
        const auto field = selected == data->overrides.end() ? plan.node_id.value : selected->node_name;
        if (plan.variant) {
            const auto material_label = [&](const AssetHandle& asset) {
                const auto* row = frame.scene->asset_manager().asset_registry().find_by_uuid(asset.uuid);
                return row ? sentwin::core::path_to_utf8(row->relative_path.stem()) :
                    asset.valid() ? asset.uuid : std::string(i18n::text("Unbound"));
            };
            const auto slot_label = selected == data->overrides.end() ? plan.variant->slot_id : selected->slot_label;
            ImGui::TextWrapped("%s · %s", slot_label.c_str(), field.c_str());
            ImGui::TextWrapped("%s · %s", i18n::text("Template value"), material_label(plan.variant->template_material).c_str());
            ImGui::TextWrapped("%s · %s", i18n::text("Instance value"), material_label(plan.variant->proposed_material).c_str());
        } else {
            ImGui::TextWrapped("%s · %s", i18n::text("Camera Field of View"), field.c_str());
            ImGui::TextWrapped("%s %.2f°  ·  %s %.2f°", i18n::text("Template value"), plan.template_old_value,
                i18n::text("Instance value"), plan.proposed_value);
        }
        ImGui::TextWrapped("%s · %s", i18n::text("Write to Prefab"), preview.target_path.c_str());
        ImGui::TextWrapped("%s", i18n::text("Instances without their own override for this field inherit the new value."));
        ImGui::TextWrapped(i18n::text("Known impact in this Scene · %zu follow the template, %zu keep their override"),
            static_cast<std::size_t>(inherits), plan.current_scene_impact.size() - static_cast<std::size_t>(inherits));
        if (ImGui::TreeNode(i18n::text("Instances in this Scene"))) {
            for (const auto& impact : plan.current_scene_impact) {
                const auto* instance = frame.scene->game_object(impact.instance_root_id);
                ImGui::TextWrapped("%s · %s", instance ? instance->name().c_str() : impact.instance_root_id.value().c_str(),
                    i18n::text(impact.kind == PrefabApplyImpactKind::Inherits ? "Follows template" : "Keeps override"));
                ImGui::SetItemTooltip("%s", impact.instance_root_id.value().c_str());
            }
            ImGui::TreePop();
        }
        ImGui::TextWrapped("%s", i18n::text("Apply saves the source Prefab now. Save the Scene to persist instance changes."));
        if (!preview.blocked.empty()) ImGui::TextWrapped("%s", preview.blocked.c_str());
        ImGui::BeginDisabled(!preview.blocked.empty());
        const bool confirmed = ImGui::Button(i18n::text(plan.variant ? "Apply to Variant" : "Apply to Prefab"));
        ImGui::EndDisabled();
        if (confirmed) {
            if (finish_edit(frame, result)) {
                result.prefab_apply = std::move(preview.plan);
                prefab_apply_preview_.reset();
                return true;
            }
            preview.blocked = i18n::text("Finish the active Inspector edit and preview again.");
        }
        ImGui::SameLine();
        if (ImGui::Button(i18n::text("Cancel"))) prefab_apply_preview_.reset();
    }
    return false;
}

void InspectorPanel::embedded_materials(InspectorPanelFrame& f, const GameObjectId& id, InspectorPanelResult& result) {
    const auto* renderer = f.scene->embedded_model_renderer(id);
    if (!renderer) return;
    const auto& binding = *renderer->embedded_model();
    const auto* source = f.scene->asset_manager().persistent_artifact_registry().find_model_prefab(binding.prefab.uuid);
    const auto& models = f.scene->extract_render_data().models;
    const auto proxy = std::ranges::find(models, id, &ModelRenderProxy::game_object_id);
    const bool missing = !source || source->uuid != binding.model.uuid || source->model_generation != binding.generation;
    const char* status = missing ? "Missing Prefab" :
        proxy != models.end() && proxy->runtime_ready() ? "Read Only" :
        f.scene->has_embedded_model_resources(binding) ? (binding.skeleton.valid() ? "Invalid or Missing Joint Pose" : "Load Failed") :
        "Loading";
    ImGui::TextDisabled("%s · %s", i18n::text(binding.skeleton.valid() ? "Skinned Mesh" : "Mesh"), i18n::text(status));
    ImGui::SetItemTooltip("%s", binding.model.uuid.c_str());
    const auto rows = InspectorResourceController::read_embedded_materials(*f.scene, id);
    const bool editable = f.authoring && !f.selection.model_node() && f.selection.size() == 1;
    const auto scope = f.context.command_scope();
    const auto picker_key = picker_scope(f.context, id);
    const auto generation = renderer->embedded_request_generation();
    const auto artifacts = f.scene->asset_manager().artifact_registry_generation();
    constexpr const char* popup = "EmbeddedMaterialPicker";
    const auto consume = [&](const InspectorEditResult& edit) {
        result.cancel_ui_drag |= edit.cancelled_ui_drag;
        if (!edit.command.success && !edit.command.reported)
            SENTWIN_WARN("Inspector material slot: {}", edit.command.error);
    };
    if (const auto event = draw_embedded_material_slots(rows, editable, f.material_slot_preview)) {
        const InspectorResourceTarget target{scope, id, InspectorResourceKind::Material, event->slot_id, generation, artifacts};
        switch (event->action.kind) {
        case InspectorResourceAction::Kind::Select:
            if (finish_edit(f, result)) {
                const auto row = std::ranges::find(rows, event->slot_id, &ModelMaterialSlotDisplay::id);
                embedded_material_picker_target_ = target;
                material_picker_.open(popup, picker_key,
                    InspectorResourceController::picker_items(*f.scene, target.kind), row->uuid);
            }
            break;
        case InspectorResourceAction::Kind::Clear:
            consume(InspectorResourceController::bind(*f.scene, f.commands, f.edit_session, f.context, target, {}, editable));
            break;
        case InspectorResourceAction::Kind::Drop:
            consume(InspectorResourceController::drop(*f.scene, f.commands, f.edit_session, f.context,
                target, event->action.payload, f.model_drag_generation, editable));
            break;
        case InspectorResourceAction::Kind::None: break;
        }
    }
    if (embedded_material_picker_target_) {
        if (const auto chosen = draw_editor_picker(popup, i18n::text("Select Material..."), material_picker_, picker_key))
            consume(InspectorResourceController::choose(*f.scene, f.commands, f.edit_session, f.context,
                *embedded_material_picker_target_, *chosen, editable));
        if (!material_picker_.model.active()) embedded_material_picker_target_.reset();
    }
}

void InspectorPanel::add_menu(InspectorPanelFrame& f, GameObject& object, InspectorPanelResult& result) {
    ImGui::Spacing(); ImGui::Separator();
    if (ImGui::Button(i18n::text("Add Component"), ImVec2(-1.0f, 0.0f))) {
        if (finish_edit(f,result)) {
            add_object_ = object.id();
            component_picker_.open("AddComponentPopup", picker_scope(f.context, object.id()),
                InspectorObjectController::component_items(*f.scene,object.id(),f.behaviors,f.scripts));
        }
    }
    if(f.scripts && f.authoring && !f.selection.model_node())
        if(const auto path=accept_script_asset_drop()) {
            const auto applied=f.scripts->drop(*f.scene,f.commands,f.edit_session,f.context,
                {f.context.command_scope(),object.id(),f.scripts->epoch()},
                &f.scene->asset_manager().asset_registry(),
                f.assets_root,*path,false,true);
            result.cancel_ui_drag|=applied.cancelled_ui_drag;
            if(!applied.command.success&&!applied.command.reported)SENTWIN_WARN("Script drop: {}",applied.command.error);
        }
    const auto chosen = draw_editor_picker("AddComponentPopup", i18n::text("Add Component"),
        component_picker_, picker_scope(f.context, object.id()));
    if (chosen && f.authoring && !f.selection.model_node() && add_object_ == object.id())
        result.component = InspectorComponentRequest{f.context.command_scope(), object.id(),
            InspectorComponentRequest::Kind::Add, ComponentType::Unknown, *chosen};
}

void InspectorPanel::submit_remove(InspectorPanelFrame& f, const GameObjectId& id, InspectorPanelResult& result) {
    const auto request = remove_; remove_.reset();
    if (!request || request->object != id || !f.authoring || !f.scene ||
        f.selection.model_node() || !f.scene->game_object(id)) return;
    result.component = InspectorComponentRequest{f.context.command_scope(), id,
        InspectorComponentRequest::Kind::Remove, request->type, {}};
}

void InspectorPanel::batch_component_menu(InspectorPanelFrame& frame, InspectorPanelResult& result) {
    using Kind = InspectorComponentRequest::Kind;
    const auto scope = component_selection_scope(frame);
    const bool enabled = frame.commands.accepting_commands() && !frame.commands.dangerous_operations_blocked() &&
        frame.context.command_scope().valid() && frame.context.command_scope() == frame.commands.current_command_scope();
    if (!enabled) component_picker_.cancel();
    const auto draw = [&](Kind kind, const char* popup, const char* title) {
        ImGui::BeginDisabled(!enabled);
        const bool opened = ImGui::Button(title, ImVec2(-1.0f, 0.0f));
        ImGui::EndDisabled();
        if (!enabled && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", i18n::text("Scene editing is unavailable."));
        if (opened && finish_edit(frame, result)) {
            component_picker_.open(popup, scope, InspectorObjectController::batch_component_items(
                *frame.scene, frame.selection.selected_ids(), kind, frame.behaviors, frame.scripts));
        }
        if (component_picker_.popup_id != ImGui::GetID(popup)) return;
        if (auto chosen = draw_editor_picker(popup, title, component_picker_, scope)) {
            result.component_batch = InspectorComponentBatchRequest{frame.context.command_scope(),
                frame.selection.selected_ids(), frame.selection.change_serial(), kind, std::move(*chosen)};
        }
    };
    ImGui::Spacing();
    ImGui::Separator();
    draw(Kind::Add, "BatchAddComponentPopup", i18n::text("Add Component"));
    draw(Kind::Remove, "BatchRemoveComponentPopup", i18n::text("Remove Component"));
}

void InspectorPanel::script(InspectorPanelFrame& f,GameObject& object,bool read_only,InspectorPanelResult& result) {
    const bool expanded=read_only?EditorTheme::section_header("Script",ImGuiTreeNodeFlags_DefaultOpen)
        :component_header(object,ComponentType::Script,"Script",true);
    if(!expanded)return;
    if(!f.scripts||!f.script_status){ImGui::TextDisabled("Script Inspector is unavailable.");return;}
    const ScriptInspectorTarget target{f.context.command_scope(),object.id(),f.scripts->epoch()};
    const auto value=ScriptInspectorController::read(*f.scene,target,f.context.command_scope());
    const auto* component=object.component<sentwin::scene::ScriptComponent>();
    if(!value||!component){ImGui::TextDisabled("Script target is no longer available.");return;}
    ScriptDrawerData data;data.target=target;data.snapshot=*value;
    const auto& status=*f.script_status;
    data.compilation=status.compilation;data.compile_state=status.state;data.feedback=status.feedback;data.diagnostics=status.diagnostics;
    data.manifest_error=f.scripts->error();
    data.runtime_state=sentwin::scene::script_runtime_state_name(component->runtime_state());
    data.runtime_diagnostic=component->runtime_diagnostic();
    data.runtime_failed=component->runtime_state()==sentwin::scene::ScriptRuntimeState::Failed;
    const auto& registry=f.scene->asset_manager().asset_registry();
    if(const auto* type=f.scripts->manifest().find(value->script_asset_uuid,value->script_type_id))data.selected_type=*type;
    const auto* asset=registry.find_by_uuid(value->script_asset_uuid);
    if(asset)data.source_path=sentwin::core::path_to_utf8(asset->relative_path);
    data.missing=!value->script_asset_uuid.empty()&&(!asset||asset->missing||!data.selected_type);
    data.choices={{"action:none","None",{},{},true,{}}};
    for(const auto* type:f.scripts->manifest().available_types(registry))for(const auto& uuid:type->source_asset_uuids) {
        const auto* source=registry.find_by_uuid(uuid);
        if(source&&!source->missing&&source->type==sentwin::assets::AssetType::CSharpScript)
            data.choices.push_back({type->type_id+"|"+uuid,type->type_name,sentwin::core::path_to_utf8(source->relative_path),"C# Scripts",true,{}});
    }
    const auto operations=draw_script_component_fields(data,script_picker_,picker_scope(f.context,object.id()),read_only);
    const auto consume=[&](const InspectorEditResult& edit){
        result.cancel_ui_drag|=edit.cancelled_ui_drag;
        if(!edit.command.success&&!edit.command.reported)SENTWIN_WARN("Script Inspector: {}",edit.command.error);
    };
    const bool editable=!read_only&&f.authoring&&!f.selection.model_node();
    // Binding changes end this frame's field intents: they describe the old type.
    if(operations.choice)consume(f.scripts->choose(*f.scene,f.commands,f.edit_session,f.context,target,&registry,*operations.choice,true,editable));
    else if(operations.drop)consume(f.scripts->drop(*f.scene,f.commands,f.edit_session,f.context,target,&registry,f.assets_root,*operations.drop,true,editable));
    else for(const auto& edit:operations.edits)consume(f.scripts->apply(*f.scene,f.commands,f.edit_session,f.context,edit,editable));
    result.script_sources.insert(result.script_sources.end(),operations.sources.begin(),operations.sources.end());
}

void InspectorPanel::legacy_model_conversion(InspectorPanelFrame& f, const GameObjectId& id,
        InspectorPanelResult& result) {
    if (!f.authoring || f.project_asset || f.selection.model_node() || f.selection.size() != 1 ||
        !f.commands.accepting_commands()) return;
    if (ImGui::Button(i18n::text("Preview Model Prefab Conversion"))) {
        if (finish_edit(f, result)) {
            conversion_owner_ = id;
            conversion_error_.clear();
            conversion_preview_ = scene::LegacyModelConversion::preview(*f.scene, id);
        }
    }
    if (!conversion_error_.empty()) ImGui::TextWrapped("%s", i18n::text(conversion_error_.c_str()));
    if (!conversion_preview_) return;
    auto& plan = *conversion_preview_;
    if (!plan.diagnostic.empty()) ImGui::TextWrapped("%s", i18n::text(plan.diagnostic.c_str()));
    if (plan.owner.valid()) {
        const auto& tree = plan.generated.snapshot;
        ImGui::TextWrapped(i18n::text("Keep %s in its current position and sibling order."),
            tree.root.name.c_str());
        ImGui::TextWrapped(i18n::text("Create %zu model objects, keep %zu existing Scene children, and migrate %zu material overrides."),
            plan.generated.identity.nodes.size() - 1, plan.scene_children.size(), plan.migrated_materials);
        if (ImGui::TreeNode("##LegacyModelConversionPlacement", "%s", i18n::text("Root placement"))) {
            const auto* parent = f.scene->game_object(tree.original_parent_id);
            const auto& local = std::get<scene::TransformSnapshot>(tree.root.components.front()).local;
            const auto rotation = local.euler_degrees();
            ImGui::TextWrapped(i18n::text("Parent · %s"), parent ? parent->name().c_str() : i18n::text("Scene root"));
            ImGui::Text(i18n::text("Sibling position · %zu"), tree.original_sibling_index + 1);
            ImGui::Text(i18n::text("Local position · %.3g, %.3g, %.3g"), local.position.x, local.position.y, local.position.z);
            ImGui::Text(i18n::text("Local rotation · %.3g, %.3g, %.3g"), rotation.x, rotation.y, rotation.z);
            ImGui::Text(i18n::text("Local scale · %.3g, %.3g, %.3g"), local.scale.x, local.scale.y, local.scale.z);
            ImGui::TreePop();
        }
        if (ImGui::TreeNode("##LegacyModelConversionTree", "%s", i18n::text("Objects after conversion"))) {
            const auto draw_node = [&](auto&& self, const scene::GameObjectSubtreeNodeSnapshot& node) -> void {
                const ImGuiTreeNodeFlags flags = node.children.empty()
                    ? ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen : ImGuiTreeNodeFlags_None;
                const bool open = ImGui::TreeNodeEx(node.id.value().c_str(), flags, "%s", node.name.c_str());
                if (open && !node.children.empty()) {
                    for (const auto& child : node.children) self(self, child);
                    ImGui::TreePop();
                }
            };
            for (const auto& name : plan.scene_child_names)
                ImGui::TextWrapped(i18n::text("Existing Scene child · %s"), name.c_str());
            for (const auto& child : tree.root.children) draw_node(draw_node, child);
            ImGui::TreePop();
        }
    }
    if (!plan.unmapped_materials.empty() &&
        ImGui::TreeNode("##LegacyModelConversionSlots", "%s", i18n::text("Unmatched material overrides"))) {
        for (const auto& [slot, uuid] : plan.unmapped_materials) {
            ImGui::TextWrapped("%s", uuid.c_str());
            if (ImGui::IsItemHovered() && ImGui::BeginTooltip()) {
                ImGui::PushTextWrapPos(ImGui::GetFontSize() * 32);
                ImGui::TextUnformatted(slot.c_str());
                ImGui::PopTextWrapPos();
                ImGui::EndTooltip();
            }
        }
        ImGui::TreePop();
    }
    const bool expired = plan.owner.valid() && (f.scene->content_generation() != plan.scene_content ||
        f.scene->asset_manager().artifact_registry_generation() != plan.registry_generation);
    const bool over_budget = plan.ready() && plan.history_bytes() > f.commands.history_memory_budget();
    if (expired) ImGui::TextWrapped("%s", i18n::text("Conversion preview expired. Preview the model again."));
    if (over_budget) ImGui::TextWrapped("%s", i18n::text("This conversion exceeds the Undo snapshot budget."));
    ImGui::BeginDisabled(!plan.ready() || expired || over_budget);
    if (ImGui::Button(i18n::text("Convert to Model Prefab")) && finish_edit(f, result)) {
        result.legacy_model_conversion = std::move(conversion_preview_);
        conversion_preview_.reset();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::PushID("LegacyModelConversion");
    if (ImGui::Button(i18n::text("Cancel"))) conversion_preview_.reset();
    ImGui::PopID();
}

void InspectorPanel::draw(InspectorPanelFrame& f, InspectorPanelResult& result) {
    result = {};
    if (!f.names.owns_name_edit(f.edit_session)) f.names.clear_name_edit();
    const bool source_selected = f.selection.model_node().has_value();
    const bool multiple = f.selection.size() > 1 && !source_selected;
    const auto selection_edit = InspectorSelectionEdit::reconcile(f.scene, f.selection, f.commands, f.edit_session, f.context,
        f.authoring && !f.project_asset && !ImGui::GetIO().AppFocusLost && !ImGui::IsKeyPressed(ImGuiKey_Escape));
    if (!selection_edit.success) SENTWIN_WARN("Inspector selection cancellation: {}", selection_edit.error);
    // Capture ownership before validate/reset can clear the UI observation.
    // The host also reconciles, but standalone/hidden Panels must reject stale targets.
    const bool owns_edit = f.edit_session.active() && observed_edit_begin_ != 0 &&
        observed_edit_begin_ == f.edit_session.stats().began &&
        f.edit_session.descriptor().source == EditorEditSource::Inspector;
    if (owns_edit) {
        if (f.scene && f.names.owns_name_edit(f.edit_session)) {
            const auto target = f.names.name_target();
            // Active rename validation must precede the generic target check,
            // including when this window is hidden or the Context is stale.
            const auto checked = f.names.edit_name(*f.scene, f.commands, f.edit_session, f.context,
                target, {}, {}, {});
            if (!checked.success && !checked.reported) SENTWIN_WARN("Inspector name validation: {}", checked.error);
        }
        const auto checked = InspectorEditController::validate_target(f.scene, f.edit_session, f.context);
        if (!checked.success && !checked.reported) SENTWIN_TRACE("Inspector stale edit: {}", checked.error);
        if (!f.edit_session.active()) f.names.clear_name_edit();
        if (f.edit_session.active() && f.edit_session.descriptor().component_type == ComponentType::Script &&
            script_epoch_ != (f.scripts ? f.scripts->epoch() : 0))
            f.edit_session.cancel_edit(f.context);
    }
    // This stays ahead of Begin: collapsed windows cannot retain stale pickers.
    validate(f);
    const bool visible = ImGui::Begin(i18n::window("Inspector"));
    if (reset_ui_pending_) {
        // Reset may happen outside a frame. Do not steal another panel's input.
        auto* window = ImGui::GetCurrentWindow();
        const ImGuiID name = window->GetID("##GameObjectName");
        const bool owned = GImGui->ActiveIdWindow && (GImGui->ActiveIdWindow == window ||
            ImGui::IsWindowChildOf(GImGui->ActiveIdWindow, window, true, false));
        const auto previous = owned ? GImGui->ActiveId : 0;
        if (owned) ImGui::ClearActiveID();
        if (GImGui->InputTextDeactivatedState.ID == name ||
            (previous && GImGui->InputTextDeactivatedState.ID == previous))
            GImGui->InputTextDeactivatedState.ClearFreeMemory();
        if (auto* text = ImGui::GetInputTextState(name)) text->ClearText();
        reset_ui_pending_ = false;
    }
    // Host reconciliation also runs before all panels. Widgets not submitted
    // while collapsed/read-only must not leave an Inspector transaction open.
    if (owns_edit && f.edit_session.active() && (!visible || f.project_asset || source_selected || !f.authoring ||
        multiple || f.selection.primary_id() != f.edit_session.descriptor().game_object_id))
        finish_edit(f,result);
    if (!visible && InspectorSelectionEdit::active(f.edit_session)) {
        const auto cancelled = f.edit_session.cancel_edit(f.context);
        if (!cancelled.success) SENTWIN_WARN("Inspector selection cancellation: {}", cancelled.error);
    }
    if (!visible) { assets_.deactivate(f.asset?f.asset->previews:nullptr); result.asset_edit=assets_.take_deactivation_edit();ImGui::End(); return; }
    if(f.project_asset) {
        AssetInspectorFrame fallback;fallback.path=f.asset_path;
        if(f.asset)fallback=*f.asset;
        fallback.editable=fallback.editable&&f.authoring;
        result.asset_edit=assets_.draw(fallback, &result.create_model_variant_base);
        ImGui::End();return;
    }
    assets_.deactivate(f.asset?f.asset->previews:nullptr);
    result.asset_edit=assets_.take_deactivation_edit();
    const auto prefab_selected = [&] {
        return f.scene && std::ranges::any_of(f.selection.selected_ids(),
            [&](const auto& selected) { return f.scene->prefab_instance_link(selected) != nullptr; });
    };
    if (!f.authoring && !source_selected) {
        ImGui::TextDisabled("Play Mode: persistent Inspector editing is locked");
        if (auto* object = f.scene ? f.scene->game_object(f.selection.primary_id()) : nullptr) {
            ImGui::Separator(); ImGui::Text("Selected: %s", object->name().c_str());
            ImGui::TextDisabled("GameObjectId: %s", object->id().value().c_str());
            if (object->has_component(ComponentType::Script)) {
                ImGui::Separator(); script(f,*object,true,result);
            }
        }
        if (prefab_selected())
            draw_disabled_prefab_apply(i18n::text("Exit Play Mode to apply Prefab overrides."));
        ImGui::End(); return;
    }
    if (multiple && f.selection.size() > 1 && f.scene) {
        draw_selection_fields(f, result);
        if (prefab_selected())
            draw_disabled_prefab_apply(i18n::text("Select a single Prefab instance root to apply an override."));
        batch_component_menu(f, result);
        ImGui::End(); return;
    }
    auto* object = f.scene ? f.scene->game_object(f.selection.primary_id()) : nullptr;
    if (!object) {
        if (source_selected) ImGui::TextDisabled("Source Node is no longer available.");
        else ImGui::TextUnformatted(i18n::text("No GameObject selected"));
        ImGui::End(); return;
    }
    if (source_selected) {
        const auto selected_node = f.selection.model_node();
        const auto* model = object->component<ModelComponent>();
        const auto* instance = model ? model->runtime_instance() : nullptr;
        if (selected_node && instance && selected_node->game_object_id == object->id() &&
            selected_node->node_index < instance->nodes().size()) {
            const auto& node = instance->nodes()[selected_node->node_index];
            const EditorTheme::InspectorRows rows;
            ImGui::TextDisabled("%s", i18n::text("Source Node (Read Only)"));
            rows.label(node.name.empty() ? i18n::text("Unnamed Model Node") : node.name.c_str(),
                ImGui::GetContentRegionAvail().x);
            const auto owner = std::string(i18n::text("Owner GameObject")) + " · " + object->name();
            rows.label(owner.c_str(), ImGui::GetContentRegionAvail().x);
            if (ImGui::Button(i18n::text("Select Owner"), {-1.0f, 0.0f})) {
                f.selection.select(object->id()); f.names.clear_anchor();
            }
            ImGui::SetItemTooltip("%s", i18n::text("Select its owner to edit Transform or components."));
            const auto details = std::string(i18n::text("Details")) + "###InspectorModelNodeDetails";
            if (rows.section(details.c_str())) {
                ImGui::Text("%s: %u", i18n::text("Node Index"), selected_node->node_index);
                if (node.parent_index == sentwin::assets::kInvalidModelNodeIndex)
                    ImGui::Text("%s: %s", i18n::text("Parent Node"), i18n::text("None"));
                else ImGui::Text("%s: %u", i18n::text("Parent Node"), node.parent_index);
                ImGui::Text("%s: %zu", i18n::text("Mesh Bindings"), node.meshes.size());
                if (!node.source_node_path.empty())
                    ImGui::TextWrapped("%s: %s", i18n::text("Source Path"), node.source_node_path.c_str());
            }
        } else ImGui::TextDisabled("Source Node is no longer available.");
        if (prefab_selected())
            draw_disabled_prefab_apply(i18n::text("Select the editable Prefab instance root to apply an override."));
        ImGui::End(); return;
    }
    const auto id = object->id();
    if (prefab(f, id, result)) { ImGui::End(); return; }
    if (const auto* link = f.scene->prefab_instance_link(id); link && link->instance_root_id == id &&
        link->source_prefab && scene::model_prefab_has_skin(*link->source_prefab)) {
        const auto clips = f.scene->model_animation_clips(id);
        const auto before = link->animation;
        auto after = before;
        if ((!clips.empty() || before) && ImGui::CollapsingHeader("Model Animation", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::PushID("ModelAnimation");
            const auto selected = std::ranges::find_if(clips, [&](const auto& clip) {
                return before && before->clip == clip->handle;
            });
            const char* label = selected != clips.end() ? (*selected)->name.c_str() :
                (before ? "Missing Clip" : "None");
            ImGui::BeginDisabled(!f.authoring);
            if (ImGui::BeginCombo("Clip", label)) {
                if (ImGui::Selectable("None", !before)) after.reset();
                for (const auto& clip : clips) {
                    ImGui::PushID(clip->handle.uuid.c_str());
                    if (ImGui::Selectable(clip->name.c_str(), before && before->clip == clip->handle)) {
                        if (!after) after.emplace();
                        after->clip = clip->handle;
                    }
                    ImGui::SetItemTooltip("%s", clip->handle.uuid.c_str());
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            if (after) {
                ImGui::Checkbox("Play on start", &after->autoplay);
                ImGui::Checkbox("Loop", &after->loop);
                ImGui::InputDouble("Start time (s)", &after->offset_seconds, 0, 0, "%.3f", ImGuiInputTextFlags_EnterReturnsTrue);
                ImGui::InputDouble("Speed", &after->speed, 0, 0, "%.2f", ImGuiInputTextFlags_EnterReturnsTrue);
            }
            ImGui::EndDisabled();
            if (const auto diagnostic = f.scene->model_animation_diagnostic(id); !diagnostic.empty()) {
                ImGui::TextWrapped("%s", diagnostic.c_str());
                ImGui::SetItemTooltip("%s", before->clip.uuid.c_str());
            }
            if (f.scene->runtime_updates_enabled() && before) {
                const bool running = f.scene->model_animation_running(id);
                ImGui::BeginDisabled(!running && selected == clips.end());
                if (ImGui::Button(running ? "Stop Clip" : "Play Clip"))
                    f.scene->set_model_animation_running(id, !running);
                ImGui::EndDisabled();
            }
            if (f.authoring && after != before && finish_edit(f, result))
                f.commands.execute(std::make_unique<ModelAnimationCommand>(
                    f.context.command_scope(), id, before, after), f.context);
            ImGui::PopID();
        }
    }
    // Reacquire after any structural command, including Prefab changes.
    object = f.scene->game_object(id);
    if (!object) { ImGui::End(); return; }
    header(f, *object, result); ImGui::Separator();
    for (auto type : component_order()) {
        object = f.scene->game_object(id);
        if (!object) break;
        if (!object->has_component(type)) continue;
        const InspectorPropertyTarget target{f.context.command_scope(), id, type};
        const auto apply = [&](const auto& operations) {
            for (const auto& operation : operations) {
                const auto applied = InspectorPropertyEditCoordinator::apply(*f.scene,
                    f.commands, f.edit_session, f.context, operation, f.authoring && !f.selection.model_node());
                result.cancel_ui_drag |= applied.cancelled_ui_drag;
                if (!applied.command.success && !applied.command.reported)
                    SENTWIN_ERROR("Inspector property edit failed: {}", applied.command.error);
            }
        };
        if (type == ComponentType::Model || type == ComponentType::MeshRenderer) {
            const bool model = type == ComponentType::Model;
            if (!component_header(*object, type, model ? "ModelComponent" : "MeshRendererComponent")) continue;
            if (!model && f.scene->embedded_model_renderer(id)) {
                embedded_materials(f, id, result);
                continue;
            }
            const InspectorResourceTarget resource{f.context.command_scope(),id,
                model?InspectorResourceKind::Model:InspectorResourceKind::Material};
            auto model_data=model?InspectorResourceController::read_model(*f.scene,resource,resource.scope):std::nullopt;
            auto mesh_data=!model?InspectorResourceController::read_mesh(*f.scene,resource,resource.scope):std::nullopt;
            if (!model_data && !mesh_data) { ImGui::TextDisabled("Resource target is no longer available."); continue; }
            auto& picker=model?model_picker_:material_picker_;
            const char* popup=model?"ModelAssetPicker":"MaterialAssetPicker";
            const char* title=i18n::text(model?"Select Model...":"Select Material...");
            const bool editable=f.authoring && !f.selection.model_node();
            const auto consume=[&](const InspectorEditResult& edited) {
                result.cancel_ui_drag |= edited.cancelled_ui_drag;
                if(!edited.command.success && !edited.command.reported)
                    SENTWIN_ERROR("Inspector resource edit failed: {}",edited.command.error);
            };
            const auto action = model ? draw_model_reference_fields(*model_data) :
                draw_mesh_renderer_reference_fields(*mesh_data, editable, f.material_slot_preview);
            bool reference_event=action.kind==InspectorResourceAction::Kind::Clear || action.kind==InspectorResourceAction::Kind::Drop;
            if(action.kind==InspectorResourceAction::Kind::Select) {
                const auto finished=InspectorEditController::finish_active(f.scene,f.commands,f.edit_session,f.context);
                consume(finished);
                if(finished.command.success) picker.open(popup,picker_scope(f.context,id),
                    InspectorResourceController::picker_items(*f.scene,resource.kind),model?model_data->uuid:mesh_data->material_uuid);
            } else if(action.kind==InspectorResourceAction::Kind::Clear)
                consume(InspectorResourceController::bind(*f.scene,f.commands,f.edit_session,f.context,resource,{},editable));
            else if(action.kind==InspectorResourceAction::Kind::Drop)
                consume(InspectorResourceController::drop(*f.scene,f.commands,f.edit_session,f.context,resource,action.payload,f.model_drag_generation,editable));
            if(const auto chosen=draw_editor_picker(popup,title,picker,picker_scope(f.context,id))) {
                reference_event=true;
                consume(InspectorResourceController::choose(*f.scene,f.commands,f.edit_session,f.context,resource,*chosen,editable));
            }
            // A reference command may destroy the old runtime. Re-read only after all mutations.
            if(model) {
                if(reference_event)model_data=InspectorResourceController::read_model(*f.scene,resource,resource.scope);
                if(model_data) {
                    const auto& model_component = *f.scene->game_object(id)->component<ModelComponent>();
                    model_materials_.refresh(*f.scene, resource, model_component);
                    draw_model_runtime_fields(*model_data, model_materials_.missing_textures());
                    std::optional<ModelMaterialAction> event;
                    if (model_material_slots_header(model_materials_.slot_count()))
                        event = draw_model_material_slots(model_materials_.slots(*f.scene, model_component),
                            editable, f.material_slot_preview);
                    if (event) {
                        const InspectorResourceTarget slot{resource.scope,id,InspectorResourceKind::ModelMaterial,event->slot_id};
                        if(event->copy_source)result.material_copy=slot;
                        else if(event->action.kind==InspectorResourceAction::Kind::Select) {
                            const auto finished=InspectorEditController::finish_active(f.scene,f.commands,f.edit_session,f.context);consume(finished);
                            if(finished.command.success) {
                                model_material_picker_slot_=event->slot_id;
                                const auto* component=f.scene->game_object(id)->component<ModelComponent>();
                                const auto found=component->material_overrides().find(event->slot_id);
                                material_picker_.open("ModelMaterialPicker",picker_scope(f.context,id),
                                    InspectorResourceController::picker_items(*f.scene,InspectorResourceKind::ModelMaterial),
                                    found==component->material_overrides().end()?std::string{}:found->second);
                            }
                        } else if(event->action.kind==InspectorResourceAction::Kind::Clear)
                            consume(InspectorResourceController::bind(*f.scene,f.commands,f.edit_session,f.context,slot,{},editable));
                        else if(event->action.kind==InspectorResourceAction::Kind::Drop)
                            consume(InspectorResourceController::drop(*f.scene,f.commands,f.edit_session,f.context,slot,event->action.payload,{},editable));
                    }
                    const auto* component=f.scene->game_object(id)->component<ModelComponent>();
                    if(!component->runtime_instance()||!component->runtime_instance()->material_slot(model_material_picker_slot_))material_picker_.cancel();
                    if(const auto chosen=draw_editor_picker("ModelMaterialPicker",i18n::text("Select Material..."),material_picker_,picker_scope(f.context,id))) {
                        const InspectorResourceTarget slot{resource.scope,id,InspectorResourceKind::ModelMaterial,model_material_picker_slot_};
                        consume(InspectorResourceController::choose(*f.scene,f.commands,f.edit_session,f.context,slot,*chosen,editable));
                    }
                    legacy_model_conversion(f, id, result);
                }
            }
        } else if (type == ComponentType::Transform) {
            bool reset_clicked = false;
            const bool expanded = component_header(*object, type, "Transform", true, false, &reset_clicked);
            const InspectorTransformTarget transform_target{f.context.command_scope(),id};
            if (reset_clicked) {
                const auto reset = InspectorEditController::reset(*f.scene,f.commands,f.edit_session,f.context,
                    transform_target,f.authoring && !f.selection.model_node());
                if (!reset.success && !reset.reported) SENTWIN_ERROR("Cannot reset Transform: {}",reset.error);
            }
            if (!expanded) continue;
            if (const auto data = InspectorEditController::read_local(*f.scene,transform_target,f.context.command_scope())) {
                const auto drawer = draw_transform_component_fields(transform_target, *data, false);
                for (size_t item=0;item<drawer.count;++item) {
                    const auto edited = InspectorEditController::apply(*f.scene,f.commands,f.edit_session,f.context,
                        drawer.edits[item],f.authoring && !f.selection.model_node());
                    result.cancel_ui_drag |= edited.cancelled_ui_drag;
                    if (!edited.command.success && !edited.command.reported)
                        SENTWIN_ERROR("Inspector Transform edit failed: {}",edited.command.error);
                }
            } else ImGui::TextDisabled("Transform is no longer available.");
        } else if (type==ComponentType::UICanvas || type==ComponentType::UIRect || type==ComponentType::UIImage || type==ComponentType::UIText || type==ComponentType::UIButton || type==ComponentType::UIInputField) {
            using namespace sentwin::runtime::ui;
            const char* label=type==ComponentType::UICanvas?"UI Canvas":type==ComponentType::UIRect?"UI Rect":type==ComponentType::UIImage?"UI Image":type==ComponentType::UIText?"UI Text":type==ComponentType::UIInputField?"UI Input Field":"UI Button";
            const char* scope=type==ComponentType::UICanvas?"UICanvas":type==ComponentType::UIRect?"UIRect":type==ComponentType::UIImage?"UIImage":type==ComponentType::UIText?"UIText":type==ComponentType::UIInputField?"UIInputField":"UIButton";
            if(!component_header(*object,type,label))continue;
            auto data=InspectorPropertyEditCoordinator::read_ui(*f.scene,target,f.context.command_scope());
            if(!data){ImGui::TextDisabled("UI component is no longer available.");continue;}
            ImGui::PushID(scope);
            if(type==ComponentType::UICanvas)apply(draw_ui_canvas_fields(target,std::get<UiCanvasData>(*data)));
            else if(type==ComponentType::UIRect)apply(draw_ui_rect_fields(target,std::get<UiRectData>(*data)));
            else if(type==ComponentType::UIButton)apply(draw_ui_button_fields(target,std::get<UiButtonData>(*data),f.button_clicks));
            else if(type==ComponentType::UIInputField)apply(draw_ui_input_field_fields(target,std::get<UiInputFieldData>(*data)));
            else {
                const bool font=type==ComponentType::UIText;
                if(font)apply(draw_ui_text_content(target,std::get<UiTextData>(*data)));
                const InspectorResourceTarget resource{f.context.command_scope(),id,font?InspectorResourceKind::UIFont:InspectorResourceKind::UITexture};
                auto display=InspectorResourceController::read_ui_resource(*f.scene,resource,resource.scope);
                if(display){
                    auto& picker=font?font_picker_:texture_picker_;const char* popup=font?"UITextFontPicker":"UIImageTexturePicker";
                    const char* title=font?"Font":i18n::text("Select Texture...");
                    const auto consume=[&](const InspectorEditResult& edited){result.cancel_ui_drag|=edited.cancelled_ui_drag;
                        if(!edited.command.success&&!edited.command.reported)SENTWIN_ERROR("Inspector UI reference failed: {}",edited.command.error);};
                    const auto action=font?draw_ui_font_reference(*display):draw_ui_image_reference(*display);
                    if(action.kind==InspectorResourceAction::Kind::Select){
                        const auto finished=InspectorEditController::finish_active(f.scene,f.commands,f.edit_session,f.context);consume(finished);
                        if(finished.command.success)picker.open(popup,picker_scope(f.context,id),InspectorResourceController::picker_items(*f.scene,resource.kind),display->uuid.empty()?"action:none":display->uuid);
                    }else if(action.kind==InspectorResourceAction::Kind::Clear)consume(InspectorResourceController::bind(*f.scene,f.commands,f.edit_session,f.context,resource,{},f.authoring&&!f.selection.model_node()));
                    else if(action.kind==InspectorResourceAction::Kind::Drop)consume(InspectorResourceController::drop(*f.scene,f.commands,f.edit_session,f.context,resource,action.payload,{},f.authoring&&!f.selection.model_node()));
                    const auto chosen=draw_editor_picker(popup,title,picker,picker_scope(f.context,id));
                    if(chosen)consume(InspectorResourceController::choose(*f.scene,f.commands,f.edit_session,f.context,resource,*chosen,f.authoring&&!f.selection.model_node()));
                    if(font && (chosen||action.kind!=InspectorResourceAction::Kind::None))
                        display=InspectorResourceController::read_ui_resource(*f.scene,resource,resource.scope);
                    if(font && display)draw_ui_font_warning(*display);
                }
                // Resource operations can finish/cancel a shared UI Editor preview.
                data=InspectorPropertyEditCoordinator::read_ui(*f.scene,target,f.context.command_scope());
                if(data){if(font)apply(draw_ui_text_style(target,std::get<UiTextData>(*data)));else apply(draw_ui_image_fields(target,std::get<UiImageData>(*data)));}
            }
            ImGui::PopID();
        } else if (type == ComponentType::BoxCollider || type == ComponentType::SphereCollider) {
            if(!component_header(*object,type,type==ComponentType::BoxCollider?"Box Collider":"Sphere Collider"))continue;
            if(const auto data=InspectorPropertyEditCoordinator::read_collider(*f.scene,target,f.context.command_scope()))
                apply(draw_collider_component_fields(target,*data));
            else ImGui::TextDisabled("Collider properties are unavailable.");
        } else if (type == ComponentType::Rigidbody) {
            if(!component_header(*object,type,"Rigidbody"))continue;
            if(const auto data=InspectorPropertyEditCoordinator::read_rigidbody(*f.scene,target,f.context.command_scope()))
                apply(draw_rigidbody_component_fields(target,*data));
            else ImGui::TextDisabled("Rigidbody properties are unavailable.");
        } else if (type == ComponentType::Camera) {
            if (!component_header(*object, type, "CameraComponent")) continue;
            if (const auto data = InspectorPropertyEditCoordinator::read_camera(*f.scene, target, f.context.command_scope()))
                apply(draw_camera_component_fields(target, *data));
            else ImGui::TextDisabled("Camera properties are unavailable.");
        } else if (type == ComponentType::PointLight || type == ComponentType::SpotLight) {
            const bool point = type == ComponentType::PointLight;
            if (!component_header(*object, type, point ? "PointLightComponent" : "SpotLightComponent")) continue;
            if (point) {
                if (const auto data = InspectorPropertyEditCoordinator::read_point_light(*f.scene, target, target.scope))
                    apply(draw_point_light_component_fields(target, *data));
                const auto status=f.point_shadows?f.point_shadows(f.scene->runtime_scene_scope(),id):sentwin::scene::PointShadowStatus{};
                ImGui::TextWrapped("%s",i18n::text(sentwin::scene::point_shadow_state_text(status.state)));
                if(status.resolution_fallback)ImGui::TextWrapped("%s",i18n::text("Requested resolution unavailable; using previous allocation."));
                if(status.resolution)ImGui::Text("%s: %u | %s: %u",i18n::text("Actual resolution"),status.resolution,i18n::text("Casters"),status.casters);
                if(status.near_plane>0)ImGui::Text("Near / Far: %.4f / %.3f",status.near_plane,status.far_plane);
                ImGui::Text("%s: %u | %s: %u",i18n::text("Updated faces"),status.faces,i18n::text("Draw calls"),status.draw_calls);
                if(status.depth_reused)ImGui::TextDisabled("%s",i18n::text("Shadow depth reused; receiver parameters remain live."));
            } else if (const auto data = InspectorPropertyEditCoordinator::read_spot_light(*f.scene, target, target.scope)) {
                apply(draw_spot_light_component_fields(target, *data));
                ImGui::Checkbox(i18n::text("Show spot depth map"),&show_spot_depth_);
                const auto status=f.spot_shadows?f.spot_shadows(f.scene->runtime_scene_scope(),id,show_spot_depth_):sentwin::scene::SpotShadowStatus{};
                ImGui::TextWrapped("%s",i18n::text(sentwin::scene::spot_shadow_state_text(status.state)));
                if(status.resolution_fallback)ImGui::TextWrapped("%s",i18n::text("Requested resolution unavailable; using previous allocation."));
                if(status.resolution)ImGui::Text("%s: %u | %s: %u | %s: %u",i18n::text("Actual resolution"),status.resolution,
                    i18n::text("Casters"),status.casters,i18n::text("Draw calls"),status.draw_calls);
                if(status.near_plane>0)ImGui::Text("Near / Far: %.4f / %.3f",status.near_plane,status.far_plane);
                if(show_spot_depth_ && status.debug_texture) {
                    const float size=std::min(ImGui::GetContentRegionAvail().x,ImGui::GetFontSize()*12.f);
                    ImGui::Image(static_cast<ImTextureID>(status.debug_texture),ImVec2(size,size));
                    ImGui::TextWrapped("%s",i18n::text("Red channel: projected depth, not linear distance. No GPU readback."));
                }
            }
        } else if (type == ComponentType::DirectionalLight) {
            if (!component_header(*object, type, "DirectionalLightComponent")) continue;
            if (const auto data = InspectorPropertyEditCoordinator::read_light(*f.scene, target, f.context.command_scope()))
                apply(draw_directional_light_component_fields(target, *data));
            else ImGui::TextDisabled("Directional Light properties are unavailable.");
        } else if(type==ComponentType::Script) script(f,*object,false,result);
        else if(type==ComponentType::Behavior) {
            if(!component_header(*object,type,"Behavior",true))continue;
            const auto* component=object->component<sentwin::scene::BehaviorComponent>();
            const auto captured=component?sentwin::scene::capture_component_snapshot(*component):std::nullopt;
            if(captured) {
                const auto& value=std::get<sentwin::scene::BehaviorSnapshot>(*captured);
                const auto* descriptor=f.behaviors?f.behaviors->find(value.behavior_type_id):nullptr;
                apply(draw_behavior_component_fields(target,value,descriptor?descriptor->display_name:std::string{},!f.authoring));
            }
        }
    }
    object = f.scene->game_object(id);
    if (object) { add_menu(f, *object, result); submit_remove(f, id, result); }
    auto* input_window = GImGui->ActiveIdWindow;
    auto* window = ImGui::GetCurrentWindow();
    if (!f.edit_session.active()) observed_edit_begin_ = 0;
    else if (input_window && (input_window == window ||
        ImGui::IsWindowChildOf(input_window, window, true, false)))
        observed_edit_begin_ = f.edit_session.stats().began;
    ImGui::End();
}
} // namespace sentwin::editor
