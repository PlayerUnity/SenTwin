#include "../../src/rhi/vulkan/BatchSplitDiagnostics.h"
#include <iostream>
using namespace sentwin::rhi::vulkan;
static bool check(bool value, const char* message) {
    if (!value) std::cerr << message << '\n';
    return value;
}
int main() {
    bool ok = true;
    std::array<std::string, 6> textures{}, other_textures{};
    other_textures[3] = "roughness-texture";
    BatchDiagnosticKey a, b;
    a.texture_sources = textures; b.texture_sources = textures;
    BatchSplitSnapshot same;
    same.boundary(a, b, true);
    ok &= check(same.boundaries == 1 && same.unknown_texture_pairs == 0,
        "Known empty texture slots must not be reported as unknown");
    for (auto count : same.differences) ok &= check(count == 0, "Equal fields reported as split");
    b.pipeline = 1; b.raster_variant = 4; b.material = "other-material";
    b.descriptor = 2; b.vertex_page = 3; b.index_page = 4;
    b.vertex_buffer = 5; b.index_buffer = 6; b.mesh = 7; b.chunk = 8;
    b.lod = 9; b.alpha_mode = 2; b.texture_sources = other_textures;
    BatchSplitSnapshot all;
    all.boundary(a, b, true);
    for (auto count : all.differences) ok &= check(count == 1, "Real field difference was omitted");
    ok &= check(all.boundaries == 1 && all.cross_geometry_pairs == 1,
        "Overlapping causes must not inflate boundary count");
    BatchSplitSnapshot mdi;
    mdi.boundary(a, b, false);
    ok &= check(mdi.differences[static_cast<size_t>(BatchDifference::Mesh)] == 0 &&
        mdi.differences[static_cast<size_t>(BatchDifference::Chunk)] == 0 &&
        mdi.differences[static_cast<size_t>(BatchDifference::TextureSources)] == 0,
        "Different geometry must not become an indexed MDI compatibility constraint");
    ok &= check(mdi.differences[static_cast<size_t>(BatchDifference::Descriptor)] == 1,
        "Indexed material binding boundary was omitted");
    BatchSplitSnapshot unknown;
    b = a; b.texture_sources = {};
    unknown.boundary(a, b, true);
    ok &= check(unknown.unknown_texture_pairs == 1 &&
        unknown.differences[static_cast<size_t>(BatchDifference::TextureSources)] == 0,
        "Diagnostics enabled late must not invent texture equality/differences");
    // Observation must not modify either input or turn diagnostic differences
    // into a merge decision. Existing renderer policies remain authoritative.
    ok &= check(a.pipeline == 0 && a.texture_sources.size() == 6 && textures[3].empty(),
        "Observation changed source data");
    return ok ? 0 : 1;
}
