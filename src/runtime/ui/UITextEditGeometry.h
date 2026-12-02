#pragma once
#include "UIDrawCommand.h"

namespace sentwin::runtime::ui {
inline UiCalculatedRect password_toggle_rect(UiCalculatedRect field) {
    const float width=std::min(48.0f,std::max(0.0f,field.size.x/3));
    return {{field.min.x+field.size.x-width,field.min.y},{width,field.size.y}};
}
// CPU geometry of the text that was actually laid out for display, not a second
// font measurement path. No text/asset pointers or glyph/GPU handles.
struct UiTextEditGeometry {
    GameObjectId id;
    std::uint64_t component_identity = 0;
    std::uint64_t text_revision = 0;
    UiCalculatedRect source_rect;
    UiCalculatedRect source_clip;
    UiTransform2D transform;
    UiCalculatedRect content_rect;
    std::vector<float> caret_stops; // advance offsets at Unicode scalar boundaries
    float scroll_x = 0;
    UiCalculatedRect caret_rect; // Actual laid-out baseline/alignment, before transform.
    GameObjectId canvas_id;
    UiCanvasRenderMode render_mode = UiCanvasRenderMode::ScreenSpaceOverlay;
};
} // namespace sentwin::runtime::ui
