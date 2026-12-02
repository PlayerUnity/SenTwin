#include "ScreenMapping.h"
#include "QueryNumeric.h"

namespace sentwin::math {
namespace {
bool valid(const ScreenViewportRect& image) {
    return detail::finite(image.min_pixels) && detail::finite(image.size_pixels) &&
        image.size_pixels.x > 0 && image.size_pixels.y > 0;
}
}

QueryResult<ViewportMapping> screen_to_viewport(const ScreenViewportRect& image, ScreenPoint screen) {
    if (!valid(image)) return QueryResult<ViewportMapping>::failed(QueryStatus::InvalidViewport);
    if (!detail::finite(screen.pixels)) return QueryResult<ViewportMapping>::failed(QueryStatus::InvalidArgument);
    const auto mapped = (glm::dvec2(screen.pixels) - glm::dvec2(image.min_pixels)) / glm::dvec2(image.size_pixels);
    const auto point = detail::float_vector(mapped);
    if (!point) return QueryResult<ViewportMapping>::failed(QueryStatus::UnrepresentableResult);
    return QueryResult<ViewportMapping>::ok({{*point}, mapped.x >= 0 && mapped.x <= 1 && mapped.y >= 0 && mapped.y <= 1});
}

QueryResult<ScreenPoint> viewport_to_screen(const ScreenViewportRect& image, ViewportPoint viewport) {
    if (!valid(image)) return QueryResult<ScreenPoint>::failed(QueryStatus::InvalidViewport);
    if (!detail::finite(viewport.value)) return QueryResult<ScreenPoint>::failed(QueryStatus::InvalidArgument);
    const auto point = detail::float_vector(glm::dvec2(image.min_pixels) +
        glm::dvec2(viewport.value) * glm::dvec2(image.size_pixels));
    if (!point) return QueryResult<ScreenPoint>::failed(QueryStatus::UnrepresentableResult);
    return QueryResult<ScreenPoint>::ok({*point});
}

} // namespace sentwin::math
