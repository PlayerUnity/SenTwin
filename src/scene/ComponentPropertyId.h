#pragma once

#include <cstdint>

namespace nexus::scene {

// Stable serialized/editor identity, deliberately independent of the value
// types (and therefore of GLM).
enum class ComponentPropertyId : std::uint32_t {
    CameraFieldOfViewDegrees = 0x0004'0001,
    CameraNearPlane = 0x0004'0002,
    CameraFarPlane = 0x0004'0003,
    DirectionalLightColor = 0x0005'0001,
    DirectionalLightIntensity = 0x0005'0002,
    ModelReference = 0x0003'0001,
    MeshRendererMeshReference = 0x0002'0001,
    MeshRendererMaterialReference = 0x0002'0002,
};

} // namespace nexus::scene
