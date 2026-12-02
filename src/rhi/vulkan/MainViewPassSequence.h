#pragma once

#include <optional>

namespace sentwin::rhi::vulkan {

struct MainViewPassOptions {
    bool required = false;
    bool has_camera = false;
    bool grid = false;
    bool selection = false;
    bool overlay = false;
};

enum class MainViewOutput { Skipped, Cleared, WithCamera };

// One synchronous recording of one view. Targets borrow one current
// generation (HDR color+depth and its corresponding display). Geometry is
// prepared once and never retained. The model operation may split the open
// HDR pass for compute and must return with the same attachments open.
// end_hdr hands off completed HDR color/depth. Display records the one
// scene-to-display transform; all subsequent layers operate on SDR color.
// Render passes and their existing dependencies remain the layout authority.
template<class Targets, class Operations>
MainViewOutput record_main_view_passes(const MainViewPassOptions& options,
    const Targets& targets, Operations&& ops) {
    if (!options.required) return MainViewOutput::Skipped;

    std::optional<decltype(ops.prepare_geometry())> geometry;
    if (options.has_camera) geometry.emplace(ops.prepare_geometry());
    // Prepare can establish layouts without producing a sampleable pyramid.
    const bool hiz_built = geometry && geometry->try_hiz && ops.build_hiz();

    ops.begin_hdr(targets.hdr, options.has_camera);
    if (geometry) {
        ops.background(*geometry);
        ops.models(targets.hdr, *geometry, hiz_built);
    }
    ops.end_hdr();
    if (geometry) ops.publish_depth();
    else ops.invalidate_depth(); // This clear replaced depth without a camera.

    ops.display(targets.display_pass, targets.display);
    if (geometry) {
        if (options.grid) ops.grid(targets.display);
        ops.world_ui(targets.display, *geometry);
        ops.finish_visibility();
        if (options.selection) ops.selection(targets.display, *geometry);
    }
    if (options.overlay) ops.overlay(targets.display);
    return geometry ? MainViewOutput::WithCamera : MainViewOutput::Cleared;
}

// Concrete operation set for this sequence; callbacks are stack borrows, not
// registered render nodes, type-erased callbacks or stored services.
template<class Prepare, class Build, class Begin, class Background, class Models,
    class End, class Publish, class Invalidate, class Display, class Grid,
    class WorldUi, class Finish, class Selection, class Overlay>
struct MainViewPassOperations {
    Prepare prepare_geometry;
    Build build_hiz;
    Begin begin_hdr;
    Background background;
    Models models;
    End end_hdr;
    Publish publish_depth;
    Invalidate invalidate_depth;
    Display display;
    Grid grid;
    WorldUi world_ui;
    Finish finish_visibility;
    Selection selection;
    Overlay overlay;
};

} // namespace sentwin::rhi::vulkan
