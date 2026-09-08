#pragma once

#include <cstdint>

namespace nexus::editor {

enum class TransformCommandOperation : std::uint8_t {
    Position,
    Rotation,
    Scale,
    Reset,
};

} // namespace nexus::editor
