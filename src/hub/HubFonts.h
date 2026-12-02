#pragma once
#include "HubTheme.h"
#include <imgui.h>

namespace sentwin::hub {
// One mixed-language font: retain CJK sizing while enlarging Latin glyphs.
// Exclusion ranges also apply to ImGui's dynamic glyph loading (not only its legacy atlas).
inline ImFont* load_hub_interface_font(ImFontAtlas& atlas, const char* path,
                                      float size, const ImWchar* ranges) {
    static const ImWchar latin[] = {0x0020, 0x00ff, 0};
    static const ImWchar non_latin[] = {0x0100, IM_UNICODE_CODEPOINT_MAX, 0};
    ImFontConfig cjk;
    cjk.GlyphExcludeRanges = latin;
    auto* font = atlas.AddFontFromFileTTF(path, size, &cjk, ranges);
    if (!font) return nullptr;
    ImFontConfig english;
    english.MergeMode = true;
    english.GlyphExcludeRanges = non_latin;
    english.ExtraSizeScale = 1.0f + HubTheme::metrics().interface_latin_size_increase /
                                       HubTheme::metrics().interface_base_font_size;
    return atlas.AddFontFromFileTTF(path, size, &english, latin);
}
} // namespace sentwin::hub
