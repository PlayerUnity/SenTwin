#pragma once
#include "../math/ViewportInteraction.h"
namespace sentwin::editor {
// Immediate overlay only, no input capture, Scene mutation or retained frame.
void draw_coordinate_query_diagnostics(const char* view_name, const math::CameraProjectionView&,
    const math::ViewportPresentation&);
}
