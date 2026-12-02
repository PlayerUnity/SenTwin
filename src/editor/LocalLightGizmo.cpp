#include "LocalLightGizmo.h"
#include "LocalLightGizmoGeometry.h"
#include "EditorTheme.h"
#include <algorithm>

namespace sentwin::editor {
void draw_local_light_gizmo(std::span<const scene::LocalLightRenderData> lights,
    const GameObjectId& selected, const math::CameraProjectionView& camera, const math::ScreenViewportRect& image) {
    if (!selected.valid()) return;
    auto first = std::lower_bound(lights.begin(),lights.end(),selected,
        [](const auto& light, const auto& id) { return light.game_object_id < id; });
    if (first == lights.end() || first->game_object_id != selected) return;
    const auto prepared = math::prepare_camera_projection(camera);
    if (!prepared) return;
    auto* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect({image.min_pixels.x,image.min_pixels.y},
        {image.min_pixels.x+image.size_pixels.x,image.min_pixels.y+image.size_pixels.y},true);
    // At most Point + Spot on a selected GameObject; no whole-scene traversal.
    for (;first != lights.end() && first->game_object_id == selected;++first) {
        const auto geometry = build_local_light_gizmo(*first);
        for (std::size_t i=0;i<geometry.count;++i) {
            const auto& line=geometry.lines[i];
            const auto a=math::world_to_screen(*prepared.value,image,line.from);
            const auto b=math::world_to_screen(*prepared.value,image,line.to);
            if (!a || !b || !a.value->in_front || !b.value->in_front ||
                !a.value->inside_depth || !b.value->inside_depth) continue;
            const auto token=line.part==LocalLightGizmoPart::Direction ? EditorTheme::ColorToken::Warning :
                line.part==LocalLightGizmoPart::InnerCone ? EditorTheme::ColorToken::TextMuted :
                first->kind==scene::LocalLightKind::Point ? EditorTheme::ColorToken::Accent : EditorTheme::ColorToken::Info;
            const auto color=ImGui::ColorConvertFloat4ToU32(EditorTheme::color(token));
            draw->AddLine({a.value->point.pixels.x,a.value->point.pixels.y},
                {b.value->point.pixels.x,b.value->point.pixels.y},color,EditorTheme::px(1.25f));
        }
    }
    draw->PopClipRect();
}
}
