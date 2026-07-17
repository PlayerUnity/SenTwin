#include "PrimitiveMeshFactory.h"

MeshData PrimitiveMeshFactory::create(PrimitiveMeshType type) {
    switch (type) {
    case PrimitiveMeshType::Triangle:
        return create_triangle();
    case PrimitiveMeshType::Quad:
        return create_quad();
    case PrimitiveMeshType::Cube:
        return create_cube();
    }

    return create_triangle();
}

MeshData PrimitiveMeshFactory::create_triangle() {
    MeshData mesh{};
    mesh.vertices = {
        {{0.0f, -0.5f, 0.0f}, {1.0f, 0.2f, 0.2f}, {0.0f, 0.0f, 1.0f}},
        {{0.5f, 0.5f, 0.0f}, {0.2f, 1.0f, 0.2f}, {0.0f, 0.0f, 1.0f}},
        {{-0.5f, 0.5f, 0.0f}, {0.2f, 0.4f, 1.0f}, {0.0f, 0.0f, 1.0f}}
    };
    mesh.indices = {
        0, 1, 2
    };

    return mesh;
}

MeshData PrimitiveMeshFactory::create_quad() {
    MeshData mesh{};
    mesh.vertices = {
        {{-0.5f, -0.5f, 0.0f}, {1.0f, 0.2f, 0.2f}, {0.0f, 0.0f, 1.0f}},
        {{0.5f, -0.5f, 0.0f}, {0.2f, 1.0f, 0.2f}, {0.0f, 0.0f, 1.0f}},
        {{0.5f, 0.5f, 0.0f}, {0.2f, 0.4f, 1.0f}, {0.0f, 0.0f, 1.0f}},
        {{-0.5f, 0.5f, 0.0f}, {1.0f, 0.9f, 0.2f}, {0.0f, 0.0f, 1.0f}}
    };
    mesh.indices = {
        0, 1, 2,
        2, 3, 0
    };
        
    return mesh;
}

MeshData PrimitiveMeshFactory::create_cube() {
    MeshData mesh{};
    mesh.vertices = {
        {{-0.5f, -0.5f, 0.5f}, {0.95f, 0.20f, 0.20f}, {0.0f, 0.0f, 1.0f}},
        {{0.5f, -0.5f, 0.5f}, {0.95f, 0.20f, 0.20f}, {0.0f, 0.0f, 1.0f}},
        {{0.5f, 0.5f, 0.5f}, {0.95f, 0.20f, 0.20f}, {0.0f, 0.0f, 1.0f}},
        {{-0.5f, 0.5f, 0.5f}, {0.95f, 0.20f, 0.20f}, {0.0f, 0.0f, 1.0f}},

        {{0.5f, -0.5f, -0.5f}, {0.20f, 0.75f, 0.25f}, {0.0f, 0.0f, -1.0f}},
        {{-0.5f, -0.5f, -0.5f}, {0.20f, 0.75f, 0.25f}, {0.0f, 0.0f, -1.0f}},
        {{-0.5f, 0.5f, -0.5f}, {0.20f, 0.75f, 0.25f}, {0.0f, 0.0f, -1.0f}},
        {{0.5f, 0.5f, -0.5f}, {0.20f, 0.75f, 0.25f}, {0.0f, 0.0f, -1.0f}},

        {{-0.5f, -0.5f, -0.5f}, {0.20f, 0.45f, 1.00f}, {-1.0f, 0.0f, 0.0f}},
        {{-0.5f, -0.5f, 0.5f}, {0.20f, 0.45f, 1.00f}, {-1.0f, 0.0f, 0.0f}},
        {{-0.5f, 0.5f, 0.5f}, {0.20f, 0.45f, 1.00f}, {-1.0f, 0.0f, 0.0f}},
        {{-0.5f, 0.5f, -0.5f}, {0.20f, 0.45f, 1.00f}, {-1.0f, 0.0f, 0.0f}},

        {{0.5f, -0.5f, 0.5f}, {0.95f, 0.85f, 0.20f}, {1.0f, 0.0f, 0.0f}},
        {{0.5f, -0.5f, -0.5f}, {0.95f, 0.85f, 0.20f}, {1.0f, 0.0f, 0.0f}},
        {{0.5f, 0.5f, -0.5f}, {0.95f, 0.85f, 0.20f}, {1.0f, 0.0f, 0.0f}},
        {{0.5f, 0.5f, 0.5f}, {0.95f, 0.85f, 0.20f}, {1.0f, 0.0f, 0.0f}},

        {{-0.5f, 0.5f, 0.5f}, {0.80f, 0.30f, 0.95f}, {0.0f, 1.0f, 0.0f}},
        {{0.5f, 0.5f, 0.5f}, {0.80f, 0.30f, 0.95f}, {0.0f, 1.0f, 0.0f}},
        {{0.5f, 0.5f, -0.5f}, {0.80f, 0.30f, 0.95f}, {0.0f, 1.0f, 0.0f}},
        {{-0.5f, 0.5f, -0.5f}, {0.80f, 0.30f, 0.95f}, {0.0f, 1.0f, 0.0f}},

        {{-0.5f, -0.5f, -0.5f}, {0.20f, 0.90f, 0.90f}, {0.0f, -1.0f, 0.0f}},
        {{0.5f, -0.5f, -0.5f}, {0.20f, 0.90f, 0.90f}, {0.0f, -1.0f, 0.0f}},
        {{0.5f, -0.5f, 0.5f}, {0.20f, 0.90f, 0.90f}, {0.0f, -1.0f, 0.0f}},
        {{-0.5f, -0.5f, 0.5f}, {0.20f, 0.90f, 0.90f}, {0.0f, -1.0f, 0.0f}}
    };

    mesh.indices = {
        0, 1, 2, 2, 3, 0,
        4, 5, 6, 6, 7, 4,
        8, 9, 10, 10, 11, 8,
        12, 13, 14, 14, 15, 12,
        16, 17, 18, 18, 19, 16,
        20, 21, 22, 22, 23, 20
    };

    return mesh;
}
