#include "UITextLayout.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace sentwin::runtime::ui {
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
    const std::function<std::uint32_t(const std::string&)>& font_index,
    std::vector<UiTextEditGeometry>* edit_geometry) {
    std::unordered_map<GameObjectId, const UiTextVisual*> by_id;
    by_id.reserve(visuals.size());
    for (const auto& visual : visuals) by_id.emplace(visual.game_object_id, &visual);
    std::vector<UiTextGlyphDraw> output;
    for (const auto& source_entry : layout) {
        auto entry = source_entry;
        const auto found = by_id.find(entry.game_object_id);
        if (found == by_id.end()) continue;
        const auto& visual = *found->second;
        const auto& data = visual.data;
        const auto text=visual.sensitive_text ? visual.sensitive_text->render_utf8() : std::string_view(data.utf8_text);
        if (visual.password_control) {
            const auto toggle=password_toggle_rect(entry.screen_rect);
            UiLayoutEntry button=source_entry; button.screen_rect=toggle;
            UiTextVisual label; label.game_object_id=entry.game_object_id; label.data=data;
            label.data.utf8_text=visual.password_revealed ? "Hide" : "Show";
            label.data.font_size=std::min(14.0f,data.font_size);
            label.data.horizontal_align=UiTextHorizontalAlign::Center;
            label.data.vertical_align=UiTextVerticalAlign::Middle;
            label.data.wrap=false; label.control_order=4;
            auto glyphs=build_ui_text_glyphs(std::span<const UiLayoutEntry>(&button,1),std::span<const UiTextVisual>(&label,1),atlas,font_index);
            output.insert(output.end(),glyphs.begin(),glyphs.end());
            entry.screen_rect.size.x=std::max(0.0f,entry.screen_rect.size.x-toggle.size.x);
        }
        if (visual.padding > 0 || visual.password_control) {
            const float padding = visual.padding * entry.canvas_scale;
            const float inset = std::min(padding, entry.screen_rect.size.x * 0.5f);
            const float inset_y = std::min(padding, entry.screen_rect.size.y * 0.5f);
            entry.screen_rect.min.x += inset;
            entry.screen_rect.size.x = std::max(0.0f, entry.screen_rect.size.x - 2 * inset);
            entry.screen_rect.min.y += inset_y;
            entry.screen_rect.size.y = std::max(0.0f, entry.screen_rect.size.y - 2 * inset_y);
            const auto content = ui_corners(entry.screen_rect, entry.transform);
            if (entry.clip_polygon.empty()) {
                const auto parent = ui_corners(entry.clip_rect);
                entry.clip_polygon = ui_clip_polygon(content, parent);
            } else entry.clip_polygon = ui_clip_polygon(content, entry.clip_polygon);
            entry.clip_rect = ui_polygon_bounds(entry.clip_polygon);
        }
        if (!data.enabled || (data.color.a <= 0 && !visual.input_component_identity) || entry.screen_rect.size.x <= 0 ||
            entry.screen_rect.size.y <= 0 || entry.clip_rect.size.x <= 0 ||
            entry.clip_rect.size.y <= 0 || (text.empty() && !visual.caret_codepoints && !visual.input_component_identity)) continue;
        const auto font_px = static_cast<std::uint32_t>(std::clamp(
            std::lround(std::clamp(data.font_size * entry.canvas_scale, 1.0f, 256.0f)), 1l, 256l));
        const auto font = font_index ? font_index(data.font_ref.uuid) : 0u;
        const float line_height = static_cast<float>(font_px) * 1.2f;
        std::vector<Line> lines(1);
        char32_t previous = 0;
        std::size_t source_index = 0;
        float caret_x = 0.0f;
        std::vector<float> caret_stops{0.0f};
        for (const char32_t cp : decode_font_utf8(text)) {
            if (cp == U'\r') continue;
            if (cp == U'\n') { lines.emplace_back(); previous = 0; continue; }
            const auto handle = atlas.request(cp, font_px, font);
            if (!atlas.valid(handle)) { ++source_index; caret_stops.push_back(lines.back().width); continue; }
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
            ++source_index;
            caret_stops.push_back(current.width);
            if (visual.caret_codepoints && source_index <= *visual.caret_codepoints) caret_x = current.width;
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
        const float maximum_scroll = std::max(0.0f, lines.front().width - entry.screen_rect.size.x + 2.0f);
        float scroll_x = std::clamp(visual.scroll_x, 0.0f, maximum_scroll);
        if (visual.caret_codepoints) {
            if (caret_x - scroll_x > entry.screen_rect.size.x - 2.0f)
                scroll_x = std::max(0.0f, caret_x - entry.screen_rect.size.x + 2.0f);
            if (caret_x - scroll_x < 0) scroll_x = std::max(0.0f, caret_x);
        }
        if (edit_geometry && visual.input_component_identity) {
            edit_geometry->push_back({entry.game_object_id, visual.input_component_identity, visual.text_revision,
                source_entry.screen_rect, source_entry.clip_rect, source_entry.transform, entry.screen_rect,
                visual.placeholder ? std::vector<float>{0} : caret_stops, scroll_x,
                {{entry.screen_rect.min.x+caret_x-scroll_x,top},{1,std::min(line_height,entry.screen_rect.size.y)}}});
            edit_geometry->back().canvas_id=source_entry.canvas_id;
            edit_geometry->back().render_mode=source_entry.render_mode;
        }
        for (std::size_t row = 0; row < lines.size(); ++row) {
            const auto& line = lines[row];
            float left = entry.screen_rect.min.x;
            left -= scroll_x;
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
        if (visual.caret_codepoints && visual.anchor_codepoints &&
            *visual.caret_codepoints != *visual.anchor_codepoints && !visual.placeholder) {
            const auto a = std::min(*visual.caret_codepoints, caret_stops.size()-1);
            const auto b = std::min(*visual.anchor_codepoints, caret_stops.size()-1);
            const float left = std::min(caret_stops[a], caret_stops[b]);
            const float right = std::max(caret_stops[a], caret_stops[b]);
            UiTextGlyphDraw selection;
            selection.game_object_id=entry.game_object_id; selection.canvas_id=entry.canvas_id;
            selection.screen_rect={{entry.screen_rect.min.x+left-scroll_x,top},{right-left,line_height}};
            selection.clip_rect=entry.clip_rect; selection.clip_polygon=entry.clip_polygon; selection.transform=entry.transform;
            selection.color={0.2f,0.45f,0.9f,0.45f}; selection.solid=true;
            selection.canvas_sort_order=entry.canvas_sort_order; selection.paint_order=entry.paint_order;
            selection.control_order=visual.control_order-1;
            output.push_back(std::move(selection));
        }
        if (visual.composition_range) {
            const auto [first,last]=*visual.composition_range;
            const float left=caret_stops[std::min(first,caret_stops.size()-1)];
            const float right=caret_stops[std::min(last,caret_stops.size()-1)];
            UiTextGlyphDraw underline;
            underline.game_object_id=entry.game_object_id; underline.canvas_id=entry.canvas_id;
            underline.screen_rect={{entry.screen_rect.min.x+left-scroll_x,top+line_height-1},{std::max(1.0f,right-left),1}};
            underline.clip_rect=entry.clip_rect; underline.clip_polygon=entry.clip_polygon; underline.transform=entry.transform;
            underline.color=data.color; underline.solid=true;
            underline.canvas_sort_order=entry.canvas_sort_order; underline.paint_order=entry.paint_order;
            underline.control_order=visual.control_order+1;
            output.push_back(std::move(underline));
        }
        if (visual.caret_codepoints) {
            UiTextGlyphDraw caret;
            caret.game_object_id = entry.game_object_id;
            caret.canvas_id = entry.canvas_id;
            caret.screen_rect = {{entry.screen_rect.min.x + caret_x - scroll_x, top},
                {1.0f, std::min(line_height, entry.screen_rect.size.y)}};
            caret.clip_rect = entry.clip_rect;
            caret.color = data.color;
            caret.color.a = 1.0f;
            caret.canvas_sort_order = entry.canvas_sort_order;
            caret.paint_order = entry.paint_order;
            caret.control_order = visual.control_order + 1;
            caret.transform = entry.transform;
            caret.clip_polygon = entry.clip_polygon;
            caret.solid = true;
            output.push_back(std::move(caret));
        }
    }
    return output;
}

std::vector<UiTextGlyphDraw> UITextDrawCache::update(
    std::span<const UiLayoutEntry> layout, std::span<const UiTextVisual> visuals,
    RuntimeGlyphAtlas& atlas,
    const std::function<std::uint32_t(const std::string&)>& font_index,
    std::vector<UiTextEditGeometry>* edit_geometry) {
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
            !visual.sensitive_text &&
            previous->second.data == visual.data &&
            previous->second.padding == visual.padding &&
            previous->second.caret_codepoints == visual.caret_codepoints &&
            previous->second.anchor_codepoints == visual.anchor_codepoints &&
            previous->second.scroll_x == visual.scroll_x &&
            previous->second.placeholder == visual.placeholder &&
            previous->second.composition_range == visual.composition_range &&
            previous->second.password_control == visual.password_control &&
            previous->second.password_revealed == visual.password_revealed &&
            previous->second.geometry.has_value() == (visual.input_component_identity != 0) &&
            previous->second.layout_generation == entry.layout_generation;
        if (reuse) for (const auto& glyph : previous->second.glyphs)
            if (!glyph.solid && !atlas.valid(glyph.glyph)) { reuse = false; break; }
        Entry cached;
        cached.data = visual.data;
        cached.padding = visual.padding;
        cached.caret_codepoints = visual.caret_codepoints;
        cached.anchor_codepoints = visual.anchor_codepoints;
        cached.scroll_x = visual.scroll_x;
        cached.placeholder = visual.placeholder;
        cached.composition_range = visual.composition_range;
        cached.password_control=visual.password_control;
        cached.password_revealed=visual.password_revealed;
        cached.layout_generation = entry.layout_generation;
        if (reuse) { cached.glyphs = std::move(previous->second.glyphs); cached.geometry = std::move(previous->second.geometry); }
        else {
            std::vector<UiTextEditGeometry> measured;
            cached.glyphs = build_ui_text_glyphs(
                std::span<const UiLayoutEntry>(&entry, 1),
                std::span<const UiTextVisual>(&visual, 1), atlas, font_index, &measured);
            if (!measured.empty()) cached.geometry = std::move(measured.front());
            ++rebuild_count_;
        }
        if (edit_geometry && cached.geometry) {
            cached.geometry->component_identity=visual.input_component_identity;
            cached.geometry->text_revision=visual.text_revision;
            edit_geometry->push_back(*cached.geometry);
        }
        for (auto& glyph : cached.glyphs) {
            glyph.canvas_sort_order = entry.canvas_sort_order;
            glyph.paint_order = entry.paint_order;
            output.push_back(glyph);
        }
        // Revealed passwords are drawn synchronously; never retain their source
        // payload or per-field glyph sequence in the general text cache.
        if (!visual.sensitive_text) next.emplace(entry.game_object_id, std::move(cached));
    }
    entries_ = std::move(next);
    return output;
}

} // namespace sentwin::runtime::ui
