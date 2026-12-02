#include "runtime/ui/RuntimeFont.h"

#define STB_TRUETYPE_IMPLEMENTATION
#include <stb_truetype.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <unordered_map>

namespace sentwin::runtime::ui {

RuntimeFontSources runtime_font_sources(const RuntimeResourcePaths& context) {
    RuntimeFontSources result{context.font_root / "Inter-Regular.otf", {}};
    const auto bundled_cjk = context.font_root / "NotoSansSC-Regular.otf";
    const auto bundled_source_han = context.font_root / "SourceHanSansSC-Medium.otf";
    if (std::filesystem::is_regular_file(bundled_cjk)) result.cjk_fallback = bundled_cjk;
    else if (std::filesystem::is_regular_file(bundled_source_han)) result.cjk_fallback = bundled_source_han;
    else result.cjk_fallback = context.development_cjk_fallback;
    return result;
}

struct RuntimeFontFace::Impl {
    std::filesystem::path path;
    std::vector<unsigned char> bytes;
    stbtt_fontinfo font{};
};

RuntimeFontFace::RuntimeFontFace() : impl_(std::make_unique<Impl>()) {}
RuntimeFontFace::~RuntimeFontFace() = default;

std::shared_ptr<RuntimeFontFace> RuntimeFontFace::load(
    const std::filesystem::path& path, std::string* error) {
    auto fail = [&](const char* message) -> std::shared_ptr<RuntimeFontFace> {
        if (error) *error = message;
        return {};
    };
    if (!path.is_absolute()) return fail("Font path must be absolute");
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec || size == 0 || size > 64u * 1024u * 1024u) return fail("Font file missing or invalid size");
    auto face = std::shared_ptr<RuntimeFontFace>(new RuntimeFontFace());
    face->impl_->bytes.resize(static_cast<std::size_t>(size));
    std::ifstream file(path, std::ios::binary);
    if (!file.read(reinterpret_cast<char*>(face->impl_->bytes.data()),
            static_cast<std::streamsize>(size))) return fail("Font read failed");
    const int offset = stbtt_GetFontOffsetForIndex(face->impl_->bytes.data(), 0);
    if (offset < 0 || !stbtt_InitFont(&face->impl_->font, face->impl_->bytes.data(), offset))
        return fail("Invalid TrueType/OpenType font");
    face->impl_->path = path;
    if (error) error->clear();
    return face;
}

bool RuntimeFontFace::contains(char32_t cp) const {
    return cp <= 0x10ffff && stbtt_FindGlyphIndex(&impl_->font, static_cast<int>(cp)) != 0;
}

FontGlyphMetrics RuntimeFontFace::metrics(char32_t cp, float height) const {
    FontGlyphMetrics result;
    if (!contains(cp) || !std::isfinite(height) || height <= 0) return result;
    const float scale = stbtt_ScaleForPixelHeight(&impl_->font, height);
    int advance = 0, bearing = 0;
    stbtt_GetCodepointHMetrics(&impl_->font, static_cast<int>(cp), &advance, &bearing);
    result.advance = static_cast<int>(std::lround(advance * scale));
    result.left_bearing = static_cast<int>(std::lround(bearing * scale));
    int x1 = 0, y1 = 0;
    stbtt_GetCodepointBitmapBox(&impl_->font, static_cast<int>(cp), scale, scale,
        &result.x0, &result.y0, &x1, &y1);
    result.width = std::max(0, x1 - result.x0);
    result.height = std::max(0, y1 - result.y0);
    return result;
}

std::vector<std::uint8_t> RuntimeFontFace::rasterize(char32_t cp, float height) const {
    const auto m = metrics(cp, height);
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(m.width) * m.height);
    if (!pixels.empty()) {
        const float scale = stbtt_ScaleForPixelHeight(&impl_->font, height);
        stbtt_MakeCodepointBitmap(&impl_->font, pixels.data(), m.width, m.height,
            m.width, scale, scale, static_cast<int>(cp));
    }
    return pixels;
}

int RuntimeFontFace::kerning(char32_t left, char32_t right, float height) const {
    if (!contains(left) || !contains(right) || height <= 0) return 0;
    return static_cast<int>(std::lround(stbtt_GetCodepointKernAdvance(&impl_->font,
        static_cast<int>(left), static_cast<int>(right)) *
        stbtt_ScaleForPixelHeight(&impl_->font, height)));
}

int RuntimeFontFace::ascent(float height) const {
    if (height <= 0) return 0;
    int ascent = 0, descent = 0, line_gap = 0;
    stbtt_GetFontVMetrics(&impl_->font, &ascent, &descent, &line_gap);
    return static_cast<int>(std::lround(ascent * stbtt_ScaleForPixelHeight(&impl_->font, height)));
}

const std::filesystem::path& RuntimeFontFace::path() const { return impl_->path; }

std::vector<char32_t> decode_font_utf8(std::string_view text) {
    std::vector<char32_t> out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size();) {
        const auto a = static_cast<unsigned char>(text[i]);
        if (a < 0x80) { out.push_back(a); ++i; continue; }
        int count = a >= 0xc2 && a <= 0xdf ? 2 :
            a >= 0xe0 && a <= 0xef ? 3 : a >= 0xf0 && a <= 0xf4 ? 4 : 0;
        if (!count || i + count > text.size()) { out.push_back(0xfffd); ++i; continue; }
        char32_t cp = a & (count == 2 ? 0x1f : count == 3 ? 0x0f : 0x07);
        bool valid = true;
        for (int j = 1; j < count; ++j) {
            const auto b = static_cast<unsigned char>(text[i + j]);
            if ((b & 0xc0) != 0x80) { valid = false; break; }
            cp = (cp << 6) | (b & 0x3f);
        }
        if (!valid || (count == 2 && cp < 0x80) || (count == 3 && cp < 0x800) ||
            (count == 4 && cp < 0x10000) || (cp >= 0xd800 && cp <= 0xdfff) ||
            cp > 0x10ffff) { out.push_back(0xfffd); ++i; continue; }
        out.push_back(cp); i += count;
    }
    return out;
}

struct RuntimeGlyphAtlas::Impl {
    struct Key { char32_t cp; std::uint32_t height; std::uint32_t font_index;
        bool operator==(const Key&) const = default; };
    struct Hash { std::size_t operator()(Key key) const {
        return (static_cast<std::size_t>(key.cp) << 24) ^
            (static_cast<std::size_t>(key.height) << 8) ^ key.font_index; } };
    struct Page {
        std::vector<std::uint8_t> pixels;
        std::uint32_t x = 1, y = 1, row_height = 0;
        std::uint64_t generation = 1, revision = 0, last_used = 0;
        bool dirty = false;
    };
    std::shared_ptr<const RuntimeFontFace> primary, fallback;
    std::vector<std::shared_ptr<const RuntimeFontFace>> custom_fonts;
    std::uint32_t size, max_pages;
    std::vector<Page> pages;
    std::unordered_map<Key, FontGlyphHandle, Hash> glyphs;
    std::uint64_t tick = 0, hits = 0;
};

RuntimeGlyphAtlas::RuntimeGlyphAtlas(std::shared_ptr<const RuntimeFontFace> primary,
    std::shared_ptr<const RuntimeFontFace> fallback,
    std::uint32_t page_size, std::uint32_t max_pages) : impl_(std::make_unique<Impl>()) {
    impl_->primary = std::move(primary);
    impl_->fallback = std::move(fallback);
    impl_->size = std::clamp(page_size, 32u, 4096u);
    impl_->max_pages = std::clamp(max_pages, 1u, 64u);
}

std::uint32_t RuntimeGlyphAtlas::register_font(
    std::shared_ptr<const RuntimeFontFace> face) {
    if (!face) return 0;
    if (impl_->custom_fonts.size() >= 64) return 0;
    impl_->custom_fonts.push_back(std::move(face));
    return static_cast<std::uint32_t>(impl_->custom_fonts.size());
}

bool RuntimeGlyphAtlas::replace_font(std::uint32_t index,
    std::shared_ptr<const RuntimeFontFace> face) {
    auto& s = *impl_;
    if (index == 0 || index > s.custom_fonts.size()) return false;
    s.custom_fonts[index - 1] = face ? std::move(face) : s.primary;
    std::vector<bool> affected(s.pages.size(), false);
    for (const auto& [key, handle] : s.glyphs)
        if (key.font_index == index && handle.page < affected.size())
            affected[handle.page] = true;
    for (std::uint32_t page = 0; page < affected.size(); ++page) {
        if (!affected[page]) continue;
        auto& item = s.pages[page];
        ++item.generation; ++item.revision;
        std::fill(item.pixels.begin(), item.pixels.end(), 0);
        item.x = item.y = 1; item.row_height = 0; item.dirty = true;
    }
    for (auto it = s.glyphs.begin(); it != s.glyphs.end();) {
        if (it->second.page < affected.size() && affected[it->second.page])
            it = s.glyphs.erase(it);
        else ++it;
    }
    return true;
}

FontGlyphHandle RuntimeGlyphAtlas::request(char32_t cp, std::uint32_t height,
    std::uint32_t font_index) {
    auto& s = *impl_;
    if (!s.primary || height == 0 || height > 512) return {};
    if (font_index > s.custom_fonts.size()) font_index = 0;
    const Impl::Key key{cp, height, font_index};
    if (auto it = s.glyphs.find(key); it != s.glyphs.end() && valid(it->second)) {
        s.pages[it->second.page].last_used = ++s.tick;
        ++s.hits;
        return it->second;
    }
    const RuntimeFontFace* face = font_index
        ? s.custom_fonts[font_index - 1].get() : s.primary.get();
    const RuntimeFontFace* selected = face;
    char32_t actual = cp;
    if (!face->contains(actual)) {
        if (s.fallback && s.fallback->contains(actual)) face = s.fallback.get();
        else if (s.primary->contains(actual)) face = s.primary.get();
        else {
            const RuntimeFontFace* candidates[]{selected, s.primary.get(), s.fallback.get()};
            bool found = false;
            for (const char32_t replacement : {char32_t{0xfffd}, U'?'}) {
                for (const auto* candidate : candidates) {
                    if (candidate && candidate->contains(replacement)) {
                        face = candidate; actual = replacement; found = true; break;
                    }
                }
                if (found) break;
            }
            if (!found) return {};
        }
    }
    const auto m = face->metrics(actual, static_cast<float>(height));
    if (m.width + 2 > s.size || m.height + 2 > s.size) return {};
    auto fits = [&](Impl::Page& p) {
        std::uint32_t x = p.x, y = p.y;
        if (x + m.width + 1 > s.size) { x = 1; y += p.row_height + 1; }
        return y + m.height + 1 <= s.size;
    };
    std::uint32_t index = 0;
    for (; index < s.pages.size() && !fits(s.pages[index]); ++index) {}
    if (index == s.pages.size()) {
        if (s.pages.size() < s.max_pages) {
            s.pages.emplace_back();
            s.pages.back().pixels.resize(static_cast<std::size_t>(s.size) * s.size);
        } else {
            index = static_cast<std::uint32_t>(std::min_element(s.pages.begin(), s.pages.end(),
                [](const auto& a, const auto& b) { return a.last_used < b.last_used; }) - s.pages.begin());
            auto& page = s.pages[index];
            ++page.generation;
            std::fill(page.pixels.begin(), page.pixels.end(), 0);
            page.x = page.y = 1; page.row_height = 0;
            for (auto it = s.glyphs.begin(); it != s.glyphs.end();) {
                if (it->second.page == index) it = s.glyphs.erase(it);
                else ++it;
            }
        }
    }
    auto& page = s.pages[index];
    if (page.x + m.width + 1 > s.size) {
        page.x = 1; page.y += page.row_height + 1; page.row_height = 0;
    }
    FontGlyphHandle handle{index, page.generation, page.x, page.y, m,
        actual, actual != cp || face != selected};
    const auto pixels = face->rasterize(actual, static_cast<float>(height));
    for (int row = 0; row < m.height; ++row)
        std::copy_n(pixels.data() + static_cast<std::size_t>(row) * m.width, m.width,
            page.pixels.data() + static_cast<std::size_t>(page.y + row) * s.size + page.x);
    page.x += m.width + 1;
    page.row_height = std::max(page.row_height, static_cast<std::uint32_t>(m.height));
    page.last_used = ++s.tick;
    ++page.revision;
    page.dirty = true;
    s.glyphs[key] = handle;
    return handle;
}

int RuntimeGlyphAtlas::ascent(std::uint32_t font_index, float height) const {
    const auto& s = *impl_;
    return (font_index > 0 && font_index <= s.custom_fonts.size()
        ? s.custom_fonts[font_index - 1].get() : s.primary.get())->ascent(height);
}
int RuntimeGlyphAtlas::kerning(std::uint32_t font_index, char32_t left,
    char32_t right, float height) const {
    const auto& s = *impl_;
    const auto* face = font_index > 0 && font_index <= s.custom_fonts.size()
        ? s.custom_fonts[font_index - 1].get() : s.primary.get();
    if (!face->contains(left) || !face->contains(right)) return 0;
    return face->kerning(left, right, height);
}

RuntimeGlyphAtlas::~RuntimeGlyphAtlas() = default;
bool RuntimeGlyphAtlas::valid(const FontGlyphHandle& h) const {
    return h.page < impl_->pages.size() && h.page_generation != 0 &&
        impl_->pages[h.page].generation == h.page_generation;
}
std::vector<FontAtlasPageUpdate> RuntimeGlyphAtlas::take_pending_updates() {
    std::vector<FontAtlasPageUpdate> out;
    for (std::uint32_t i = 0; i < impl_->pages.size(); ++i) {
        auto& page = impl_->pages[i];
        if (!page.dirty) continue;
        out.push_back({i, page.generation, page.revision,
            impl_->size, impl_->size, page.pixels});
        page.dirty = false;
    }
    return out;
}
std::uint32_t RuntimeGlyphAtlas::page_count() const {
    return static_cast<std::uint32_t>(impl_->pages.size());
}
std::uint32_t RuntimeGlyphAtlas::page_size() const { return impl_->size; }
std::uint64_t RuntimeGlyphAtlas::page_revision(std::uint32_t page) const {
    return page < impl_->pages.size() ? impl_->pages[page].revision : 0;
}
FontAtlasPageUpdate RuntimeGlyphAtlas::snapshot_page(std::uint32_t page) const {
    if (page >= impl_->pages.size()) return {};
    const auto& item = impl_->pages[page];
    return {page, item.generation, item.revision, impl_->size, impl_->size, item.pixels};
}
std::size_t RuntimeGlyphAtlas::cached_glyph_count() const { return impl_->glyphs.size(); }
std::size_t RuntimeGlyphAtlas::cpu_bytes() const {
    return impl_->pages.size() * static_cast<std::size_t>(impl_->size) * impl_->size;
}
std::uint64_t RuntimeGlyphAtlas::cache_hits() const { return impl_->hits; }

} // namespace sentwin::runtime::ui
