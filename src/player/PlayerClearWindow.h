#pragma once
#include "PlayerRuntimeContext.h"
namespace nexus::player {
class PlayerSceneSession;
// Only the platform window and low-level Vulkan context/swapchain. No Editor host.
void run_player_clear_window(const PlayerRuntimeContext& context, PlayerSceneSession* session = nullptr);
}
