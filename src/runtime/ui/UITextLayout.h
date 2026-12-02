#pragma once

#include "RuntimeFont.h"
#include "UIRuntimeLayoutSystem.h"
#include "UITextEditGeometry.h"

#include <span>
#include <functional>
#include <vector>
#include <unordered_map>
#include <optional>

namespace sentwin::runtime::ui {

struct UiTextVisual {
    GameObjectId game_object_id;
    UiTextData data;
    std::int32_t control_order = 1;
    float padding = 0.0f;
    std::optional<std::size_t> caret_codepoints;
    std::optional<std::size_t> anchor_codepoints;
    float scroll_x = 0;
    std::uint64_t input_component_identity = 0;
    std::uint64_t text_revision = 0;
    bool placeholder = false;
    std::optional<std::pair<std::size_t,std::size_t>> composition_range;
    bool password_control=false, password_revealed=false;
    std::shared_ptr<const SensitiveTextDisplay> sensitive_text;
};

struct UiTextGlyphDraw {
    GameObjectId game_object_id;
    GameObjectId canvas_id;
    UiCalculatedRect screen_rect;
    UiCalculatedRect clip_rect;
    UiColor color;
    FontGlyphHandle glyph;
    std::int32_t canvas_sort_order = 0;
    std::uint64_t paint_order = 0;
    std::int32_t control_order = 1;
    UiTransform2D transform{};
    std::vector<UiVec2> clip_polygon;
    bool solid = false; // Caret decoration, uses the existing solid UI pipeline.
};

// One codepoint at a time; explicit newlines and simple advance-based wrapping.
// No shaping, bidi, rich text or input editing in the MVP.
std::vector<UiTextGlyphDraw> build_ui_text_glyphs(
    std::span<const UiLayoutEntry> layout,
    std::span<const UiTextVisual> visuals,
    RuntimeGlyphAtlas& atlas,
    const std::function<std::uint32_t(const std::string&)>& font_index = {},
    std::vector<UiTextEditGeometry>* edit_geometry = nullptr);

class UITextDrawCache {
public:
    std::vector<UiTextGlyphDraw> update(std::span<const UiLayoutEntry> layout,
        std::span<const UiTextVisual> visuals, RuntimeGlyphAtlas& atlas,
        const std::function<std::uint32_t(const std::string&)>& font_index = {},
        std::vector<UiTextEditGeometry>* edit_geometry = nullptr);
    void clear() { entries_.clear(); }
    std::size_t rebuild_count() const { return rebuild_count_; }
private:
    struct Entry {
        UiTextData data;
        float padding = 0;
        std::optional<std::size_t> caret_codepoints;
        std::optional<std::size_t> anchor_codepoints;
        float scroll_x = 0;
        std::optional<UiTextEditGeometry> geometry;
        bool placeholder = false;
        std::optional<std::pair<std::size_t,std::size_t>> composition_range;
        bool password_control=false, password_revealed=false;
        std::uint64_t layout_generation = 0;
        std::vector<UiTextGlyphDraw> glyphs;
    };
    std::unordered_map<GameObjectId, Entry> entries_;
    std::size_t rebuild_count_ = 0;
};

} // namespace sentwin::runtime::ui
