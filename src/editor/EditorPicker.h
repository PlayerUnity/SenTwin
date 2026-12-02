#pragma once

#include <imgui.h>
#include <array>
#include <optional>
#include <string>
#include <vector>

namespace sentwin::editor {

// Values only: no component, asset, Scene or GPU pointers survive a UI frame.
struct PickerItem {
    std::string id, label, detail, category;
    bool enabled = true;
    std::string reason;
};

class PickerModel {
public:
    void open(std::string scope, std::vector<PickerItem> items, const std::string& current = {});
    void clear();
    bool current(const std::string& scope) const { return !scope_.empty() && scope == scope_; }
    bool active() const { return !scope_.empty(); }
    void search(std::string query);
    void category(std::string value);
    void move(int direction);
    void select(size_t visible_index);
    std::optional<std::string> confirm() const;
    const std::vector<PickerItem>& items() const { return items_; }
    const std::vector<size_t>& visible() const { return visible_; }
    const std::vector<std::string>& categories() const { return categories_; }
    const std::string& category() const { return category_; }
    const std::string& query() const { return query_; }
    int selected() const { return selected_; }
    size_t filter_count() const { return filter_count_; }
private:
    void filter(const std::string& preferred = {});
    std::string scope_, query_, category_;
    std::vector<PickerItem> items_;
    std::vector<std::string> keys_, categories_;
    std::vector<size_t> visible_;
    int selected_ = -1;
    size_t filter_count_ = 0;
};

struct PopupRect { ImVec2 position, size; };
PopupRect fit_editor_popup(ImVec2 work_position, ImVec2 work_size,
                          ImVec2 anchor, ImVec2 requested);

struct EditorPickerState {
    PickerModel model;
    std::array<char, 256> search{};
    ImVec2 anchor{};
    ImGuiID popup_id = 0;
    void open(const char* popup, std::string scope, std::vector<PickerItem> items,
              const std::string& current = {});
    void cancel();
    void validate(const std::string& scope);
};

// Returns one stable identity. Callers revalidate against the current registry
// and dispatch their existing command; this helper never changes scene data.
std::optional<std::string> draw_editor_picker(const char* popup, const char* title,
    EditorPickerState& state, const std::string& scope);
void update_editor_popup_focus();

} // namespace sentwin::editor
