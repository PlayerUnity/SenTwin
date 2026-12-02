#include "EditorPicker.h"
#include "EditorTheme.h"
#include "EditorI18n.h"
#include <imgui_internal.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_set>

namespace sentwin::editor {
namespace {
std::string folded(std::string value) {
    // Fold ASCII only; preserve UTF-8 byte sequences exactly.
    for (char& c : value) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return value;
}
}
void PickerModel::open(std::string scope, std::vector<PickerItem> items, const std::string& current) {
    clear(); scope_ = std::move(scope);
    std::unordered_set<std::string> ids;
    for (auto& item : items)
        if (!item.id.empty() && ids.insert(item.id).second) items_.push_back(std::move(item));
    std::stable_sort(items_.begin(), items_.end(), [](const auto& a, const auto& b) {
        if (a.category != b.category) return a.category < b.category;
        if (a.label != b.label) return a.label < b.label;
        return a.id < b.id;
    });
    for (const auto& item : items_) {
        keys_.push_back(folded(item.label + " " + item.detail + " " + item.category + " " + item.id));
        if (!item.category.empty() && (categories_.empty() || categories_.back() != item.category))
            categories_.push_back(item.category);
    }
    filter(current);
}
void PickerModel::clear() {
    scope_.clear(); query_.clear(); category_.clear();
    items_.clear(); keys_.clear(); categories_.clear(); visible_.clear(); selected_ = -1;
}
void PickerModel::search(std::string query) {
    if (query == query_) return;
    query_ = std::move(query); filter();
}
void PickerModel::category(std::string category) {
    if (category == category_) return;
    category_ = std::move(category); filter();
}
void PickerModel::filter(const std::string& preferred) {
    ++filter_count_; visible_.clear(); selected_ = -1;
    const auto needle = folded(query_);
    for (size_t index = 0; index < items_.size(); ++index) {
        if (!category_.empty() && items_[index].category != category_) continue;
        if (!needle.empty() && keys_[index].find(needle) == std::string::npos) continue;
        visible_.push_back(index);
        if (items_[index].enabled && (selected_ < 0 || items_[index].id == preferred))
            selected_ = static_cast<int>(visible_.size() - 1);
    }
}
void PickerModel::move(int direction) {
    if (visible_.empty() || direction == 0) return;
    const int count = static_cast<int>(visible_.size());
    int next = selected_;
    if (next < 0) next = direction > 0 ? -1 : 0;
    for (int visited = 0; visited < count; ++visited) {
        next = (next + (direction > 0 ? 1 : -1) + count) % count;
        if (items_[visible_[next]].enabled) { selected_ = next; return; }
    }
}
void PickerModel::select(size_t index) {
    if (index < visible_.size() && items_[visible_[index]].enabled) selected_ = static_cast<int>(index);
}
std::optional<std::string> PickerModel::confirm() const {
    if (!active() || selected_ < 0 || static_cast<size_t>(selected_) >= visible_.size()) return {};
    const auto& item = items_[visible_[selected_]];
    return item.enabled ? std::optional<std::string>(item.id) : std::nullopt;
}

PopupRect fit_editor_popup(ImVec2 origin, ImVec2 area, ImVec2 anchor, ImVec2 desired) {
    const auto safe = [](float value) { return std::isfinite(value) ? value : 0.0f; };
    origin = {safe(origin.x), safe(origin.y)};
    area = {std::max(1.0f, safe(area.x)), std::max(1.0f, safe(area.y))};
    const ImVec2 size{std::clamp(safe(desired.x), 1.0f, area.x),
                      std::clamp(safe(desired.y), 1.0f, area.y)};
    return {{std::clamp(safe(anchor.x), origin.x, origin.x + area.x - size.x),
             std::clamp(safe(anchor.y), origin.y, origin.y + area.y - size.y)}, size};
}

void EditorPickerState::open(const char* popup, std::string scope, std::vector<PickerItem> items,
                             const std::string& current) {
    cancel();
    model.open(std::move(scope), std::move(items), current); search.fill('\0');
    anchor = {ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y};
    popup_id = ImGui::GetID(popup);
    ImGui::OpenPopup(popup);
}
void EditorPickerState::cancel() {
    if (popup_id && ImGui::GetCurrentContext()) {
        for (int index = 0; index < GImGui->OpenPopupStack.Size; ++index)
            if (GImGui->OpenPopupStack[index].PopupId == popup_id) {
                ImGui::ClosePopupToLevel(index, true); break;
            }
    }
    popup_id = 0; model.clear(); search.fill('\0');
}
void EditorPickerState::validate(const std::string& scope) {
    if (model.active() && !model.current(scope)) cancel();
}
void update_editor_popup_focus() {
    if (ImGui::GetIO().AppFocusLost) ImGui::ClosePopupsExceptModals();
}

std::optional<std::string> draw_editor_picker(const char* popup, const char* title,
    EditorPickerState& state, const std::string& scope) {
    state.validate(scope);
    if (!state.model.active()) return {};
    if (ImGui::GetIO().AppFocusLost || !ImGui::IsPopupOpen(popup)) { state.cancel(); return {}; }
    const auto& metrics = EditorTheme::metrics();
    const auto* viewport = ImGui::GetWindowViewport();
    const auto rect = fit_editor_popup(viewport->WorkPos, viewport->WorkSize, state.anchor,
        EditorTheme::size(metrics.picker_width, metrics.picker_height));
    ImGui::SetNextWindowPos(rect.position);
    ImGui::SetNextWindowSize(rect.size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, EditorTheme::size(8,8));
    if (!ImGui::BeginPopup(popup, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize)) {
        ImGui::PopStyleVar(); return {};
    }
    std::optional<std::string> result;
    // Handle result navigation before native Combo navigation can consume Enter.
    // A nested category popup owns its own keys while it is open.
    const bool owns_keys = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
        !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
    bool navigated = false;
    if (owns_keys && ImGui::IsKeyPressed(ImGuiKey_DownArrow)) { state.model.move(1); navigated = true; }
    if (owns_keys && ImGui::IsKeyPressed(ImGuiKey_UpArrow)) { state.model.move(-1); navigated = true; }
    const bool confirm = owns_keys && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false));
    const bool cancel = owns_keys && ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    ImGui::TextUnformatted(title); ImGui::Separator();
    if (ImGui::IsWindowAppearing() || navigated) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##Search", i18n::text("Search name or path..."),
        state.search.data(), state.search.size());
    state.model.search(state.search.data());
    if (confirm) result = state.model.confirm();
    if (result || cancel) {
        ImGui::CloseCurrentPopup(); ImGui::EndPopup(); ImGui::PopStyleVar();
        state.cancel(); return result;
    }
    const char* category = state.model.category().empty() ? i18n::text("All categories") : state.model.category().c_str();
    ImGui::SetNextItemWidth(-1);
    if (!confirm && ImGui::BeginCombo("##Category", category)) {
        if (ImGui::Selectable(i18n::text("All categories"), state.model.category().empty())) state.model.category({});
        for (const auto& value : state.model.categories())
            if (ImGui::Selectable(value.c_str(), value == state.model.category())) state.model.category(value);
        ImGui::EndCombo();
    }
    const float footer = ImGui::GetTextLineHeightWithSpacing() * 2 + EditorTheme::px(6);
    ImGui::BeginChild("##Results", {0, std::max(1.0f, ImGui::GetContentRegionAvail().y - footer)});
    const auto& visible = state.model.visible();
    if (visible.empty()) ImGui::TextDisabled("%s", i18n::text("No matching results"));
    const float row_height = ImGui::GetTextLineHeight() * 2 + EditorTheme::px(8);
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(visible.size()), row_height + ImGui::GetStyle().ItemSpacing.y);
    if (navigated && state.model.selected() >= 0) clipper.IncludeItemByIndex(state.model.selected());
    while (clipper.Step()) for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
        const auto& item = state.model.items()[visible[row]];
        ImGui::PushID(item.id.c_str());
        ImGui::BeginDisabled(!item.enabled);
        const auto position = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x;
        if (ImGui::Selectable("##Item", row == state.model.selected(), 0, {width, row_height})) {
            state.model.select(row); result = state.model.confirm();
        }
        const auto foreground = ImGui::GetColorU32(ImGuiCol_Text);
        const auto secondary = ImGui::GetColorU32(ImGuiCol_TextDisabled);
        auto* draw = ImGui::GetWindowDrawList();
        draw->PushClipRect(position, {position.x + width, position.y + row_height}, true);
        draw->AddText({position.x + EditorTheme::px(4), position.y + EditorTheme::px(2)}, foreground, item.label.c_str());
        draw->AddText({position.x + EditorTheme::px(4), position.y + ImGui::GetTextLineHeight() + EditorTheme::px(4)}, secondary,
            item.enabled ? item.detail.c_str() : item.reason.c_str());
        draw->PopClipRect();
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::BeginTooltip(); ImGui::TextUnformatted(item.label.c_str());
            ImGui::TextUnformatted(item.detail.c_str());
            if (!item.reason.empty()) ImGui::TextUnformatted(item.reason.c_str());
            ImGui::EndTooltip();
        }
        if (navigated && row == state.model.selected()) ImGui::SetScrollHereY();
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::Separator();
    ImGui::TextDisabled("%zu %s", visible.size(), i18n::text("results"));
    ImGui::TextDisabled("%s", i18n::text("Up/Down select | Enter confirm | Esc close"));
    if (confirm && !result) result = state.model.confirm();
    if (result || cancel) ImGui::CloseCurrentPopup();
    ImGui::EndPopup(); ImGui::PopStyleVar();
    if (result || cancel) state.cancel();
    return result;
}
} // namespace sentwin::editor
