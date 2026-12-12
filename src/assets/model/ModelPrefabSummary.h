#pragma once

#include <array>
#include <cstddef>
#include <string>

namespace sentwin::assets {

struct ModelPrefabSummary {
    std::string uuid;
    std::array<std::size_t, 4> counts{}; // Nodes, meshes, materials, slots.
    std::string diagnostic;
    auto operator<=>(const ModelPrefabSummary&) const = default;
};

} // namespace sentwin::assets
