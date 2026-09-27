#pragma once

#include "VulkanMesh.h"

struct MeshData {
    std::vector<Vertex> vertices;
    std::vector<uint16_t> indices;
};

enum class PrimitiveMeshType {
    Triangle,
    Quad,
    Cube,
    Sphere,
    Capsule,
    Cylinder,
    Plane
};

class PrimitiveMeshFactory {
public:
    static MeshData create(PrimitiveMeshType type);
    static MeshData create_triangle();
    static MeshData create_quad();
    static MeshData create_cube();
    static MeshData create_sphere();
    static MeshData create_capsule();
    static MeshData create_cylinder();
    static MeshData create_plane();
};
