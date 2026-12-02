#include "UIEditorPreview.h"
#include <algorithm>
#include <unordered_set>

namespace sentwin::editor {
namespace {
bool pick_contains(const runtime::ui::UIDrawCommand& item, runtime::ui::UiVec2 pixel) {
    const auto& clip = item.clip_rect;
    return pixel.x >= clip.min.x && pixel.y >= clip.min.y &&
        pixel.x < clip.min.x + clip.size.x && pixel.y < clip.min.y + clip.size.y &&
        ui_polygon_contains(ui_corners(item.screen_rect, item.transform), pixel) &&
        (item.clip_polygon.empty() || ui_polygon_contains(item.clip_polygon, pixel));
}
}

void UIEditorPreview::clear() {
    layout.invalidate(); images.clear(); texts.clear(); items.clear();
    pick_items_.clear(); project_.clear(); scene_.clear(); generation_ = 0;
    text_cache_.clear(); spans_.clear(); pages_.clear();
}
void UIEditorPreview::update(const runtime::ui::UiLayoutSceneSnapshot& scene,
    const GameObjectId& canvas, runtime::ui::UiVec2 resolution,
    std::span<const runtime::ui::UiSolidRectVisual> image_visuals,
    std::span<const runtime::ui::UiTextVisual> text_visuals,
    runtime::ui::RuntimeGlyphAtlas* atlas,
    const std::function<std::uint32_t(const std::string&)>& font_index) {
    layout.update(scene, resolution, 1, runtime::ui::UiLayoutCollection::IncludeWorld);
    std::vector<runtime::ui::UiLayoutEntry> selected;
    for (const auto& entry : layout.entries())
        if (entry.canvas_id == canvas) selected.push_back(entry);
    images = runtime::ui::build_ui_draw_commands(selected, image_visuals);
    project_ = scene.project_uuid; scene_ = scene.scene_identity; generation_ = scene.scene_generation;
    // Reuse the visual builder's Active/finite/opacity/clip validation for Text
    // too. Picking remains available while font glyphs are being prepared.
    std::vector<runtime::ui::UiSolidRectVisual> pick_visuals(image_visuals.begin(), image_visuals.end());
    for (const auto& text : text_visuals)
        if (text.data.enabled && !text.data.utf8_text.empty())
            pick_visuals.push_back({text.game_object_id, text.data.color, text.control_order, {}, false, false, true});
    pick_items_ = runtime::ui::build_ui_draw_commands(selected, pick_visuals);
    std::stable_sort(pick_items_.begin(), pick_items_.end(), [](const auto& a, const auto& b) {
        return std::tie(a.canvas_sort_order, a.paint_order, a.control_order) <
            std::tie(b.canvas_sort_order, b.paint_order, b.control_order);
    });
    texts = atlas ? text_cache_.update(selected, text_visuals, *atlas, font_index)
                  : std::vector<runtime::ui::UiTextGlyphDraw>{};
    items.clear(); items.reserve(images.size() + texts.size());
    for (std::size_t i = 0; i < images.size(); ++i)
        items.push_back({false, i, images[i].canvas_sort_order, images[i].paint_order, images[i].control_order});
    for (std::size_t i = 0; i < texts.size(); ++i)
        items.push_back({true, i, texts[i].canvas_sort_order, texts[i].paint_order, texts[i].control_order});
    std::stable_sort(items.begin(), items.end(), [](const auto& a, const auto& b) {
        return std::tie(a.sort, a.paint, a.control) < std::tie(b.sort, b.paint, b.control);
    });
}
GameObjectId UIEditorPreview::hit_test(runtime::ui::UiVec2 pixel,
    const std::string& project, const std::string& scene, std::uint64_t generation) const {
    if (project.empty() || scene.empty() || !generation || project != project_ ||
        scene != scene_ || generation != generation_) return {};
    for (auto it = pick_items_.rbegin(); it != pick_items_.rend(); ++it)
        if (pick_contains(*it, pixel)) return it->game_object_id;
    return {};
}
std::vector<GameObjectId> UIEditorPreview::hit_test_candidates(runtime::ui::UiVec2 pixel,
    const std::string& project, const std::string& scene, std::uint64_t generation) const {
    std::vector<GameObjectId> candidates;
    if (project.empty() || scene.empty() || !generation || project != project_ ||
        scene != scene_ || generation != generation_) return candidates;
    std::unordered_set<GameObjectId> seen;
    // Reuse the existing stable paint order and exact hit geometry. An object
    // with several visuals occupies its frontmost matching position only.
    for (auto it = pick_items_.rbegin(); it != pick_items_.rend(); ++it)
        if (pick_contains(*it, pixel) && seen.insert(it->game_object_id).second)
            candidates.push_back(it->game_object_id);
    return candidates;
}
const std::vector<UIEditorGlyphSpan>& UIEditorPreview::glyph_spans(
    const runtime::ui::FontGlyphHandle& glyph, runtime::ui::RuntimeGlyphAtlas& atlas) {
    static const std::vector<UIEditorGlyphSpan> empty;
    if (!atlas.valid(glyph)) return empty;
    const GlyphKey key{glyph.page, glyph.page_generation, glyph.x, glyph.y};
    if (auto it = spans_.find(key); it != spans_.end()) return it->second;
    // Bounded editor-only CPU cache; it owns no GPU resources or Scene pointers.
    if (spans_.size() >= 4096) spans_.clear();
    auto& page = pages_[glyph.page];
    if (page.generation != glyph.page_generation || page.revision != atlas.page_revision(glyph.page))
        page = atlas.snapshot_page(glyph.page);
    if (glyph.x + glyph.metrics.width > page.width || glyph.y + glyph.metrics.height > page.height)
        return empty;
    auto& spans = spans_[key];
    for (int y = 0; y < glyph.metrics.height; ++y) {
        for (int x = 0; x < glyph.metrics.width;) {
            const auto coverage = page.pixels[(glyph.y + y) * page.width + glyph.x + x];
            const int start = x++;
            while (x < glyph.metrics.width &&
                page.pixels[(glyph.y + y) * page.width + glyph.x + x] == coverage) ++x;
            if (coverage) spans.push_back({start, y, x - start, coverage});
        }
    }
    return spans;
}
}
