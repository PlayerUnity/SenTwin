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
    DirectionalLightCastShadows = 0x0005'0003,
    DirectionalLightShadowStrength = 0x0005'0004,
    DirectionalLightShadowBias = 0x0005'0005,
    DirectionalLightShadowNormalBias = 0x0005'0006,
    DirectionalLightShadowDistance = 0x0005'0007,
    DirectionalLightShadowResolution = 0x0005'0008,
    ModelReference = 0x0003'0001,
    MeshRendererMeshReference = 0x0002'0001,
    MeshRendererMaterialReference = 0x0002'0002,
    BehaviorEnabled = 0x0006'0001,
    BehaviorAngularVelocity = 0x0006'0002,
    BehaviorUseLocalSpace = 0x0006'0003,
    BehaviorMoveSpeed = 0x0006'0004,
    BehaviorDirection = 0x0006'0005,
    BehaviorMoverLocalSpace = 0x0006'0006,
    BehaviorUseInputAxis = 0x0006'0007,
    BehaviorSpawnOnStart = 0x0006'0008,
    BehaviorSpawnInterval = 0x0006'0009,
    BehaviorMaxCount = 0x0006'000A,
};

} // namespace nexus::scene
