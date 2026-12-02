#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace sentwin::runtime::ui {
enum class UiVisibilityReason : std::uint8_t {
    Inactive, DisabledGraphic, MissingRect, NoCanvas, DisabledLayout,
    InvalidLayout, Transparent, Clipped, EmptyText, FontUnavailable, Count
};
inline const char* ui_visibility_reason_name(UiVisibilityReason value) noexcept {
    constexpr const char* names[]{"Inactive", "DisabledGraphic", "MissingRect", "NoCanvas",
        "DisabledCanvasOrRect", "InvalidLayout", "Transparent", "Clipped", "EmptyText", "FontUnavailable"};
    return static_cast<std::size_t>(value) < std::size(names) ? names[static_cast<std::size_t>(value)] : "Unknown";
}
enum class UiRenderStage : std::uint8_t { GameHiddenOrInvalid, PassUnavailable, NoGraphics, LayoutRejected, Recorded };
inline const char* ui_render_stage_name(UiRenderStage value) noexcept {
    switch (value) {
    case UiRenderStage::GameHiddenOrInvalid: return "GameHiddenOrInvalid";
    case UiRenderStage::PassUnavailable: return "PassUnavailable";
    case UiRenderStage::NoGraphics: return "NoGraphics";
    case UiRenderStage::LayoutRejected: return "LayoutRejected";
    case UiRenderStage::Recorded: return "Recorded";
    } return "Unknown";
}
struct UiVisibilityDiagnostics {
    UiRenderStage stage = UiRenderStage::GameHiddenOrInvalid;
    std::uint32_t width = 0, height = 0;
    bool target_ready = false, pass_ready = false, font_ready = false;
    std::size_t canvases = 0, enabled_canvases = 0, rects = 0, valid_rects = 0;
    std::size_t images = 0, texts = 0, image_commands = 0, text_glyphs = 0, recorded_draws = 0;
    std::size_t image_draws = 0, text_draws = 0;
    std::array<std::size_t, static_cast<std::size_t>(UiVisibilityReason::Count)> rejected{};
};
// Callers use a monotonic clock. No allocations or per-frame logging when off.
class UiDiagnosticsThrottle {
public:
    bool sample(bool enabled, double seconds) noexcept {
        if (!enabled) { armed_ = false; return false; }
        if (!armed_ || seconds - last_ >= 1.0) { armed_ = true; last_ = seconds; return true; }
        return false;
    }
private:
    bool armed_ = false;
    double last_ = 0;
};
}
