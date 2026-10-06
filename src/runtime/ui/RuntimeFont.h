#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace nexus::core { struct EditorRuntimeContext; }

namespace nexus::runtime::ui {

// Paths are resolved by the host; the font core never searches the working directory.
struct RuntimeFontSources {
    std::filesystem::path primary;
    std::filesystem::path cjk_fallback;
};
RuntimeFontSources development_font_sources(const core::EditorRuntimeContext& context);

struct FontGlyphMetrics {
    int advance = 0;
    int left_bearing = 0;
    int x0 = 0;
    int y0 = 0;
    int width = 0;
    int height = 0;
};

class RuntimeFontFace {
public:
    static std::shared_ptr<RuntimeFontFace> load(const std::filesystem::path& absolute_path,
        std::string* error = nullptr);
    ~RuntimeFontFace();
    RuntimeFontFace(const RuntimeFontFace&) = delete;
    RuntimeFontFace& operator=(const RuntimeFontFace&) = delete;
    bool contains(char32_t codepoint) const;
    FontGlyphMetrics metrics(char32_t codepoint, float pixel_height) const;
    std::vector<std::uint8_t> rasterize(char32_t codepoint, float pixel_height) const;
    int kerning(char32_t left, char32_t right, float pixel_height) const;
    int ascent(float pixel_height) const;
    const std::filesystem::path& path() const;
private:
    RuntimeFontFace();
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Invalid UTF-8 emits U+FFFD and consumes at least one byte.
std::vector<char32_t> decode_font_utf8(std::string_view text);

struct FontGlyphHandle {
    std::uint32_t page = 0;
    std::uint64_t page_generation = 0;
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    FontGlyphMetrics metrics;
    char32_t rendered_codepoint = 0;
    bool used_fallback = false;
};

// CPU-only R8 atlas. GPU uploads must consume owned snapshots on the render thread;
// replacing a GPU page requires in-flight-frame retirement by the renderer.
struct FontAtlasPageUpdate {
    std::uint32_t page = 0;
    std::uint64_t generation = 0;
    std::uint64_t revision = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> pixels;
};

class RuntimeGlyphAtlas {
public:
    RuntimeGlyphAtlas(std::shared_ptr<const RuntimeFontFace> primary,
        std::shared_ptr<const RuntimeFontFace> fallback,
        std::uint32_t page_size = 512, std::uint32_t max_pages = 4);
    ~RuntimeGlyphAtlas();
    std::uint32_t register_font(std::shared_ptr<const RuntimeFontFace> face);
    bool replace_font(std::uint32_t font_index,
        std::shared_ptr<const RuntimeFontFace> face);
    FontGlyphHandle request(char32_t codepoint, std::uint32_t pixel_height,
        std::uint32_t font_index = 0);
    int ascent(std::uint32_t font_index, float pixel_height) const;
    int kerning(std::uint32_t font_index, char32_t left, char32_t right,
        float pixel_height) const;
    bool valid(const FontGlyphHandle& handle) const;
    std::vector<FontAtlasPageUpdate> take_pending_updates();
    std::uint32_t page_count() const;
    std::uint32_t page_size() const;
    std::uint64_t page_revision(std::uint32_t page) const;
    FontAtlasPageUpdate snapshot_page(std::uint32_t page) const;
    std::size_t cached_glyph_count() const;
    std::size_t cpu_bytes() const;
    std::uint64_t cache_hits() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace nexus::runtime::ui
