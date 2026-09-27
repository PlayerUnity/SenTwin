#include "PrimitiveMeshFactory.h"

#include <cmath>

namespace {
constexpr float pi = 3.14159265358979323846f;
constexpr uint16_t segments = 24;

void append_ring(
    MeshData& mesh, float y, float radius, float normal_y,
    float normal_radius, float v) {
    for (uint16_t slice = 0; slice <= segments; ++slice) {
        const float angle = 2.0f * pi * float(slice) / float(segments);
        const float x = std::cos(angle);
        const float z = std::sin(angle);
        mesh.vertices.push_back(Vertex{
            {radius * x, y, radius * z},
            {1.0f, 1.0f, 1.0f},
            {normal_radius * x, normal_y, normal_radius * z},
            {float(slice) / float(segments), v},
            {0.0f, 0.0f}});
    }
}

void connect_rings(MeshData& mesh, uint16_t ring_count) {
    for (uint16_t ring = 0; ring + 1 < ring_count; ++ring) {
        for (uint16_t slice = 0; slice < segments; ++slice) {
            const uint16_t a = ring * (segments + 1) + slice;
            const uint16_t b = a + segments + 1;
            const uint16_t c = b + 1;
            const uint16_t d = a + 1;
            mesh.indices.insert(mesh.indices.end(), {a, c, b, a, d, c});
        }
    }
}
} // namespace

MeshData PrimitiveMeshFactory::create(PrimitiveMeshType type) {
    switch (type) {
    case PrimitiveMeshType::Triangle:
        return create_triangle();
    case PrimitiveMeshType::Quad:
        return create_quad();
    case PrimitiveMeshType::Cube:
        return create_cube();
    case PrimitiveMeshType::Sphere:
        return create_sphere();
    case PrimitiveMeshType::Capsule:
        return create_capsule();
    case PrimitiveMeshType::Cylinder:
        return create_cylinder();
    case PrimitiveMeshType::Plane:
        return create_plane();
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

MeshData PrimitiveMeshFactory::create_sphere() {
    MeshData mesh;
    constexpr uint16_t rings = 16;
    for (uint16_t ring = 0; ring <= rings; ++ring) {
        const float angle = pi * float(ring) / float(rings);
        append_ring(mesh, 0.5f * std::cos(angle),
            0.5f * std::sin(angle), std::cos(angle),
            std::sin(angle), float(ring) / float(rings));
    }
    connect_rings(mesh, rings + 1);
    return mesh;
}

MeshData PrimitiveMeshFactory::create_capsule() {
    MeshData mesh;
    constexpr uint16_t hemisphere_rings = 8;
    for (uint16_t ring = 0; ring <= hemisphere_rings; ++ring) {
        const float angle = 0.5f * pi * float(ring) /
            float(hemisphere_rings);
        const float y = 0.5f + 0.5f * std::cos(angle);
        append_ring(mesh, y, 0.5f * std::sin(angle),
            std::cos(angle), std::sin(angle), (1.0f - y) * 0.5f);
    }
    append_ring(mesh, -0.5f, 0.5f, 0.0f, 1.0f, 0.75f);
    for (uint16_t ring = 1; ring <= hemisphere_rings; ++ring) {
        const float angle = 0.5f * pi + 0.5f * pi * float(ring) /
            float(hemisphere_rings);
        const float y = -0.5f + 0.5f * std::cos(angle);
        append_ring(mesh, y, 0.5f * std::sin(angle),
            std::cos(angle), std::sin(angle), (1.0f - y) * 0.5f);
    }
    connect_rings(mesh, hemisphere_rings * 2 + 2);
    return mesh;
}

MeshData PrimitiveMeshFactory::create_cylinder() {
    MeshData mesh;
    append_ring(mesh, 0.5f, 0.5f, 0.0f, 1.0f, 0.0f);
    append_ring(mesh, -0.5f, 0.5f, 0.0f, 1.0f, 1.0f);
    connect_rings(mesh, 2);
    for (int top = 0; top < 2; ++top) {
        const float y = top == 0 ? 0.5f : -0.5f;
        const float ny = top == 0 ? 1.0f : -1.0f;
        const uint16_t center = static_cast<uint16_t>(mesh.vertices.size());
        mesh.vertices.push_back(Vertex{
            {0.0f, y, 0.0f}, {1.0f, 1.0f, 1.0f},
            {0.0f, ny, 0.0f}, {0.5f, 0.5f}, {0.0f, 0.0f}});
        const uint16_t first = static_cast<uint16_t>(mesh.vertices.size());
        for (uint16_t slice = 0; slice <= segments; ++slice) {
            const float angle = 2.0f * pi * float(slice) / float(segments);
            const float x = std::cos(angle);
            const float z = std::sin(angle);
            mesh.vertices.push_back(Vertex{
                {0.5f * x, y, 0.5f * z}, {1.0f, 1.0f, 1.0f},
                {0.0f, ny, 0.0f},
                {0.5f + 0.5f * x, 0.5f + 0.5f * z}, {0.0f, 0.0f}});
        }
        for (uint16_t slice = 0; slice < segments; ++slice) {
            if (top == 0)
                mesh.indices.insert(mesh.indices.end(),
                    {center, uint16_t(first + slice + 1),
                     uint16_t(first + slice)});
            else
                mesh.indices.insert(mesh.indices.end(),
                    {center, uint16_t(first + slice),
                     uint16_t(first + slice + 1)});
        }
    }
    return mesh;
}

MeshData PrimitiveMeshFactory::create_plane() {
    MeshData mesh;
    mesh.vertices = {
        {{-0.5f, 0.0f, -0.5f}, {1, 1, 1}, {0, 1, 0}, {0, 0}, {0, 0}},
        {{ 0.5f, 0.0f, -0.5f}, {1, 1, 1}, {0, 1, 0}, {1, 0}, {0, 0}},
        {{ 0.5f, 0.0f,  0.5f}, {1, 1, 1}, {0, 1, 0}, {1, 1}, {0, 0}},
        {{-0.5f, 0.0f,  0.5f}, {1, 1, 1}, {0, 1, 0}, {0, 1}, {0, 0}}};
    mesh.indices = {0, 2, 1, 0, 3, 2};
    return mesh;
}
