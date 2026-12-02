#pragma once

#include "../scene/GameObjectId.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>

namespace sentwin::editor {
// A selection is a value snapshot, never a retained Scene/Component pointer.
struct OutlineSelection {
    GameObjectId object;
    uint32_t node = UINT32_MAX;
    bool matches(const GameObjectId& candidate, uint32_t candidate_node,
                 std::span<const uint32_t> parents = {}) const {
        if (!object.valid() || candidate != object) return false;
        if (node == UINT32_MAX) return true;
        // Bound the walk even if an imported hierarchy is malformed/cyclic.
        for (size_t remaining = parents.size() + 1; remaining > 0; --remaining) {
            if (candidate_node == node) return true;
            if (candidate_node >= parents.size()) return false;
            candidate_node = parents[candidate_node];
        }
        return false;
    }
};
enum class OutlineCoverage : uint8_t { Empty, Visible, Occluded };

inline bool outline_edge(std::span<const OutlineCoverage> mask, int width, int height,
                         int x, int y, int radius = 2) {
    if (width <= 0 || height <= 0 || mask.size() != size_t(width)*size_t(height) ||
        x < 0 || y < 0 || x >= width || y >= height ||
        mask[size_t(y)*width+x] != OutlineCoverage::Empty) return false;
    radius = std::clamp(radius, 1, 4);
    for (int dy = -radius; dy <= radius; ++dy)
        for (int dx = -radius; dx <= radius; ++dx) {
            const int nx = x+dx, ny = y+dy;
            if (dx*dx+dy*dy <= radius*radius && nx >= 0 && ny >= 0 && nx < width && ny < height &&
                mask[size_t(ny)*width+nx] == OutlineCoverage::Visible) return true;
        }
    return false;
}
} // namespace sentwin::editor
