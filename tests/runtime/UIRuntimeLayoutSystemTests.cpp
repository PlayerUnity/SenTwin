#include "../../src/runtime/ui/UIRuntimeLayoutSystem.h"
#include "../../src/runtime/ui/UIDrawCommand.h"

#include <cmath>
#include <iostream>
#include <limits>

using namespace sentwin::runtime::ui;

namespace {
bool check(bool value, const char* message) {
    if (!value) std::cerr << "FAILED: " << message << '\n';
    return value;
}

const UiLayoutEntry* find(const UIRuntimeLayoutSystem& system, const char* id) {
    const auto target = GameObjectId::from_string(id);
    for (const auto& entry : system.entries())
        if (entry.game_object_id == target) return &entry;
    return nullptr;
}

UiLayoutSceneSnapshot scene_snapshot() {
    UiLayoutSceneSnapshot scene;
    scene.project_uuid = "project-A";
    scene.scene_identity = "scene-A";
    scene.scene_generation = 1;
    UiLayoutNodeSnapshot canvas;
    canvas.id = GameObjectId::from_string("canvas");
    canvas.canvas = UiCanvasData{};
    UiLayoutNodeSnapshot parent;
    parent.id = GameObjectId::from_string("parent");
    parent.parent_id = canvas.id;
    parent.rect = UiRectData{};
    parent.rect->size_delta = {400.0f, 300.0f};
    UiLayoutNodeSnapshot child;
    child.id = GameObjectId::from_string("child");
    child.parent_id = parent.id;
    child.rect = UiRectData{};
    child.rect->anchor_min = {0.0f, 0.0f};
    child.rect->anchor_max = {1.0f, 1.0f};
    child.rect->size_delta = {-20.0f, -20.0f};
    scene.nodes = {canvas, parent, child};
    return scene;
}
} // namespace

int main() {
    bool passed = true;
    {
        auto rotated=scene_snapshot(); UIRuntimeLayoutSystem system;
        for (const float angle : {0.f,90.f,37.f}) {
            rotated.nodes[1].rect->rotation_degrees=angle;
            system.update(rotated,{1920,1080});
            const auto* p=find(system,"parent"); const auto* c=find(system,"child");
            const auto center=p->transform.apply({960,540});
            passed &= check(std::abs(center.x-960)<.001f && std::abs(center.y-540)<.001f,"Rotation moved Pivot");
            const auto a=ui_corners(p->screen_rect,p->transform);
            const auto bounds=ui_polygon_bounds(a);
            if (angle==90) passed &= check(std::abs(bounds.size.x-300)<.01f && std::abs(bounds.size.y-400)<.01f,"90 degree geometry incorrect");
            passed &= check(c->transform==p->transform,"Nested Rect did not inherit rotation");
            const auto vertices=ui_clipped_quad(c->screen_rect,c->transform,c->clip_polygon,c->clip_rect);
            for (auto v:vertices) passed &= check(ui_polygon_contains(p->clip_polygon,v.pixel),"Rotated parent clipping leaks");
        }
        rotated.nodes[2].rect->rotation_degrees=-37;
        system.update(rotated,{1920,1080});
        passed &= check(std::abs(find(system,"child")->transform.x.x-1)<.001f,"Nested local rotations do not compose");
    }
    auto scene = scene_snapshot();
    UIRuntimeLayoutSystem layout;
    auto result = layout.update(scene, {1920.0f, 1080.0f});
    const auto* parent = find(layout, "parent");
    const auto* child = find(layout, "child");
    passed &= check(result.status == UiLayoutUpdateStatus::Ready &&
        result.statistics.output_count == 3 &&
        result.statistics.recalculated_nodes == 3 && parent && child &&
        parent->screen_rect.min.x == 760.0f &&
        parent->screen_rect.min.y == 390.0f &&
        child->screen_rect.size.x == 380.0f &&
        child->screen_rect.size.y == 280.0f &&
        child->clip_rect.size.x == 380.0f,
        "Canvas scaling, anchors, nested Rects, or clipping failed");
    const std::vector<UiSolidRectVisual> image_visuals{{
        GameObjectId::from_string("child"), {0.2f, 0.4f, 0.6f, 0.4f}, 0}};
    auto draws = build_ui_draw_commands(layout.entries(), image_visuals);
    passed &= check(draws.size() == 1 &&
        draws[0].game_object_id == image_visuals[0].game_object_id &&
        draws[0].color.a == 0.4f,
        "Image visual did not use the child Rect layout and alpha");

    const auto first_generation = result.layout_generation;
    result = layout.update(scene, {1920.0f, 1080.0f});
    passed &= check(result.statistics.recalculated_nodes == 0 &&
        result.statistics.reused_nodes == 3 &&
        result.layout_generation == first_generation,
        "Static UI recalculated or advanced Layout Generation");

    scene.nodes[2].rect->anchored_position.x = 12.0f;
    result = layout.update(scene, {1920.0f, 1080.0f});
    passed &= check(result.statistics.recalculated_nodes == 1 &&
        result.statistics.reused_nodes == 2 &&
        find(layout, "child")->screen_rect.min.x == 782.0f,
        "Child-only dirty update rebuilt unrelated ancestors");
    scene.nodes[1].rect->size_delta.x = 300.0f;
    result = layout.update(scene, {1920.0f, 1080.0f});
    passed &= check(result.statistics.recalculated_nodes == 2 &&
        result.statistics.reused_nodes == 1 &&
        find(layout, "child")->screen_rect.size.x == 280.0f,
        "Parent Rect change did not update exactly its affected subtree");

    UiLayoutNodeSnapshot second_canvas;
    second_canvas.id = GameObjectId::from_string("second-canvas");
    second_canvas.canvas = UiCanvasData{};
    second_canvas.canvas->sort_order = -1;
    scene.nodes.push_back(second_canvas);
    result = layout.update(scene, {1920.0f, 1080.0f});
    passed &= check(layout.entries().front().game_object_id == second_canvas.id &&
        result.statistics.recalculated_nodes == 1 &&
        result.statistics.hierarchy_changed,
        "Canvas sort order or incremental addition failed");
    scene.nodes[1].rect->anchored_position.y = 5.0f;
    result = layout.update(scene, {1920.0f, 1080.0f});
    passed &= check(result.statistics.recalculated_nodes == 2 &&
        result.statistics.reused_nodes == 2,
        "A parent Rect edit rebuilt an unrelated Canvas");
    scene.nodes[3].canvas->sort_order = 2;
    result = layout.update(scene, {1920.0f, 1080.0f});
    passed &= check(layout.entries().back().game_object_id == second_canvas.id,
        "Canvas sort property did not reorder output");

    result = layout.update(scene, {960.0f, 540.0f});
    passed &= check(result.statistics.viewport_rebuilt &&
        result.statistics.recalculated_nodes == 4 &&
        find(layout, "canvas")->screen_rect.size.x == 960.0f &&
        find(layout, "child")->screen_rect.size.x == 140.0f,
        "Game View resize did not invalidate all UI layouts");
    result = layout.update(scene, {960.0f, 540.0f}, 2.0f);
    passed &= check(result.statistics.viewport_rebuilt &&
        result.statistics.recalculated_nodes == 4,
        "DPI change did not invalidate cached layout");
    result = layout.update(scene, {0.0f, 540.0f});
    passed &= check(result.status == UiLayoutUpdateStatus::ZeroViewport &&
        layout.entries().empty(), "Zero-size Game View published stale UI Rects");
    result = layout.update(scene, {960.0f, 540.0f}, 2.0f);
    passed &= check(result.statistics.recalculated_nodes == 4,
        "Restoring the Game View did not rebuild invalidated layout");

    scene.nodes[1].rect->anchor_min.x = std::numeric_limits<float>::quiet_NaN();
    result = layout.update(scene, {960.0f, 540.0f}, 2.0f);
    passed &= check(result.status == UiLayoutUpdateStatus::Ready &&
        result.statistics.invalid_subtrees == 1 &&
        !find(layout, "parent") && !find(layout, "child") &&
        find(layout, "canvas") && find(layout, "second-canvas"),
        "Invalid Rect data affected unrelated Canvas or published stale child");
    scene.nodes[1].rect->anchor_min.x = 0.5f;
    scene.nodes[0].active = false;
    result = layout.update(scene, {960.0f, 540.0f}, 2.0f);
    passed &= check(result.statistics.output_count == 1 &&
        find(layout, "second-canvas") != nullptr,
        "Inactive Canvas did not hide its descendants");
    passed &= check(build_ui_draw_commands(layout.entries(), image_visuals).empty(),
        "Inactive Canvas still produced an Image draw command");
    scene.nodes[0].active = true;
    result = layout.update(scene, {960.0f, 540.0f}, 2.0f);
    passed &= check(result.statistics.recalculated_nodes == 3 &&
        result.statistics.reused_nodes == 1 &&
        find(layout, "child") != nullptr,
        "Re-enabled Canvas reused stale hidden Rect generations");

    scene.scene_generation = 2;
    result = layout.update(scene, {960.0f, 540.0f}, 2.0f);
    passed &= check(result.statistics.scope_rebuilt &&
        result.statistics.recalculated_nodes == 4,
        "Scene reload reused an old Scene layout cache");
    scene.nodes[0].parent_id = scene.nodes[2].id;
    result = layout.update(scene, {960.0f, 540.0f}, 2.0f);
    passed &= check(result.status == UiLayoutUpdateStatus::InvalidSnapshot &&
        layout.entries().empty(), "Cyclic hierarchy was accepted");
    scene.nodes[0].parent_id = {};
    scene.nodes[2].parent_id = GameObjectId::from_string("missing-parent");
    result = layout.update(scene, {960.0f, 540.0f}, 2.0f);
    passed &= check(result.status == UiLayoutUpdateStatus::InvalidSnapshot &&
        layout.entries().empty(), "Missing parent was accepted");

    auto order_scene = scene_snapshot();
    order_scene.nodes[2].parent_id = order_scene.nodes[0].id;
    order_scene.nodes[1].sibling_index = 1;
    order_scene.nodes[2].sibling_index = 0;
    UIRuntimeLayoutSystem ordered_layout;
    result = ordered_layout.update(order_scene, {1920.0f, 1080.0f});
    passed &= check(result.status == UiLayoutUpdateStatus::Ready &&
        ordered_layout.entries()[1].game_object_id == order_scene.nodes[2].id &&
        ordered_layout.entries()[2].game_object_id == order_scene.nodes[1].id,
        "UI sibling sorting ignored stable hierarchy order");
    order_scene.nodes[1].sibling_index = 0;
    order_scene.nodes[2].sibling_index = 1;
    result = ordered_layout.update(order_scene, {1920.0f, 1080.0f});
    passed &= check(result.statistics.hierarchy_changed &&
        result.statistics.recalculated_nodes == 0 &&
        ordered_layout.entries()[1].game_object_id == order_scene.nodes[1].id,
        "Sibling reorder unnecessarily recalculated geometry or kept stale paint order");
    return passed ? 0 : 1;
}
