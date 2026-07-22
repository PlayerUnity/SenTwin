#pragma once

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

enum class MeshTopology : uint8_t {
    Triangles,
};

struct MeshVertexStreams {
    std::vector<glm::vec3> positions;
    std::vector<glm::vec3> normals;
    std::vector<glm::vec4> tangents;
    std::vector<glm::vec2> texcoord0;
    std::vector<glm::vec2> texcoord1;
    std::vector<glm::vec4> colors0;
    std::vector<glm::uvec4> bone_indices;
    std::vector<glm::vec4> bone_weights;

    size_t vertex_count() const;
    bool empty() const;
    bool validate(std::string* error = nullptr) const;
};

struct CpuMeshGeometry {
    MeshTopology topology = MeshTopology::Triangles;
    MeshVertexStreams vertices;
    std::vector<uint32_t> indices;

    bool validate(std::string* error = nullptr) const;
};
