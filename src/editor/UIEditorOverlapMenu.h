#pragma once

#include "UIEditorInteraction.h"
#include <optional>
#include <utility>

class Scene;
class EditorSelection;
namespace sentwin::editor {
inline bool ui_editor_overlap_shortcut(bool control, bool shift, bool alt, bool super) {
    return control && !shift && !alt && !super;
}
struct UIEditorOverlapRow {
    GameObjectId id;
    std::string name, path;
    bool selected = false;
};
struct UIEditorOverlapChoice {
    UIEditorPickScope scope;
    UIEditorPickView view;
    std::vector<GameObjectId> candidates;
    runtime::ui::UiVec2 screen_position{}; // logical pixels at menu opening, not item position
    GameObjectId target;
};
// Identity-only popup state. No Scene, frame references, or Selection copy.
class UIEditorOverlapMenu {
public:
    void cancel() { *this = UIEditorOverlapMenu{}; }
    bool active() const noexcept { return active_; }
    const GameObjectId& canvas() const noexcept { return choice_.view.canvas; }
    runtime::ui::UiVec2 canvas_position() const noexcept { return canvas_position_; }
    bool open(const UIEditorPickScope& scope, const UIEditorPickView& view,
        runtime::ui::UiVec2 canvas_position, runtime::ui::UiVec2 screen_position,
        std::span<const GameObjectId> candidates, std::uint64_t selection_serial, bool allowed) {
        cancel();
        if (!allowed || scope.project.empty() || scope.scene.empty() || !scope.generation ||
            !view.canvas.valid() || candidates.empty() ||
            !std::isfinite(canvas_position.x) || !std::isfinite(canvas_position.y) ||
            !std::isfinite(screen_position.x) || !std::isfinite(screen_position.y)) return false;
        choice_ = {scope, view, {candidates.begin(), candidates.end()}, screen_position, {}};
        canvas_position_ = canvas_position; serial_ = selection_serial; active_ = request_ = true;
        return true;
    }
    bool take_open_request() { return std::exchange(request_, false); }
    bool validate(const UIEditorPickScope& scope, const UIEditorPickView* view,
        std::span<const GameObjectId> current_hits, std::uint64_t serial, bool allowed) {
        if (!active_) return false;
        if (!allowed || !view || scope != choice_.scope || *view != choice_.view || serial != serial_ ||
            current_hits.size() != choice_.candidates.size() ||
            !std::equal(current_hits.begin(), current_hits.end(), choice_.candidates.begin())) {
            cancel(); return false;
        }
        return true;
    }
    std::optional<UIEditorOverlapChoice> confirm(const GameObjectId& id, const UIEditorPickScope& scope,
        const UIEditorPickView* view, std::span<const GameObjectId> hits, std::uint64_t serial, bool allowed) {
        if (!validate(scope, view, hits, serial, allowed)) return {};
        if (std::find(choice_.candidates.begin(), choice_.candidates.end(), id) == choice_.candidates.end()) {
            cancel(); return {};
        }
        auto result = choice_; result.target = id; cancel(); return result;
    }
private:
    UIEditorOverlapChoice choice_;
    runtime::ui::UiVec2 canvas_position_{};
    std::uint64_t serial_ = 0;
    bool active_ = false, request_ = false;
};

// Synchronous Scene reads only, bounded parent-chain walk; no resource queries.
std::optional<UIEditorOverlapRow> ui_editor_overlap_row(
    const Scene& scene, const EditorSelection& selection, const GameObjectId& id);
// All borrows expire on return. Caller supplies freshly validated hits from the
// existing Preview API at the saved Canvas-local point; this function never picks.
std::optional<UIEditorOverlapChoice> draw_ui_editor_overlap_menu(UIEditorOverlapMenu& menu,
    const Scene& scene, const EditorSelection& selection, const UIEditorPickScope& scope,
    const UIEditorPickView* view, std::span<const GameObjectId> current_hits, bool allowed);
} // namespace sentwin::editor
