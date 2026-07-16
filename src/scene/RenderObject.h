#pragma once

#include "Material.h"
#include "MeshAsset.h"
#include "Transform.h"

#include <string>

struct RenderObject {
    std::string name;
    MeshRef mesh;
    Transform transform;
    Material material;
};
