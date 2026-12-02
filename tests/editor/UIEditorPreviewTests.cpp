#include "editor/UIEditorPreviewFonts.h"
#include "editor/UIEditorViewport.h"
#include "editor/UIEditorOverlapMenu.h"
#include "input/InputRouter.h"
#include <iostream>
#include <thread>

using namespace sentwin::runtime::ui;
using namespace sentwin::editor;
int main() {
    bool ok = true;
    const auto check = [&](bool value, const char* message) {
        if (!value) { std::cerr << message << '\n'; ok = false; }
    };
    const auto id = [](const char* value) { return GameObjectId::from_string(value); };
    {
        UiLayoutSceneSnapshot pick_scene{"project", "pick-scene", 1};
        UiLayoutNodeSnapshot canvas; canvas.id = id("pick-canvas"); canvas.canvas = UiCanvasData{};
        canvas.canvas->reference_resolution = {320, 240};
        canvas.canvas->scale_mode = UiCanvasScaleMode::ScaleWithScreenSize;
        UiLayoutNodeSnapshot container; container.id = id("pick-container"); container.parent_id = canvas.id;
        container.rect = UiRectData{}; container.rect->size_delta = {320, 240};
        auto button = container; button.id = id("pick-button"); button.parent_id = container.id;
        button.rect->size_delta = {160, 80};
        auto label = button; label.id = id("pick-label"); label.parent_id = button.id;
        label.rect->anchor_min = {0, 0}; label.rect->anchor_max = {1, 1}; label.rect->size_delta = {};
        auto separate = button; separate.id = id("pick-separate"); separate.parent_id = container.id;
        separate.sibling_index = 1; separate.rect->size_delta = {40, 40};
        separate.rect->anchored_position = {-130, 0};
        pick_scene.nodes = {canvas, container, button, label, separate};
        std::vector<UiSolidRectVisual> visuals{{button.id, {1, 1, 1, 1}}, {separate.id, {1, 1, 1, 1}}};
        visuals[0].raycast_target = false;
        UiTextVisual label_visual; label_visual.game_object_id = label.id; label_visual.data.utf8_text = "Button";
        std::vector<UiTextVisual> labels{label_visual};
        UIEditorPreview picks;
        const auto query = [&](UiVec2 pixel) {
            const auto candidates = picks.hit_test_candidates(pixel, "project", "pick-scene", 1);
            check(picks.hit_test(pixel, "project", "pick-scene", 1) ==
                (candidates.empty() ? GameObjectId{} : candidates.front()), "Candidate front changed single-target picking");
            return candidates;
        };
        const auto update = [&] { picks.update(pick_scene, canvas.id, {320, 240}, visuals, labels, nullptr); };
        update();
        const std::vector<GameObjectId> button_hits{label.id, button.id};
        check(query({160, 120}) == button_hits, "Stretched Button Text and Button must both hit, Text first");
        UIEditorOverlapMenu menu;
        const UIEditorPickScope pick_scope{"project", "pick-scene", 1};
        const UIEditorPickView pick_view{canvas.id, {}, {320, 240}, {320, 240}};
        const auto menu_hits = query({160, 120});
        check(menu.open(pick_scope, pick_view, {160, 120}, {160, 120}, menu_hits, 0, true), "Real preview candidates did not open menu");
        const auto chosen = menu.confirm(button.id, pick_scope, &pick_view, menu_hits, 0, true);
        check(chosen && chosen->candidates == button_hits && chosen->target == button.id,
            "Menu changed actual picker candidates or added Parent/Canvas");
        check(query({30, 120}) == std::vector<GameObjectId>{separate.id}, "Non-overlapping candidate was lost or polluted");
        check(query({310, 230}).empty(), "Nonvisual Parent/Canvas was appended to candidates");
        // Several controls on one object must not consume several cycling steps.
        visuals.push_back({button.id, {1, 1, 1, 1}, 9});
        visuals.push_back(visuals.front());
        update();
        check(query({160, 120}) == button_hits, "Image/Text or duplicate visual IDs were not deduplicated");
        auto front = button; front.id = id("pick-front"); front.sibling_index = 2;
        pick_scene.nodes.push_back(front);
        visuals.insert(visuals.begin(), {front.id, {1, 1, 1, 1}, -20});
        update();
        const std::vector<GameObjectId> layered{front.id, label.id, button.id};
        check(query({160, 120}) == layered, "Sibling/subtree order must dominate per-object control order");
        std::reverse(visuals.begin(), visuals.end());
        std::reverse(pick_scene.nodes.begin(), pick_scene.nodes.end());
        update();
        const auto layout_generation = picks.layout.layout_generation();
        for (int repeat = 0; repeat < 5; ++repeat)
            check(query({160, 120}) == layered, "Candidate order depended on visual/snapshot input order");
        check(picks.layout.layout_generation() == layout_generation, "Candidate query rebuilt the layout");
        std::reverse(pick_scene.nodes.begin(), pick_scene.nodes.end());
        pick_scene.nodes.pop_back(); // front
        update(); // stale visuals deliberately remain
        check(query({160, 120}) == button_hits, "Deleted object survived in candidates through stale visuals");
        // The returned vector is value-only, so refreshing the preview cannot dangle its IDs.
        const auto old_candidates = query({160, 120});
        pick_scene.nodes.erase(pick_scene.nodes.begin() + 3); // label
        update();
        check(query({160, 120}) == std::vector<GameObjectId>{button.id} && old_candidates == button_hits,
            "Deletion left a candidate or invalidated an owned result's storage");
        pick_scene.nodes.insert(pick_scene.nodes.begin() + 3, label);
        pick_scene.nodes[3].active = false; // EditorHidden is captured through the same active flag.
        update();
        check(query({160, 120}) == std::vector<GameObjectId>{button.id}, "Hidden/inactive Text remained a candidate");
        pick_scene.nodes[3].active = true;
        pick_scene.nodes[2].rect->enabled = false;
        update();
        check(query({160, 120}).empty(), "Disabled Rect subtree remained selectable");
        pick_scene.nodes[2].rect->enabled = true;
        pick_scene.nodes[0].canvas->enabled = false;
        update();
        check(query({160, 120}).empty(), "Disabled Canvas retained candidates");
        pick_scene.nodes[0].canvas->enabled = true;
        for (auto& visual : visuals) if (visual.game_object_id == button.id) visual.color.a = 0;
        update();
        check(query({160, 120}) == std::vector<GameObjectId>{label.id},
            "Transparent Parent was appended instead of keeping only the visible Text");
        labels[0].data.enabled = false;
        update();
        check(query({160, 120}).empty(), "Disabled Text remained a candidate");
        labels[0].data.enabled = true;
        for (auto& visual : visuals) if (visual.game_object_id == button.id) visual.color.a = 1;
        update();
        check(picks.hit_test_candidates({160, 120}, "other-project", "pick-scene", 1).empty() &&
            picks.hit_test_candidates({160, 120}, "project", "other-scene", 1).empty() &&
            picks.hit_test_candidates({160, 120}, "project", "pick-scene", 2).empty() &&
            picks.hit_test_candidates({160, 120}, "", "pick-scene", 1).empty() &&
            picks.hit_test_candidates({NAN, 120}, "project", "pick-scene", 1).empty(),
            "Invalid Scope or nonfinite point produced candidates");
        // Reuse actual scaled/rotated layout and ancestor clipping, not Rect AABBs.
        pick_scene.nodes[2].rect->rotation_degrees = 37;
        pick_scene.nodes[3].rect->size_delta = {80, 80}; // extends beyond its parent, must be clipped
        picks.update(pick_scene, canvas.id, {640, 480}, visuals, labels, nullptr);
        const auto button_draw = std::find_if(picks.images.begin(), picks.images.end(),
            [&](const auto& draw) { return draw.game_object_id == button.id; });
        check(button_draw != picks.images.end(), "Scaled/rotated Button draw missing");
        if (button_draw != picks.images.end()) {
            const auto& draw = *button_draw;
            const auto center = draw.transform.apply({320, 240});
            check(query(center) == button_hits, "Scaled/rotated candidate identities differ from visuals");
            check(query(draw.transform.apply({490, 240})).empty(), "Overflowing child escaped rotated ancestor clip");
            check(query({640, 240}).empty(), "Point outside the Canvas viewport produced candidates");
            check(query({draw.clip_rect.min.x + .5f, draw.clip_rect.min.y + .5f}).empty(),
                "Rotated clip AABB was mistaken for its polygon");
            for (float dpi : {1.f, 1.5f, 2.f}) {
                UIEditorViewport viewport;
                const UiVec2 placement{800, -80}, window_origin{73, 41};
                viewport.resize_workspace({1000, 700}, {placement, {640, 480}}, dpi);
                viewport.fit_bounds({placement, {640, 480}});
                viewport.zoom_at({500, 350}, 2);
                viewport.pan({17, -9});
                const auto screen = viewport.to_screen({center.x + placement.x, center.y + placement.y});
                const UiVec2 mouse{screen.x + window_origin.x, screen.y + window_origin.y};
                const auto world = viewport.to_canvas({mouse.x - window_origin.x, mouse.y - window_origin.y});
                check(query({world.x - placement.x, world.y - placement.y}) == button_hits,
                    "Viewport/placement/DPI mapping changed the candidate set");
            }
        }
        pick_scene.scene_identity = "new-pick-scene"; ++pick_scene.scene_generation;
        picks.update(pick_scene, canvas.id, {640, 480}, visuals, labels, nullptr);
        check(query({320, 240}).empty() &&
            picks.hit_test_candidates({320, 240}, "project", "new-pick-scene", 2) == button_hits,
            "Scene switch retained previous candidate Scope");
        picks.clear();
        check(picks.hit_test_candidates({320, 240}, "project", "new-pick-scene", 2).empty(),
            "Clear retained candidate geometry");
    }
    {
        UiLayoutSceneSnapshot rotated_scene{"project", "rotation-scene", 1};
        UiLayoutNodeSnapshot canvas; canvas.id = id("rotation-canvas"); canvas.canvas = UiCanvasData{};
        canvas.canvas->reference_resolution = {256,256};
        UiLayoutNodeSnapshot element; element.id = id("rotation-element"); element.parent_id = canvas.id;
        element.rect = UiRectData{}; element.rect->size_delta = {80,40};
        rotated_scene.nodes = {canvas,element};
        std::vector<UiSolidRectVisual> visuals{{element.id,{1,0,0,1}}};
        UIEditorPreview rotated;
        for (float angle : {0.f,90.f,37.f}) {
            rotated_scene.nodes[1].rect->rotation_degrees = angle;
            rotated.update(rotated_scene,canvas.id,{256,256},visuals,{},nullptr,{});
            check(rotated.images.size()==1 &&
                rotated.hit_test({128,128},"project","rotation-scene",1)==element.id,
                "Rotated editor preview center was not selectable");
            if (angle==37.f && !rotated.images.empty()) {
                const auto bounds=rotated.images[0].clip_rect;
                check(!rotated.hit_test({bounds.min.x+.25f,bounds.min.y+.25f},"project","rotation-scene",1).valid(),
                    "Editor hit testing selected outside the rotated polygon");
            }
        }
    }
    {
        UiCalculatedRect parent{{0,0},{400,300}};
        UiRectData data; data.anchor_min = data.anchor_max = {0,0}; data.pivot = {0,0};
        data.anchored_position = {3,103}; data.size_delta = {40,40};
        std::array<UiCalculatedRect, 2> refs{{parent, {{100,100},{40,40}}}};
        UIEditorSnapSettings settings; settings.grid = false;
        auto snapped = ui_editor_snap_rect(data,parent,refs,-1,1,settings);
        check(snapped.data.anchored_position == UiVec2{0,100} && snapped.guide_count == 2,
            "Parent/sibling edge alignment failed");
        data.anchored_position = {183,133};
        snapped = ui_editor_snap_rect(data,parent,refs,-1,1,settings);
        check(snapped.data.anchored_position == UiVec2{180,130}, "Parent centers failed");
        for (float zoom : {.25f, 1.f, 2.f}) {
            data.anchored_position = {5.f/zoom,70};
            check(ui_editor_snap_rect(data,parent,std::span(refs).first(1),-1,zoom,settings).data.anchored_position.x == 0,
                "Screen tolerance differs with Zoom");
            data.anchored_position = {7.f/zoom,70};
            check(ui_editor_snap_rect(data,parent,std::span(refs).first(1),-1,zoom,settings).data.anchored_position.x == data.anchored_position.x,
                "Outside screen tolerance snapped");
        }
        settings.grid = true; settings.alignment = false;
        data.anchored_position = {13,19};
        check(ui_editor_snap_rect(data,parent,refs,-1,1,settings).data.anchored_position == UiVec2{16,16}, "Design grid snap failed");
        auto bypass = ui_editor_snap_rect(data,parent,refs,-1,1,settings,true);
        check(bypass.data.anchored_position == data.anchored_position && bypass.guide_count == 0, "Alt bypass failed");
        settings.grid = false;
        check(ui_editor_snap_rect(data,parent,refs,-1,1,settings).data.anchored_position == data.anchored_position, "Off toggles still snap");
        settings.grid = true;
        for (int handle = 0; handle < 8; ++handle) {
            data.anchored_position = {13,19}; data.size_delta = {40,40};
            const auto before = calculate_rect_layout(data,parent).logical_rect;
            const auto resized = ui_editor_snap_rect(data,parent,{},handle,1,settings);
            const auto after = calculate_rect_layout(resized.data,parent).logical_rect;
            constexpr std::array<UiVec2,8> signs{{{-1,-1},{1,-1},{1,1},{-1,1},{0,-1},{0,1},{-1,0},{1,0}}};
            const auto s = signs[handle];
            check((s.x < 0 ? after.min.x+after.size.x == before.min.x+before.size.x : after.min.x == before.min.x) &&
                (s.y < 0 ? after.min.y+after.size.y == before.min.y+before.size.y : after.min.y == before.min.y),
                "Resize snapping moved fixed opposite edge");
        }
        data.anchored_position = {40,70}; data.size_delta = {117,40};
        settings.grid = false; settings.alignment = true;
        // Parent center x=200: resizing right aligns its center while left stays at 40.
        std::array<UiCalculatedRect,1> center_ref{{{{97,0},{0.001f,300}}}};
        auto resized = ui_editor_snap_rect(data,parent,center_ref,7,1,settings);
        auto after = calculate_rect_layout(resized.data,parent).logical_rect;
        check(after.min.x == 40 && std::abs(after.min.x+after.size.x*.5f-97) < .01f && resized.guide_count > 0,
            "Resize center alignment failed");
        check(ui_editor_nudge_delta(true,false,false,true,false) == UiVec2{-1,1} &&
            ui_editor_nudge_delta(false,true,true,false,true) == UiVec2{10,-10}, "Keyboard design-unit increments failed");
        check(ui_editor_nudge_allowed(true,false,false,false,true,false) &&
            !ui_editor_nudge_allowed(true,true,false,false,true,false) &&
            !ui_editor_nudge_allowed(false,false,false,false,true,false) &&
            !ui_editor_nudge_allowed(true,false,false,true,true,false) &&
            !ui_editor_nudge_allowed(true,false,true,false,true,false), "Keyboard focus/shortcut isolation failed");
    }
    UiLayoutSceneSnapshot scene{"project", "scene", 1};
    UiLayoutNodeSnapshot canvas; canvas.id = id("canvas"); canvas.canvas = UiCanvasData{};
    canvas.canvas->reference_resolution = {800, 600};
    UiLayoutNodeSnapshot parent; parent.id = id("parent"); parent.parent_id = canvas.id;
    parent.rect = UiRectData{}; parent.rect->size_delta = {400, 200};
    UiLayoutNodeSnapshot child; child.id = id("child"); child.parent_id = parent.id;
    child.rect = UiRectData{}; child.rect->anchor_min = {0, 0}; child.rect->anchor_max = {1, 1};
    child.rect->size_delta = {40, 40}; child.sibling_index = 0;
    UiLayoutNodeSnapshot other; other.id = id("other"); other.canvas = UiCanvasData{};
    other.canvas->sort_order = -10; other.parent_id = child.id;
    scene.nodes = {canvas, parent, child, other};
    std::vector<UiSolidRectVisual> images{{parent.id, {1, 0, 0, 1}}, {child.id, {0, 1, 0, 1}}, {other.id, {0, 0, 1, 1}}};
    images[1].texture_ref.uuid = "missing-texture";
    UiTextVisual text; text.game_object_id = child.id; text.data.utf8_text = "中文 Text";
    text.data.font_ref.uuid = "missing-font";
    const std::vector<UiTextVisual> texts{text};
    auto font = RuntimeFontFace::load(std::filesystem::path(SENTWIN_TEST_FONT_ROOT) / "Inter-Regular.otf");
    auto cjk = RuntimeFontFace::load("C:/Windows/Fonts/simhei.ttf");
    check(font != nullptr, "Packaged default font missing");
    if (!font) return 1;
    RuntimeGlyphAtlas atlas(font, cjk, 512, 4);
    UIEditorPreview preview;
    preview.update(scene, canvas.id, {800, 600}, images, texts, &atlas);
    check(preview.images.size() == 2 && !preview.texts.empty(), "Image/Text previews missing");
    check(preview.images[0].screen_rect.min == UiVec2{200, 200}, "Reference resolution not used");
    check(preview.images[1].screen_rect.min == UiVec2{180, 180} &&
        preview.images[1].screen_rect.size == UiVec2{440, 240} &&
        preview.images[1].clip_rect.min == UiVec2{200, 200} &&
        preview.images[1].clip_rect.size == UiVec2{400, 200}, "Nested Anchor/Pivot/clipping mismatch");
    check(preview.images[1].texture_ref.uuid == "missing-texture", "Missing UUID was discarded");
    check(ui_editor_texture_placeholder(true, .4f) == UiColor{1, 0, .75f, .4f} &&
        ui_editor_texture_placeholder(false, .4f) == UiColor{.32f, .32f, .32f, .4f}, "Missing/loading texture fallback differs from Runtime");
    UIRuntimeLayoutSystem runtime;
    runtime.update(scene, {800, 600});
    {
        auto target = ui_editor_creation_target(scene, canvas.id, parent.id, {350, 250}, runtime.entries());
        check(target && target->parent == parent.id, "Selected UI parent not used for creation");
        UiRectData created;
        check(target && ui_editor_place_created_rect(created, *target, scene, runtime.entries(), {{0, 0}, {800, 600}}),
            "Visible nested UI creation placement rejected");
        auto resolved = calculate_rect_layout(created, {{200, 200}, {400, 200}});
        check(resolved.valid() && resolved.logical_rect.min.x + resolved.logical_rect.size.x * .5f == 350 &&
            resolved.logical_rect.min.y + resolved.logical_rect.size.y * .5f == 250, "Creation uses incorrect parent coordinates");
        auto root = ui_editor_creation_target(scene, canvas.id, other.id, {400, 300}, runtime.entries());
        check(root && root->parent == canvas.id, "Foreign Canvas selection leaked into creation parent");
        auto expired = scene; ++expired.scene_generation;
        check(!ui_editor_place_created_rect(created, *target, expired, runtime.entries(), {{0, 0}, {800, 600}}),
            "Old Scene creation target accepted");
        check(!ui_editor_place_created_rect(created, *target, scene, {}, {{0, 0}, {800, 600}}),
            "Deleted parent silently replaced with Canvas");
        check(!ui_editor_creation_target(scene, id("missing"), parent.id, {0, 0}, runtime.entries()),
            "No Canvas produced hidden root");
        check(!ui_editor_place_created_rect(created, *target, scene, runtime.entries(), {{900, 900}, {20, 20}}),
            "Invisible parent accepted creation");
    }
    for (const auto& image : preview.images) {
        for (const auto& entry : runtime.entries()) if (entry.game_object_id == image.game_object_id)
            check(entry.screen_rect.min == image.screen_rect.min && entry.screen_rect.size == image.screen_rect.size,
                "Editor layout diverged from Runtime layout");
    }
    const auto glyphs = build_ui_text_glyphs(runtime.entries(), texts, atlas);
    check(glyphs.size() == preview.texts.size(), "Runtime/Editor glyph count differs");
    for (std::size_t i = 0; i < glyphs.size(); ++i) {
        check(glyphs[i].screen_rect.min == preview.texts[i].screen_rect.min, "Text positions diverged");
        check(!preview.glyph_spans(preview.texts[i].glyph, atlas).empty(), "Glyph pixels missing");
    }
    check(preview.items.front().index == 0 && !preview.items.front().text && preview.items.back().text,
        "Hierarchy/Image/Text paint order mismatch");
    preview.update(scene, canvas.id, {800, 600}, images, texts, &atlas);
    check(preview.layout.entries().size() == 4, "Independent Canvas snapshot was changed");
    check(preview.images.size() == 2, "Unselected Canvas leaked into preview");
    check(preview.hit_test({300, 300}, "project", "scene", 1) == child.id,
        "Topmost nested Image/Text identity not picked");
    check(!preview.hit_test({190, 190}, "project", "scene", 1).valid(), "Ancestor clip ignored");
    check(!preview.hit_test({300, 300}, "project", "other-scene", 1).valid() &&
        !preview.hit_test({300, 300}, "other-project", "scene", 1).valid() &&
        !preview.hit_test({300, 300}, "project", "scene", 2).valid(), "Expired scope picked");
    auto label = child; label.id = id("button-label"); label.parent_id = child.id;
    label.rect = UiRectData{}; label.rect->size_delta = {100, 40};
    scene.nodes.push_back(label);
    auto label_text = text; label_text.game_object_id = label.id;
    std::vector<UiTextVisual> with_label{text, label_text};
    images[1].raycast_target = false;
    preview.update(scene, canvas.id, {800, 600}, images, with_label, nullptr);
    check(preview.hit_test({400, 300}, "project", "scene", 1) == label.id,
        "Button label must select Text child, including while font loads");
    check(preview.hit_test({250, 250}, "project", "scene", 1) == child.id,
        "Authoring picking incorrectly used gameplay RaycastTarget");
    scene.nodes.back().active = false;
    preview.update(scene, canvas.id, {800, 600}, images, with_label, nullptr);
    check(preview.hit_test({400, 300}, "project", "scene", 1) == child.id, "Inactive Text selected");
    scene.nodes.pop_back();
    preview.update(scene, canvas.id, {800, 600}, images, with_label, nullptr);
    check(preview.hit_test({400, 300}, "project", "scene", 1) == child.id, "Deleted Text selected");
    auto front = child; front.id = id("front-sibling"); front.sibling_index = 1;
    scene.nodes.push_back(front);
    auto overlap_images = images;
    overlap_images.insert(overlap_images.begin(), {front.id, {0, 0, 1, 1}});
    preview.update(scene, canvas.id, {800, 600}, overlap_images, texts, nullptr);
    check(preview.hit_test({400, 300}, "project", "scene", 1) == front.id,
        "Sibling paint order lost to visual input order");
    overlap_images.front().color.a = 0;
    preview.update(scene, canvas.id, {800, 600}, overlap_images, texts, nullptr);
    check(preview.hit_test({400, 300}, "project", "scene", 1) == child.id, "Hidden visual selected");
    scene.nodes.pop_back();
    auto new_scene = scene; new_scene.scene_identity = "new-scene"; new_scene.scene_generation = 2;
    preview.update(new_scene, canvas.id, {800, 600}, images, texts, nullptr);
    check(!preview.hit_test({400, 300}, "project", "scene", 1).valid() &&
        preview.hit_test({400, 300}, "project", "new-scene", 2) == child.id,
        "Scene switch retained stale selection scope");
    preview.update(scene, other.id, {800, 600}, images, texts, nullptr);
    check(preview.hit_test({400, 300}, "project", "scene", 1) != child.id,
        "Different Canvas sort/selection leaked old pick records");
    scene.nodes[0].canvas->reference_resolution = {1280, 720};
    preview.update(scene, canvas.id, {1280, 720}, images, texts, &atlas);
    check(preview.images[0].screen_rect.min == UiVec2{440, 260}, "Reference resolution change was ignored");
    scene.nodes[0].canvas->enabled = false;
    preview.update(scene, canvas.id, {800, 600}, images, texts, &atlas);
    check(preview.items.empty(), "Disabled Canvas drew pixels");
    check(!preview.hit_test({400, 300}, "project", "scene", 1).valid(), "Disabled Canvas selected");
    scene.nodes[0].canvas->enabled = true;
    preview.update(scene, canvas.id, {0, 0}, images, texts, &atlas);
    check(preview.items.empty(), "Zero resolution drew pixels");

    UIEditorPreviewFonts loader;
    sentwin::runtime::RuntimeResourcePaths sources;
    sources.font_root = SENTWIN_TEST_FONT_ROOT;
    auto stale_sources = sources; stale_sources.font_root = "C:/missing-old-project-font-root";
    loader.request("scope-A", stale_sources, {});
    for (int n = 0; n < 300 && !loader.atlas; ++n) {
        loader.request("scope-B", sources, {{"missing-font", "C:/nonexistent-preview-font.ttf"}});
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    check(loader.atlas && loader.index("missing-font") == 0, "Missing font did not fall back safely");
    loader.clear();
    check(!loader.atlas, "Scope clear retained font atlas");
    preview.clear(); check(preview.items.empty() && preview.layout.entries().empty(), "Scene clear retained preview");
    check(!preview.hit_test({400, 300}, "project", "scene", 1).valid(), "Scene clear retained picking");
    UIEditorViewport view;
    {
        UIEditorViewport workspace_view;
        UiCalculatedRect all{{-200,50},{2400,700}};
        workspace_view.resize_workspace({1000,700},all,1);
        workspace_view.fit_bounds(all);
        auto low=workspace_view.to_screen(all.min);
        auto high=workspace_view.to_screen({all.min.x+all.size.x,all.min.y+all.size.y});
        check(low.x>=0 && low.y>=0 && high.x<=1000 && high.y<=700, "Fit All lost negative-position Canvas");
        workspace_view.fit_bounds({{1200,80},{800,600}});
        const auto focused=workspace_view.to_screen({1600,380});
        check(std::abs(focused.x-500)<.01f && std::abs(focused.y-350)<.01f, "Fit Current Canvas not centered");
        const auto observation = workspace_view.origin(); const auto zoom = workspace_view.zoom();
        workspace_view.resize_workspace({1000,700},{{-600,-100},{3600,900}},1);
        check(workspace_view.origin()==observation && workspace_view.zoom()==zoom,
            "Dragging Canvas workspace bounds unexpectedly changed observation camera");
        workspace_view.fit_bounds({{0,0},{100000,700}});
        check(workspace_view.zoom()<.05f && workspace_view.to_screen({100000,700}).x<=1000, "Large Canvas workspace cannot Fit All");
    }
    for (int handle = 0; handle < 8; ++handle) for (const float pivot : {0.f, .5f, 1.f}) {
        UiRectData data; data.pivot = {pivot, 1-pivot}; data.anchor_min = {.1f,.2f}; data.anchor_max = {.9f,.8f};
        data.size_delta = {100,60}; data.minimum_size = {20,15};
        const UiCalculatedRect parent{{70,45},{400,300}};
        const auto initial = calculate_rect_layout(data, parent).logical_rect;
        UIEditorRectResize resize;
        check(resize.begin(data, parent, {200,100}, .5f, 2, handle), "Resize begin failed");
        const auto next = resize.candidate({230,120});
        const auto final = calculate_rect_layout(next, parent).logical_rect;
        const bool left = handle==0 || handle==3 || handle==6;
        const bool right = handle==1 || handle==2 || handle==7;
        const bool top = handle==0 || handle==1 || handle==4;
        const bool bottom = handle==2 || handle==3 || handle==5;
        check(std::abs((left ? final.min.x+final.size.x : final.min.x) -
            (left ? initial.min.x+initial.size.x : initial.min.x)) < .001f &&
            std::abs((top ? final.min.y+final.size.y : final.min.y) -
            (top ? initial.min.y+initial.size.y : initial.min.y)) < .001f,
            "Resize moved fixed opposite edge for Pivot/stretched Anchor");
        check((left||right || final.size.x == initial.size.x) &&
            (top||bottom || final.size.y == initial.size.y), "Edge resize changed unrelated axis");
        check(resize.candidate({200,100}).size_delta == data.size_delta &&
            resize.candidate({200,100}).anchored_position == data.anchored_position, "No-motion resize jumped");
        const auto constrained = calculate_rect_layout(resize.candidate({100000,-100000}), parent).logical_rect;
        check(constrained.size.x >= 20 && constrained.size.y >= 15 && std::isfinite(constrained.min.x), "Resize minimum/finite constraint failed");
        const auto p = ui_rect_handle_points[handle];
        check(ui_rect_resize_hit({{10,20},{200,100}}, {10+p.x*200,20+p.y*100}, 4) == handle, "Handle hit mapping wrong");
    }
    UIEditorRectResize invalid_resize;
    check(ui_rect_gesture_workspace_matches({10,20},{800,600},{1280,720},{10,20},{800,600},{1280,720}) &&
        !ui_rect_gesture_workspace_matches({10,20},{800,600},{1280,720},{10,20},{1000,600},{1280,720}) &&
        !ui_rect_gesture_workspace_matches({10,20},{800,600},{1280,720},{20,20},{800,600},{1280,720}) &&
        !ui_rect_gesture_workspace_matches({10,20},{800,600},{1280,720},{10,20},{800,600},{1920,1080}),
        "Resize gesture must cancel on workspace move/Resize/Canvas change");
    check(!invalid_resize.begin({}, {{0,0},{100,100}}, {}, 0, 1, 0) &&
        !invalid_resize.begin({}, {{0,0},{100,100}}, {}, 1, 1, 8), "Invalid resize accepted");
    UIEditorRectDrag drag;
    for (const float zoom : {.05f, .5f, 1.f, 2.f}) {
        check(drag.begin({12, -8}, {240, 160}, zoom, 1.5f), "Drag transform rejected");
        const auto position = drag.candidate({240 + 30 * zoom * 1.5f, 160 - 20 * zoom * 1.5f});
        check(std::abs(position.x - 42) < .001f && std::abs(position.y + 28) < .001f,
            "Zoom/Canvas scale drag conversion failed");
        check(drag.candidate({240, 160}) == UiVec2{12, -8}, "No-motion drag changed position");
        UiRectData rect; rect.anchor_min = {.1f, .2f}; rect.anchor_max = {.9f, .8f};
        rect.pivot = {.8f, .15f}; rect.anchored_position = drag.before;
        const UiCalculatedRect nested_parent{{70, 45}, {300, 200}};
        const auto before_layout = calculate_rect_layout(rect, nested_parent);
        rect.anchored_position = position;
        const auto after_layout = calculate_rect_layout(rect, nested_parent);
        check(std::abs(after_layout.logical_rect.min.x - before_layout.logical_rect.min.x - 30) < .001f &&
            std::abs(after_layout.logical_rect.min.y - before_layout.logical_rect.min.y + 20) < .001f,
            "Nested parent/Anchor/Pivot drag changed displacement");
    }
    check(!drag.begin({}, {}, 0, 1) && !drag.begin({}, {}, 1, NAN), "Invalid drag scale accepted");
    check(view.resize({824, 624}, {800, 600}, 1) && view.zoom() == 1, "Fit at reference size failed");
    auto point = view.to_screen({100, 200});
    check(view.to_canvas(point) == UiVec2{100, 200}, "Coordinate round trip failed");
    view.zoom_at(point, 3);
    auto anchored = view.to_screen({100, 200});
    check(std::abs(anchored.x - point.x) < .001f && std::abs(anchored.y - point.y) < .001f, "Mouse zoom anchor moved");
    view.zoom_at(point, 100); check(view.zoom() == UIEditorViewport::max_zoom, "Zoom upper limit failed");
    view.zoom_at(point, -100); check(view.zoom() == UIEditorViewport::min_zoom, "Zoom lower limit failed");
    view.actual_size(); check(view.zoom() == 1, "100% failed");
    view.pan({100000, -100000});
    view.resize({60, 40}, {800, 600}, 2);
    check(view.origin().x < 60 && view.origin().x + 800 > 0 && view.origin().y < 40 && view.origin().y + 600 > 0,
        "Canvas lost on Resize/pan");
    view.fit(); check(view.zoom() >= .05f, "Fit below zoom limit");
    view.resize({848, 648}, {800, 600}, 2); check(view.zoom() == 1, "DPI Fit margin incorrect");
    view.actual_size(); view.resize({1000, 700}, {800, 600}, 1.25f);
    check(view.zoom() == 1 && view.to_screen({400, 300}) == UiVec2{500, 350}, "100% Resize/DPI recenter failed");
    check(!view.resize({0, 0}, {800, 600}, 1), "Zero workspace accepted");
    const auto stable_origin = view.origin(); view.pan({NAN, 0});
    check(view.origin() == stable_origin, "Invalid pan polluted state");
    sentwin::input::InputDeviceState device; device.set_window_focused(true);
    device.add_scroll_delta({0, 1}); device.set_key(sentwin::input::SenTwinKey::Space, true);
    sentwin::input::InputRoutingFrameContext routing;
    routing.editor_window_valid = true; routing.game_view_visible = true; routing.game_view_focused = true;
    routing.game_view_size_valid = true; routing.play_active = true; routing.play_session_generation = 1;
    routing.cursor_locked = true; routing.editor_workspace_input_captured = true;
    sentwin::input::InputRouter router;
    auto blocked = router.route_frame(device, routing);
    check(!blocked.runtime_allowed && !blocked.ui_pointer_allowed && !blocked.editor_shortcuts_allowed,
        "UI Editor navigation leaked to Game/shortcuts");
    check(blocked.runtime.scroll_delta().y == 0 && !blocked.runtime.key_down(sentwin::input::SenTwinKey::Space),
        "UI Editor wheel/Space leaked into Runtime snapshot");
    routing.editor_workspace_input_captured = false;
    check(router.route_frame(device, routing).runtime_allowed, "Game route did not resume");
    {
        UiLayoutSceneSnapshot world{"project","world-editor",1,{}};
        UiLayoutNodeSnapshot root;root.id=id("world-root");root.canvas=UiCanvasData{};
        root.canvas->render_mode=UiCanvasRenderMode::WorldSpace;root.canvas->world_size={800,600};
        root.canvas->reference_resolution={1920,1080};
        UiLayoutNodeSnapshot button;button.id=id("world-button");button.parent_id=root.id;
        button.rect=UiRectData{};button.rect->size_delta={160,80};world.nodes={root,button};
        UIEditorPreview preview;const std::array visuals{UiSolidRectVisual{button.id,{1,1,1,1}}};
        preview.update(world,root.id,canvas_design_size(*root.canvas),visuals,{},nullptr);
        check(preview.hit_test({400,300},"project","world-editor",1)==button.id,"World design preview uses World Size, not Overlay resolution");
    }
    return ok ? 0 : 1;
}
