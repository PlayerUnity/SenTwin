#pragma once

#include "GameObjectId.h"
#include "Material.h"
#include "Transform.h"
#include "../PrimitiveMeshFactory.h"
#include "../assets/AssetHandle.h"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

enum class GameObjectSnapshotKind : uint8_t {
    Empty,
    Primitive,
    Camera,
    DirectionalLight,
    Model,
};

struct PrimitiveComponentSnapshot {
    PrimitiveMeshType type = PrimitiveMeshType::Cube;
    AssetHandle material_ref;
    Material material;
};

struct CameraComponentSnapshot {
    float field_of_view_degrees = 45.0f;
    float near_plane = 0.1f;
    float far_plane = 10000.0f;
};

struct DirectionalLightComponentSnapshot {
    glm::vec3 color{1.0f, 0.96f, 0.84f};
    float intensity = 1.0f;
};

struct ModelComponentSnapshot { AssetHandle model_ref; };

struct GameObjectSnapshot {
    GameObjectId id;
    GameObjectId parent_id;
    std::size_t insertion_index = 0;
    std::string name = "GameObject";
    bool active = true;
    std::uint8_t layer = 0;
    Transform transform;
    GameObjectSnapshotKind kind = GameObjectSnapshotKind::Empty;
    std::optional<PrimitiveComponentSnapshot> primitive;
    std::optional<CameraComponentSnapshot> camera;
    std::optional<DirectionalLightComponentSnapshot> directional_light;
    std::optional<ModelComponentSnapshot> model;
    std::vector<GameObjectSnapshot> children;
};
