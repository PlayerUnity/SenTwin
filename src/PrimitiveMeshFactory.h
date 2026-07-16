#pragma once

#include "VulkanMesh.h"

struct MeshData {
    std::vector<Vertex> vertices;
    std::vector<uint16_t> indices;
};

enum class PrimitiveMeshType {
    Triangle,
    Quad,
    Cube
};

class PrimitiveMeshFactory {
public:
    static MeshData create(PrimitiveMeshType type);
    static MeshData create_triangle();
    static MeshData create_quad();
    static MeshData create_cube();
};
