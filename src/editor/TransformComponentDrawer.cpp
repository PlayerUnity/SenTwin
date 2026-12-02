#include "TransformComponentDrawer.h"
#include "EditorTheme.h"
#include "EditorI18n.h"
#include <imgui.h>
#include <imgui_internal.h>
#include <algorithm>

namespace sentwin::editor {
TransformDrawerResult draw_transform_component_fields(const InspectorTransformTarget& target, Transform displayed) {
    TransformDrawerResult result;
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(),
        ImGui::GetWindowContentRegionMax().x - EditorTheme::px(48.0f)));
    result.reset = ImGui::SmallButton("Reset");
    float position[3]{displayed.position.x, displayed.position.y, displayed.position.z};
    const auto degrees = displayed.euler_degrees();
    float rotation[3]{degrees.x, degrees.y, degrees.z};
    float scale[3]{displayed.scale.x, displayed.scale.y, displayed.scale.z};
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, EditorTheme::size(4.0f, 2.0f));
    if (ImGui::BeginTable("##TransformFields", 2,
        ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings)) {
        ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed, EditorTheme::px(68.0f));
        ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
        const auto row = [&](const char* label, const char* scope, float* values,
            float speed, TransformCommandOperation operation) {
            ImGui::TableNextRow(); ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(i18n::text(label));
            ImGui::TableSetColumnIndex(1); ImGui::SetNextItemWidth(-1.0f);
            ImGui::PushID(scope); ImGui::PushMultiItemsWidths(3, ImGui::CalcItemWidth());
            for (int axis = 0; axis < 3; ++axis) {
                if (axis != 0) ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
                const bool changed = ImGui::DragFloat(axis == 0 ? "##X" : axis == 1 ? "##Y" : "##Z", &values[axis], speed);
                ImGui::PopItemWidth();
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
            }
            ImGui::PopID();
        };
        row("Position", "TransformPosition", position, 0.01f, TransformCommandOperation::Position);
        row("Rotation", "TransformRotation", rotation, 0.1f, TransformCommandOperation::Rotation);
        row("Scale", "TransformScale", scale, 0.01f, TransformCommandOperation::Scale);
        ImGui::EndTable();
    }
    ImGui::PopStyleVar(); return result;
}
}
