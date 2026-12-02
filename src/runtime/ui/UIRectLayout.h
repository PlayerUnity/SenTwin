#pragma once

#include "RuntimeUiTypes.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace sentwin::runtime::ui {

struct UiCalculatedRect {
    UiVec2 min{};
    UiVec2 size{};
};

enum class UiRectLayoutStatus : std::uint8_t {
    Ready, NoCanvas, MissingRect, Inactive, ZeroViewport, InvalidData
};

struct UiRectLayoutResult {
    UiRectLayoutStatus status = UiRectLayoutStatus::MissingRect;
    UiCalculatedRect logical_rect{};
    float canvas_scale = 1.0f;
    std::uint64_t rect_generation = 0;
    std::uint64_t dependency_fingerprint = 0;
    bool valid() const noexcept { return status == UiRectLayoutStatus::Ready; }
};

inline bool valid_viewport(UiVec2 size) noexcept {
    return std::isfinite(size.x) && std::isfinite(size.y) &&
        size.x > 0.0f && size.y > 0.0f;
}
inline UiVec2 canvas_design_size(const UiCanvasData& canvas) noexcept {
    return canvas.render_mode==UiCanvasRenderMode::WorldSpace ? canvas.world_size : canvas.reference_resolution;
}

inline UiRectLayoutResult canvas_layout(
    const UiCanvasData& canvas, UiVec2 viewport) noexcept {
    if (!valid_canvas_data(canvas)) return {UiRectLayoutStatus::InvalidData};
    if (canvas.render_mode == UiCanvasRenderMode::WorldSpace) {
        if (!canvas.enabled) return {UiRectLayoutStatus::Inactive};
        return {UiRectLayoutStatus::Ready, {{0,0}, canvas.world_size}, 1};
    }
    if (!valid_viewport(viewport))
        return {UiRectLayoutStatus::ZeroViewport};
    if (!std::isfinite(canvas.reference_resolution.x) ||
        !std::isfinite(canvas.reference_resolution.y) ||
        canvas.reference_resolution.x < 1.0f ||
        canvas.reference_resolution.y < 1.0f ||
        !std::isfinite(canvas.match_width_or_height) ||
        canvas.match_width_or_height < 0.0f ||
        canvas.match_width_or_height > 1.0f ||
        (canvas.scale_mode != UiCanvasScaleMode::ConstantPixelSize &&
         canvas.scale_mode != UiCanvasScaleMode::ScaleWithScreenSize))
        return {UiRectLayoutStatus::InvalidData};
    if (!canvas.enabled) return {UiRectLayoutStatus::Inactive};
    float scale = 1.0f;
    if (canvas.scale_mode == UiCanvasScaleMode::ScaleWithScreenSize) {
        const float x = viewport.x / canvas.reference_resolution.x;
        const float y = viewport.y / canvas.reference_resolution.y;
        scale = std::exp2(std::log2(x) * (1.0f - canvas.match_width_or_height) +
                          std::log2(y) * canvas.match_width_or_height);
    }
    if (!std::isfinite(scale) || scale <= 0.0f)
        return {UiRectLayoutStatus::InvalidData};
    return {UiRectLayoutStatus::Ready,
        {{0.0f, 0.0f}, {viewport.x / scale, viewport.y / scale}}, scale};
}

// Anchor span adds to SizeDelta. A negative SizeDelta is valid, but the
// resolved width/height are clamped to MinimumSize (never mirrored).
inline UiRectLayoutResult calculate_rect_layout(
    const UiRectData& data, UiCalculatedRect parent,
    float canvas_scale = 1.0f) noexcept {
    const auto normalized = [](UiVec2 v) {
        return std::isfinite(v.x) && std::isfinite(v.y) &&
            v.x >= 0.0f && v.x <= 1.0f && v.y >= 0.0f && v.y <= 1.0f;
    };
    const auto finite = [](UiVec2 v) {
        return std::isfinite(v.x) && std::isfinite(v.y);
    };
    if (!normalized(data.anchor_min) || !normalized(data.anchor_max) ||
        !normalized(data.pivot) || !finite(data.anchored_position) ||
        !finite(data.size_delta) || !finite(data.minimum_size) || !std::isfinite(data.rotation_degrees) ||
        !finite(parent.min) || !finite(parent.size) ||
        data.anchor_min.x > data.anchor_max.x ||
        data.anchor_min.y > data.anchor_max.y ||
        data.minimum_size.x < 0.0f || data.minimum_size.y < 0.0f ||
        parent.size.x < 0.0f || parent.size.y < 0.0f ||
        !std::isfinite(canvas_scale) || canvas_scale <= 0.0f)
        return {UiRectLayoutStatus::InvalidData};
    if (!data.enabled) return {UiRectLayoutStatus::Inactive};
    const UiVec2 anchor_min{
        parent.min.x + parent.size.x * data.anchor_min.x,
        parent.min.y + parent.size.y * data.anchor_min.y};
    const UiVec2 span{
        parent.size.x * (data.anchor_max.x - data.anchor_min.x),
        parent.size.y * (data.anchor_max.y - data.anchor_min.y)};
    const UiVec2 size{
        std::max(data.minimum_size.x, span.x + data.size_delta.x),
        std::max(data.minimum_size.y, span.y + data.size_delta.y)};
    const UiVec2 min{
        anchor_min.x + span.x * data.pivot.x + data.anchored_position.x - size.x * data.pivot.x,
        anchor_min.y + span.y * data.pivot.y + data.anchored_position.y - size.y * data.pivot.y};
    if (!finite(min) || !finite(size))
        return {UiRectLayoutStatus::InvalidData};
    return {UiRectLayoutStatus::Ready, {min, size}, canvas_scale};
}

} // namespace sentwin::runtime::ui
