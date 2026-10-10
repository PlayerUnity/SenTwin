#include "UITextLayout.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace nexus::runtime::ui {
namespace {
struct PendingGlyph { FontGlyphHandle handle; float x = 0; };
struct Line { std::vector<PendingGlyph> glyphs; float width = 0; };
UiCalculatedRect intersect(UiCalculatedRect a, UiCalculatedRect b) {
    const float x = std::max(a.min.x, b.min.x);
    const float y = std::max(a.min.y, b.min.y);
    const float right = std::min(a.min.x + a.size.x, b.min.x + b.size.x);
    const float bottom = std::min(a.min.y + a.size.y, b.min.y + b.size.y);
    return {{x, y}, {std::max(0.0f, right - x), std::max(0.0f, bottom - y)}};
}
}

std::vector<UiTextGlyphDraw> build_ui_text_glyphs(
    std::span<const UiLayoutEntry> layout,
    std::span<const UiTextVisual> visuals,
    RuntimeGlyphAtlas& atlas,
    const std::function<std::uint32_t(const std::string&)>& font_index) {
    std::unordered_map<GameObjectId, const UiTextVisual*> by_id;
    by_id.reserve(visuals.size());
    for (const auto& visual : visuals) by_id.emplace(visual.game_object_id, &visual);
    std::vector<UiTextGlyphDraw> output;
    for (const auto& entry : layout) {
        const auto found = by_id.find(entry.game_object_id);
        if (found == by_id.end()) continue;
        const auto& visual = *found->second;
        const auto& data = visual.data;
        if (!data.enabled || data.color.a <= 0 || entry.screen_rect.size.x <= 0 ||
            entry.screen_rect.size.y <= 0 || entry.clip_rect.size.x <= 0 ||
            entry.clip_rect.size.y <= 0 || data.utf8_text.empty()) continue;
        const auto font_px = static_cast<std::uint32_t>(std::clamp(
            std::lround(data.font_size), 1l, 256l));
        const auto font = font_index ? font_index(data.font_ref.uuid) : 0u;
        const float line_height = static_cast<float>(font_px) * 1.2f;
        std::vector<Line> lines(1);
        char32_t previous = 0;
        for (const char32_t cp : decode_font_utf8(data.utf8_text)) {
            if (cp == U'\r') continue;
            if (cp == U'\n') { lines.emplace_back(); previous = 0; continue; }
            const auto handle = atlas.request(cp, font_px, font);
            if (!atlas.valid(handle)) continue;
            const float kern = previous ? static_cast<float>(atlas.kerning(
                font, previous, handle.rendered_codepoint, static_cast<float>(font_px))) : 0.0f;
            auto& line = lines.back();
            float x = line.width + kern;
            if (data.wrap && !line.glyphs.empty() &&
                x + handle.metrics.advance > entry.screen_rect.size.x) {
                lines.emplace_back();
                x = 0; previous = 0;
            }
            auto& current = lines.back();
            current.glyphs.push_back({handle, x});
            current.width = x + handle.metrics.advance;
            previous = handle.rendered_codepoint;
        }
        const float content_height = line_height * static_cast<float>(lines.size());
        float top = entry.screen_rect.min.y;
        if (data.vertical_align == UiTextVerticalAlign::Middle)
            top += (entry.screen_rect.size.y - content_height) * 0.5f;
        else if (data.vertical_align == UiTextVerticalAlign::Bottom)
            top += entry.screen_rect.size.y - content_height;
        const float baseline_offset = static_cast<float>(atlas.ascent(font,
            static_cast<float>(font_px)));
        for (std::size_t row = 0; row < lines.size(); ++row) {
            const auto& line = lines[row];
            float left = entry.screen_rect.min.x;
            if (data.horizontal_align == UiTextHorizontalAlign::Center)
                left += (entry.screen_rect.size.x - line.width) * 0.5f;
            else if (data.horizontal_align == UiTextHorizontalAlign::Right)
                left += entry.screen_rect.size.x - line.width;
            for (const auto& glyph : line.glyphs) {
                if (!atlas.valid(glyph.handle) || glyph.handle.metrics.width == 0 ||
                    glyph.handle.metrics.height == 0) continue;
                UiCalculatedRect rect{{left + glyph.x + glyph.handle.metrics.x0,
                    top + static_cast<float>(row) * line_height + baseline_offset +
                    glyph.handle.metrics.y0},
                    {static_cast<float>(glyph.handle.metrics.width),
                     static_cast<float>(glyph.handle.metrics.height)}};
                const auto clip = entry.clip_rect;
                if (ui_clipped_quad(rect,entry.transform,entry.clip_polygon,clip).size()<3) continue;
                output.push_back({entry.game_object_id, entry.canvas_id, rect, clip,
                    data.color, glyph.handle, entry.canvas_sort_order,
                    entry.paint_order, visual.control_order});
                output.back().transform=entry.transform;
                output.back().clip_polygon=entry.clip_polygon;
            }
        }
    }
    return output;
}

std::vector<UiTextGlyphDraw> UITextDrawCache::update(
    std::span<const UiLayoutEntry> layout, std::span<const UiTextVisual> visuals,
    RuntimeGlyphAtlas& atlas,
    const std::function<std::uint32_t(const std::string&)>& font_index) {
    std::unordered_map<GameObjectId, const UiTextVisual*> by_id;
    by_id.reserve(visuals.size());
    for (const auto& visual : visuals) by_id.emplace(visual.game_object_id, &visual);
    std::vector<UiTextGlyphDraw> output;
    std::unordered_map<GameObjectId, Entry> next;
    next.reserve(by_id.size());
    for (const auto& entry : layout) {
        const auto found = by_id.find(entry.game_object_id);
        if (found == by_id.end()) continue;
        const auto& visual = *found->second;
        auto previous = entries_.find(entry.game_object_id);
        bool reuse = previous != entries_.end() &&
            previous->second.data == visual.data &&
            previous->second.layout_generation == entry.layout_generation;
        if (reuse) for (const auto& glyph : previous->second.glyphs)
            if (!atlas.valid(glyph.glyph)) { reuse = false; break; }
        Entry cached;
        cached.data = visual.data;
        cached.layout_generation = entry.layout_generation;
        if (reuse) cached.glyphs = std::move(previous->second.glyphs);
        else {
            cached.glyphs = build_ui_text_glyphs(
                std::span<const UiLayoutEntry>(&entry, 1),
                std::span<const UiTextVisual>(&visual, 1), atlas, font_index);
            ++rebuild_count_;
        }
        for (auto& glyph : cached.glyphs) {
            glyph.canvas_sort_order = entry.canvas_sort_order;
            glyph.paint_order = entry.paint_order;
            output.push_back(glyph);
        }
        next.emplace(entry.game_object_id, std::move(cached));
    }
    entries_ = std::move(next);
    return output;
}

} // namespace nexus::runtime::ui
