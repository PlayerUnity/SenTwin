#pragma once

#include "../assets/MaterialAsset.h"
#include "Material.h"
#include "MeshAsset.h"
#include "Transform.h"

#include <string>

struct RenderObject {
    std::string name;
    MeshRef mesh;
    Transform transform;
    MaterialRef material_ref;
    Material material;
};
