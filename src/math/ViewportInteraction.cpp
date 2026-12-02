#include "ViewportInteraction.h"
#include "QueryNumeric.h"

namespace sentwin::math {
namespace {
bool valid(const ViewportPresentation& p) {
    return p.ready && detail::finite(p.output_extent) && p.output_extent.x > 0 && p.output_extent.y > 0;
}
}
QueryResult<ScreenPoint> host_to_screen(const ViewportPresentation& p, glm::vec2 host) {
    if (!valid(p)) return QueryResult<ScreenPoint>::failed(QueryStatus::InvalidViewport);
    const auto uv = screen_to_viewport(p.host_image, {host});
    if (!uv) return QueryResult<ScreenPoint>::failed(uv.status);
    if (!uv.value->inside_image) return QueryResult<ScreenPoint>::failed(QueryStatus::OutsideImage);
    return viewport_to_screen({{0, 0}, p.output_extent}, uv.value->point);
}
QueryResult<glm::vec2> screen_to_host(const ViewportPresentation& p, ScreenPoint screen) {
    if (!valid(p)) return QueryResult<glm::vec2>::failed(QueryStatus::InvalidViewport);
    const auto uv = screen_to_viewport({{0, 0}, p.output_extent}, screen);
    if (!uv) return QueryResult<glm::vec2>::failed(uv.status);
    const auto host = viewport_to_screen(p.host_image, uv.value->point);
    return host ? QueryResult<glm::vec2>::ok(host.value->pixels) : QueryResult<glm::vec2>::failed(host.status);
}
QueryResult<Ray> host_ray(const CameraProjectionView& camera, const ViewportPresentation& p, glm::vec2 host) {
    const auto screen = host_to_screen(p, host);
    if (!screen) return QueryResult<Ray>::failed(screen.status);
    return screen_ray(camera, {{0, 0}, p.output_extent}, *screen.value);
}
}
