#pragma once

#include <cstdint>

namespace sentwin::editor {

enum class TransformCommandOperation : std::uint8_t {
    Position,
    Rotation,
    Scale,
    Reset,
};

} // namespace sentwin::editor
