#pragma once

#include <cstdint>

enum class CoordinateHandedness : uint8_t {
    RightHanded,
    LeftHanded,
};

enum class CoordinateAxis : uint8_t {
    PositiveX,
    PositiveY,
    PositiveZ,
    NegativeX,
    NegativeY,
    NegativeZ,
};

enum class FrontFaceWinding : uint8_t {
    CounterClockwise,
    Clockwise,
};

struct AssetCoordinateSystem {
    CoordinateHandedness handedness = CoordinateHandedness::RightHanded;
    CoordinateAxis up_axis = CoordinateAxis::PositiveY;
    CoordinateAxis forward_axis = CoordinateAxis::NegativeZ;
    FrontFaceWinding front_face = FrontFaceWinding::CounterClockwise;
    float meters_per_unit = 1.0f;
};

// All imported CPU assets must be converted to this space before Artifact output.
inline constexpr AssetCoordinateSystem kSenTwinAssetCoordinateSystem{};
