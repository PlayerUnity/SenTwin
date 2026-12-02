#include "math/ScreenMapping.h" // No UI/window backend required.
#include "QueryTestChecks.h"
#include <limits>

void run_screen_mapping_tests() {
    using namespace sentwin::math;
    using namespace sentwin::tests;
    for (const ScreenViewportRect image : {ScreenViewportRect{{0, 0}, {1920, 960}},
        {{100, 300}, {800, 400}}, {{200, 40}, {600, 900}}, {{12.5f, 17.25f}, {0.5f, 0.25f}}}) {
        for (glm::vec2 uv : {glm::vec2(0), {1, 1}, {.625f, .25f}, {-1, 2}}) {
            const auto screen = viewport_to_screen(image, {uv});
            check(screen.success(), "nonzero origin/aspect/finite outside mapping");
            const auto restored = screen_to_viewport(image, *screen.value);
            check(restored.success(), "screen to viewport");
            close(restored.value->point.value, uv, "mapping round trip");
            check(restored.value->inside_image == (uv.x >= 0 && uv.x <= 1 && uv.y >= 0 && uv.y <= 1),
                "inside image is distinct from mathematical success");
        }
    }
    const ScreenViewportRect letterbox{{100, 300}, {800, 400}};
    const auto image = screen_to_viewport(letterbox, {{600, 400}});
    check(image.success() && image.value->inside_image, "actual fitted image");
    close(image.value->point.value, glm::vec2(.625f, .25f), "letterbox uses actual image rect");
    const auto black_bar = screen_to_viewport(letterbox, {{600, 250}});
    check(black_bar.success() && !black_bar.value->inside_image, "black bar not clamped into image");
    close(black_bar.value->point.value.y, -.125f, "outside image extrapolation");
    // Pixel units already supplied by the host; no guessed window DPI multiplier.
    const auto twice = screen_to_viewport({{200, 600}, {1600, 800}}, {{1200, 800}});
    close(twice.value->point.value, image.value->point.value, "same geometry at 200 percent pixel scale");
    for (const glm::vec2 size : {glm::vec2(0, 100), {-10, 100}, {100, 0}})
        check(screen_to_viewport({{0, 0}, size}, {{10, 10}}).status == QueryStatus::InvalidViewport,
            "invalid viewport size");
    const auto nan = std::numeric_limits<float>::quiet_NaN();
    check(!screen_to_viewport({{nan, 0}, {100, 100}}, {{0, 0}}).value, "nonfinite image origin");
    check(!screen_to_viewport({{0, 0}, {100, nan}}, {{0, 0}}).value, "nonfinite image size");
    check(!screen_to_viewport(letterbox, {{nan, 0}}).value, "nonfinite screen point");
    check(!viewport_to_screen(letterbox, {{0, nan}}).value, "nonfinite viewport point");
    const auto barely_outside = screen_to_viewport({{0, 0}, {1e30f, 1e30f}},
        {{-std::numeric_limits<float>::denorm_min(), 0}});
    check(barely_outside.success() && !barely_outside.value->inside_image,
        "float output rounding cannot turn an outside point into containment");
}
