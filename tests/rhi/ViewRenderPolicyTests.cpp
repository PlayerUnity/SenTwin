#include "../../src/rhi/vulkan/ViewRenderPolicy.h"
#include "../../src/rhi/vulkan/MainViewPassSequence.h"
#include "../../src/rhi/vulkan/ResizeDebounce.h"
#include "../../src/rhi/vulkan/DescriptorSetRetirementQueue.h"
#include "../../src/editor/ViewportImageLayout.h"

#include <iostream>
#include <string_view>
#include <vector>

namespace {

bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

bool main_view_sequence() {
    using namespace sentwin::rhi::vulkan;
    using Steps = std::vector<std::string_view>;
    struct Targets { int hdr, display, display_pass; };
    struct Geometry { bool try_hiz; int identity; };
    bool passed = true;
    auto check = [&](MainViewPassOptions options, const Targets& targets, bool try_hiz, bool build,
        bool split, MainViewOutput expected, Steps expected_steps) {
        Steps steps;
        bool hdr_open=false, hdr_ready=false, display_ready=false;
        const auto check_hdr = [&](const int& a) { passed &= require(&a==&targets.hdr,"Wrong HDR attachment"); };
        const auto check_display = [&](const int& a) {
            passed &= require(&a==&targets.display && hdr_ready && !hdr_open,"Wrong or premature Display consumer");
        };
        const auto ops = MainViewPassOperations{
            [&]{steps.push_back("prepare");return Geometry{try_hiz,targets.hdr};},
            [&]{steps.push_back("hi-z");return build;},
            [&](const int& a,bool camera){check_hdr(a);hdr_open=true;steps.push_back(camera?"hdr-clear":"clear-only");},
            [&](const Geometry& g){passed &= require(hdr_open && g.identity==targets.hdr,"Background had no current geometry");steps.push_back("background");},
            [&](const int& a,const Geometry&,bool hiz){
                check_hdr(a);
                passed &= require(hdr_open && hiz==(try_hiz&&build),"Models used unbuilt Hi-Z");
                if(split)steps.insert(steps.end(),{"model-close","model-compute","model-load"});
                steps.push_back("models");
            },
            [&]{passed &= require(hdr_open,"HDR not open");hdr_open=false;hdr_ready=true;steps.push_back("hdr-end");},
            [&]{steps.push_back("depth-publish");},
            [&]{steps.push_back("depth-invalidate");},
            [&](const int& source, const int& a){
                check_display(a);
                passed &= require(&source==&targets.display_pass,"Display source from the wrong view");
                display_ready=true;steps.push_back("display");
            },
            [&](const int& a){check_display(a);passed &= require(display_ready,"Grid before Display");steps.push_back("grid");},
            [&](const int& a,const Geometry&){check_display(a);passed &= require(display_ready,"World UI before Display");steps.push_back("world-ui");},
            [&]{steps.push_back("visibility-finish");},
            [&](const int& a,const Geometry&){check_display(a);passed &= require(display_ready,"Selection before Display");steps.push_back("selection");},
            [&](const int& a){check_display(a);passed &= require(display_ready,"Overlay before Display");steps.push_back("overlay");},
        };
        const auto result=record_main_view_passes(options,targets,ops);
        passed &= require(result==expected && steps==expected_steps,"Unexpected main view pass order");
    };
    const Targets game{1,2,3}, scene{4,5,6};
    check({false,true,true,true,true},game,true,true,true,MainViewOutput::Skipped,{});
    check({true,false,true,true,true},game,true,true,true,MainViewOutput::Cleared,
        {"clear-only","hdr-end","depth-invalidate","display","overlay"});
    check({true,true,false,false,true},game,false,false,false,MainViewOutput::WithCamera,
        {"prepare","hdr-clear","background","models","hdr-end","depth-publish","display","world-ui","visibility-finish","overlay"});
    check({true,true,true,true,false},scene,true,true,true,MainViewOutput::WithCamera,
        {"prepare","hi-z","hdr-clear","background","model-close","model-compute","model-load","models",
            "hdr-end","depth-publish","display","grid","world-ui","visibility-finish","selection"});
    check({true,true,false,true,false},scene,true,false,false,MainViewOutput::WithCamera,
        {"prepare","hi-z","hdr-clear","background","models","hdr-end","depth-publish","display","world-ui","visibility-finish","selection"});
    return passed;
}

} // namespace

int main() {
using namespace sentwin::rhi::vulkan;
    bool passed = main_view_sequence();
    ResizeDebounce interactive(0);
    DebouncedExtent applied{800, 600};
    for (uint64_t frame = 0; frame < 120; ++frame) {
        const DebouncedExtent requested{static_cast<uint32_t>(801 + frame), 600};
        const auto ready = interactive.update(requested, applied, frame * 16);
        passed &= require(ready && *ready == requested && !interactive.pending(),
            "Interactive resize deferred a continuously changing extent");
        if (ready) applied = *ready;
    }
    passed &= require(!interactive.update(applied, applied, 2000) &&
        !interactive.update({0, 0}, applied, 2016) &&
        !interactive.update({1, 1}, applied, 2032),
        "Interactive resize rebuilt an unchanged/hidden/zero-size view");
    const auto restored = interactive.update({640, 480}, applied, 2048);
    passed &= require(restored && restored->width == 640,
        "Restored viewport did not resize immediately");
    const auto wide = sentwin::editor::fit_viewport_image(1000, 600, 800, 600);
    const auto tall = sentwin::editor::fit_viewport_image(800, 800, 800, 600);
    const auto matching = sentwin::editor::fit_viewport_image(800, 600, 800, 600);
    passed &= require(wide.width == 800 && wide.height == 600 && wide.offset_x == 100 &&
        tall.width == 800 && tall.height == 600 && tall.offset_y == 100 &&
        matching.offset_x == 0 && matching.offset_y == 0,
        "Viewport presentation stretched the old projection or shifted matching input bounds");
    passed &= require(sentwin::editor::fit_viewport_image(0, 600, 800, 600).width == 0 &&
        sentwin::editor::fit_viewport_image(800, 600, 0, 0).width == 800,
        "Invalid viewport/texture extent was not handled safely");
    passed &= require(
        classify_view_render_mode(true, false) ==
            ViewRenderMode::SceneOnly,
        "Visible Scene with hidden Game was not SceneOnly");
    passed &= require(
        classify_view_render_mode(false, true) ==
            ViewRenderMode::GameOnly,
        "Hidden Scene with visible Game was not GameOnly");
    passed &= require(
        classify_view_render_mode(true, true) ==
            ViewRenderMode::DualView,
        "Two visible Views were not DualView");
    passed &= require(
        classify_view_render_mode(false, false) ==
            ViewRenderMode::HiddenView,
        "Two hidden or invalid Views were not HiddenView");

    ResizeDebounce resize(125);
    const DebouncedExtent current{800, 600};
    passed &= require(
        !resize.update({900, 600}, current, 0) &&
        !resize.update({920, 600}, current, 50) &&
        !resize.update({940, 600}, current, 100),
        "Continuous resize rebuilt before the target stabilized");
    passed &= require(
        !resize.update({940, 600}, current, 224),
        "Resize debounce committed before 125 ms");
    const auto stable =
        resize.update({940, 600}, current, 225);
    passed &= require(
        stable && stable->width == 940 &&
        stable->height == 600,
        "Stable resize did not commit the latest target extent");
    resize.update({1000, 700}, current, 300);
    passed &= require(
        !resize.update({0, 0}, current, 500) &&
        !resize.pending(),
        "Minimized View retained a stale resize request");

    const RenderTargetPipelineCompatibility compatible_a{
        37, 126, 1, 1};
    const RenderTargetPipelineCompatibility compatible_b{
        37, 126, 1, 1};
    RenderTargetPipelineCompatibility incompatible =
        compatible_a;
    incompatible.sample_count = 4;
    passed &= require(
        compatible_a == compatible_b &&
        !(compatible_a == incompatible),
        "Pipeline compatibility ignored a format/sample change");

    DescriptorSetRetirementQueue scene_descriptors;
    DescriptorSetRetirementQueue game_descriptors;
    scene_descriptors.retire(101, 12);
    game_descriptors.retire(202, 15);
    passed &= require(
        scene_descriptors.collect(11).empty() &&
        game_descriptors.collect(14).empty() &&
        scene_descriptors.size() == 1 &&
        game_descriptors.size() == 1,
        "Resize released a DescriptorSet before its last-use frame");
    const auto retired_scene = scene_descriptors.collect(12);
    passed &= require(
        retired_scene.size() == 1 &&
        retired_scene.front() == 101 &&
        scene_descriptors.size() == 0 &&
        game_descriptors.size() == 1,
        "Scene DescriptorSet retirement affected Game View state");
    game_descriptors.retire(303, 16);
    const auto retired_game = game_descriptors.collect(16);
    passed &= require(
        retired_game.size() == 2 &&
        retired_game[0] == 202 &&
        retired_game[1] == 303,
        "Continuous resize did not retire all completed descriptors");
    scene_descriptors.retire(404, 30);
    const auto shutdown_descriptors = scene_descriptors.drain();
    passed &= require(
        shutdown_descriptors.size() == 1 &&
        shutdown_descriptors.front() == 404 &&
        scene_descriptors.size() == 0,
        "Shutdown did not drain a pending DescriptorSet");
    return passed ? 0 : 1;
}
