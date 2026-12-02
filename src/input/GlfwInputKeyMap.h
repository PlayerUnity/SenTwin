#pragma once

#include "InputTypes.h"

namespace sentwin::input {

[[nodiscard]] SenTwinKey sentwin_key_from_glfw(int glfw_key) noexcept;
[[nodiscard]] int glfw_key_from_sentwin(SenTwinKey key) noexcept;

} // namespace sentwin::input
