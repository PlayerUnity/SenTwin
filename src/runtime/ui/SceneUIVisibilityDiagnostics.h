#pragma once
#include "UIVisibilityDiagnostics.h"
#include "SceneUIRectResolver.h"
#include "UIRuntimeLayoutSystem.h"
#include "../../scene/UIImageComponent.h"
#include "../../scene/UITextComponent.h"
#include <span>

namespace sentwin::runtime::ui {
// Diagnostic-only Scene read; called at most once a second. Retains no pointers.
inline UiVisibilityDiagnostics collect_ui_visibility_diagnostics(const Scene& scene,
    std::span<const UiLayoutEntry> entries, UiVisibilityDiagnostics out) {
    const auto reject = [&](UiVisibilityReason why) { ++out.rejected[static_cast<std::size_t>(why)]; };
    for (const auto& object : scene.game_objects()) {
        if (!object) continue;
        const bool active = scene.game_object_active_in_hierarchy(object->id());
        if (const auto* canvas = object->component<UICanvasComponent>()) {
            ++out.canvases;
            out.enabled_canvases += active && canvas->data().enabled;
        }
        if (object->component<UIRectComponent>()) {
            ++out.rects;
            out.valid_rects += resolve_scene_rect(scene, object->id(),
                {static_cast<float>(out.width), static_cast<float>(out.height)}).valid();
        }
        const auto* image = object->component<UIImageComponent>();
        const auto* text = object->component<UITextComponent>();
        out.images += image != nullptr; out.texts += text != nullptr;
        for (int kind = 0; kind < 2; ++kind) {
            if ((kind == 0 && !image) || (kind == 1 && !text)) continue;
            if (!active) { reject(UiVisibilityReason::Inactive); continue; }
            if (!(kind == 0 ? image->data().enabled : text->data().enabled)) {
                reject(UiVisibilityReason::DisabledGraphic); continue;
            }
            const auto resolved = resolve_scene_rect(scene, object->id(),
                {static_cast<float>(out.width), static_cast<float>(out.height)});
            if (!resolved.valid()) {
                reject(resolved.status == UiRectLayoutStatus::NoCanvas ? UiVisibilityReason::NoCanvas :
                    resolved.status == UiRectLayoutStatus::MissingRect ? UiVisibilityReason::MissingRect :
                    resolved.status == UiRectLayoutStatus::Inactive ? UiVisibilityReason::DisabledLayout : UiVisibilityReason::InvalidLayout);
                continue;
            }
            const float alpha = kind == 0 ? image->data().color.a * image->data().opacity : text->data().color.a;
            if (alpha <= 0) { reject(UiVisibilityReason::Transparent); continue; }
            if (kind == 1 && text->data().utf8_text.empty()) { reject(UiVisibilityReason::EmptyText); continue; }
            if (kind == 1 && !out.font_ready) { reject(UiVisibilityReason::FontUnavailable); continue; }
            if (out.stage == UiRenderStage::Recorded) {
                const auto found = std::find_if(entries.begin(), entries.end(), [&](const auto& e) { return e.game_object_id == object->id(); });
                if (found == entries.end() || found->screen_rect.size.x <= 0 || found->screen_rect.size.y <= 0 ||
                    found->clip_rect.size.x <= 0 || found->clip_rect.size.y <= 0) reject(UiVisibilityReason::Clipped);
            }
        }
    }
    return out;
}
}
