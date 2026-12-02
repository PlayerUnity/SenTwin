#include "MeshVertexStreams.h"

#include <initializer_list>
#include <utility>

namespace {

void set_error(std::string* error, const std::string& message) {
    if (error) {
        *error = message;
    }
}

bool validate_optional_stream(
    size_t vertex_count,
    size_t stream_size,
    const char* stream_name,
    std::string* error) {
    if (stream_size == 0 || stream_size == vertex_count) {
        return true;
    }

    set_error(error,
        std::string("Vertex stream '") + stream_name + "' has " +
        std::to_string(stream_size) + " elements; expected 0 or " +
        std::to_string(vertex_count));
    return false;
}

} // namespace

size_t MeshVertexStreams::vertex_count() const {
    return positions.size();
}

bool MeshVertexStreams::empty() const {
    return positions.empty();
}

bool MeshVertexStreams::validate(std::string* error) const {
    const size_t count = vertex_count();
    if (count == 0) {
        set_error(error, "Mesh positions cannot be empty");
        return false;
    }

    const std::initializer_list<std::pair<size_t, const char*>> streams{
        {normals.size(), "normals"},
        {tangents.size(), "tangents"},
        {texcoord0.size(), "texcoord0"},
        {texcoord1.size(), "texcoord1"},
        {colors0.size(), "colors0"},
        {bone_indices.size(), "bone_indices"},
        {bone_weights.size(), "bone_weights"},
    };

    for (const auto& [stream_size, stream_name] : streams) {
        if (!validate_optional_stream(count, stream_size, stream_name, error)) {
            return false;
        }
    }

    if (bone_indices.empty() != bone_weights.empty()) {
        set_error(error, "Bone indices and bone weights must either both exist or both be empty");
        return false;
    }

    return true;
}

bool CpuMeshGeometry::validate(std::string* error) const {
    if (!vertices.validate(error)) {
        return false;
    }

    if (topology != MeshTopology::Triangles) {
        set_error(error, "Only triangle topology is supported by SenTwin CPU mesh assets");
        return false;
    }

    if (indices.empty() || indices.size() % 3 != 0) {
        set_error(error, "Triangle mesh indices must be non-empty and divisible by three");
        return false;
    }

    const size_t count = vertices.vertex_count();
    for (uint32_t index : indices) {
        if (index >= count) {
            set_error(error, "Mesh index is outside the vertex range");
            return false;
        }
    }

    return true;
}
