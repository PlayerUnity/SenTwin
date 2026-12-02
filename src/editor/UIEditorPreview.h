#pragma once
#include "../runtime/ui/UIDrawCommand.h"
#include "../runtime/ui/UITextLayout.h"
#include <map>
#include <algorithm>
#include <cmath>
#include <tuple>

namespace sentwin::editor {
// Cross-frame popup state contains identities and coordinates, never Scene pointers.
struct UIEditorCreationTarget {
    std::string project, scene;
    std::uint64_t generation = 0;
    GameObjectId canvas, parent;
    runtime::ui::UiVec2 point{};
};
inline std::optional<UIEditorCreationTarget> ui_editor_creation_target(
    const runtime::ui::UiLayoutSceneSnapshot& scene, const GameObjectId& canvas,
    const GameObjectId& selected, runtime::ui::UiVec2 point,
    std::span<const runtime::ui::UiLayoutEntry> entries) {
    using namespace runtime::ui;
    if (!std::isfinite(point.x) || !std::isfinite(point.y)) return {};
    const auto node = std::find_if(scene.nodes.begin(), scene.nodes.end(),
        [&](const auto& n) { return n.id == canvas && n.canvas.has_value(); });
    if (node == scene.nodes.end() || !node->active || !node->canvas->enabled) return {};
    GameObjectId parent = canvas;
    for (const auto& entry : entries)
        if (entry.game_object_id == selected && entry.canvas_id == canvas) { parent = selected; break; }
    return UIEditorCreationTarget{scene.project_uuid, scene.scene_identity, scene.scene_generation, canvas, parent, point};
}
inline bool ui_editor_place_created_rect(runtime::ui::UiRectData& rect,
    const UIEditorCreationTarget& target, const runtime::ui::UiLayoutSceneSnapshot& scene,
    std::span<const runtime::ui::UiLayoutEntry> entries,
    runtime::ui::UiCalculatedRect visible_canvas) {
    using namespace runtime::ui;
    if (target.project != scene.project_uuid || target.scene != scene.scene_identity ||
        target.generation != scene.scene_generation) return false;
    auto canvas = std::find_if(scene.nodes.begin(), scene.nodes.end(),
        [&](const auto& n) { return n.id == target.canvas && n.canvas.has_value(); });
    if (canvas == scene.nodes.end() || !canvas->active) return false;
    auto layout = canvas_layout(*canvas->canvas, canvas->canvas->reference_resolution);
    if (!layout.valid()) return false;
    auto parent = layout.logical_rect;
    auto clip = parent;
    if (target.parent != target.canvas) {
        const auto found = std::find_if(entries.begin(), entries.end(), [&](const auto& e) {
            return e.game_object_id == target.parent && e.canvas_id == target.canvas; });
        if (found == entries.end()) return false; // deleted, inactive, or reparented
        parent = found->screen_rect; clip = found->clip_rect;
    }
    const UiVec2 low{std::max(clip.min.x, visible_canvas.min.x), std::max(clip.min.y, visible_canvas.min.y)};
    const UiVec2 high{std::min(clip.min.x + clip.size.x, visible_canvas.min.x + visible_canvas.size.x),
        std::min(clip.min.y + clip.size.y, visible_canvas.min.y + visible_canvas.size.y)};
    if (high.x <= low.x || high.y <= low.y) return false;
    rect.anchored_position = {};
    const auto initial = calculate_rect_layout(rect, parent);
    if (!initial.valid()) return false;
    // Place the resolved rectangle's center at the click/visible center using the shared formula.
    rect.anchored_position = {std::clamp(target.point.x, low.x, high.x) - initial.logical_rect.min.x - initial.logical_rect.size.x * .5f,
        std::clamp(target.point.y, low.y, high.y) - initial.logical_rect.min.y - initial.logical_rect.size.y * .5f};
    return calculate_rect_layout(rect, parent).valid();
}
// Read-only presentation of Runtime layout. The only editor transform is the
// uniform fit of the completed pixel coordinates into the workspace.
struct UIEditorPreviewItem {
    bool text = false;
    std::size_t index = 0;
    std::int32_t sort = 0;
    std::uint64_t paint = 0;
    std::int32_t control = 0;
};
struct UIEditorGlyphSpan { int x, y, width; std::uint8_t coverage; };
inline runtime::ui::UiColor ui_editor_texture_placeholder(bool missing_or_failed, float alpha) {
    return missing_or_failed ? runtime::ui::UiColor{1, 0, .75f, alpha}
                             : runtime::ui::UiColor{.32f, .32f, .32f, alpha};
}
class UIEditorPreview {
public:
    void update(const runtime::ui::UiLayoutSceneSnapshot& scene,
        const GameObjectId& canvas, runtime::ui::UiVec2 reference_resolution,
        std::span<const runtime::ui::UiSolidRectVisual> images,
        std::span<const runtime::ui::UiTextVisual> texts,
        runtime::ui::RuntimeGlyphAtlas* atlas,
        const std::function<std::uint32_t(const std::string&)>& font_index = {});
    void clear();
    // Authoring picking: full clipped visual Rect, not gameplay RaycastTarget
    // or Button event bubbling. Text children retain their own stable identity.
    GameObjectId hit_test(runtime::ui::UiVec2 canvas_pixel,
        const std::string& project, const std::string& scene, std::uint64_t generation) const;
    // Front-to-back, unique IDs from this Canvas's current preview snapshot.
    // Same coordinate space and eligibility as hit_test; never appends ancestors.
    // The returned values own no Scene pointers. Do not retain them as authority:
    // update/clear after source changes and revalidate live IDs/Scope before use.
    // Workspace mouse -> viewport.to_canvas -> subtract Canvas placement; do not
    // apply DPI or Canvas scaling again here.
    std::vector<GameObjectId> hit_test_candidates(runtime::ui::UiVec2 canvas_pixel,
        const std::string& project, const std::string& scene, std::uint64_t generation) const;
    const std::vector<UIEditorGlyphSpan>& glyph_spans(
        const runtime::ui::FontGlyphHandle& glyph, runtime::ui::RuntimeGlyphAtlas& atlas);
    runtime::ui::UIRuntimeLayoutSystem layout;
    std::vector<runtime::ui::UIDrawCommand> images;
    std::vector<runtime::ui::UiTextGlyphDraw> texts;
    std::vector<UIEditorPreviewItem> items;
private:
    std::vector<runtime::ui::UIDrawCommand> pick_items_;
    std::string project_, scene_;
    std::uint64_t generation_ = 0;
    runtime::ui::UITextDrawCache text_cache_;
    using GlyphKey = std::tuple<std::uint32_t, std::uint64_t, std::uint32_t, std::uint32_t>;
    std::map<GlyphKey, std::vector<UIEditorGlyphSpan>> spans_;
    std::map<std::uint32_t, runtime::ui::FontAtlasPageUpdate> pages_;
};
}
