#include "runtime/ui/RuntimeFont.h"
#include "core/EditorRuntimeContext.h"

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
    context.font_root = std::filesystem::path(SENTWIN_TEST_FONT_ROOT);
    auto sources = runtime_font_sources(context.runtime_resources());
    ok &= check(sources.primary.is_absolute(), "Font source must be absolute");
    std::string error;
    auto primary = RuntimeFontFace::load(sources.primary, &error);
    ok &= check(primary != nullptr, "Inter failed to load");
    ok &= check(!RuntimeFontFace::load("Inter-Regular.otf", &error) && !error.empty(),
        "Relative path accepted");
    if (!primary) return 1;
    ok &= check(primary->contains(U'A') && primary->contains(U'7') &&
        primary->contains(U'?'), "Latin glyphs missing");
    auto metrics = primary->metrics(U'A', 24);
    ok &= check(metrics.advance > 0 && metrics.width > 0 && metrics.height > 0 &&
        primary->rasterize(U'A', 24).size() ==
            static_cast<std::size_t>(metrics.width * metrics.height), "Metrics/raster mismatch");
    ok &= check(primary->ascent(24) > 0, "Invalid font ascent");

    const auto unicode = decode_font_utf8("A7,\xE4\xB8\xAD\xE6\x96\x87\xE3\x80\x82");
    ok &= check(unicode.size() == 6 && unicode[3] == U'中' && unicode[4] == U'文' &&
        unicode[5] == U'。', "UTF-8 Chinese/punctuation decoding failed");
    ok &= check(decode_font_utf8("\xF0\x28\x8C\x28")[0] == 0xfffd,
        "Invalid UTF-8 was not replaced");

    std::shared_ptr<RuntimeFontFace> fallback;
    if (std::filesystem::is_regular_file(sources.cjk_fallback))
        fallback = RuntimeFontFace::load(sources.cjk_fallback, &error);
    RuntimeGlyphAtlas atlas(primary, fallback, 64, 1);
    auto a = atlas.request(U'A', 20);
    ok &= check(atlas.valid(a) && a.metrics.advance > 0, "Atlas glyph failed");
    auto a2 = atlas.request(U'A', 20);
    ok &= check(atlas.cache_hits() == 1 && a.page_generation == a2.page_generation,
        "Atlas cache did not hit");
    auto updates = atlas.take_pending_updates();
    ok &= check(updates.size() == 1 && updates[0].pixels.size() == 64u * 64u &&
        atlas.take_pending_updates().empty(), "Atlas owned upload snapshot failed");
    auto missing = atlas.request(0x10ffff, 20);
    ok &= check(atlas.valid(missing) && missing.used_fallback &&
        missing.rendered_codepoint != 0x10ffff, "Missing glyph fallback failed");
    if (fallback) {
        ok &= check(fallback->contains(U'中') && atlas.valid(atlas.request(U'中', 20)),
            "CJK fallback font failed");
    }
    for (char32_t cp = U'!'; cp < U'~'; ++cp) atlas.request(cp, 20);
    ok &= check(atlas.cpu_bytes() <= 64u * 64u && !atlas.valid(a),
        "Capacity bound/page generation invalidation failed");
    ok &= check(!atlas.valid(atlas.request(U'A', 0)), "Invalid font size accepted");
    return ok ? 0 : 1;
}
