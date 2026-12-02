#pragma once
#include "../runtime/ui/UIRectLayout.h"
#include <cmath>
#include <array>
#include <span>
#include <limits>

namespace sentwin::editor {
struct UIEditorSnapSettings {
    bool grid = false, alignment = true;
    float grid_step = 8, tolerance_pixels = 6;
};
struct UIEditorAlignmentGuide { bool vertical; float position, begin, end; };
struct UIEditorSnapResult {
    runtime::ui::UiRectData data;
    std::array<UIEditorAlignmentGuide, 2> guides{};
    std::size_t guide_count = 0;
};
// Pure authoring math. Coordinates are Canvas design units; tolerance is in screen pixels.
inline UIEditorSnapResult ui_editor_snap_rect(runtime::ui::UiRectData data,
    runtime::ui::UiCalculatedRect parent, std::span<const runtime::ui::UiCalculatedRect> references,
    int handle, float pixels_per_unit, UIEditorSnapSettings settings, bool bypass = false) {
    using namespace runtime::ui;
    UIEditorSnapResult out{data};
    auto calculated = calculate_rect_layout(data, parent);
    if (bypass || !calculated.valid() || !std::isfinite(pixels_per_unit) || pixels_per_unit <= 0 ||
        handle < -1 || handle >= 8 || !std::isfinite(settings.tolerance_pixels) || settings.tolerance_pixels < 0) return out;
    constexpr std::array<UiVec2, 8> signs{{{-1,-1},{1,-1},{1,1},{-1,1},{0,-1},{0,1},{-1,0},{1,0}}};
    const auto sign = handle < 0 ? UiVec2{1,1} : signs[handle];
    const float tolerance = settings.tolerance_pixels / pixels_per_unit;
    for (int axis = 0; axis < 2; ++axis) {
        const float s = axis == 0 ? sign.x : sign.y;
        if (s == 0) continue;
        auto rect = calculate_rect_layout(out.data, parent).logical_rect;
        const float low = axis == 0 ? rect.min.x : rect.min.y;
        const float extent = axis == 0 ? rect.size.x : rect.size.y;
        const float high = low + extent;
        float correction = 0, best = std::numeric_limits<float>::infinity();
        const UiCalculatedRect* reference = nullptr;
        float guide_position = 0;
        if (settings.alignment) for (const auto& candidate : references) {
            if (!valid_viewport(candidate.size)) continue;
            const float start = axis == 0 ? candidate.min.x : candidate.min.y;
            const float size = axis == 0 ? candidate.size.x : candidate.size.y;
            for (int a = 0; a < 3; ++a) {
                // Resize only the moving edge and center; never move its fixed edge.
                if (handle >= 0 && a == (s < 0 ? 2 : 0)) continue;
                const float point = low + extent * (a * .5f);
                for (int b = 0; b < 3; ++b) {
                    const float target = start + size * (b * .5f);
                    const float delta = target - point;
                    const float movement = delta * (handle >= 0 && a == 1 ? 2.f : 1.f);
                    const float minimum = axis == 0 ? data.minimum_size.x : data.minimum_size.y;
                    if (handle >= 0 && extent + s * movement < std::max(.001f, minimum)) continue;
                    if (std::abs(delta) <= tolerance && std::abs(movement) < best) {
                        best = std::abs(movement); correction = movement;
                        reference = &candidate; guide_position = target;
                    }
                }
            }
        }
        if (!reference && settings.grid && std::isfinite(settings.grid_step) && settings.grid_step > 0) {
            const float point = handle < 0 || s < 0 ? low : high;
            correction = std::round(point / settings.grid_step) * settings.grid_step - point;
        }
        auto& position = axis == 0 ? out.data.anchored_position.x : out.data.anchored_position.y;
        if (handle < 0) position += correction;
        else {
            auto& size_delta = axis == 0 ? out.data.size_delta.x : out.data.size_delta.y;
            const float minimum = axis == 0 ? data.minimum_size.x : data.minimum_size.y;
            const float next = std::clamp(extent + s * correction, std::max(.001f, minimum), std::max(1000000.f, extent));
            const float change = next - extent;
            size_delta += change;
            position += (s < 0 ? -change : 0) + change * (axis == 0 ? data.pivot.x : data.pivot.y);
        }
        if (reference) {
            const float start = axis == 0 ? reference->min.y : reference->min.x;
            const float size = axis == 0 ? reference->size.y : reference->size.x;
            const float from = axis == 0 ? rect.min.y : rect.min.x;
            const float span = axis == 0 ? rect.size.y : rect.size.x;
            out.guides[out.guide_count++] = {axis == 0, guide_position, std::min(start, from), std::max(start + size, from + span)};
        }
    }
    if (!calculate_rect_layout(out.data, parent).valid()) return UIEditorSnapResult{data};
    return out;
}
inline bool ui_editor_nudge_allowed(bool focused, bool text_input, bool popup, bool modifiers,
    bool authoring, bool gesture) { return focused && !text_input && !popup && !modifiers && authoring && !gesture; }
inline runtime::ui::UiVec2 ui_editor_nudge_delta(bool left, bool right, bool up, bool down, bool shift) {
    const float step = shift ? 10.f : 1.f;
    return {(static_cast<int>(right) - static_cast<int>(left)) * step,
        (static_cast<int>(down) - static_cast<int>(up)) * step};
}
inline bool ui_rect_gesture_workspace_matches(runtime::ui::UiVec2 start_origin,
    runtime::ui::UiVec2 start_size, runtime::ui::UiVec2 start_resolution,
    runtime::ui::UiVec2 origin, runtime::ui::UiVec2 size, runtime::ui::UiVec2 resolution) {
    return runtime::ui::valid_viewport(size) && runtime::ui::valid_viewport(resolution) &&
        origin == start_origin && size == start_size && resolution == start_resolution;
}
// TL, TR, BR, BL, top, bottom, left, right. Editor-only geometry.
inline constexpr std::array<runtime::ui::UiVec2, 8> ui_rect_handle_points{{
    {0,0}, {1,0}, {1,1}, {0,1}, {.5f,0}, {.5f,1}, {0,.5f}, {1,.5f}}};
inline int ui_rect_resize_hit(runtime::ui::UiCalculatedRect rect,
    runtime::ui::UiVec2 mouse, float radius) {
    if (!runtime::ui::valid_viewport(rect.size) || !std::isfinite(radius) || radius <= 0) return -1;
    for (int i = 0; i < 8; ++i) {
        const auto p = ui_rect_handle_points[i];
        if (std::abs(mouse.x - rect.min.x - p.x * rect.size.x) <= radius &&
            std::abs(mouse.y - rect.min.y - p.y * rect.size.y) <= radius) return i;
    }
    // Full edges, after corner and midpoint priority.
    if (mouse.x >= rect.min.x && mouse.x <= rect.min.x + rect.size.x) {
        if (std::abs(mouse.y - rect.min.y) <= radius) return 4;
        if (std::abs(mouse.y - rect.min.y - rect.size.y) <= radius) return 5;
    }
    if (mouse.y >= rect.min.y && mouse.y <= rect.min.y + rect.size.y) {
        if (std::abs(mouse.x - rect.min.x) <= radius) return 6;
        if (std::abs(mouse.x - rect.min.x - rect.size.x) <= radius) return 7;
    }
    return -1;
}
struct UIEditorRectResize {
    using Vec = runtime::ui::UiVec2;
    runtime::ui::UiRectData before{};
    Vec initial_size{}, anchor_span{}, mouse_start{};
    float pixels_per_unit = 0;
    int handle = -1;
    bool begin(const runtime::ui::UiRectData& data, runtime::ui::UiCalculatedRect parent,
        Vec mouse, float zoom, float canvas_scale, int index) {
        const auto layout = runtime::ui::calculate_rect_layout(data, parent, canvas_scale);
        pixels_per_unit = zoom * canvas_scale;
        if (!layout.valid() || index < 0 || index >= 8 || !std::isfinite(pixels_per_unit) ||
            pixels_per_unit <= 0 || !std::isfinite(mouse.x) || !std::isfinite(mouse.y)) return false;
        before = data; initial_size = layout.logical_rect.size; mouse_start = mouse; handle = index;
        anchor_span = {parent.size.x * (data.anchor_max.x - data.anchor_min.x),
            parent.size.y * (data.anchor_max.y - data.anchor_min.y)};
        return true;
    }
    runtime::ui::UiRectData candidate(Vec mouse) const {
        auto out = before;
        if (handle < 0 || pixels_per_unit <= 0 || !std::isfinite(mouse.x) || !std::isfinite(mouse.y)) return out;
        constexpr std::array<Vec, 8> signs{{{-1,-1},{1,-1},{1,1},{-1,1},{0,-1},{0,1},{-1,0},{1,0}}};
        const auto s = signs[handle];
        const Vec delta{(mouse.x - mouse_start.x) / pixels_per_unit, (mouse.y - mouse_start.y) / pixels_per_unit};
        const auto axis = [](float sign, float movement, float initial, float minimum,
            float span, float pivot, float& size_delta, float& position) {
            if (sign == 0 || movement == 0) return;
            const float extent = std::clamp(initial + sign * movement, std::max(.001f, minimum),
                std::max({1000000.f, minimum, initial}));
            if (extent == initial) return;
            size_delta = extent - span;
            position += (sign < 0 ? initial - extent : 0) + (extent - initial) * pivot;
        };
        axis(s.x, delta.x, initial_size.x, before.minimum_size.x, anchor_span.x, before.pivot.x,
            out.size_delta.x, out.anchored_position.x);
        axis(s.y, delta.y, initial_size.y, before.minimum_size.y, anchor_span.y, before.pivot.y,
            out.size_delta.y, out.anchored_position.y);
        if (!std::isfinite(out.size_delta.x) || !std::isfinite(out.size_delta.y) ||
            !std::isfinite(out.anchored_position.x) || !std::isfinite(out.anchored_position.y)) return before;
        return out;
    }
};
// Capture the observation transform for a gesture. Parent Rect/Anchor/Pivot
// remain fixed: calculate_rect_layout is affine with derivative 1 with respect
// to AnchoredPosition. Canvas scale is the shared layout's scale, not DPI.
struct UIEditorRectDrag {
    using Vec = runtime::ui::UiVec2;
    Vec before{}, mouse_start{};
    float pixels_per_unit = 0;
    bool begin(Vec position, Vec mouse, float zoom, float canvas_scale) {
        pixels_per_unit = zoom * canvas_scale;
        before = position; mouse_start = mouse;
        return std::isfinite(pixels_per_unit) && pixels_per_unit > 0 &&
            std::isfinite(position.x) && std::isfinite(position.y) &&
            std::isfinite(mouse.x) && std::isfinite(mouse.y);
    }
    Vec candidate(Vec mouse) const {
        if (pixels_per_unit <= 0 || !std::isfinite(mouse.x) || !std::isfinite(mouse.y)) return before;
        return {before.x + (mouse.x - mouse_start.x) / pixels_per_unit,
            before.y + (mouse.y - mouse_start.y) / pixels_per_unit};
    }
};
// Editor observation only. Never serialized into Scene or sent to Runtime layout.
class UIEditorViewport {
public:
    using Vec = runtime::ui::UiVec2;
    static constexpr float min_zoom = .05f, max_zoom = 2.f;
    float zoom() const { return zoom_; }
    Vec origin() const { return origin_; }
    void reset() { *this = UIEditorViewport{}; }
    Vec to_screen(Vec point) const { return {origin_.x + point.x * zoom_, origin_.y + point.y * zoom_}; }
    Vec to_canvas(Vec point) const { return {(point.x - origin_.x) / zoom_, (point.y - origin_.y) / zoom_}; }
    bool resize_workspace(Vec area, runtime::ui::UiCalculatedRect bounds, float dpi) {
        if (!runtime::ui::valid_viewport(area) || !runtime::ui::valid_viewport(bounds.size) || !std::isfinite(dpi) || dpi <= 0) return false;
        workspace_ = true;
        world_min_ = bounds.min;
        if (!initialized_) return resize(area, bounds.size, dpi);
        // Moving a workspace Canvas changes bounds, not the observation camera.
        const auto old = area_;
        area_ = area; canvas_ = bounds.size; dpi_ = dpi;
        origin_.x += (area.x-old.x)*.5f; origin_.y += (area.y-old.y)*.5f;
        return true;
    }
    void fit_bounds(runtime::ui::UiCalculatedRect bounds) {
        if (!runtime::ui::valid_viewport(bounds.size) || !runtime::ui::valid_viewport(area_)) return;
        const float margin = 36*dpi_;
        zoom_ = std::clamp(std::min(std::max(1.f,area_.x-2*margin)/bounds.size.x,
            std::max(1.f,area_.y-2*margin)/bounds.size.y), .00001f, max_zoom);
        origin_ = {(area_.x-bounds.size.x*zoom_)*.5f-bounds.min.x*zoom_,
            (area_.y-bounds.size.y*zoom_)*.5f-bounds.min.y*zoom_};
        initialized_ = true; fit_ = false;
    }
    bool resize(Vec area, Vec canvas, float dpi) {
        if (!runtime::ui::valid_viewport(area) || !runtime::ui::valid_viewport(canvas) || !std::isfinite(dpi) || dpi <= 0) return false;
        const auto old = area_;
        const bool changed_canvas = canvas != canvas_;
        const bool changed_area = area != area_ || dpi != dpi_;
        area_ = area; canvas_ = canvas; dpi_ = dpi;
        if (!initialized_ || changed_canvas || (fit_ && changed_area)) fit();
        else if (changed_area) {
            origin_.x += (area.x - old.x) * .5f; origin_.y += (area.y - old.y) * .5f;
            keep_visible();
        }
        initialized_ = true; return true;
    }
    void fit() {
        if (!runtime::ui::valid_viewport(area_) || !runtime::ui::valid_viewport(canvas_)) return;
        const float margin = 12 * dpi_;
        zoom_ = std::clamp(std::min(std::max(1.f, area_.x - 2 * margin) / canvas_.x,
            std::max(1.f, area_.y - 2 * margin) / canvas_.y), min_zoom, max_zoom);
        center(); fit_ = true;
    }
    void actual_size() { zoom_ = 1; center(); fit_ = false; }
    void zoom_at(Vec mouse, float wheel) {
        if (!initialized_ || !std::isfinite(wheel) || !std::isfinite(mouse.x) || !std::isfinite(mouse.y)) return;
        const Vec anchor = to_canvas(mouse);
        zoom_ = std::clamp(zoom_ * std::exp(std::clamp(wheel, -100.f, 100.f) * .1f), workspace_ ? .00001f : min_zoom, max_zoom);
        origin_ = {mouse.x - anchor.x * zoom_, mouse.y - anchor.y * zoom_};
        fit_ = false;
    }
    void pan(Vec delta) {
        if (!initialized_ || !std::isfinite(delta.x) || !std::isfinite(delta.y)) return;
        origin_.x += delta.x; origin_.y += delta.y; fit_ = false; keep_visible();
    }
private:
    void center() { origin_ = {(area_.x - canvas_.x * zoom_) * .5f-world_min_.x*zoom_, (area_.y - canvas_.y * zoom_) * .5f-world_min_.y*zoom_}; }
    void keep_visible() {
        const float visible_x = std::min({24 * dpi_, area_.x * .5f, canvas_.x * zoom_});
        const float visible_y = std::min({24 * dpi_, area_.y * .5f, canvas_.y * zoom_});
        origin_.x = std::clamp(origin_.x, visible_x - (world_min_.x+canvas_.x) * zoom_, area_.x - visible_x-world_min_.x*zoom_);
        origin_.y = std::clamp(origin_.y, visible_y - (world_min_.y+canvas_.y) * zoom_, area_.y - visible_y-world_min_.y*zoom_);
    }
    Vec area_{}, canvas_{}, origin_{};
    Vec world_min_{};
    float zoom_ = 1, dpi_ = 1;
    bool initialized_ = false, fit_ = true;
    bool workspace_ = false;
};
}
