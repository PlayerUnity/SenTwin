#pragma once
#include "UICanvasComponent.h"
#include <nlohmann/json.hpp>

namespace sentwin::scene {
// Shared additive Canvas v2 fields for Scene and Prefab. No runtime state or ABI data.
inline void write_canvas_world_fields(nlohmann::json& json, const runtime::ui::UiCanvasData& data) {
    json["render_mode"] = data.render_mode == runtime::ui::UiCanvasRenderMode::WorldSpace
        ? "WorldSpace" : "ScreenSpaceOverlay";
    json["world_size"] = {data.world_size.x, data.world_size.y};
    json["world_pivot"] = {data.world_pivot.x, data.world_pivot.y};
    json["world_units_per_ui_unit"] = data.world_units_per_ui_unit;
    json["world_pointer_mode"] = data.world_pointer_mode == runtime::ui::UiWorldPointerMode::ColliderBlocking ? "ColliderBlocking" : "Disabled";
}
inline bool read_canvas_world_fields(const nlohmann::json& json, std::uint32_t version,
    runtime::ui::UiCanvasData& data) {
    using namespace runtime::ui;
    if (version != 1 && version != UICanvasComponent::kDataVersion) return false;
    const auto mode = json.value("render_mode", std::string{"ScreenSpaceOverlay"});
    if (mode == "ScreenSpaceOverlay") data.render_mode = UiCanvasRenderMode::ScreenSpaceOverlay;
    else if (mode == "WorldSpace" && version >= 2) data.render_mode = UiCanvasRenderMode::WorldSpace;
    else return false;
    const auto read_vec = [&](const char* name, UiVec2& v) {
        if (!json.contains(name)) return true;
        const auto& j = json.at(name);
        if (!j.is_array() || j.size() != 2 || !j[0].is_number() || !j[1].is_number()) return false;
        v = {j[0].get<float>(), j[1].get<float>()};
        return true;
    };
    if (version == 1 && (json.contains("world_size") || json.contains("world_pivot") ||
        json.contains("world_units_per_ui_unit") || json.contains("world_pointer_mode"))) return false;
    if (!read_vec("world_size", data.world_size) || !read_vec("world_pivot", data.world_pivot)) return false;
    data.world_units_per_ui_unit = json.value("world_units_per_ui_unit", .01f);
    const auto pointer = json.value("world_pointer_mode", std::string{"Disabled"});
    if(pointer == "Disabled") data.world_pointer_mode = UiWorldPointerMode::Disabled;
    else if(pointer == "ColliderBlocking") data.world_pointer_mode = UiWorldPointerMode::ColliderBlocking;
    else return false;
    return valid_canvas_data(data);
}
}
