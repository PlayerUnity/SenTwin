#include "TransformComponentDrawer.h"
#include "EditorTheme.h"
#include "EditorI18n.h"
#include <imgui.h>
#include <imgui_internal.h>
#include <algorithm>
#include <cmath>

namespace sentwin::editor {
TransformDrawerResult draw_transform_component_fields(const InspectorTransformTarget& target, Transform displayed,
    bool show_reset) {
    TransformDrawerResult result;
    const EditorTheme::InspectorRows rows;
    if (show_reset) {
        const float reset_width = ImGui::CalcTextSize("Reset").x + ImGui::GetStyle().FramePadding.x * 2.0f;
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, ImGui::GetContentRegionAvail().x - reset_width));
        result.reset = ImGui::Button("Reset");
    }
    float position[3]{displayed.position.x, displayed.position.y, displayed.position.z};
    const auto degrees = displayed.euler_degrees();
    float rotation[3]{degrees.x, degrees.y, degrees.z};
    float scale[3]{displayed.scale.x, displayed.scale.y, displayed.scale.z};
    const float available_width = ImGui::GetContentRegionAvail().x;
    const float field_offset = std::floor(available_width * 0.36f);
    const auto& style = ImGui::GetStyle();
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {EditorTheme::px(6.0f), style.FramePadding.y});
    const float axis_width = ImGui::CalcTextSize("-0.000").x + style.FramePadding.x * 2.0f;
    const bool stack_axes = available_width - field_offset < axis_width * 3.0f + style.ItemInnerSpacing.x * 2.0f;
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(0.0f, 0.0f));
    if (ImGui::BeginTable("##TransformFields", 2,
        ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings |
        ImGuiTableFlags_NoPadOuterX | ImGuiTableFlags_NoPadInnerX)) {
        ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed, field_offset);
        ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
        const auto row = [&](const char* label, const char* scope, float* values,
            float speed, TransformCommandOperation operation) {
            constexpr const char* axes[]{"X", "Y", "Z"};
            constexpr const char* axis_ids[]{"##X", "##Y", "##Z"};
            using Color = EditorTheme::ColorToken;
            constexpr Color axis_colors[]{Color::AxisX, Color::AxisY, Color::AxisZ};
            ImGui::PushID(scope);
            for (int axis = 0; axis < 3; ++axis) {
                if (axis == 0 || stack_axes) {
                    ImGui::TableNextRow(0, ImGui::GetFrameHeightWithSpacing());
                    ImGui::TableSetColumnIndex(0);
                    const std::string row_label = !stack_axes ? i18n::text(label) :
                        axis == 0 ? std::string(i18n::text(label)) + " X" : axes[axis];
                    rows.label(row_label.c_str(), std::max(0.0f, field_offset - style.ItemSpacing.x));
                    ImGui::TableSetColumnIndex(1);
                    ImGui::SetNextItemWidth(-1.0f);
                    if (!stack_axes) ImGui::PushMultiItemsWidths(3, ImGui::CalcItemWidth());
                } else ImGui::SameLine(0.0f, style.ItemInnerSpacing.x);
                const bool changed = ImGui::DragFloat(axis_ids[axis], &values[axis], speed, 0.0f, 0.0f, "%.3f");
                if (ImGui::IsItemVisible()) {
                    const auto min = ImGui::GetItemRectMin();
                    const auto max = ImGui::GetItemRectMax();
                    const float inset_x = EditorTheme::px(2.0f);
                    const float inset_y = EditorTheme::px(3.0f);
                    const float stripe_width = EditorTheme::px(3.0f);
                    if (max.x - min.x >= inset_x + stripe_width) {
                        ImGui::GetWindowDrawList()->AddRectFilled({min.x + inset_x, min.y + inset_y},
                            {min.x + inset_x + stripe_width, max.y - inset_y},
                            ImGui::GetColorU32(EditorTheme::color(axis_colors[axis])), stripe_width * 0.5f);
                    }
                }
                if (!stack_axes) ImGui::PopItemWidth();
                if (changed) {
                    if (operation == TransformCommandOperation::Position) displayed.position = {values[0],values[1],values[2]};
                    else if (operation == TransformCommandOperation::Rotation) displayed.set_euler_degrees({values[0],values[1],values[2]});
                    else displayed.scale = {values[0],values[1],values[2]};
                }
                const bool deactivated = ImGui::IsItemDeactivated() || ImGui::IsItemDeactivatedAfterEdit();
                const bool keyboard = ImGui::IsItemActive() || ImGui::IsItemFocused() || deactivated;
                result.edits[result.count++] = {target,operation,axis,displayed,{ImGui::IsItemActivated(),deactivated,
                    keyboard && (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)),
                    keyboard && ImGui::IsKeyPressed(ImGuiKey_Escape),changed}};
                if (!ImGui::IsItemActive())
                    ImGui::SetItemTooltip("%s %s: %.3f", i18n::text(label), axes[axis], values[axis]);
            }
            ImGui::PopID();
        };
        row("Position", "TransformPosition", position, 0.01f, TransformCommandOperation::Position);
        row("Rotation", "TransformRotation", rotation, 0.1f, TransformCommandOperation::Rotation);
        row("Scale", "TransformScale", scale, 0.01f, TransformCommandOperation::Scale);
        ImGui::EndTable();
    }
    ImGui::PopStyleVar(2);
    return result;
}
}
