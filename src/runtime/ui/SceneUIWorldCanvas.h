#pragma once
#include "UIWorldCanvasGeometry.h"
#include "../../scene/Scene.h"
#include "../../scene/UICanvasComponent.h"
#include "../../scene/TransformComponent.h"

namespace sentwin::runtime::ui {
// Read only, synchronous Scene adapter. Uses published world transforms; never
// refreshes the Scene or retains component pointers. Caller supplies current UiScope.
inline UiCanvasGeometryResult capture_scene_world_canvas(const Scene& scene, const UiScope& scope,
    const GameObjectId& id, std::uint64_t layout_generation) {
    const auto fail=[](UiCanvasGeometryStatus s){return UiCanvasGeometryResult{s,{}};};
    const auto* object=scene.game_object(id);
    const auto* canvas=object?object->component<UICanvasComponent>():nullptr;
    const auto* transform=object?object->component<TransformComponent>():nullptr;
    if(!canvas || !transform) return fail(UiCanvasGeometryStatus::TargetMissing);
    auto parent=object->parent_id();
    for(std::size_t depth=0;parent.valid();++depth) {
        if(depth>=scene.game_objects().size()) return fail(UiCanvasGeometryStatus::UnsupportedNesting);
        const auto* ancestor=scene.game_object(parent);
        if(!ancestor) return fail(UiCanvasGeometryStatus::TargetMissing);
        if(ancestor->component<UICanvasComponent>()) return fail(UiCanvasGeometryStatus::UnsupportedNesting);
        const auto* t=ancestor->component<TransformComponent>();
        if(t && (t->local_dirty()||t->world_dirty())) return fail(UiCanvasGeometryStatus::TransformNotPublished);
        parent=ancestor->parent_id();
    }
    // No nested Canvas is supported inside a World root, including Overlay children.
    for(const auto& candidate:scene.game_objects()) if(candidate && candidate->id()!=id && candidate->component<UICanvasComponent>()) {
        auto ancestor=candidate->parent_id();
        for(std::size_t depth=0;ancestor.valid() && depth<scene.game_objects().size();++depth) {
            if(ancestor==id) return fail(UiCanvasGeometryStatus::UnsupportedNesting);
            const auto* node=scene.game_object(ancestor);
            if(!node) break;
            ancestor=node->parent_id();
        }
    }
    if(transform->local_dirty()||transform->world_dirty()) return fail(UiCanvasGeometryStatus::TransformNotPublished);
    return build_world_canvas_geometry(canvas->data(),transform->world_transform(),scope,id,scene.lifetime_generation(),
        transform->world_generation(),layout_generation,scene.game_object_active_in_hierarchy(id));
}
}
