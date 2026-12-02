#pragma once
#include "CoordinateQuery.h"

namespace sentwin::math {
// Host image bounds use host units (e.g. client logical pixels). Output extent
// is the already-created RT extent. This is the only host -> output scale.
struct ViewportPresentation {
    ScreenViewportRect host_image;
    glm::vec2 output_extent;
    bool ready = false;
};
QueryResult<ScreenPoint> host_to_screen(const ViewportPresentation&, glm::vec2 host);
QueryResult<glm::vec2> screen_to_host(const ViewportPresentation&, ScreenPoint);
QueryResult<Ray> host_ray(const CameraProjectionView&, const ViewportPresentation&, glm::vec2 host);
}
