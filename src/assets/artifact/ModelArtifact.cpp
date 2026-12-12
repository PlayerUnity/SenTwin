#include "ModelArtifact.h"
#include "../model/SkeletonAsset.h"
#include "../model/AnimationAsset.h"
#include "../../core/Utf8Path.h"

#include "ArtifactHeader.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <fstream>
#include <limits>
#include <nlohmann/json.hpp>
#include <type_traits>
#include <unordered_map>

namespace {

using json = nlohmann::json;
using namespace sentwin::assets;

thread_local ArtifactLoadStatistics* artifact_load_statistics = nullptr;
thread_local const ArtifactFileSnapshot* active_artifact_snapshot = nullptr;
constexpr uint32_t kGpuVertexStrideV4 =
    sizeof(float) * (3 + 3 + 3 + 2 + 2);

class ArtifactStatisticsScope {
public:
    explicit ArtifactStatisticsScope(ArtifactLoadStatistics* statistics)
        : previous_(artifact_load_statistics) {
        artifact_load_statistics = statistics;
    }
    ~ArtifactStatisticsScope() {
        artifact_load_statistics = previous_;
    }
private:
    ArtifactLoadStatistics* previous_ = nullptr;
};

class ArtifactFileScope {
public:
    ArtifactFileScope(
        const std::filesystem::path& path,
        std::string* error)
        : previous_(active_artifact_snapshot) {
        ArtifactFileReadMetrics metrics;
        valid_ = acquire_artifact_file_snapshot(
            path, snapshot_, &metrics, error);
        if (valid_) {
            active_artifact_snapshot = &snapshot_;
            if (artifact_load_statistics) {
                artifact_load_statistics->peak_read_buffer_bytes = std::max<uint64_t>(
                    artifact_load_statistics->peak_read_buffer_bytes, snapshot_.file_size);
                artifact_load_statistics->file_open_count +=
                    metrics.file_open_count;
                artifact_load_statistics->read_call_count +=
                    metrics.read_call_count;
                artifact_load_statistics->read_bytes +=
                    metrics.read_bytes;
                artifact_load_statistics->file_read_milliseconds +=
                    metrics.file_read_milliseconds;
                artifact_load_statistics->cache_lock_wait_milliseconds += metrics.lock_wait_milliseconds;
                artifact_load_statistics->file_cache_hit =
                    metrics.cache_hit;
            }
        }
    }
    ~ArtifactFileScope() {
        active_artifact_snapshot = previous_;
    }
    bool valid() const { return valid_; }
    const ArtifactFileSnapshot& snapshot() const { return snapshot_; }
private:
    const ArtifactFileSnapshot* previous_ = nullptr;
    ArtifactFileSnapshot snapshot_;
    bool valid_ = false;
};

bool snapshot_matches(const std::filesystem::path& path) {
    if (!active_artifact_snapshot)
        return false;
    return active_artifact_snapshot->path.lexically_normal() ==
        path.lexically_normal();
}

bool read_snapshot_range(
    const std::filesystem::path& path,
    uint64_t offset,
    uint64_t size,
    std::vector<uint8_t>& bytes,
    std::string* error) {
    if (!snapshot_matches(path) ||
        !active_artifact_snapshot->bytes) {
        if (error) *error = "Artifact read session is not active";
        return false;
    }
    const auto& source = *active_artifact_snapshot->bytes;
    if (offset > source.size() || size > source.size() - offset ||
        size > std::numeric_limits<size_t>::max()) {
        if (error) *error = "Artifact read range is invalid";
        return false;
    }
    bytes.assign(
        source.begin() + static_cast<size_t>(offset),
        source.begin() + static_cast<size_t>(offset + size));
    if (artifact_load_statistics)
        artifact_load_statistics->file_bytes_read += size;
    if (artifact_load_statistics && size) {
        artifact_load_statistics->copy_bytes += size;
        ++artifact_load_statistics->copy_count;
    }
    return true;
}

bool read_active_artifact_identity(
    const std::filesystem::path& path,
    ArtifactIdentity& identity,
    std::string* error) {
    if (!snapshot_matches(path) || !active_artifact_snapshot) {
        if (error) *error = "Artifact read session is not active";
        return false;
    }
    return read_artifact_identity(
        *active_artifact_snapshot, identity, error);
}

double elapsed_milliseconds(
    std::chrono::steady_clock::time_point started_at) {
    return std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - started_at).count();
}

void fail(std::string* error, const std::string& message) {
    if (error) *error = message;
}

json vec2(const glm::vec2& v) { return {v.x, v.y}; }
json vec3(const glm::vec3& v) { return {v.x, v.y, v.z}; }
json vec4(const glm::vec4& v) { return {v.x, v.y, v.z, v.w}; }
json uvec4(const glm::uvec4& v) { return {v.x, v.y, v.z, v.w}; }
json mat3(const glm::mat3& m) {
    json value = json::array();
    for (int c = 0; c < 3; ++c) for (int r = 0; r < 3; ++r) value.push_back(m[c][r]);
    return value;
}
json mat4(const glm::mat4& m) {
    json value = json::array();
    for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) value.push_back(m[c][r]);
    return value;
}
json bounds(const Aabb& b) {
    if (!b.valid()) {
        return {{"valid", false}};
    }
    return {
        {"valid", true},
        {"min", vec3(b.min)},
        {"max", vec3(b.max)}
    };
}

glm::vec2 as_vec2(const json& j) { return {j.at(0), j.at(1)}; }
glm::vec3 as_vec3(const json& j) { return {j.at(0), j.at(1), j.at(2)}; }
glm::vec4 as_vec4(const json& j) { return {j.at(0), j.at(1), j.at(2), j.at(3)}; }
glm::uvec4 as_uvec4(const json& j) { return {j.at(0), j.at(1), j.at(2), j.at(3)}; }
glm::mat3 as_mat3(const json& j) {
    glm::mat3 m(1.0f); size_t i = 0;
    for (int c = 0; c < 3; ++c) for (int r = 0; r < 3; ++r) m[c][r] = j.at(i++);
    return m;
}
glm::mat4 as_mat4(const json& j) {
    glm::mat4 m(1.0f); size_t i = 0;
    for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) m[c][r] = j.at(i++);
    return m;
}
Aabb as_bounds(const json& j) {
    const auto started_at = std::chrono::steady_clock::now();
    const auto finish = [](Aabb value) {
        if (artifact_load_statistics) {
            // Bounds decoding is deliberately reported separately from its
            // enclosing descriptor phase.
        }
        return value;
    };
    if (!j.is_object() || j.value("valid", true) == false ||
        !j.contains("min") || !j.contains("max") ||
        !j["min"].is_array() || !j["max"].is_array() ||
        j["min"].size() != 3 || j["max"].size() != 3) {
        const Aabb value = finish(Aabb::invalid());
        if (artifact_load_statistics)
            artifact_load_statistics->bounds_build_milliseconds +=
                elapsed_milliseconds(started_at);
        return value;
    }
    for (size_t component = 0; component < 3; ++component) {
        if (!j["min"][component].is_number() ||
            !j["max"][component].is_number()) {
            // v1 compatibility: nlohmann-json encoded +/-Infinity as null.
            const Aabb value = finish(Aabb::invalid());
            if (artifact_load_statistics)
                artifact_load_statistics->bounds_build_milliseconds +=
                    elapsed_milliseconds(started_at);
            return value;
        }
    }
    const Aabb value{
        as_vec3(j.at("min")), as_vec3(j.at("max"))};
    if (artifact_load_statistics)
        artifact_load_statistics->bounds_build_milliseconds +=
            elapsed_milliseconds(started_at);
    return value;
}
json handle(const AssetHandle& h) { return h.uuid; }
AssetHandle as_handle(const json& j) { return AssetHandle{j.get<std::string>()}; }

template<typename T, typename Convert>
json array_of(const std::vector<T>& values, Convert convert) {
    json result = json::array();
    for (const T& value : values) result.push_back(convert(value));
    return result;
}
template<typename T, typename Convert>
std::vector<T> vector_of(const json& values, Convert convert) {
    std::vector<T> result; result.reserve(values.size());
    for (const json& value : values) result.push_back(convert(value));
    return result;
}

json encode(const ModelAsset& a) {
    json nodes = json::array();
    for (const ModelNode& n : a.nodes) nodes.push_back({
        {"name", n.name}, {"parent", n.parent_index}, {"children", n.children},
        {"transform", mat4(n.local_transform)},
        {"meshes", array_of(n.mesh_refs, handle)}, {"sourcePath", n.source_node_path},
        {"localBounds", bounds(n.local_bounds)}, {"hierarchyBounds", bounds(n.hierarchy_bounds)}});
    return {{"sourcePath", sentwin::core::path_to_utf8(a.source_path)}, {"rootNode", a.root_node},
        {"nodes", nodes}, {"meshes", array_of(a.mesh_refs, handle)},
        {"materials", array_of(a.material_refs, handle)}, {"skeleton", handle(a.skeleton_ref)},
        {"importPolicyVersion", 1}, {"useImportedMaterials", a.use_imported_materials},
        {"materialRemaps", a.material_remaps},
        {"animations", array_of(a.animation_refs, handle)}, {"bounds", bounds(a.bounds)}};
}

json encode(const MeshAsset& a) {
    json submeshes = json::array();
    for (const SubMesh& s : a.submeshes) submeshes.push_back({
        {"firstIndex", s.first_index}, {"indexCount", s.index_count},
        {"baseVertex", s.base_vertex}, {"material", handle(s.material_ref)},
        {"bounds", bounds(s.bounds)}});
    const auto& v = a.geometry.vertices;
    return {{"topology", static_cast<uint8_t>(a.geometry.topology)},
        {"positions", array_of(v.positions, vec3)}, {"normals", array_of(v.normals, vec3)},
        {"tangents", array_of(v.tangents, vec4)}, {"texcoord0", array_of(v.texcoord0, vec2)},
        {"texcoord1", array_of(v.texcoord1, vec2)}, {"colors0", array_of(v.colors0, vec4)},
        {"boneIndices", array_of(v.bone_indices, uvec4)},
        {"boneWeights", array_of(v.bone_weights, vec4)}, {"indices", a.geometry.indices},
        {"submeshes", submeshes}, {"bounds", bounds(a.bounds)}};
}

json encode(const MaterialAsset& a) {
    json textures = json::array();
    for (const MaterialTextureBinding& t : a.textures) textures.push_back({
        {"semantic", static_cast<uint8_t>(t.semantic)}, {"texture", handle(t.texture_ref)},
        {"texcoord", t.texcoord_set}, {"uvTransform", mat3(t.uv_transform)},
        {"channels", {static_cast<uint8_t>(t.channels.red), static_cast<uint8_t>(t.channels.green),
            static_cast<uint8_t>(t.channels.blue), static_cast<uint8_t>(t.channels.alpha)}},
        {"strength", t.strength}});
    return {{"workflow", static_cast<uint8_t>(a.workflow)}, {"baseColor", vec4(a.base_color)},
        {"metallic", a.metallic}, {"roughness", a.roughness}, {"emissive", vec3(a.emissive)},
        {"normalScale", a.normal_scale}, {"occlusionStrength", a.occlusion_strength},
        {"alphaMode", static_cast<uint8_t>(a.alpha_mode)}, {"alphaCutoff", a.alpha_cutoff},
        {"doubleSided", a.double_sided}, {"useVertexColors", a.use_vertex_colors}, {"textures", textures}};
}

json encode(const TextureAsset& a) {
    json mips = json::array();
    for (const TextureMipLevel& m : a.mip_levels) mips.push_back({
        {"width", m.width}, {"height", m.height}, {"depth", m.depth}, {"layer", m.layer},
        {"level", m.mip_level}, {"offset", m.byte_offset}, {"size", m.byte_size}});
    std::vector<uint8_t> bytes(a.data.size());
    for (size_t i = 0; i < a.data.size(); ++i) bytes[i] = std::to_integer<uint8_t>(a.data[i]);
    return {{"sourcePath", sentwin::core::path_to_utf8(a.source_path)}, {"dimension", static_cast<uint8_t>(a.dimension)},
        {"usage", static_cast<uint8_t>(a.usage)}, {"colorSpace", static_cast<uint8_t>(a.color_space)},
        {"format", static_cast<uint8_t>(a.format)}, {"width", a.width}, {"height", a.height},
        {"depth", a.depth}, {"layers", a.array_layers}, {"mipCount", a.mip_count},
        {"sampler", {{"min", static_cast<uint8_t>(a.sampler.min_filter)},
            {"mag", static_cast<uint8_t>(a.sampler.mag_filter)}, {"mip", static_cast<uint8_t>(a.sampler.mip_filter)},
            {"u", static_cast<uint8_t>(a.sampler.address_u)}, {"v", static_cast<uint8_t>(a.sampler.address_v)},
            {"w", static_cast<uint8_t>(a.sampler.address_w)}, {"anisotropy", a.sampler.max_anisotropy}}},
        {"mips", mips}, {"data", bytes}};
}

void decode(const json& j, ModelAsset& a) {
    a.source_path = sentwin::core::path_from_utf8(
        j.at("sourcePath").get<std::string>());
    a.root_node = j.at("rootNode");
    a.nodes.clear();
    for (const json& x : j.at("nodes")) {
        ModelNode n; n.name=x.at("name"); n.parent_index=x.at("parent");
        n.children=x.at("children").get<std::vector<uint32_t>>(); n.local_transform=as_mat4(x.at("transform"));
        n.mesh_refs=vector_of<AssetHandle>(x.at("meshes"), as_handle); n.source_node_path=x.at("sourcePath");
        n.local_bounds=as_bounds(x.at("localBounds")); n.hierarchy_bounds=as_bounds(x.at("hierarchyBounds"));
        a.nodes.push_back(std::move(n));
    }
    a.mesh_refs=vector_of<AssetHandle>(j.at("meshes"), as_handle);
    a.material_refs=vector_of<AssetHandle>(j.at("materials"), as_handle);
    if (j.value("importPolicyVersion", 1) != 1) throw std::runtime_error("Unsupported model import policy");
    a.use_imported_materials = j.value("useImportedMaterials", true);
    a.material_remaps = j.value("materialRemaps", std::map<std::string, std::string>{});
    a.skeleton_ref=as_handle(j.at("skeleton"));
    a.animation_refs=vector_of<AssetHandle>(j.at("animations"), as_handle); a.bounds=as_bounds(j.at("bounds"));
}

void decode(const json& j, MeshAsset& a) {
    a.geometry.topology=static_cast<MeshTopology>(j.at("topology").get<uint8_t>()); auto& v=a.geometry.vertices;
    v.positions=vector_of<glm::vec3>(j.at("positions"), as_vec3); v.normals=vector_of<glm::vec3>(j.at("normals"), as_vec3);
    v.tangents=vector_of<glm::vec4>(j.at("tangents"), as_vec4); v.texcoord0=vector_of<glm::vec2>(j.at("texcoord0"), as_vec2);
    v.texcoord1=vector_of<glm::vec2>(j.at("texcoord1"), as_vec2); v.colors0=vector_of<glm::vec4>(j.at("colors0"), as_vec4);
    v.bone_indices=vector_of<glm::uvec4>(j.at("boneIndices"), as_uvec4); v.bone_weights=vector_of<glm::vec4>(j.at("boneWeights"), as_vec4);
    a.geometry.indices=j.at("indices").get<std::vector<uint32_t>>(); a.submeshes.clear();
    for (const json& x:j.at("submeshes")) { SubMesh s; s.first_index=x.at("firstIndex"); s.index_count=x.at("indexCount");
        s.base_vertex=x.at("baseVertex"); s.material_ref=as_handle(x.at("material")); s.bounds=as_bounds(x.at("bounds")); a.submeshes.push_back(s); }
    a.bounds=as_bounds(j.at("bounds"));
}

void decode(const json& j, MaterialAsset& a) {
    a.workflow=static_cast<MaterialWorkflow>(j.at("workflow").get<uint8_t>()); a.base_color=as_vec4(j.at("baseColor"));
    a.metallic=j.at("metallic"); a.roughness=j.at("roughness"); a.emissive=as_vec3(j.at("emissive"));
    a.normal_scale=j.at("normalScale"); a.occlusion_strength=j.at("occlusionStrength");
    a.alpha_mode=static_cast<AlphaMode>(j.at("alphaMode").get<uint8_t>()); a.alpha_cutoff=j.at("alphaCutoff");
    a.double_sided=j.at("doubleSided");
    // Old imported materials did not explicitly request vertex tinting. Do not
    // multiply DCC auxiliary (often black) color channels into their textures.
    a.use_vertex_colors=j.value("useVertexColors", false);
    a.textures.clear();
    for (const json& x:j.at("textures")) { MaterialTextureBinding t;
        t.semantic=static_cast<MaterialTextureSemantic>(x.at("semantic").get<uint8_t>()); t.texture_ref=as_handle(x.at("texture"));
        t.texcoord_set=x.at("texcoord"); t.uv_transform=as_mat3(x.at("uvTransform")); const json& c=x.at("channels");
        t.channels={static_cast<TextureComponent>(c.at(0).get<uint8_t>()),static_cast<TextureComponent>(c.at(1).get<uint8_t>()),
            static_cast<TextureComponent>(c.at(2).get<uint8_t>()),static_cast<TextureComponent>(c.at(3).get<uint8_t>())};
        t.strength=x.at("strength"); a.textures.push_back(t); }
}

void decode(const json& j, TextureAsset& a) {
    a.source_path=sentwin::core::path_from_utf8(
        j.at("sourcePath").get<std::string>());
    a.dimension=static_cast<TextureDimension>(j.at("dimension").get<uint8_t>());
    a.usage=static_cast<TextureUsage>(j.at("usage").get<uint8_t>()); a.color_space=static_cast<ColorSpace>(j.at("colorSpace").get<uint8_t>());
    a.format=static_cast<PixelFormat>(j.at("format").get<uint8_t>()); a.width=j.at("width"); a.height=j.at("height");
    a.depth=j.at("depth"); a.array_layers=j.at("layers"); a.mip_count=j.at("mipCount"); const json& s=j.at("sampler");
    a.sampler.min_filter=static_cast<TextureFilter>(s.at("min").get<uint8_t>()); a.sampler.mag_filter=static_cast<TextureFilter>(s.at("mag").get<uint8_t>());
    a.sampler.mip_filter=static_cast<TextureFilter>(s.at("mip").get<uint8_t>()); a.sampler.address_u=static_cast<TextureAddressMode>(s.at("u").get<uint8_t>());
    a.sampler.address_v=static_cast<TextureAddressMode>(s.at("v").get<uint8_t>()); a.sampler.address_w=static_cast<TextureAddressMode>(s.at("w").get<uint8_t>());
    a.sampler.max_anisotropy=s.at("anisotropy"); a.mip_levels.clear();
    for(const json& x:j.at("mips")) a.mip_levels.push_back({x.at("width"),x.at("height"),x.at("depth"),x.at("layer"),x.at("level"),x.at("offset"),x.at("size")});
    const auto bytes=j.at("data").get<std::vector<uint8_t>>(); a.data.resize(bytes.size());
    for(size_t i=0;i<bytes.size();++i) a.data[i]=static_cast<std::byte>(bytes[i]);
}

template<typename UInt> void append(std::vector<uint8_t>& out, UInt value) {
    for(size_t i=0;i<sizeof(UInt);++i) out.push_back(static_cast<uint8_t>(value >> (i*8)));
}
void append_string(std::vector<uint8_t>& out,const std::string& value) {
    append<uint32_t>(out,static_cast<uint32_t>(value.size())); out.insert(out.end(),value.begin(),value.end());
}

enum class BinarySectionKind : uint32_t {
    Descriptor = 1,
    Positions = 10,
    Normals = 11,
    Tangents = 12,
    Texcoord0 = 13,
    Texcoord1 = 14,
    Colors0 = 15,
    BoneIndices = 16,
    BoneWeights = 17,
    Indices = 18,
    LodIndices = 19,
    TextureData = 20,
    Meshlets = 21,
    MeshletVertices = 22,
    MeshletPrimitives = 23,
    ChunkPayload = 24,
};

struct BinarySection {
    BinarySectionKind kind{};
    uint64_t count = 0;
    std::vector<uint8_t> bytes;
};

struct BinarySectionLocation {
    uint32_t flags = 0;
    uint64_t offset = 0;
    uint64_t size = 0;
    uint64_t decoded_size = 0;
    uint64_t count = 0;
    uint32_t alignment = 0;
    uint16_t compression = 0;
    uint32_t checksum = 0;
};

constexpr uint64_t kSectionTableEntrySize = 52;
constexpr uint32_t kSectionRequired = 1;
constexpr uint32_t kSectionAlignment = 8;
constexpr uint32_t kMaximumSectionCount = 64;
static_assert(sizeof(glm::vec2) == sizeof(float) * 2);
static_assert(sizeof(glm::vec3) == sizeof(float) * 3);
static_assert(sizeof(glm::vec4) == sizeof(float) * 4);
static_assert(sizeof(glm::uvec4) == sizeof(uint32_t) * 4);

template<typename T>
BinarySection vector_section(
    BinarySectionKind kind,
    const std::vector<T>& values) {
    BinarySection section;
    section.kind = kind;
    section.count = values.size();
    section.bytes.resize(values.size() * sizeof(T));
    if (!section.bytes.empty()) {
        std::memcpy(
            section.bytes.data(), values.data(), section.bytes.size());
    }
    return section;
}

BinarySection json_section(const json& value) {
    BinarySection section;
    section.kind = BinarySectionKind::Descriptor;
    const std::string serialized = value.dump();
    section.count = serialized.size();
    section.bytes.assign(serialized.begin(), serialized.end());
    return section;
}

uint32_t crc32(const uint8_t* bytes, size_t size) {
    uint32_t crc = 0xffffffffu;
    for (size_t index = 0; index < size; ++index) {
        crc ^= bytes[index];
        for (uint32_t bit = 0; bit < 8; ++bit) {
            const uint32_t mask =
                0u - static_cast<uint32_t>(crc & 1u);
            crc = (crc >> 1u) ^ (0xedb88320u & mask);
        }
    }
    return ~crc;
}

uint64_t align_up(uint64_t value, uint32_t alignment) {
    return (value + alignment - 1) &
        ~static_cast<uint64_t>(alignment - 1);
}

struct BinaryMeshlet {
    uint32_t vertex_offset;
    uint32_t vertex_count;
    uint32_t primitive_offset;
    uint32_t primitive_count;
    float center[3];
    float radius;
    float cone_apex[3];
    float cone_axis[3];
    float cone_cutoff;
};

struct BinaryChunkVertex {
    glm::vec3 position{};
    glm::vec3 normal{};
    glm::vec4 tangent{};
    glm::vec2 texcoord0{};
    glm::vec2 texcoord1{};
    glm::vec4 color0{};
    glm::uvec4 bone_indices{};
    glm::vec4 bone_weights{};
    uint32_t stream_mask = 0;
};

uint32_t crc32(const uint8_t* bytes, size_t size);

struct ChunkPayloadBuild {
    std::vector<uint8_t> bytes;
    std::vector<MeshChunkPayloadRanges> ranges;
};

json payload_range(const MeshChunkPayloadRange& range) {
    return {
        {"offset", range.offset},
        {"size", range.size},
        {"count", range.count},
        {"alignment", range.alignment},
        {"checksum", range.checksum},
    };
}

template<typename T>
void append_chunk_payload(
    ChunkPayloadBuild& payload,
    const std::vector<T>& values,
    MeshChunkPayloadRange& range,
    uint32_t alignment = 16) {
    const uint64_t offset = align_up(payload.bytes.size(), alignment);
    payload.bytes.resize(static_cast<size_t>(offset), 0);
    range.offset = offset;
    range.size = values.size() * sizeof(T);
    range.count = values.size();
    range.alignment = alignment;
    const auto* source =
        reinterpret_cast<const uint8_t*>(values.data());
    range.checksum = crc32(source, static_cast<size_t>(range.size));
    if (range.size > 0) {
        payload.bytes.insert(
            payload.bytes.end(), source, source + range.size);
    }
}

void append_chunk_vertices(
    ChunkPayloadBuild& payload,
    const std::vector<BinaryChunkVertex>& vertices,
    MeshChunkPayloadRange& range) {
    constexpr uint32_t alignment = 16;
    const uint64_t offset = align_up(payload.bytes.size(), alignment);
    payload.bytes.resize(static_cast<size_t>(offset), 0);
    std::vector<uint8_t> encoded;
    const uint32_t mask =
        vertices.empty() ? 0 : vertices.front().stream_mask;
    append<uint32_t>(encoded, mask);
    append<uint32_t>(
        encoded, static_cast<uint32_t>(vertices.size()));
    const auto append_member = [&]<typename T>(
        T BinaryChunkVertex::* member) {
        for (const BinaryChunkVertex& vertex : vertices) {
            const T& value = vertex.*member;
            const auto* begin =
                reinterpret_cast<const uint8_t*>(&value);
            encoded.insert(
                encoded.end(), begin, begin + sizeof(T));
        }
    };
    if (mask & 1u) append_member(&BinaryChunkVertex::position);
    if (mask & (1u << 1))
        append_member(&BinaryChunkVertex::normal);
    if (mask & (1u << 2))
        append_member(&BinaryChunkVertex::tangent);
    if (mask & (1u << 3))
        append_member(&BinaryChunkVertex::texcoord0);
    if (mask & (1u << 4))
        append_member(&BinaryChunkVertex::texcoord1);
    if (mask & (1u << 5))
        append_member(&BinaryChunkVertex::color0);
    if (mask & (1u << 6))
        append_member(&BinaryChunkVertex::bone_indices);
    if (mask & (1u << 7))
        append_member(&BinaryChunkVertex::bone_weights);
    range.offset = offset;
    range.size = encoded.size();
    range.count = vertices.size();
    range.alignment = alignment;
    range.checksum = crc32(encoded.data(), encoded.size());
    payload.bytes.insert(
        payload.bytes.end(), encoded.begin(), encoded.end());
}

ChunkPayloadBuild build_chunk_payload(const MeshAsset& asset) {
    ChunkPayloadBuild result;
    result.ranges.resize(asset.chunks.size());
    const MeshVertexStreams& streams = asset.geometry.vertices;
    for (size_t chunk_index = 0;
         chunk_index < asset.chunks.size();
         ++chunk_index) {
        const MeshChunk& chunk = asset.chunks[chunk_index];
        std::unordered_map<uint32_t, uint32_t> remap;
        std::vector<BinaryChunkVertex> vertices;
        std::vector<uint32_t> indices;
        std::vector<uint32_t> lod_indices;
        std::vector<BinaryMeshlet> meshlets;
        std::vector<uint32_t> meshlet_vertices;
        std::vector<uint8_t> meshlet_primitives;
        const auto local_vertex = [&](uint32_t global) {
            auto [found, inserted] = remap.emplace(
                global, static_cast<uint32_t>(vertices.size()));
            if (inserted) {
                BinaryChunkVertex vertex;
                vertex.position = streams.positions.at(global);
                vertex.stream_mask = 1u;
                if (!streams.normals.empty()) {
                    vertex.normal = streams.normals.at(global);
                    vertex.stream_mask |= 1u << 1;
                }
                if (!streams.tangents.empty()) {
                    vertex.tangent = streams.tangents.at(global);
                    vertex.stream_mask |= 1u << 2;
                }
                if (!streams.texcoord0.empty()) {
                    vertex.texcoord0 = streams.texcoord0.at(global);
                    vertex.stream_mask |= 1u << 3;
                }
                if (!streams.texcoord1.empty()) {
                    vertex.texcoord1 = streams.texcoord1.at(global);
                    vertex.stream_mask |= 1u << 4;
                }
                if (!streams.colors0.empty()) {
                    vertex.color0 = streams.colors0.at(global);
                    vertex.stream_mask |= 1u << 5;
                }
                if (!streams.bone_indices.empty()) {
                    vertex.bone_indices =
                        streams.bone_indices.at(global);
                    vertex.stream_mask |= 1u << 6;
                }
                if (!streams.bone_weights.empty()) {
                    vertex.bone_weights =
                        streams.bone_weights.at(global);
                    vertex.stream_mask |= 1u << 7;
                }
                vertices.push_back(vertex);
            }
            return found->second;
        };
        for (uint32_t offset = 0;
             offset < chunk.index_count;
             ++offset) {
            indices.push_back(local_vertex(
                asset.geometry.indices.at(
                    chunk.first_index + offset)));
        }
        for (const MeshChunk::Lod& lod : chunk.lods) {
            const uint32_t vertex_base =
                static_cast<uint32_t>(meshlet_vertices.size());
            const uint32_t primitive_base =
                static_cast<uint32_t>(meshlet_primitives.size());
            for (uint32_t offset = 0;
                 offset < lod.index_count;
                 ++offset) {
                lod_indices.push_back(local_vertex(
                    asset.lod_indices.at(
                        lod.first_index + offset)));
            }
            for (uint32_t global : lod.meshlet_vertices)
                meshlet_vertices.push_back(local_vertex(global));
            meshlet_primitives.insert(
                meshlet_primitives.end(),
                lod.meshlet_primitives.begin(),
                lod.meshlet_primitives.end());
            for (const MeshChunk::Meshlet& source : lod.meshlets) {
                meshlets.push_back({
                    vertex_base + source.vertex_offset,
                    source.vertex_count,
                    primitive_base + source.primitive_offset,
                    source.primitive_count,
                    {source.center.x, source.center.y, source.center.z},
                    source.radius,
                    {source.cone_apex.x, source.cone_apex.y,
                     source.cone_apex.z},
                    {source.cone_axis.x, source.cone_axis.y,
                     source.cone_axis.z},
                    source.cone_cutoff,
                });
            }
        }
        MeshChunkPayloadRanges& ranges = result.ranges[chunk_index];
        append_chunk_vertices(result, vertices, ranges.vertex);
        append_chunk_payload(result, indices, ranges.index);
        append_chunk_payload(result, lod_indices, ranges.lod);
        append_chunk_payload(result, meshlets, ranges.meshlet);
        append_chunk_payload(
            result, meshlet_vertices,
            ranges.meshlet_vertex_remap);
        append_chunk_payload(
            result, meshlet_primitives,
            ranges.meshlet_primitive);
    }
    return result;
}

json mesh_descriptor(
    const MeshAsset& asset,
    std::vector<BinaryMeshlet>& meshlets,
    std::vector<uint32_t>& meshlet_vertices,
    std::vector<uint8_t>& meshlet_primitives,
    const std::vector<MeshChunkPayloadRanges>& chunk_ranges) {
    json submeshes = json::array();
    for (const SubMesh& submesh : asset.submeshes) {
        submeshes.push_back({
            {"firstIndex", submesh.first_index},
            {"indexCount", submesh.index_count},
            {"baseVertex", submesh.base_vertex},
            {"material", handle(submesh.material_ref)},
            {"bounds", bounds(submesh.bounds)}
        });
    }
    json chunks = json::array();
    for (size_t chunk_index = 0;
         chunk_index < asset.chunks.size();
         ++chunk_index) {
        const MeshChunk& chunk = asset.chunks[chunk_index];
        json lods = json::array();
        for (const MeshChunk::Lod& lod : chunk.lods) {
            const uint64_t meshlet_offset = meshlets.size();
            const uint64_t vertex_offset = meshlet_vertices.size();
            const uint64_t primitive_offset = meshlet_primitives.size();
            for (const MeshChunk::Meshlet& source : lod.meshlets) {
                meshlets.push_back({
                    static_cast<uint32_t>(
                        vertex_offset + source.vertex_offset),
                    source.vertex_count,
                    static_cast<uint32_t>(
                        primitive_offset + source.primitive_offset),
                    source.primitive_count,
                    {source.center.x, source.center.y, source.center.z},
                    source.radius,
                    {source.cone_apex.x, source.cone_apex.y,
                     source.cone_apex.z},
                    {source.cone_axis.x, source.cone_axis.y,
                     source.cone_axis.z},
                    source.cone_cutoff,
                });
            }
            meshlet_vertices.insert(
                meshlet_vertices.end(),
                lod.meshlet_vertices.begin(),
                lod.meshlet_vertices.end());
            meshlet_primitives.insert(
                meshlet_primitives.end(),
                lod.meshlet_primitives.begin(),
                lod.meshlet_primitives.end());
            lods.push_back({
                {"level", lod.level},
                {"firstIndex", lod.first_index},
                {"indexCount", lod.index_count},
                {"geometricError", lod.geometric_error},
                {"meshletOffset", meshlet_offset},
                {"meshletCount", lod.meshlets.size()},
                {"meshletVertexOffset", vertex_offset},
                {"meshletVertexCount", lod.meshlet_vertices.size()},
                {"meshletPrimitiveOffset", primitive_offset},
                {"meshletPrimitiveCount", lod.meshlet_primitives.size()}
            });
        }
        chunks.push_back({
            {"firstIndex", chunk.first_index},
            {"indexCount", chunk.index_count},
            {"submeshIndex", chunk.submesh_index},
            {"uniqueVertexCount", chunk.unique_vertex_count},
            {"material", handle(chunk.material_ref)},
            {"bounds", bounds(chunk.bounds)},
            {"lods", std::move(lods)},
            {"payloadRanges", {
                {"vertex", payload_range(
                    chunk_ranges.at(chunk_index).vertex)},
                {"index", payload_range(
                    chunk_ranges.at(chunk_index).index)},
                {"lod", payload_range(
                    chunk_ranges.at(chunk_index).lod)},
                {"meshlet", payload_range(
                    chunk_ranges.at(chunk_index).meshlet)},
                {"meshletVertexRemap", payload_range(
                    chunk_ranges.at(chunk_index).
                        meshlet_vertex_remap)},
                {"meshletPrimitive", payload_range(
                    chunk_ranges.at(chunk_index).
                        meshlet_primitive)},
            }}
        });
    }
    return {
        {"topology", static_cast<uint8_t>(asset.geometry.topology)},
        {"gpuLayout", {
            {"version", kGpuMeshArtifactLayoutVersion},
            {"vertexBuffers", 1},
            {"indexBuffers", 1},
            {"meshletDataBuffers", 3},
            {"indirectBuffers", 1},
            {"texcoordSets", 2},
            {"vertexStride", kGpuVertexStrideV4},
            {"rangeAddressing", "offset-count"}
        }},
        {"submeshes", std::move(submeshes)},
        {"chunks", std::move(chunks)},
        {"bounds", bounds(asset.bounds)}
    };
}

json texture_descriptor(const TextureAsset& asset) {
    json mips = json::array();
    for (const TextureMipLevel& mip : asset.mip_levels) {
        mips.push_back({
            {"width", mip.width}, {"height", mip.height},
            {"depth", mip.depth}, {"layer", mip.layer},
            {"level", mip.mip_level}, {"offset", mip.byte_offset},
            {"size", mip.byte_size}
        });
    }
    return {
        {"sourcePath", sentwin::core::path_to_utf8(asset.source_path)},
        {"dimension", static_cast<uint8_t>(asset.dimension)},
        {"usage", static_cast<uint8_t>(asset.usage)},
        {"colorSpace", static_cast<uint8_t>(asset.color_space)},
        {"format", static_cast<uint8_t>(asset.format)},
        {"width", asset.width}, {"height", asset.height},
        {"depth", asset.depth}, {"layers", asset.array_layers},
        {"mipCount", asset.mip_count},
        {"sampler", {
            {"min", static_cast<uint8_t>(asset.sampler.min_filter)},
            {"mag", static_cast<uint8_t>(asset.sampler.mag_filter)},
            {"mip", static_cast<uint8_t>(asset.sampler.mip_filter)},
            {"u", static_cast<uint8_t>(asset.sampler.address_u)},
            {"v", static_cast<uint8_t>(asset.sampler.address_v)},
            {"w", static_cast<uint8_t>(asset.sampler.address_w)},
            {"anisotropy", asset.sampler.max_anisotropy}
        }},
        {"mips", std::move(mips)}
    };
}

bool write_binary_sections(
    const std::string& uuid,
    const std::string& name,
    AssetType type,
    uint32_t format_version,
    const char* extension,
    const std::filesystem::path& path,
    const std::vector<BinarySection>& sections,
    std::string* error) {
    if (path.extension() != extension) {
        fail(error, "Artifact file extension does not match asset type");
        return false;
    }
    if (sections.empty() ||
        sections.size() > kMaximumSectionCount ||
        sections.size() > std::numeric_limits<uint32_t>::max()) {
        fail(error, "Binary Artifact section count is invalid");
        return false;
    }

    std::vector<uint8_t> metadata;
    append_string(metadata, uuid);
    append_string(metadata, name);
    const uint64_t table_offset = kArtifactHeaderSizeV1 + metadata.size();
    const uint64_t table_size =
        sections.size() * kSectionTableEntrySize;
    const uint64_t data_begin = table_offset + table_size;
    uint64_t data_offset = data_begin;
    std::vector<uint8_t> table;
    std::vector<uint8_t> payload;
    for (const BinarySection& section : sections) {
        const uint64_t aligned_offset =
            align_up(data_offset, kSectionAlignment);
        payload.resize(static_cast<size_t>(
            aligned_offset - data_begin), 0);
        append<uint32_t>(table, static_cast<uint32_t>(section.kind));
        append<uint32_t>(table, kSectionRequired);
        append<uint64_t>(table, aligned_offset);
        append<uint64_t>(table, section.bytes.size());
        append<uint64_t>(table, section.bytes.size());
        append<uint64_t>(table, section.count);
        append<uint32_t>(table, kSectionAlignment);
        append<uint16_t>(table, 0);
        append<uint16_t>(table, 0);
        append<uint32_t>(table, crc32(
            section.bytes.data(), section.bytes.size()));
        payload.insert(
            payload.end(), section.bytes.begin(), section.bytes.end());
        data_offset = aligned_offset + section.bytes.size();
    }

    std::vector<uint8_t> header;
    header.insert(
        header.end(), kArtifactMagic.begin(), kArtifactMagic.end());
    append(header, kArtifactEndianMarker);
    append(header, kArtifactHeaderVersion);
    append(header, artifact_asset_type_code(type));
    append<uint32_t>(header, format_version);
    append<uint32_t>(header, 0);
    append(header, kArtifactHeaderSizeV1);
    append(header, data_begin + payload.size());
    append<uint64_t>(header, kArtifactHeaderSizeV1);
    append<uint64_t>(header, metadata.size());
    append<uint64_t>(header, table_offset);
    append<uint32_t>(header, static_cast<uint32_t>(sections.size()));
    append<uint32_t>(header, 0);
    header.resize(kArtifactHeaderSizeV1, 0);

    std::error_code filesystem_error;
    std::filesystem::create_directories(
        path.parent_path(), filesystem_error);
    if (filesystem_error) {
        fail(error, filesystem_error.message());
        return false;
    }
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) {
        fail(error, "Cannot create Artifact file");
        return false;
    }
    file.write(
        reinterpret_cast<const char*>(header.data()), header.size());
    file.write(
        reinterpret_cast<const char*>(metadata.data()), metadata.size());
    file.write(reinterpret_cast<const char*>(table.data()), table.size());
    file.write(
        reinterpret_cast<const char*>(payload.data()),
        static_cast<std::streamsize>(payload.size()));
    if (!file) {
        fail(error, "Cannot write binary Artifact file");
        return false;
    }
    return true;
}

template<typename UInt>
bool read_integer(
    const std::vector<uint8_t>& bytes,
    size_t& cursor,
    UInt& value) {
    static_assert(std::is_unsigned_v<UInt>);
    if (cursor > bytes.size() ||
        bytes.size() - cursor < sizeof(UInt)) return false;
    value = 0;
    for (size_t byte = 0; byte < sizeof(UInt); ++byte) {
        value |= static_cast<UInt>(bytes[cursor + byte]) << (byte * 8);
    }
    cursor += sizeof(UInt);
    return true;
}

bool read_section_table(
    const std::filesystem::path& path,
    const ArtifactIdentity& identity,
    std::unordered_map<uint32_t, BinarySectionLocation>& locations,
    std::string* error) {
    const uint64_t table_size =
        static_cast<uint64_t>(identity.header.section_count) *
        kSectionTableEntrySize;
    if (identity.header.section_count == 0 ||
        identity.header.section_count > kMaximumSectionCount) {
        fail(error, "Binary Artifact section count is invalid");
        return false;
    }
    if (identity.header.section_table_offset >
            identity.header.file_size ||
        table_size > identity.header.file_size -
            identity.header.section_table_offset) {
        fail(error, "Binary Artifact section table range is invalid");
        return false;
    }
    const uint64_t section_data_begin =
        identity.header.section_table_offset + table_size;
    std::vector<uint8_t> table(static_cast<size_t>(table_size));
    if (!read_snapshot_range(
            path, identity.header.section_table_offset,
            table_size, table, error)) {
        fail(error, "Binary Artifact section table is truncated");
        return false;
    }

    const auto parse_started = std::chrono::steady_clock::now();
    size_t cursor = 0;
    for (uint32_t index = 0;
         index < identity.header.section_count; ++index) {
        uint32_t kind = 0;
        uint16_t reserved = 0;
        BinarySectionLocation location;
        if (!read_integer(table, cursor, kind) ||
            !read_integer(table, cursor, location.flags) ||
            !read_integer(table, cursor, location.offset) ||
            !read_integer(table, cursor, location.size) ||
            !read_integer(table, cursor, location.decoded_size) ||
            !read_integer(table, cursor, location.count) ||
            !read_integer(table, cursor, location.alignment) ||
            !read_integer(table, cursor, location.compression) ||
            !read_integer(table, cursor, reserved) ||
            !read_integer(table, cursor, location.checksum)) {
            fail(error, "Binary Artifact section entry is truncated");
            return false;
        }
        if (kind == 0 || locations.contains(kind) ||
            location.offset < section_data_begin ||
            location.offset > identity.header.file_size ||
            location.size > identity.header.file_size - location.offset ||
            location.decoded_size != location.size ||
            location.compression != 0 || reserved != 0 ||
            location.alignment == 0 ||
            (location.alignment & (location.alignment - 1)) != 0 ||
            location.offset % location.alignment != 0) {
            fail(error, "Binary Artifact section entry is invalid");
            return false;
        }
        locations.emplace(kind, location);
    }
    std::vector<std::pair<uint64_t, uint64_t>> ranges;
    ranges.reserve(locations.size());
    for (const auto& [kind, location] : locations) {
        (void)kind;
        ranges.emplace_back(
            location.offset, location.offset + location.size);
    }
    std::sort(ranges.begin(), ranges.end());
    for (size_t index = 1; index < ranges.size(); ++index) {
        if (ranges[index].first < ranges[index - 1].second) {
            fail(error, "Binary Artifact sections overlap");
            return false;
        }
    }
    if (artifact_load_statistics)
        artifact_load_statistics->metadata_parse_milliseconds +=
            elapsed_milliseconds(parse_started);
    return true;
}

bool read_section_bytes(
    const std::filesystem::path& path,
    const BinarySectionLocation& location,
    std::vector<uint8_t>& bytes,
    std::string* error) {
    if (location.size > std::numeric_limits<size_t>::max() ||
        location.size >
            static_cast<uint64_t>(
                std::numeric_limits<std::streamsize>::max())) {
        fail(error, "Binary Artifact section is too large for this platform");
        return false;
    }
    if (!read_snapshot_range(
            path, location.offset, location.size, bytes, error)) {
        fail(error, "Binary Artifact section is truncated");
        return false;
    }
    const bool checksum_cached =
        artifact_range_checksum_cached(
            *active_artifact_snapshot, location.offset,
            location.size, location.checksum);
    if (!checksum_cached &&
        crc32(bytes.data(), bytes.size()) != location.checksum) {
        fail(error, "Binary Artifact section checksum does not match");
        return false;
    }
    if (!checksum_cached)
        cache_artifact_range_checksum(
            *active_artifact_snapshot, location.offset,
            location.size, location.checksum);
    return true;
}

template<typename T>
bool read_vector_section(
    const std::filesystem::path& path,
    const std::unordered_map<uint32_t, BinarySectionLocation>& locations,
    BinarySectionKind kind,
    std::vector<T>& values,
    std::string* error) {
    const auto found = locations.find(static_cast<uint32_t>(kind));
    if (found == locations.end()) {
        values.clear();
        return true;
    }
    if (found->second.count > std::numeric_limits<size_t>::max() ||
        found->second.count >
            std::numeric_limits<uint64_t>::max() / sizeof(T) ||
        found->second.count * sizeof(T) != found->second.size) {
        fail(error, "Binary Artifact vertex stream layout is incompatible");
        return false;
    }
    std::vector<uint8_t> bytes;
    if (!read_section_bytes(path, found->second, bytes, error))
        return false;
    const auto deserialize_started = std::chrono::steady_clock::now();
    values.resize(static_cast<size_t>(found->second.count));
    if (!bytes.empty())
        std::memcpy(values.data(), bytes.data(), bytes.size());
    if (artifact_load_statistics) {
        double* phase = &artifact_load_statistics->mesh_deserialize_milliseconds;
        if (kind == BinarySectionKind::LodIndices)
            phase = &artifact_load_statistics->lod_deserialize_milliseconds;
        else if (kind == BinarySectionKind::Meshlets ||
                 kind == BinarySectionKind::MeshletVertices ||
                 kind == BinarySectionKind::MeshletPrimitives)
            phase = &artifact_load_statistics->meshlet_deserialize_milliseconds;
        *phase += elapsed_milliseconds(deserialize_started);
    }
    return true;
}
template<typename T> bool write_impl(const T& a, AssetType type, const char* extension,
    const std::filesystem::path& path, std::string* error) {
    std::string validation; if(!a.validate(&validation)){fail(error,validation);return false;}
    if(path.extension()!=extension){fail(error,"Artifact file extension does not match asset type");return false;}
    std::vector<uint8_t> metadata; append_string(metadata,a.handle.uuid); append_string(metadata,a.name);
    const std::string payload=encode(a).dump();
    const uint64_t payload_offset=kArtifactHeaderSizeV1+metadata.size();
    const uint64_t file_size=payload_offset+payload.size(); std::vector<uint8_t> header;
    header.insert(header.end(),kArtifactMagic.begin(),kArtifactMagic.end()); append(header,kArtifactEndianMarker);
    append(header,kArtifactHeaderVersion); append(header,artifact_asset_type_code(type)); append<uint32_t>(header,1);
    append<uint32_t>(header,0); append(header,kArtifactHeaderSizeV1); append(header,file_size);
    append<uint64_t>(header,kArtifactHeaderSizeV1); append<uint64_t>(header,metadata.size());
    append<uint64_t>(header,payload_offset); append<uint32_t>(header,1); append<uint32_t>(header,0);
    header.resize(kArtifactHeaderSizeV1,0); std::error_code ec; std::filesystem::create_directories(path.parent_path(),ec);
    if(ec){fail(error,ec.message());return false;} std::ofstream file(path,std::ios::binary|std::ios::trunc);
    if(!file){fail(error,"Cannot create Artifact file");return false;} file.write(reinterpret_cast<const char*>(header.data()),header.size());
    file.write(reinterpret_cast<const char*>(metadata.data()),metadata.size());
    file.write(payload.data(),static_cast<std::streamsize>(payload.size()));
    if(!file){fail(error,"Cannot write Artifact file");return false;} return true;
}
template<typename T> bool read_impl(const std::filesystem::path& path, AssetType type,T& a,std::string* error){
    const auto metadata_started = std::chrono::steady_clock::now();
    ArtifactIdentity id; if(!read_active_artifact_identity(path,id,error))return false;
    if (artifact_load_statistics)
        artifact_load_statistics->metadata_parse_milliseconds += elapsed_milliseconds(metadata_started);
    if(id.header.asset_type!=type){fail(error,"Artifact type mismatch");return false;}
    if(id.header.section_count!=1 || id.header.section_table_offset>=id.header.file_size){fail(error,"Artifact payload section is missing");return false;}
    std::vector<uint8_t> data(static_cast<size_t>(id.header.file_size-id.header.section_table_offset));
    if (!read_snapshot_range(
            path, id.header.section_table_offset,
            id.header.file_size - id.header.section_table_offset,
            data, error)) return false;
    const auto deserialize_started = std::chrono::steady_clock::now();
    try { json payload=json::parse(data.begin(),data.end()); a={}; a.handle.uuid=id.uuid; a.name=id.name; decode(payload,a); }
    catch(const std::exception& e){fail(error,std::string("Invalid Artifact payload: ")+e.what());return false;}
    if (artifact_load_statistics) {
        if constexpr (std::is_same_v<T, ModelAsset>)
            artifact_load_statistics->model_deserialize_milliseconds += elapsed_milliseconds(deserialize_started);
        else if constexpr (std::is_same_v<T, MeshAsset>)
            artifact_load_statistics->mesh_deserialize_milliseconds += elapsed_milliseconds(deserialize_started);
    }
    std::string validation;if(!a.validate(&validation)){fail(error,"Decoded Artifact is invalid: "+validation);return false;}return true;
}

bool write_binary_mesh(
    const MeshAsset& asset,
    const std::filesystem::path& path,
    std::string* error) {
    std::string validation;
    if (!asset.validate(&validation)) {
        fail(error, validation);
        return false;
    }
    const MeshVertexStreams& vertices = asset.geometry.vertices;
    std::vector<BinaryMeshlet> meshlets;
    std::vector<uint32_t> meshlet_vertices;
    std::vector<uint8_t> meshlet_primitives;
    ChunkPayloadBuild chunk_payload = build_chunk_payload(asset);
    std::vector<BinarySection> sections;
    sections.reserve(15);
    sections.push_back(json_section(mesh_descriptor(
        asset, meshlets, meshlet_vertices, meshlet_primitives,
        chunk_payload.ranges)));
    sections.push_back(vector_section(
        BinarySectionKind::Positions, vertices.positions));
    if (!vertices.normals.empty())
        sections.push_back(vector_section(
            BinarySectionKind::Normals, vertices.normals));
    if (!vertices.tangents.empty())
        sections.push_back(vector_section(
            BinarySectionKind::Tangents, vertices.tangents));
    if (!vertices.texcoord0.empty())
        sections.push_back(vector_section(
            BinarySectionKind::Texcoord0, vertices.texcoord0));
    if (!vertices.texcoord1.empty())
        sections.push_back(vector_section(
            BinarySectionKind::Texcoord1, vertices.texcoord1));
    if (!vertices.colors0.empty())
        sections.push_back(vector_section(
            BinarySectionKind::Colors0, vertices.colors0));
    if (!vertices.bone_indices.empty())
        sections.push_back(vector_section(
            BinarySectionKind::BoneIndices, vertices.bone_indices));
    if (!vertices.bone_weights.empty())
        sections.push_back(vector_section(
            BinarySectionKind::BoneWeights, vertices.bone_weights));
    sections.push_back(vector_section(
        BinarySectionKind::Indices, asset.geometry.indices));
    if (!asset.lod_indices.empty()) {
        sections.push_back(vector_section(
            BinarySectionKind::LodIndices, asset.lod_indices));
    }
    if (!meshlets.empty()) {
        sections.push_back(vector_section(
            BinarySectionKind::Meshlets, meshlets));
        sections.push_back(vector_section(
            BinarySectionKind::MeshletVertices, meshlet_vertices));
        sections.push_back(vector_section(
            BinarySectionKind::MeshletPrimitives, meshlet_primitives));
    }
    BinarySection chunk_payload_section;
    chunk_payload_section.kind = BinarySectionKind::ChunkPayload;
    chunk_payload_section.count = asset.chunks.size();
    chunk_payload_section.bytes = std::move(chunk_payload.bytes);
    sections.push_back(std::move(chunk_payload_section));
    return write_binary_sections(
        asset.handle.uuid, asset.name, AssetType::Mesh,
        kMeshArtifactFormatVersion,
        ".mesh", path, sections, error);
}

bool write_binary_texture(
    const TextureAsset& asset,
    const std::filesystem::path& path,
    std::string* error) {
    std::string validation;
    if (!asset.validate(&validation)) {
        fail(error, validation);
        return false;
    }
    std::vector<BinarySection> sections;
    sections.push_back(json_section(texture_descriptor(asset)));
    BinarySection data;
    data.kind = BinarySectionKind::TextureData;
    data.count = asset.data.size();
    data.bytes.resize(asset.data.size());
    if (!data.bytes.empty())
        std::memcpy(data.bytes.data(), asset.data.data(), data.bytes.size());
    sections.push_back(std::move(data));
    return write_binary_sections(
        asset.handle.uuid, asset.name, AssetType::Texture,
        kTextureArtifactFormatVersion,
        ".texture", path, sections, error);
}

bool read_binary_descriptor(
    const std::filesystem::path& path,
    const std::unordered_map<uint32_t, BinarySectionLocation>& locations,
    json& descriptor,
    std::string* error) {
    const auto found = locations.find(
        static_cast<uint32_t>(BinarySectionKind::Descriptor));
    if (found == locations.end() ||
        found->second.count != found->second.size) {
        fail(error, "Binary Artifact descriptor section is missing");
        return false;
    }
    std::vector<uint8_t> bytes;
    if (!read_section_bytes(path, found->second, bytes, error))
        return false;
    const auto parse_started = std::chrono::steady_clock::now();
    try {
        descriptor = json::parse(bytes.begin(), bytes.end());
    } catch (const std::exception& exception) {
        fail(error, "Invalid binary Artifact descriptor: " +
            std::string(exception.what()));
        return false;
    }
    if (artifact_load_statistics)
        artifact_load_statistics->metadata_parse_milliseconds +=
            elapsed_milliseconds(parse_started);
    return true;
}

MeshChunkPayloadRange as_payload_range(const json& value) {
    return {
        value.at("offset").get<uint64_t>(),
        value.at("size").get<uint64_t>(),
        value.at("count").get<uint64_t>(),
        value.at("alignment").get<uint32_t>(),
        value.at("checksum").get<uint32_t>(),
    };
}

bool read_chunk_payload_range(
    const std::filesystem::path& path,
    const BinarySectionLocation& section,
    const MeshChunkPayloadRange& range,
    size_t element_size,
    std::vector<uint8_t>& bytes,
    std::string* error) {
    const bool valid_alignment =
        range.alignment != 0 &&
        (range.alignment & (range.alignment - 1)) == 0;
    if (!valid_alignment ||
        range.offset % range.alignment != 0 ||
        range.offset > section.size ||
        range.size > section.size - range.offset ||
        range.count > std::numeric_limits<size_t>::max() ||
        (element_size != 0 &&
         (range.count >
              std::numeric_limits<uint64_t>::max() / element_size ||
          range.count * element_size != range.size)) ||
        range.size > std::numeric_limits<size_t>::max()) {
        fail(error, "Mesh Chunk payload range is invalid");
        return false;
    }
    const uint64_t absolute_offset = section.offset + range.offset;
    if (!read_snapshot_range(
            path, absolute_offset, range.size, bytes, error)) {
        fail(error, "Mesh Chunk payload is truncated");
        return false;
    }
    const bool checksum_cached =
        artifact_range_checksum_cached(
            *active_artifact_snapshot, absolute_offset,
            range.size, range.checksum);
    if (!checksum_cached &&
        crc32(bytes.data(), bytes.size()) != range.checksum) {
        fail(error, "Mesh Chunk payload checksum mismatch");
        return false;
    }
    if (!checksum_cached)
        cache_artifact_range_checksum(
            *active_artifact_snapshot, absolute_offset,
            range.size, range.checksum);
    return true;
}

template<typename T>
bool read_chunk_payload_vector(
    const std::filesystem::path& path,
    const BinarySectionLocation& section,
    const MeshChunkPayloadRange& range,
    std::vector<T>& values,
    std::string* error) {
    std::vector<uint8_t> bytes;
    if (!read_chunk_payload_range(
            path, section, range, sizeof(T), bytes, error))
        return false;
    values.resize(static_cast<size_t>(range.count));
    if (!bytes.empty())
        std::memcpy(values.data(), bytes.data(), bytes.size());
    return true;
}

bool read_chunk_vertices(
    const std::filesystem::path& path,
    const BinarySectionLocation& section,
    const MeshChunkPayloadRange& range,
    MeshVertexStreams& streams,
    std::string* error) {
    std::vector<uint8_t> bytes;
    if (!read_chunk_payload_range(
            path, section, range, 0, bytes, error))
        return false;
    size_t cursor = 0;
    uint32_t mask = 0;
    uint32_t count = 0;
    if (!read_integer(bytes, cursor, mask) ||
        !read_integer(bytes, cursor, count) ||
        count != range.count || (mask & 1u) == 0) {
        fail(error, "Mesh Chunk vertex payload header is invalid");
        return false;
    }
    const auto read_stream = [&]<typename T>(
        std::vector<T>& values) {
        const uint64_t byte_count =
            static_cast<uint64_t>(count) * sizeof(T);
        if (cursor > bytes.size() ||
            byte_count > bytes.size() - cursor)
            return false;
        values.resize(count);
        if (byte_count > 0)
            std::memcpy(
                values.data(), bytes.data() + cursor,
                static_cast<size_t>(byte_count));
        cursor += static_cast<size_t>(byte_count);
        return true;
    };
    if (!read_stream(streams.positions) ||
        ((mask & (1u << 1)) && !read_stream(streams.normals)) ||
        ((mask & (1u << 2)) && !read_stream(streams.tangents)) ||
        ((mask & (1u << 3)) && !read_stream(streams.texcoord0)) ||
        ((mask & (1u << 4)) && !read_stream(streams.texcoord1)) ||
        ((mask & (1u << 5)) && !read_stream(streams.colors0)) ||
        ((mask & (1u << 6)) &&
         !read_stream(streams.bone_indices)) ||
        ((mask & (1u << 7)) &&
         !read_stream(streams.bone_weights)) ||
        cursor != bytes.size()) {
        fail(error, "Mesh Chunk vertex payload range is invalid");
        return false;
    }
    return true;
}

bool read_binary_mesh(
    const std::filesystem::path& path,
    const ArtifactIdentity& identity,
    MeshAsset& asset,
    std::string* error) {
    std::unordered_map<uint32_t, BinarySectionLocation> locations;
    if (!read_section_table(path, identity, locations, error))
        return false;
    const auto chunk_payload = locations.find(
        static_cast<uint32_t>(BinarySectionKind::ChunkPayload));
    if (identity.header.format_version ==
            kMeshArtifactFormatVersion) {
        if (chunk_payload == locations.end()) {
            fail(error, "Mesh Chunk payload section is missing");
            return false;
        }
        std::vector<uint8_t> verified_chunk_payload;
        if (!read_section_bytes(
                path, chunk_payload->second,
                verified_chunk_payload, error))
            return false;
    }
    json descriptor;
    if (!read_binary_descriptor(path, locations, descriptor, error))
        return false;
    std::vector<BinaryMeshlet> binary_meshlets;
    std::vector<uint32_t> binary_meshlet_vertices;
    std::vector<uint8_t> binary_meshlet_primitives;
    if (!read_vector_section(
            path, locations, BinarySectionKind::Meshlets,
            binary_meshlets, error) ||
        !read_vector_section(
            path, locations, BinarySectionKind::MeshletVertices,
            binary_meshlet_vertices, error) ||
        !read_vector_section(
            path, locations, BinarySectionKind::MeshletPrimitives,
            binary_meshlet_primitives, error)) {
        return false;
    }

    asset = {};
    asset.handle.uuid = identity.uuid;
    asset.name = identity.name;
    asset.gpu_layout_version =
        identity.header.format_version >= kMeshArtifactFormatVersion
            ? kGpuMeshArtifactLayoutVersion
            : 1;
    double lod_descriptor_milliseconds = 0.0;
    double meshlet_descriptor_milliseconds = 0.0;
    const auto mesh_descriptor_started =
        std::chrono::steady_clock::now();
    try {
        if (identity.header.format_version >=
                kMeshArtifactFormatVersion) {
            const json& gpu_layout = descriptor.at("gpuLayout");
            if (gpu_layout.at("version").get<uint32_t>() !=
                    kGpuMeshArtifactLayoutVersion ||
                gpu_layout.at("vertexBuffers").get<uint32_t>() == 0 ||
                gpu_layout.at("indexBuffers").get<uint32_t>() == 0 ||
                gpu_layout.at("texcoordSets").get<uint32_t>() != 2 ||
                gpu_layout.at("vertexStride").get<uint32_t>() !=
                    kGpuVertexStrideV4 ||
                gpu_layout.at("rangeAddressing").get<std::string>() !=
                    "offset-count") {
                throw std::runtime_error(
                    "GPU layout metadata is unsupported");
            }
        }
        asset.geometry.topology = static_cast<MeshTopology>(
            descriptor.at("topology").get<uint8_t>());
        asset.bounds = as_bounds(descriptor.at("bounds"));
        for (const json& value : descriptor.at("submeshes")) {
            SubMesh submesh;
            submesh.first_index = value.at("firstIndex");
            submesh.index_count = value.at("indexCount");
            submesh.base_vertex = value.at("baseVertex");
            submesh.material_ref = as_handle(value.at("material"));
            submesh.bounds = as_bounds(value.at("bounds"));
            asset.submeshes.push_back(std::move(submesh));
        }
        if (descriptor.contains("chunks")) {
            for (const json& value : descriptor.at("chunks")) {
                MeshChunk chunk;
                chunk.first_index = value.at("firstIndex");
                chunk.index_count = value.at("indexCount");
                chunk.submesh_index = value.at("submeshIndex");
                chunk.unique_vertex_count = value.at("uniqueVertexCount");
                chunk.material_ref = as_handle(value.at("material"));
                chunk.bounds = as_bounds(value.at("bounds"));
                if (value.contains("lods")) {
                    const auto lod_started =
                        std::chrono::steady_clock::now();
                    for (const json& lod_value : value.at("lods")) {
                        MeshChunk::Lod lod{
                            lod_value.at("level"),
                            lod_value.at("firstIndex"),
                            lod_value.at("indexCount"),
                            lod_value.at("geometricError"),
                        };
                        if (lod_value.contains("meshletOffset")) {
                            const auto meshlet_started =
                                std::chrono::steady_clock::now();
                            const size_t meshlet_offset =
                                lod_value.at("meshletOffset");
                            const size_t meshlet_count =
                                lod_value.at("meshletCount");
                            const size_t vertex_offset =
                                lod_value.at("meshletVertexOffset");
                            const size_t vertex_count =
                                lod_value.at("meshletVertexCount");
                            const size_t primitive_offset =
                                lod_value.at("meshletPrimitiveOffset");
                            const size_t primitive_count =
                                lod_value.at("meshletPrimitiveCount");
                            if (meshlet_offset + meshlet_count >
                                    binary_meshlets.size() ||
                                vertex_offset + vertex_count >
                                    binary_meshlet_vertices.size() ||
                                primitive_offset + primitive_count >
                                    binary_meshlet_primitives.size()) {
                                throw std::runtime_error(
                                    "Meshlet section range is invalid");
                            }
                            lod.meshlet_vertices.assign(
                                binary_meshlet_vertices.begin() + vertex_offset,
                                binary_meshlet_vertices.begin() +
                                    vertex_offset + vertex_count);
                            lod.meshlet_primitives.assign(
                                binary_meshlet_primitives.begin() +
                                    primitive_offset,
                                binary_meshlet_primitives.begin() +
                                    primitive_offset + primitive_count);
                            for (size_t index = meshlet_offset;
                                 index < meshlet_offset + meshlet_count;
                                 ++index) {
                                const BinaryMeshlet& source =
                                    binary_meshlets[index];
                                lod.meshlets.push_back({
                                    static_cast<uint32_t>(
                                        source.vertex_offset - vertex_offset),
                                    source.vertex_count,
                                    static_cast<uint32_t>(
                                        source.primitive_offset -
                                        primitive_offset),
                                    source.primitive_count,
                                    {source.center[0], source.center[1],
                                     source.center[2]},
                                    source.radius,
                                    {source.cone_apex[0], source.cone_apex[1],
                                     source.cone_apex[2]},
                                    {source.cone_axis[0], source.cone_axis[1],
                                     source.cone_axis[2]},
                                    source.cone_cutoff,
                                });
                            }
                            meshlet_descriptor_milliseconds +=
                                elapsed_milliseconds(meshlet_started);
                        }
                        chunk.lods.push_back(std::move(lod));
                    }
                    lod_descriptor_milliseconds +=
                        elapsed_milliseconds(lod_started);
                }
                asset.chunks.push_back(std::move(chunk));
            }
        }
    } catch (const std::exception& exception) {
        fail(error, "Invalid binary Mesh descriptor: " +
            std::string(exception.what()));
        return false;
    }
    if (artifact_load_statistics) {
        const double descriptor_total =
            elapsed_milliseconds(mesh_descriptor_started);
        artifact_load_statistics->chunk_deserialize_milliseconds +=
            std::max(
                0.0,
                descriptor_total - lod_descriptor_milliseconds);
        artifact_load_statistics->lod_deserialize_milliseconds +=
            std::max(
                0.0,
                lod_descriptor_milliseconds -
                    meshlet_descriptor_milliseconds);
        artifact_load_statistics->meshlet_deserialize_milliseconds +=
            meshlet_descriptor_milliseconds;
    }

    MeshVertexStreams& vertices = asset.geometry.vertices;
    if (!read_vector_section(
            path, locations, BinarySectionKind::Positions,
            vertices.positions, error) ||
        !read_vector_section(
            path, locations, BinarySectionKind::Normals,
            vertices.normals, error) ||
        !read_vector_section(
            path, locations, BinarySectionKind::Tangents,
            vertices.tangents, error) ||
        !read_vector_section(
            path, locations, BinarySectionKind::Texcoord0,
            vertices.texcoord0, error) ||
        !read_vector_section(
            path, locations, BinarySectionKind::Texcoord1,
            vertices.texcoord1, error) ||
        !read_vector_section(
            path, locations, BinarySectionKind::Colors0,
            vertices.colors0, error) ||
        !read_vector_section(
            path, locations, BinarySectionKind::BoneIndices,
            vertices.bone_indices, error) ||
        !read_vector_section(
            path, locations, BinarySectionKind::BoneWeights,
            vertices.bone_weights, error) ||
        !read_vector_section(
            path, locations, BinarySectionKind::Indices,
            asset.geometry.indices, error)) {
        return false;
    }
    if (!read_vector_section(
            path, locations, BinarySectionKind::LodIndices,
            asset.lod_indices, error)) {
        return false;
    }
    std::string validation;
    if (!asset.validate(&validation)) {
        fail(error, "Decoded binary Mesh Artifact is invalid: " + validation);
        return false;
    }
    return true;
}

bool read_binary_texture(
    const std::filesystem::path& path,
    const ArtifactIdentity& identity,
    TextureAsset& asset,
    std::string* error) {
    std::unordered_map<uint32_t, BinarySectionLocation> locations;
    if (!read_section_table(path, identity, locations, error))
        return false;
    json descriptor;
    if (!read_binary_descriptor(path, locations, descriptor, error))
        return false;

    asset = {};
    asset.handle.uuid = identity.uuid;
    asset.name = identity.name;
    try {
        asset.source_path = sentwin::core::path_from_utf8(
            descriptor.at("sourcePath").get<std::string>());
        asset.dimension = static_cast<TextureDimension>(
            descriptor.at("dimension").get<uint8_t>());
        asset.usage = static_cast<TextureUsage>(
            descriptor.at("usage").get<uint8_t>());
        asset.color_space = static_cast<ColorSpace>(
            descriptor.at("colorSpace").get<uint8_t>());
        asset.format = static_cast<PixelFormat>(
            descriptor.at("format").get<uint8_t>());
        asset.width = descriptor.at("width");
        asset.height = descriptor.at("height");
        asset.depth = descriptor.at("depth");
        asset.array_layers = descriptor.at("layers");
        asset.mip_count = descriptor.at("mipCount");
        const json& sampler = descriptor.at("sampler");
        asset.sampler.min_filter = static_cast<TextureFilter>(
            sampler.at("min").get<uint8_t>());
        asset.sampler.mag_filter = static_cast<TextureFilter>(
            sampler.at("mag").get<uint8_t>());
        asset.sampler.mip_filter = static_cast<TextureFilter>(
            sampler.at("mip").get<uint8_t>());
        asset.sampler.address_u = static_cast<TextureAddressMode>(
            sampler.at("u").get<uint8_t>());
        asset.sampler.address_v = static_cast<TextureAddressMode>(
            sampler.at("v").get<uint8_t>());
        asset.sampler.address_w = static_cast<TextureAddressMode>(
            sampler.at("w").get<uint8_t>());
        asset.sampler.max_anisotropy = sampler.at("anisotropy");
        for (const json& mip : descriptor.at("mips")) {
            asset.mip_levels.push_back({
                mip.at("width"), mip.at("height"), mip.at("depth"),
                mip.at("layer"), mip.at("level"), mip.at("offset"),
                mip.at("size")
            });
        }
    } catch (const std::exception& exception) {
        fail(error, "Invalid binary Texture descriptor: " +
            std::string(exception.what()));
        return false;
    }

    const auto data = locations.find(
        static_cast<uint32_t>(BinarySectionKind::TextureData));
    if (data == locations.end() ||
        data->second.count != data->second.size) {
        fail(error, "Binary Texture data section is missing");
        return false;
    }
    std::vector<uint8_t> bytes;
    if (!read_section_bytes(path, data->second, bytes, error))
        return false;
    asset.data.resize(bytes.size());
    if (!bytes.empty())
        std::memcpy(asset.data.data(), bytes.data(), bytes.size());
    std::string validation;
    if (!asset.validate(&validation)) {
        fail(error, "Decoded binary Texture Artifact is invalid: " +
            validation);
        return false;
    }
    return true;
}

bool verify_json_artifact(
    const std::filesystem::path& path,
    const ArtifactIdentity& identity,
    std::string* error) {
    if (identity.header.section_count != 1 ||
        identity.header.section_table_offset >=
            identity.header.file_size) {
        fail(error, "Artifact JSON payload range is invalid");
        return false;
    }
    const uint64_t payload_size =
        identity.header.file_size -
        identity.header.section_table_offset;
    if (payload_size >
            static_cast<uint64_t>(
                std::numeric_limits<std::streamsize>::max()) ||
        payload_size > std::numeric_limits<size_t>::max()) {
        fail(error, "Artifact JSON payload is too large");
        return false;
    }
    std::vector<uint8_t> bytes(static_cast<size_t>(payload_size));
    std::ifstream file(path, std::ios::binary);
    file.seekg(static_cast<std::streamoff>(
        identity.header.section_table_offset));
    file.read(
        reinterpret_cast<char*>(bytes.data()),
        static_cast<std::streamsize>(bytes.size()));
    if (file.gcount() != static_cast<std::streamsize>(bytes.size())) {
        fail(error, "Artifact JSON payload is truncated");
        return false;
    }
    try {
        const json payload = json::parse(bytes.begin(), bytes.end());
        if (!payload.is_object()) {
            fail(error, "Artifact JSON payload must be an object");
            return false;
        }
    } catch (const std::exception& exception) {
        fail(error, "Invalid Artifact JSON payload: " +
            std::string(exception.what()));
        return false;
    }
    return true;
}

bool verify_binary_artifact(
    const std::filesystem::path& path,
    const ArtifactIdentity& identity,
    std::string* error) {
    std::unordered_map<uint32_t, BinarySectionLocation> locations;
    if (!read_section_table(path, identity, locations, error))
        return false;

    std::vector<uint32_t> known_sections{
        static_cast<uint32_t>(BinarySectionKind::Descriptor)};
    std::vector<uint32_t> required_sections{
        static_cast<uint32_t>(BinarySectionKind::Descriptor)};
    if (identity.header.asset_type == AssetType::Mesh) {
        known_sections.insert(known_sections.end(), {
            static_cast<uint32_t>(BinarySectionKind::Positions),
            static_cast<uint32_t>(BinarySectionKind::Normals),
            static_cast<uint32_t>(BinarySectionKind::Tangents),
            static_cast<uint32_t>(BinarySectionKind::Texcoord0),
            static_cast<uint32_t>(BinarySectionKind::Texcoord1),
            static_cast<uint32_t>(BinarySectionKind::Colors0),
            static_cast<uint32_t>(BinarySectionKind::BoneIndices),
            static_cast<uint32_t>(BinarySectionKind::BoneWeights),
            static_cast<uint32_t>(BinarySectionKind::Indices),
            static_cast<uint32_t>(BinarySectionKind::LodIndices),
            static_cast<uint32_t>(BinarySectionKind::Meshlets),
            static_cast<uint32_t>(BinarySectionKind::MeshletVertices),
            static_cast<uint32_t>(BinarySectionKind::MeshletPrimitives),
            static_cast<uint32_t>(BinarySectionKind::ChunkPayload)});
        required_sections.push_back(
            static_cast<uint32_t>(BinarySectionKind::Positions));
        required_sections.push_back(
            static_cast<uint32_t>(BinarySectionKind::Indices));
        if (identity.header.format_version ==
                kMeshArtifactFormatVersion) {
            required_sections.push_back(
                static_cast<uint32_t>(
                    BinarySectionKind::ChunkPayload));
        }
    } else if (identity.header.asset_type == AssetType::Texture) {
        known_sections.push_back(
            static_cast<uint32_t>(BinarySectionKind::TextureData));
        required_sections.push_back(
            static_cast<uint32_t>(BinarySectionKind::TextureData));
    } else if (identity.header.asset_type != AssetType::Environment &&
               identity.header.asset_type != AssetType::Skeleton &&
               identity.header.asset_type != AssetType::Animation) {
        fail(error, "Binary Artifact type is unsupported");
        return false;
    }

    for (uint32_t required : required_sections) {
        if (!locations.contains(required)) {
            fail(error, "Binary Artifact is missing a required Section");
            return false;
        }
    }
    for (const auto& [kind, location] : locations) {
        if (std::find(
                known_sections.begin(), known_sections.end(), kind) ==
                known_sections.end() &&
            (location.flags & kSectionRequired) != 0) {
            fail(error, "Binary Artifact contains an unknown required Section");
            return false;
        }
        std::vector<uint8_t> bytes;
        if (!read_section_bytes(path, location, bytes, error))
            return false;
        if (kind == static_cast<uint32_t>(
                BinarySectionKind::Descriptor)) {
            try {
                const json descriptor =
                    json::parse(bytes.begin(), bytes.end());
                if (!descriptor.is_object()) {
                    fail(error,
                        "Binary Artifact descriptor must be an object");
                    return false;
                }
            } catch (const std::exception& exception) {
                fail(error, "Invalid binary Artifact descriptor: " +
                    std::string(exception.what()));
                return false;
            }
        }
    }
    return true;
}
} // namespace

namespace sentwin::assets {

bool ModelArtifactWriter::write(const AnimationAsset& clip, const std::filesystem::path& path, std::string* error) {
    if (!clip.validate(error)) return false;
    const auto vectors = [](const auto& keys) {
        auto values = json::array();
        for (const auto& key : keys) values.push_back({key.seconds, vec3(key.value)});
        return values;
    };
    auto tracks = json::array();
    for (const auto& track : clip.tracks) {
        auto rotations = json::array();
        for (const auto& key : track.rotations)
            rotations.push_back({key.seconds, {key.value.w, key.value.x, key.value.y, key.value.z}});
        tracks.push_back({{"bone", track.bone}, {"translation", vectors(track.translations)},
            {"rotation", std::move(rotations)}, {"scale", vectors(track.scales)}});
    }
    return write_binary_sections(clip.handle.uuid, clip.name, AssetType::Animation,
        kBinaryArtifactFormatVersion, ".animation", path, {json_section(json{{"version", 1},
            {"model", clip.model.uuid}, {"prefab", clip.prefab.uuid}, {"skeleton", clip.skeleton.uuid},
            {"duration", clip.duration}, {"tracks", std::move(tracks)}})}, error);
}

bool ModelArtifactReader::read(const std::filesystem::path& path, AnimationAsset& clip, std::string* error) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec || size > 16 * 1024 * 1024) { fail(error, "Missing or oversized animation Clip"); return false; }
    ArtifactFileScope scope(path, error);
    ArtifactIdentity identity;
    if (!scope.valid() || !read_active_artifact_identity(path, identity, error)) return false;
    if (identity.header.asset_type != AssetType::Animation || identity.header.format_version != kBinaryArtifactFormatVersion) {
        fail(error, "Unsupported Animation Artifact version or type"); return false;
    }
    if (!verify_binary_artifact(path, identity, error)) return false;
    std::unordered_map<uint32_t, BinarySectionLocation> locations;
    json source;
    if (!read_section_table(path, identity, locations, error) || !read_binary_descriptor(path, locations, source, error))
        return false;
    try {
        if (source.at("version") != 1 || !source.at("tracks").is_array() ||
            source.at("tracks").size() > kSkinBoneLimit) throw std::runtime_error("Unsupported Clip schema or track count");
        AnimationAsset candidate{{identity.uuid}, identity.name, {source.at("model")}, {source.at("prefab")},
            {source.at("skeleton")}, source.at("duration")};
        std::size_t total_keys = 0;
        for (const auto& channel : source.at("tracks")) {
            auto& track = candidate.tracks.emplace_back();
            track.bone = channel.at("bone");
            const auto keys = [&](const char* label, auto& target, const auto& parse) {
                const auto& values = channel.at(label);
                if (!values.is_array() || values.size() > kModelClipKeyLimit - total_keys)
                    throw std::runtime_error("Clip exceeds the key budget");
                total_keys += values.size();
                for (const auto& key : values)
                    target.push_back({key.at(0).get<double>(), parse(key.at(1))});
            };
            keys("translation", track.translations, as_vec3);
            keys("scale", track.scales, as_vec3);
            keys("rotation", track.rotations, [](const json& q) {
                return glm::quat(q.at(0), q.at(1), q.at(2), q.at(3));
            });
        }
        if (!candidate.validate(error)) return false;
        clip = std::move(candidate);
        return true;
    } catch (const std::exception& exception) {
        fail(error, std::string("Invalid Animation Artifact: ") + exception.what());
        return false;
    }
}

bool ModelArtifactWriter::write(const SkeletonAsset& asset, const std::filesystem::path& path, std::string* error) {
    if (!asset.validate(error)) return false;
    auto bones = json::array();
    auto meshes = json::array();
    for (const auto& bone : asset.bones)
        bones.push_back({{"node", bone.node}, {"parent", bone.parent}, {"bind", mat4(bone.bind_model)}});
    for (const auto& mesh : asset.meshes) {
        auto joints = json::array();
        for (const auto& joint : mesh.joints)
            joints.push_back({{"bone", joint.bone}, {"inverseBind", mat4(joint.inverse_bind)}});
        meshes.push_back({{"mesh", mesh.mesh.uuid}, {"owner", mesh.owner_node},
            {"bind", mat4(mesh.bind_model)}, {"joints", std::move(joints)}});
    }
    return write_binary_sections(asset.handle.uuid, asset.name, AssetType::Skeleton,
        kBinaryArtifactFormatVersion, ".skeleton", path, {json_section(json{{"model", asset.model.uuid},
            {"prefab", asset.prefab.uuid}, {"bones", std::move(bones)}, {"meshes", std::move(meshes)}})}, error);
}

bool ModelArtifactReader::read(const std::filesystem::path& path, SkeletonAsset& asset, std::string* error) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec || size > 4 * 1024 * 1024) { fail(error, "Missing or oversized Skeleton Artifact"); return false; }
    ArtifactFileScope scope(path, error);
    ArtifactIdentity identity;
    if (!scope.valid() || !read_active_artifact_identity(path, identity, error)) return false;
    if (identity.header.asset_type != AssetType::Skeleton || identity.header.format_version != kBinaryArtifactFormatVersion) {
        fail(error, "Unsupported Skeleton Artifact version or type"); return false;
    }
    if (!verify_binary_artifact(path, identity, error)) return false;
    std::unordered_map<uint32_t, BinarySectionLocation> locations;
    json source;
    if (!read_section_table(path, identity, locations, error) || !read_binary_descriptor(path, locations, source, error))
        return false;
    try {
        SkeletonAsset candidate{{identity.uuid}, identity.name, {source.at("model")}, {source.at("prefab")}};
        for (const auto& bone : source.at("bones"))
            candidate.bones.push_back({bone.at("node"), bone.at("parent"), as_mat4(bone.at("bind"))});
        for (const auto& mesh : source.at("meshes")) {
            SkinMeshBinding binding{{mesh.at("mesh")}, mesh.at("owner"), as_mat4(mesh.at("bind"))};
            for (const auto& joint : mesh.at("joints"))
                binding.joints.push_back({joint.at("bone"), as_mat4(joint.at("inverseBind"))});
            candidate.meshes.push_back(std::move(binding));
        }
        if (!candidate.validate(error)) return false;
        asset = std::move(candidate);
        return true;
    } catch (const std::exception& exception) {
        fail(error, std::string("Invalid Skeleton Artifact: ") + exception.what()); return false;
    }
}

bool ModelArtifactWriter::write(const EnvironmentAsset& a, const std::filesystem::path& p, std::string* e) {
    if(!a.validate(e))return false;
    const json j{{"source_uuid",a.source_uuid},{"source_hash",a.source_hash},{"source_path",sentwin::core::path_to_utf8(a.source_path)},
        {"algorithm",a.algorithm_version},{"parameters",a.parameter_version},
        {"cube_size",a.settings.cube_size},{"diffuse_size",a.settings.diffuse_size},{"lut_size",a.settings.lut_size},{"samples",a.settings.samples},
        {"radiance",a.radiance.uuid},{"diffuse",a.diffuse.uuid},{"specular",a.specular.uuid},{"brdf_lut",a.brdf_lut.uuid}};
    return write_binary_sections(a.handle.uuid,a.name,AssetType::Environment,1,".environment",p,{json_section(j)},e);
}
bool ModelArtifactReader::read(const std::filesystem::path& p, EnvironmentAsset& a, std::string* e) {
    std::error_code ec;const auto bytes=std::filesystem::file_size(p,ec);
    if(ec||bytes>65536){fail(e,"MissingOrOversized: Environment Artifact must be <=64 KiB");return false;}
    ArtifactFileScope scope(p,e);if(!scope.valid())return false;
    ArtifactIdentity id;if(!read_active_artifact_identity(p,id,e))return false;
    if(id.header.asset_type!=AssetType::Environment||id.header.format_version!=1||id.header.file_size>65536){fail(e,"Unsupported Environment Artifact");return false;}
    if(!verify_binary_artifact(p,id,e))return false;
    std::unordered_map<uint32_t,BinarySectionLocation> locations;json j;
    if(!read_section_table(p,id,locations,e)||!read_binary_descriptor(p,locations,j,e))return false;
    try {
        EnvironmentAsset value;value.handle.uuid=id.uuid;value.name=id.name;
        value.source_uuid=j.at("source_uuid");value.source_hash=j.at("source_hash");value.source_path=sentwin::core::path_from_utf8(j.at("source_path").get<std::string>());
        value.algorithm_version=j.at("algorithm");value.parameter_version=j.at("parameters");
        value.settings={j.at("cube_size"),j.at("diffuse_size"),j.at("lut_size"),j.at("samples")};
        value.radiance.uuid=j.at("radiance");value.diffuse.uuid=j.at("diffuse");value.specular.uuid=j.at("specular");value.brdf_lut.uuid=j.at("brdf_lut");
        if(!value.validate(e))return false;a=std::move(value);return true;
    } catch(const std::exception& ex){fail(e,std::string("Invalid Environment Artifact: ")+ex.what());return false;}
}
bool ModelArtifactWriter::write(const ModelAsset&a,const std::filesystem::path&p,std::string*e){return write_impl(a,AssetType::Model,".model",p,e);}
bool ModelArtifactWriter::write(const MeshAsset&a,const std::filesystem::path&p,std::string*e){return write_binary_mesh(a,p,e);}
bool ModelArtifactWriter::write(const MaterialAsset&a,const std::filesystem::path&p,std::string*e){return write_impl(a,AssetType::Material,".material",p,e);}
bool ModelArtifactWriter::write(const TextureAsset&a,const std::filesystem::path&p,std::string*e){return write_binary_texture(a,p,e);}
bool ModelArtifactReader::read(
    const std::filesystem::path& p,
    ModelAsset& a,
    std::string* e,
    ArtifactLoadStatistics* statistics) {
    ArtifactStatisticsScope scope(statistics);
    ArtifactFileScope file_scope(p, e);
    if (!file_scope.valid()) return false;
    return read_impl(p, AssetType::Model, a, e);
}
bool ModelArtifactReader::read(
    const std::filesystem::path& p,
    MeshAsset& a,
    std::string* e,
    ArtifactLoadStatistics* statistics) {
    ArtifactStatisticsScope scope(statistics);
    ArtifactFileScope file_scope(p, e);
    if (!file_scope.valid()) return false;
    const auto metadata_started = std::chrono::steady_clock::now();
    ArtifactIdentity id;if(!read_active_artifact_identity(p,id,e))return false;
    if (artifact_load_statistics)
        artifact_load_statistics->metadata_parse_milliseconds +=
            elapsed_milliseconds(metadata_started);
    if(id.header.asset_type!=AssetType::Mesh){fail(e,"Artifact type mismatch");return false;}
    if (id.header.format_version != kMeshArtifactFormatVersion) {
        fail(e, "Mesh Artifact format is outdated; Reimport required");
        return false;
    }
    return read_binary_mesh(p,id,a,e);
}
bool ModelArtifactReader::read(const std::filesystem::path&p,MaterialAsset&a,std::string*e,ArtifactLoadStatistics* statistics){
    ArtifactStatisticsScope scope(statistics);
    ArtifactFileScope file_scope(p, e);
    if (!file_scope.valid()) return false;
    return read_impl(p,AssetType::Material,a,e);
}
bool ModelArtifactReader::read(const std::filesystem::path&p,TextureAsset&a,std::string*e,ArtifactLoadStatistics* statistics){
    ArtifactStatisticsScope scope(statistics);
    ArtifactFileScope file_scope(p, e);
    if (!file_scope.valid()) return false;
    ArtifactIdentity id;if(!read_active_artifact_identity(p,id,e))return false;
    if(id.header.asset_type!=AssetType::Texture){fail(e,"Artifact type mismatch");return false;}
    return id.header.format_version==1?read_impl(p,AssetType::Texture,a,e):
        (id.header.format_version==kBinaryArtifactFormatVersion ||
         id.header.format_version==kTextureArtifactFormatVersion)?read_binary_texture(p,id,a,e):
        (fail(e,"Texture Artifact format version is unsupported"),false);
}

bool ModelArtifactReader::read_chunk(
    const std::filesystem::path& path,
    size_t chunk_index,
    MeshChunkArtifactPayload& payload,
    std::string* error,
    ArtifactLoadStatistics* statistics) {
    ArtifactStatisticsScope scope(statistics);
    ArtifactFileScope file_scope(path, error);
    if (!file_scope.valid()) return false;
    ArtifactIdentity identity;
    if (!read_active_artifact_identity(path, identity, error))
        return false;
    if (identity.header.asset_type != AssetType::Mesh) {
        fail(error, "Artifact type mismatch");
        return false;
    }
    if (identity.header.format_version != kMeshArtifactFormatVersion) {
        fail(error, "Mesh Artifact format is outdated; Reimport required");
        return false;
    }
    std::unordered_map<uint32_t, BinarySectionLocation> locations;
    if (!read_section_table(path, identity, locations, error))
        return false;
    const auto payload_section = locations.find(
        static_cast<uint32_t>(BinarySectionKind::ChunkPayload));
    if (payload_section == locations.end()) {
        fail(error, "Mesh Chunk payload section is missing");
        return false;
    }
    json descriptor;
    if (!read_binary_descriptor(path, locations, descriptor, error))
        return false;
    try {
        const json& chunks = descriptor.at("chunks");
        if (chunk_index >= chunks.size()) {
            fail(error, "Mesh Chunk index is out of range");
            return false;
        }
        const json& value = chunks.at(chunk_index);
        const json& table = value.at("payloadRanges");
        payload = {};
        payload.ranges.vertex = as_payload_range(table.at("vertex"));
        payload.ranges.index = as_payload_range(table.at("index"));
        payload.ranges.lod = as_payload_range(table.at("lod"));
        payload.ranges.meshlet = as_payload_range(table.at("meshlet"));
        payload.ranges.meshlet_vertex_remap =
            as_payload_range(table.at("meshletVertexRemap"));
        payload.ranges.meshlet_primitive =
            as_payload_range(table.at("meshletPrimitive"));
        std::vector<BinaryMeshlet> binary_meshlets;
        std::vector<uint32_t> meshlet_vertices;
        std::vector<uint8_t> meshlet_primitives;
        const BinarySectionLocation& section = payload_section->second;
        if (!read_chunk_vertices(
                path, section, payload.ranges.vertex,
                payload.vertices, error) ||
            !read_chunk_payload_vector(
                path, section, payload.ranges.index,
                payload.indices, error) ||
            !read_chunk_payload_vector(
                path, section, payload.ranges.lod,
                payload.lod_indices, error) ||
            !read_chunk_payload_vector(
                path, section, payload.ranges.meshlet,
                binary_meshlets, error) ||
            !read_chunk_payload_vector(
                path, section,
                payload.ranges.meshlet_vertex_remap,
                meshlet_vertices, error) ||
            !read_chunk_payload_vector(
                path, section,
                payload.ranges.meshlet_primitive,
                meshlet_primitives, error)) {
            return false;
        }
        MeshChunk& chunk = payload.chunk;
        chunk.first_index = 0;
        chunk.index_count =
            static_cast<uint32_t>(payload.indices.size());
        chunk.submesh_index = value.at("submeshIndex");
        chunk.unique_vertex_count =
            static_cast<uint32_t>(
                payload.vertices.positions.size());
        chunk.material_ref = as_handle(value.at("material"));
        chunk.bounds = as_bounds(value.at("bounds"));
        size_t lod_index_cursor = 0;
        size_t meshlet_cursor = 0;
        size_t vertex_cursor = 0;
        size_t primitive_cursor = 0;
        for (const json& lod_value : value.at("lods")) {
            const size_t meshlet_count =
                lod_value.at("meshletCount");
            const size_t vertex_count =
                lod_value.at("meshletVertexCount");
            const size_t primitive_count =
                lod_value.at("meshletPrimitiveCount");
            const size_t index_count = lod_value.at("indexCount");
            if (lod_index_cursor + index_count >
                    payload.lod_indices.size() ||
                meshlet_cursor + meshlet_count >
                    binary_meshlets.size() ||
                vertex_cursor + vertex_count >
                    meshlet_vertices.size() ||
                primitive_cursor + primitive_count >
                    meshlet_primitives.size()) {
                throw std::runtime_error(
                    "Mesh Chunk LOD payload range is invalid");
            }
            MeshChunk::Lod lod{
                lod_value.at("level"),
                static_cast<uint32_t>(lod_index_cursor),
                static_cast<uint32_t>(index_count),
                lod_value.at("geometricError"),
            };
            lod.meshlet_vertices.assign(
                meshlet_vertices.begin() + vertex_cursor,
                meshlet_vertices.begin() +
                    vertex_cursor + vertex_count);
            lod.meshlet_primitives.assign(
                meshlet_primitives.begin() + primitive_cursor,
                meshlet_primitives.begin() +
                    primitive_cursor + primitive_count);
            for (size_t index = 0; index < meshlet_count; ++index) {
                const BinaryMeshlet& source =
                    binary_meshlets[meshlet_cursor + index];
                if (source.vertex_offset < vertex_cursor ||
                    source.primitive_offset < primitive_cursor) {
                    throw std::runtime_error(
                        "Mesh Chunk Meshlet offset is invalid");
                }
                lod.meshlets.push_back({
                    static_cast<uint32_t>(
                        source.vertex_offset - vertex_cursor),
                    source.vertex_count,
                    static_cast<uint32_t>(
                        source.primitive_offset -
                        primitive_cursor),
                    source.primitive_count,
                    {source.center[0], source.center[1],
                     source.center[2]},
                    source.radius,
                    {source.cone_apex[0], source.cone_apex[1],
                     source.cone_apex[2]},
                    {source.cone_axis[0], source.cone_axis[1],
                     source.cone_axis[2]},
                    source.cone_cutoff,
                });
            }
            chunk.lods.push_back(std::move(lod));
            lod_index_cursor += index_count;
            meshlet_cursor += meshlet_count;
            vertex_cursor += vertex_count;
            primitive_cursor += primitive_count;
        }
        if (lod_index_cursor != payload.lod_indices.size() ||
            meshlet_cursor != binary_meshlets.size() ||
            vertex_cursor != meshlet_vertices.size() ||
            primitive_cursor != meshlet_primitives.size()) {
            throw std::runtime_error(
                "Mesh Chunk payload counts are inconsistent");
        }
    } catch (const std::exception& exception) {
        fail(error, "Invalid Mesh Chunk payload metadata: " +
            std::string(exception.what()));
        return false;
    }
    return true;
}

bool ModelArtifactVerifier::verify(
    const std::filesystem::path& path,
    AssetType expected_type,
    std::string* error) {
    if (expected_type == AssetType::Skeleton) {
        SkeletonAsset asset;
        return ModelArtifactReader::read(path, asset, error);
    }
    if (expected_type == AssetType::Animation) {
        AnimationAsset clip;
        return ModelArtifactReader::read(path, clip, error);
    }
    ArtifactFileScope file_scope(path, error);
    if (!file_scope.valid()) return false;
    ArtifactIdentity identity;
    if (!read_active_artifact_identity(path, identity, error))
        return false;
    if (identity.header.asset_type != expected_type) {
        fail(error, "Artifact type does not match the expected transaction type");
        return false;
    }
    if (identity.header.asset_type == AssetType::Environment && identity.header.format_version == 1)
        return verify_binary_artifact(path, identity, error);
    if (identity.header.format_version == kJsonArtifactFormatVersion)
        return verify_json_artifact(path, identity, error);
    if (identity.header.format_version == kBinaryArtifactFormatVersion ||
        identity.header.format_version == kMeshArtifactFormatVersion ||
        (identity.header.asset_type == AssetType::Texture &&
         identity.header.format_version == kTextureArtifactFormatVersion))
        return verify_binary_artifact(path, identity, error);
    fail(error, "Artifact format version is unsupported");
    return false;
}
} // namespace sentwin::assets
