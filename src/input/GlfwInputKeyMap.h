#pragma once

#include "InputTypes.h"

namespace nexus::input {

[[nodiscard]] NexusKey nexus_key_from_glfw(int glfw_key) noexcept;
[[nodiscard]] int glfw_key_from_nexus(NexusKey key) noexcept;

} // namespace nexus::input
