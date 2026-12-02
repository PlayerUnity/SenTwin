#pragma once
#include "HubTheme.h"
#include <array>
#include <algorithm>
#include <cmath>
namespace sentwin::hub {
enum class HubIcon : unsigned { Projects, Settings, Open, OpenLight, Create, Launch, Import, Scan, Search, Empty, Manage, Close, Chevron, Checked, Installs, Count };
struct HubIconTexture { ImTextureID texture = 0; float aspect = 1; ImVec2 source_size{16, 16}; };
inline std::array<HubIconTexture, static_cast<unsigned>(HubIcon::Count)> hub_icon_textures{};
inline ImVec2 HubIconNativeSize(HubIcon icon) {
    return HubTheme::px(hub_icon_textures[static_cast<unsigned>(icon)].source_size);
}
inline void DrawHubIcon(ImDrawList* draw, HubIcon icon, ImVec2 position, ImVec2 size, ImU32 tint = IM_COL32_WHITE) {
    const auto& resource = hub_icon_textures[static_cast<unsigned>(icon)];
    if (!draw || !resource.texture || size.x <= 0 || size.y <= 0) return;
    const float width = std::min(size.x, size.y * resource.aspect);
    const float height = width / resource.aspect;
    position.x += (size.x - width) * 0.5f;
    position.y += (size.y - height) * 0.5f;
    // Align both edges to physical pixels; half-pixel placement blends PNG texels.
    const ImVec2 end{std::round(position.x + width), std::round(position.y + height)};
    position = {std::round(position.x), std::round(position.y)};
    draw->AddImage(resource.texture, position, end, {0, 0}, {1, 1}, tint);
}
} // namespace sentwin::hub
