#pragma once
#include <imgui.h>
#include <array>
#include <string_view>
#include <cmath>
#include <memory>
#include "../scene/Component.h"

namespace sentwin::editor::icons {
enum class EditorIcon {
    Play,
    Stop,
    Pause,
    Step,
    Hand,
    Move,
    Rotate,
    Scale,
    Grid,
    SceneLighting
};

// Draw only: uses the caller's current ImGui ID scope and existing atlas.
bool draw_icon_button(const char* id, EditorIcon icon, bool selected,
    const char* tooltip, const ImVec2& requested_size = ImVec2(0.0f, 0.0f), bool enabled = true);

struct Entry { std::string_view name; int x=0,y=0,w=0,h=0; };
inline std::unique_ptr<ImTextureData> texture;
inline std::array entries{
    Entry{"font"}, Entry{"gizmo_camera"}, Entry{"gizmo_light"}, Entry{"minus"},
    Entry{"model_3d"}, Entry{"model_expand_closed"}, Entry{"model_expand_open"},
    Entry{"picker"}, Entry{"plus"}, Entry{"readme"}, Entry{"remove"}, Entry{"script_c#"},
    Entry{"shader_frag"}, Entry{"shader_hlsl"}, Entry{"shader_vert"},
    Entry{"tool_move"}, Entry{"tool_none"}, Entry{"tool_rotate"}, Entry{"tool_scale"},
    Entry{"ui_button"}, Entry{"ui_image"}, Entry{"ui_text"}, Entry{"warning"},
    Entry{"components/component_transform"}, Entry{"components/component_camera"},
    Entry{"components/component_light"}, Entry{"components/component_meshrenderer"},
    Entry{"components/component_script"}, Entry{"components/component_boxcollider"},
    Entry{"components/component_spherecollider"}, Entry{"components/component_rigidbody"},
    Entry{"components/component_uicanvas"}, Entry{"components/component_uiimage"},
    Entry{"components/component_uitext"}, Entry{"components/component_uibutton"}
};
inline void reset() { for (auto& entry : entries) entry.x=entry.y=entry.w=entry.h=0; }
inline std::string_view component(ComponentType type) {
    switch (type) {
    case ComponentType::Transform:return "components/component_transform";
    case ComponentType::Camera:return "components/component_camera";
    case ComponentType::DirectionalLight:return "components/component_light";
    case ComponentType::PointLight:return "components/component_light";
    case ComponentType::SpotLight:return "components/component_light";
    case ComponentType::MeshRenderer:return "components/component_meshrenderer";
    case ComponentType::Model:return "model_3d";
    case ComponentType::Script:return "components/component_script";
    case ComponentType::BoxCollider:return "components/component_boxcollider";
    case ComponentType::SphereCollider:return "components/component_spherecollider";
    case ComponentType::Rigidbody:return "components/component_rigidbody";
    case ComponentType::UICanvas:return "components/component_uicanvas";
    case ComponentType::UIImage:return "components/component_uiimage";
    case ComponentType::UIText:return "components/component_uitext";
    case ComponentType::UIButton:return "components/component_uibutton";
    default:return {};
    }
}
inline bool draw(ImDrawList& list, ImVec2 origin, float size, std::string_view name) {
    if (!ImGui::GetCurrentContext() || !std::isfinite(size) || size <= 0 ||
        !std::isfinite(origin.x) || !std::isfinite(origin.y)) return false;
    for (const auto& entry : entries) if (entry.name == name) {
        if (!texture || entry.w<=0 || entry.h<=0) return false;
        // Separate immutable editor atlas: lazy CJK font repacking cannot alter
        // icon UVs already recorded earlier in this same frame.
        const float scale = size / float(entry.w > entry.h ? entry.w : entry.h);
        ImVec2 extent(entry.w * scale, entry.h * scale);
        ImVec2 p(origin.x + (size-extent.x)*.5f, origin.y + (size-extent.y)*.5f);
        list.AddImage(texture->GetTexRef(), p, ImVec2(p.x+extent.x,p.y+extent.y),
            ImVec2(float(entry.x)/texture->Width,float(entry.y)/texture->Height),
            ImVec2(float(entry.x+entry.w)/texture->Width,float(entry.y+entry.h)/texture->Height));
        return true;
    }
    return false;
}
}
