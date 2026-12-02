#pragma once
#include "../scene/LocalLightRenderData.h"
#include <array>

namespace sentwin::editor {
enum class LocalLightGizmoPart { Range, InnerCone, Direction };
struct LocalLightGizmoLine {
    glm::vec3 from{}, to{};
    LocalLightGizmoPart part = LocalLightGizmoPart::Range;
};
struct LocalLightGizmoGeometry {
    std::array<LocalLightGizmoLine, 128> lines{};
    std::size_t count = 0;
};
// Value-only, bounded visualization. No mesh, Scene object, picking or command.
LocalLightGizmoGeometry build_local_light_gizmo(const scene::LocalLightRenderData& light);
}
