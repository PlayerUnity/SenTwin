#pragma once

#include "RuntimeFont.h"
#include "UIRuntimeLayoutSystem.h"

#include <span>
#include <functional>
#include <vector>
#include <unordered_map>

namespace nexus::runtime::ui {

struct UiTextVisual {
    GameObjectId game_object_id;
    UiTextData data;
    std::int32_t control_order = 1;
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
};

// One codepoint at a time; explicit newlines and simple advance-based wrapping.
// No shaping, bidi, rich text or input editing in the MVP.
std::vector<UiTextGlyphDraw> build_ui_text_glyphs(
    std::span<const UiLayoutEntry> layout,
    std::span<const UiTextVisual> visuals,
    RuntimeGlyphAtlas& atlas,
    const std::function<std::uint32_t(const std::string&)>& font_index = {});

class UITextDrawCache {
public:
    std::vector<UiTextGlyphDraw> update(std::span<const UiLayoutEntry> layout,
        std::span<const UiTextVisual> visuals, RuntimeGlyphAtlas& atlas,
        const std::function<std::uint32_t(const std::string&)>& font_index = {});
    void clear() { entries_.clear(); }
    std::size_t rebuild_count() const { return rebuild_count_; }
private:
    struct Entry {
        UiTextData data;
        std::uint64_t layout_generation = 0;
        std::vector<UiTextGlyphDraw> glyphs;
    };
    std::unordered_map<GameObjectId, Entry> entries_;
    std::size_t rebuild_count_ = 0;
};

} // namespace nexus::runtime::ui
