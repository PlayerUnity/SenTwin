#include "runtime/ui/UITextLayout.h"
#include "core/EditorRuntimeContext.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>

using namespace sentwin::runtime::ui;

static bool check(bool value, const char* message) {
    if (!value) std::cerr << message << '\n';
    return value;
}

int main() {
    bool ok = true;
    sentwin::core::EditorRuntimeContext context;
    context.font_root = SENTWIN_TEST_FONT_ROOT;
    const auto paths = runtime_font_sources(context.runtime_resources());
    auto primary = RuntimeFontFace::load(paths.primary);
    std::shared_ptr<RuntimeFontFace> fallback;
    if (std::filesystem::is_regular_file(paths.cjk_fallback))
        fallback = RuntimeFontFace::load(paths.cjk_fallback);
    ok &= check(primary != nullptr, "Default font did not load");
    if (!primary) return 1;
    RuntimeGlyphAtlas atlas(primary, fallback, 256, 2);
    UiLayoutEntry entry;
    entry.game_object_id = GameObjectId("text-object");
    entry.canvas_id = GameObjectId("canvas-object");
    entry.screen_rect = {{0, 0}, {150, 80}};
    entry.clip_rect = entry.screen_rect;
    entry.layout_generation = 1;
    UiTextVisual visual;
    visual.game_object_id = entry.game_object_id;
    visual.data.font_size = 20;
    visual.data.utf8_text = "Hello 123, world!";
    auto glyphs = build_ui_text_glyphs({&entry, 1}, {&visual, 1}, atlas);
    ok &= check(glyphs.size() >= 12 && glyphs.front().glyph.rendered_codepoint == U'H',
        "English/digit/punctuation glyph layout failed");
    auto small = entry;
    small.canvas_scale = 0.5f;
    auto scaled = build_ui_text_glyphs({&small, 1}, {&visual, 1}, atlas);
    ok &= check(!scaled.empty() && !glyphs.empty() &&
        scaled.front().screen_rect.size.y < glyphs.front().screen_rect.size.y,
        "Text did not shrink with the overlay canvas");
    for (float angle:{90.f,37.f}) {
        auto rotated=entry;rotated.transform=ui_rotation(angle,{75,40});
        const auto corners=ui_corners(rotated.screen_rect,rotated.transform);
        rotated.clip_polygon.assign(corners.begin(),corners.end());rotated.clip_rect=ui_polygon_bounds(corners);
        const auto draws=build_ui_text_glyphs({&rotated,1},{&visual,1},atlas);
        ok &= check(!draws.empty() && draws.front().transform==rotated.transform &&
            draws.front().clip_polygon==rotated.clip_polygon,"Text lost shared rotated geometry");
    }
    visual.data.utf8_text = "A\nB";
    glyphs = build_ui_text_glyphs({&entry, 1}, {&visual, 1}, atlas);
    ok &= check(glyphs.size() == 2 && glyphs[1].screen_rect.min.y >
        glyphs[0].screen_rect.min.y, "Explicit newline failed");
    visual.data.utf8_text = "ABCD";
    entry.screen_rect.size.x = 23;
    glyphs = build_ui_text_glyphs({&entry, 1}, {&visual, 1}, atlas);
    const bool wrapped = !glyphs.empty() && std::any_of(glyphs.begin() + 1,
        glyphs.end(), [&](const UiTextGlyphDraw& glyph) {
            return glyph.screen_rect.min.y > glyphs.front().screen_rect.min.y;
        });
    ok &= check(wrapped, "Simple wrap failed");
    visual.data.horizontal_align = UiTextHorizontalAlign::Right;
    entry.screen_rect.size.x = 150;
    auto right = build_ui_text_glyphs({&entry, 1}, {&visual, 1}, atlas);
    visual.data.horizontal_align = UiTextHorizontalAlign::Left;
    auto left = build_ui_text_glyphs({&entry, 1}, {&visual, 1}, atlas);
    ok &= check(!right.empty() && !left.empty() &&
        right.front().screen_rect.min.x > left.front().screen_rect.min.x,
        "Horizontal alignment failed");
    visual.data.vertical_align = UiTextVerticalAlign::Bottom;
    auto bottom = build_ui_text_glyphs({&entry, 1}, {&visual, 1}, atlas);
    ok &= check(!bottom.empty() && bottom.front().screen_rect.min.y >
        left.front().screen_rect.min.y, "Vertical alignment failed");
    entry.clip_rect = {{0, 0}, {150, 1}};
    glyphs = build_ui_text_glyphs({&entry, 1}, {&visual, 1}, atlas);
    ok &= check(glyphs.empty(), "Clipping retained invisible glyphs");
    entry.clip_rect = entry.screen_rect;
    visual.data.vertical_align = UiTextVerticalAlign::Top;
    visual.data.utf8_text = "\xE4\xB8\xAD\xE6\x96\x87,ABC";
    glyphs = build_ui_text_glyphs({&entry, 1}, {&visual, 1}, atlas);
    ok &= check(glyphs.size() >= 5 &&
        (!fallback || glyphs.front().glyph.rendered_codepoint == U'中'),
        "Chinese UTF-8 or missing-font fallback failed");
    visual.data.utf8_text = "\xF4\x8F\xBF\xBF"; // Valid scalar with no normal glyph.
    glyphs = build_ui_text_glyphs({&entry, 1}, {&visual, 1}, atlas);
    ok &= check(glyphs.size() == 1 && glyphs[0].glyph.used_fallback,
        "Missing glyph did not use replacement");
    visual.data.utf8_text = "Resize";
    UITextDrawCache cache;
    cache.update({&entry, 1}, {&visual, 1}, atlas);
    cache.update({&entry, 1}, {&visual, 1}, atlas);
    ok &= check(cache.rebuild_count() == 1, "Unchanged text was rebuilt");
    visual.data.utf8_text = "Changed";
    cache.update({&entry, 1}, {&visual, 1}, atlas);
    ok &= check(cache.rebuild_count() == 2, "Changed text did not invalidate cache");
    entry.layout_generation = 2;
    entry.screen_rect.size.x = 40;
    cache.update({&entry, 1}, {&visual, 1}, atlas);
    ok &= check(cache.rebuild_count() == 3, "Resize did not invalidate text layout");
    visual.data.utf8_text = "";
    visual.data.wrap = false;
    visual.padding = 6;
    visual.caret_codepoints = 0;
    glyphs = cache.update({&entry, 1}, {&visual, 1}, atlas);
    ok &= check(glyphs.size()==1 && glyphs[0].solid && glyphs[0].screen_rect.size.x==1.f &&
        glyphs[0].screen_rect.min.x==entry.screen_rect.min.x+6.f,
        "Empty input must draw a one-pixel caret inside padding");
    const auto rebuilds=cache.rebuild_count();
    cache.update({&entry, 1}, {&visual, 1}, atlas);
    ok &= check(cache.rebuild_count()==rebuilds,"Solid caret must not invalidate cached glyphs");
    visual.data.utf8_text = "A long single line with spaces";
    visual.caret_codepoints = visual.data.utf8_text.size();
    glyphs = cache.update({&entry, 1}, {&visual, 1}, atlas);
    ok &= check(!glyphs.empty()&&glyphs.back().solid&&glyphs.back().screen_rect.min.x+1<=
        entry.screen_rect.min.x+entry.screen_rect.size.x-6.f,
        "Single-line scrolling keeps caret inside the content clip");
    visual.caret_codepoints.reset();
    glyphs=cache.update({&entry,1},{&visual,1},atlas);
    ok &= check(std::none_of(glyphs.begin(),glyphs.end(),[](const auto& glyph){return glyph.solid;}),
        "Blur must remove the caret");
    visual.data.utf8_text="Same";visual.data.color.a=0;visual.input_component_identity=123;
    visual.text_revision=1;visual.placeholder=true;
    std::vector<UiTextEditGeometry> measured;
    cache.update({&entry,1},{&visual,1},atlas,{},&measured);
    ok &= check(measured.size()==1&&measured[0].caret_stops.size()==1,"placeholder has only the empty-value caret boundary");
    visual.placeholder=false;visual.text_revision=2;measured.clear();
    cache.update({&entry,1},{&visual,1},atlas,{},&measured);
    ok &= check(measured.size()==1&&measured[0].caret_stops.size()==5&&measured[0].text_revision==2,
        "placeholder-to-real-value transition invalidates geometry even for transparent text");
    return ok ? 0 : 1;
}
