#include "UIEditorOverlapMenu.h"
#include "EditorSelection.h"
#include "EditorI18n.h"
#include "EditorTheme.h"
#include "../scene/Scene.h"
#include <imgui.h>

namespace sentwin::editor {
std::optional<UIEditorOverlapRow> ui_editor_overlap_row(
    const Scene& scene, const EditorSelection& selection, const GameObjectId& id) {
    const auto* object = scene.game_object(id);
    if (!object || object->editor_hidden() || !scene.game_object_active_in_hierarchy(id)) return {};
    UIEditorOverlapRow row{id, object->name(), {}, selection.contains(id)};
    if (row.name.empty()) row.name = i18n::text("Unnamed UI Object");
    std::vector<std::string> parts;
    auto current = id;
    for (std::size_t depth = 0; current.valid() && depth <= scene.game_objects().size(); ++depth) {
        const auto* node = scene.game_object(current);
        const auto location = scene.query_hierarchy_location(current);
        if (!node || !location) return {};
        const auto name = node->name().empty() ? std::string(i18n::text("Unnamed UI Object")) : node->name();
        parts.push_back(name + " [" + std::to_string(location->sibling_index + 1) + "]");
        current = node->parent_id();
    }
    if (current.valid()) return {}; // Invalid/cyclic hierarchy never becomes an owner fallback.
    for (auto it = parts.rbegin(); it != parts.rend(); ++it) {
        if (!row.path.empty()) row.path += " / ";
        row.path += *it;
    }
    return row;
}

std::optional<UIEditorOverlapChoice> draw_ui_editor_overlap_menu(UIEditorOverlapMenu& menu,
    const Scene& scene, const EditorSelection& selection, const UIEditorPickScope& scope,
    const UIEditorPickView* view, std::span<const GameObjectId> current_hits, bool allowed) {
    constexpr const char* popup = "##UIEditorOverlapMenu"; // Stable across locale and object names.
    const bool requested = menu.take_open_request();
    if (requested) {
        // A context menu opened from an unfocused UI workspace must restore
        // keyboard focus here, not back to Game/another panel after choosing.
        ImGui::SetWindowFocus();
        ImGui::OpenPopup(popup);
    }
    const bool valid = menu.validate(scope, view, current_hits, selection.change_serial(), allowed);
    const auto* viewport = ImGui::GetWindowViewport();
    const float margin = EditorTheme::px(16);
    const float width = std::max(1.f, std::min(EditorTheme::px(560), viewport->WorkSize.x - margin));
    const float height = std::max(1.f, std::min(EditorTheme::px(400), viewport->WorkSize.y - margin));
    ImGui::SetNextWindowSizeConstraints({width, 0}, {width, height});
    std::optional<UIEditorOverlapChoice> result;
    if (ImGui::BeginPopup(popup, ImGuiWindowFlags_NoSavedSettings)) {
        if (!valid) ImGui::CloseCurrentPopup();
        else {
            ImGui::TextUnformatted(i18n::text("Select Overlapping UI Object"));
            ImGui::Separator();
            const float row_height = ImGui::GetTextLineHeightWithSpacing() * 2 + EditorTheme::px(4);
            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(current_hits.size()), row_height + ImGui::GetStyle().ItemSpacing.y);
            bool cancelled = false;
            while (clipper.Step() && !cancelled && !result) {
                for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                    const auto row = ui_editor_overlap_row(scene, selection, current_hits[i]);
                    if (!row) { menu.cancel(); ImGui::CloseCurrentPopup(); cancelled = true; break; }
                    ImGui::PushID(row->id.value().c_str());
                    const bool chosen = ImGui::Selectable("##Object", row->selected, 0, {0, row_height});
                    const auto low = ImGui::GetItemRectMin(), high = ImGui::GetItemRectMax();
                    auto* draw = ImGui::GetWindowDrawList();
                    draw->PushClipRect(low, high, true);
                    const auto text = ImGui::GetColorU32(ImGuiCol_Text);
                    draw->AddText({low.x, low.y + EditorTheme::px(2)}, text, row->name.c_str());
                    draw->AddText({low.x, low.y + ImGui::GetTextLineHeightWithSpacing() + EditorTheme::px(2)},
                        ImGui::GetColorU32(ImGuiCol_TextDisabled), row->path.c_str());
                    draw->PopClipRect();
                    if (ImGui::IsItemHovered()) {
                        ImGui::BeginTooltip();
                        ImGui::TextUnformatted(row->name.c_str()); ImGui::TextUnformatted(row->path.c_str());
                        ImGui::TextUnformatted(i18n::text("Object ID")); ImGui::TextUnformatted(row->id.value().c_str());
                        ImGui::EndTooltip();
                    }
                    if (chosen) {
                        // Revalidate Scope, permission, IDs and the selected target at confirmation.
                        if (ui_editor_overlap_row(scene, selection, row->id))
                            result = menu.confirm(row->id, scope, view, current_hits, selection.change_serial(), allowed);
                        else menu.cancel();
                        ImGui::CloseCurrentPopup();
                        cancelled = true;
                    }
                    ImGui::PopID();
                    if (result || cancelled) break;
                }
            }
        }
        ImGui::EndPopup();
    } else if (menu.active()) menu.cancel(); // Escape/outside click, no Selection/Scene mutation.
    return result;
}
} // namespace sentwin::editor
