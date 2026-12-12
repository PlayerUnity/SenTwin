#pragma once

#include "EditorI18n.h"
#include "EditorTheme.h"
#include "InspectorResourceEdit.h"
#include "EditorIconAtlas.h"
#include "../assets/MaterialResourceStatus.h"

#include <imgui_internal.h>
#include <string_view>

namespace sentwin::editor {
enum class InspectorSlotTone { Neutral, Missing, Failed };

inline void inspector_slot_summary(const char* type, std::string_view name, const char* state,
    InspectorSlotTone tone = InspectorSlotTone::Neutral, bool reselect = false, bool read_only = false,
    ImTextureID thumbnail = 0) {
    const EditorTheme::InspectorRows rows;
    ImGui::BeginGroup();
    const float width = std::max(0.0f, ImGui::GetContentRegionAvail().x);
    std::string title = i18n::text(type);
    if (!name.empty()) {
        title += " · ";
        title += name;
    }
    rows.label(title.c_str(), width);
    std::string status = i18n::text(state);
    if (reselect) {
        status += " · ";
        status += i18n::text("Reselect");
    }
    const char* access = i18n::text("Read Only");
    const std::string state_and_access = read_only ? status + " · " + access : status;
    const bool separate_access = read_only && ImGui::CalcTextSize(state_and_access.c_str()).x > width;
    using Color = EditorTheme::ColorToken;
    const auto color = tone == InspectorSlotTone::Missing ? Color::Warning :
        tone == InspectorSlotTone::Failed ? Color::Error : Color::TextMuted;
    ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::color(color));
    rows.label(separate_access ? status.c_str() : state_and_access.c_str(), width);
    ImGui::PopStyleColor();
    if (separate_access) {
        ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::color(Color::TextMuted));
        rows.label(access, width);
        ImGui::PopStyleColor();
    }
    if (thumbnail) {
        const float side = std::min(EditorTheme::px(48.0f), ImGui::GetContentRegionAvail().x);
        if (side > 0.0f) ImGui::Image(thumbnail, {side, side});
    }
    ImGui::EndGroup();
}

inline const char* inspector_material_binding_label(assets::MaterialResourceState state) {
    return state == assets::MaterialResourceState::Resolved ? "Bound" : assets::material_resource_state_label(state);
}

inline InspectorSlotTone inspector_material_tone(assets::MaterialResourceState state) {
    using State = assets::MaterialResourceState;
    if (state == State::MaterialMissing || state == State::TextureMissing) return InspectorSlotTone::Missing;
    if (state == State::ParseFailed || state == State::SaveFailed) return InspectorSlotTone::Failed;
    return InspectorSlotTone::Neutral;
}

inline bool inspector_material_has_preview(assets::MaterialResourceState state) {
    using State = assets::MaterialResourceState;
    return state == State::Resolved || state == State::TextureMissing;
}

inline InspectorResourceAction::Kind inspector_slot_actions(const char* select, const char* clear,
    bool can_select = true, bool can_clear = true) {
    using Kind = InspectorResourceAction::Kind;
    const EditorTheme::InspectorRows rows;
    const auto& style = ImGui::GetStyle();
    const float available = std::max(1.0f, ImGui::GetContentRegionAvail().x);
    const float select_width = ImGui::CalcTextSize(select, nullptr, true).x + style.FramePadding.x * 2.0f;
    const float clear_width = ImGui::CalcTextSize(clear, nullptr, true).x + style.FramePadding.x * 2.0f;
    ImGui::BeginDisabled(!can_select);
    const bool select_pressed = ImGui::Button(select, {std::min(select_width, available), 0});
    ImGui::EndDisabled();
    if (select_width + clear_width + style.ItemSpacing.x <= available) ImGui::SameLine();
    ImGui::BeginDisabled(!can_clear);
    const bool clear_pressed = ImGui::Button(clear, {std::min(clear_width, available), 0});
    ImGui::EndDisabled();
    return select_pressed ? Kind::Select : clear_pressed ? Kind::Clear : Kind::None;
}

inline InspectorResourceAction inspector_slot_drop(const char* payload_type) {
    InspectorResourceAction result;
    if (ImGui::BeginDragDropTarget()) {
        if (const auto* payload = ImGui::AcceptDragDropPayload(payload_type); payload && payload->Data && payload->DataSize > 1) {
            const auto* data = static_cast<const char*>(payload->Data);
            result = {InspectorResourceAction::Kind::Drop, {data, data + payload->DataSize}};
        }
        ImGui::EndDragDropTarget();
    }
    return result;
}

inline bool inspector_slot_details(const char* id) {
    const auto label = std::string(i18n::text("Details")) + "###" + id;
    return EditorTheme::InspectorRows::section(label.c_str());
}

inline void inspector_slot_detail(const char* label, std::string_view value) {
    if (!value.empty()) ImGui::TextWrapped("%s: %.*s", i18n::text(label), static_cast<int>(value.size()), value.data());
}

struct InspectorMaterialRow {
    const char* slot;
    std::string_view name;
    const char* state = nullptr;
    InspectorSlotTone tone = InspectorSlotTone::Neutral;
    bool inherited = false;
    bool can_select = false;
    bool can_clear = false;
    bool can_copy = false;
    const char* clear_action = "Clear Material";
    const char* unavailable_reason = nullptr;
    std::string_view preview_uuid;
};

struct InspectorMaterialRowResult {
    InspectorResourceAction action;
    bool copy_source = false;
};

template <typename Details>
InspectorMaterialRowResult inspector_material_row(const InspectorMaterialRow& row,
    const InspectorMaterialPreview& preview, const char* payload_type,
    const char* details_id, Details draw_details) {
    using Kind = InspectorResourceAction::Kind;
    const EditorTheme::InspectorRows rows;
    const auto& style = ImGui::GetStyle();
    const float width = std::max(1.0f, ImGui::GetContentRegionAvail().x);
    const float control_height = ImGui::GetFrameHeight();
    const float gap = std::min(style.ItemSpacing.x, width * 0.06f);
    const float menu_width = std::min(
        std::max(control_height, ImGui::CalcTextSize("...").x + style.FramePadding.x * 2.0f), width * 0.25f);
    const float select_width = std::min(control_height, width * 0.25f);
    const float fields_width = width - menu_width - select_width - 2.0f * gap;
    const float tile_side = EditorTheme::px(26.0f);
    const bool show_tile = preview && fields_width >= tile_side + EditorTheme::px(56.0f);
    const float height = show_tile ? std::max(control_height, EditorTheme::px(34.0f)) : control_height;
    const float tile_pitch = show_tile ? tile_side + EditorTheme::px(6.0f) : 0.0f;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
        {style.FramePadding.x, (height - ImGui::GetFontSize()) * 0.5f});
    const float offset = std::min(EditorTheme::InspectorRows::field_offset(width),
        std::max(0.0f, fields_width - EditorTheme::px(68.0f) - tile_pitch));
    const bool show_label = offset > gap + ImGui::GetFontSize();
    if (show_label) {
        rows.label(row.slot, offset - gap);
        ImGui::SameLine(0.0f, gap);
    }

    std::string summary(row.state ? i18n::text(row.state) : "");
    if (!row.name.empty()) {
        if (!summary.empty()) summary += " · ";
        summary += row.name;
    }
    if (row.inherited && !row.name.empty() && !row.state) {
        summary += " · ";
        summary += i18n::text("Inherited");
    }
    if (summary.empty()) summary = i18n::text("Unbound");

    InspectorMaterialRowResult result;
    ImGui::BeginDisabled(!row.can_select);
    if (ImGui::Button("##MaterialReference", {fields_width - (show_label ? offset : 0.0f), height}))
        result.action.kind = Kind::Select;
    const auto min = ImGui::GetItemRectMin();
    const auto max = ImGui::GetItemRectMax();
    const bool visible = ImGui::IsItemVisible();
    const ImVec2 tile_min(min.x + style.FramePadding.x, min.y + (height - tile_side) * 0.5f);
    const ImVec2 tile_max(tile_min.x + tile_side, tile_min.y + tile_side);
    ImTextureID thumbnail = ImTextureID_Invalid;
    using Color = EditorTheme::ColorToken;
    if (show_tile && visible) {
        if (!row.preview_uuid.empty()) thumbnail = static_cast<ImTextureID>(preview(row.preview_uuid, 64));
        auto* draw = ImGui::GetWindowDrawList();
        const float rounding = EditorTheme::px(4.0f);
        if (thumbnail != ImTextureID_Invalid) {
            draw->AddImageRounded(thumbnail, tile_min, tile_max, {0, 0}, {1, 1}, IM_COL32_WHITE, rounding);
        } else {
            const auto background = ImGui::GetColorU32(EditorTheme::color(Color::Surface));
            const auto border = ImGui::GetColorU32(EditorTheme::color(Color::Border));
            draw->AddRectFilled(tile_min, tile_max, background, rounding);
            draw->AddCircle({tile_min.x + tile_side * 0.5f, tile_min.y + tile_side * 0.5f},
                tile_side * 0.32f, border);
        }
    }
    const ImVec2 text_min(min.x + style.FramePadding.x + tile_pitch, min.y + style.FramePadding.y);
    const float text_end = std::max(text_min.x, max.x - style.FramePadding.x);
    const bool clipped = ImGui::CalcTextSize(summary.c_str()).x > text_end - text_min.x;
    if (row.tone != InspectorSlotTone::Neutral)
        ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::color(
            row.tone == InspectorSlotTone::Missing ? Color::Warning : Color::Error));
    if (visible)
        ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), text_min, {text_end, max.y}, text_end,
            summary.c_str(), summary.c_str() + summary.size(), nullptr);
    if (row.tone != InspectorSlotTone::Neutral) ImGui::PopStyleColor();
    ImGui::EndDisabled();
    if (row.can_select) {
        auto drop = inspector_slot_drop(payload_type);
        if (drop.kind != Kind::None) result.action = std::move(drop);
    }
    const bool hover_tile = show_tile && visible && !row.preview_uuid.empty() &&
        ImGui::IsMouseHoveringRect(tile_min, tile_max);
    if ((hover_tile || clipped || !show_label || !row.can_select) &&
        ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled) &&
        ImGui::BeginTooltip()) {
        ImGui::TextUnformatted(row.slot);
        ImGui::TextUnformatted(summary.c_str());
        if (row.inherited && row.state) ImGui::TextUnformatted(i18n::text("Inherited"));
        if (row.unavailable_reason) ImGui::TextUnformatted(row.unavailable_reason);
        if (hover_tile) {
            const auto detailed = static_cast<ImTextureID>(preview(row.preview_uuid, 256));
            const auto image = detailed != ImTextureID_Invalid ? detailed : thumbnail;
            const float size = EditorTheme::px(152.0f);
            if (image != ImTextureID_Invalid) ImGui::Image(image, {size, size});
        }
        ImGui::EndTooltip();
    }

    ImGui::SameLine(0.0f, gap);
    const std::string select_id = std::string("###") + i18n::text("Select Material...");
    ImGui::BeginDisabled(!row.can_select);
    if (ImGui::Button(select_id.c_str(), {select_width, height}))
        result.action.kind = Kind::Select;
    const auto picker_min = ImGui::GetItemRectMin();
    const float icon_size = std::min(select_width, height) * 0.55f;
    const ImVec2 picker_icon(picker_min.x + (select_width - icon_size) * 0.5f,
        picker_min.y + (height - icon_size) * 0.5f);
    if (ImGui::IsItemVisible() && (!row.can_select ||
        !icons::draw(*ImGui::GetWindowDrawList(), picker_icon, icon_size, "picker"))) {
        const ImVec2 center(picker_icon.x + icon_size * 0.5f, picker_icon.y + icon_size * 0.5f);
        ImGui::GetWindowDrawList()->AddCircle(center, icon_size * 0.4f, ImGui::GetColorU32(ImGuiCol_Text));
        ImGui::GetWindowDrawList()->AddCircleFilled(center, icon_size * 0.13f, ImGui::GetColorU32(ImGuiCol_Text));
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", row.unavailable_reason ? row.unavailable_reason : i18n::text("Select Material..."));

    ImGui::SameLine(0.0f, gap);
    if (ImGui::Button("...###MaterialSlotActions", {menu_width, height}))
        ImGui::OpenPopup("MaterialSlotMenu");
    ImGui::SetItemTooltip("%s", i18n::text("Material Slot Actions"));
    ImGui::PopStyleVar();
    if (ImGui::BeginPopup("MaterialSlotMenu")) {
        if (ImGui::MenuItem(i18n::text(row.clear_action), nullptr, false, row.can_clear))
            result.action.kind = Kind::Clear;
        if (row.can_copy && ImGui::MenuItem(i18n::text("Create editable material copy")))
            result.copy_source = true;
        if (inspector_slot_details(details_id)) {
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + EditorTheme::px(275.0f));
            draw_details();
            ImGui::PopTextWrapPos();
        }
        ImGui::EndPopup();
    }
    return result;
}
} // namespace sentwin::editor
