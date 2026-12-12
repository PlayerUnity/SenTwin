#include "AssimpMeshImporter.h"
#include "../model/SkeletonAsset.h"
#include "../model/AnimationAsset.h"
#include "ModelFileFingerprint.h"
#include "ImportTimingScope.h"
#include <cstdlib>
#include "ModelTextureDependency.h"
#include "../texture/TextureMipGenerator.h"
#include "../model/MeshOptimizer.h"
#include "../../core/Utf8Path.h"

#include <assimp/GltfMaterial.h>
#include <assimp/DefaultIOSystem.h>
#include <assimp/Importer.hpp>
#include <assimp/config.h>
#include <assimp/material.h>
#include <assimp/postprocess.h>
#include <assimp/scene.h>

#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include <glm/gtc/matrix_transform.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <optional>
#include <set>
#include <sstream>
#include <system_error>
#include <unordered_map>
#include <unordered_set>

namespace {

using namespace sentwin::assets;

constexpr uint32_t kMaxSupportedBoneInfluences = 4;

class ModelInputIO final : public Assimp::IOSystem {
public:
    ModelInputIO(std::filesystem::path source, ModelImportInput& input)
        : source_(std::move(source)), input_(input) {}

    bool Exists(const char* file) const override { return io_.Exists(file); }
    char getOsSeparator() const override { return io_.getOsSeparator(); }
    bool ComparePaths(const char* first, const char* second) const override {
        return io_.ComparePaths(first, second);
    }

    Assimp::IOStream* Open(const char* file, const char* mode) override {
        std::error_code ec;
        const auto path = std::filesystem::absolute(sentwin::core::path_from_utf8(file), ec).lexically_normal();
        const bool capture = !ec && mode[0] == 'r' && path != source_ && seen_.insert(path).second;
        const auto fingerprint = capture ? read_model_file_fingerprint(path) : std::string{};
        auto* stream = io_.Open(file, mode);
        if (capture && stream) {
            auto extension = path.extension().string();
            std::ranges::transform(extension, extension.begin(),
                [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
            constexpr std::string_view textures[]{".png", ".jpg", ".jpeg", ".webp", ".bmp",
                ".tga", ".dds", ".ktx", ".ktx2", ".ppm", ".hdr", ".exr"};
            const auto kind = extension == ".mtl" ? ModelDependencyKind::Material
                : std::ranges::find(textures, extension) != std::end(textures)
                ? ModelDependencyKind::Texture : ModelDependencyKind::Geometry;
            input_.dependencies.push_back({path, fingerprint, kind});
        }
        return stream;
    }

    void Close(Assimp::IOStream* stream) override { io_.Close(stream); }

private:
    Assimp::DefaultIOSystem io_;
    std::filesystem::path source_;
    ModelImportInput& input_;
    std::set<std::filesystem::path> seen_;
};

double elapsed_milliseconds(
    const std::chrono::steady_clock::time_point& begin,
    const std::chrono::steady_clock::time_point& end) {
    return std::chrono::duration<double, std::milli>(end - begin).count();
}

std::string ai_string(const aiString& value) {
    return std::string(value.C_Str(), value.length);
}

std::string asset_name(const aiString& value, const std::string& fallback) {
    const std::string name = ai_string(value);
    return name.empty() ? fallback : name;
}

nlohmann::json gltf_document(
    const std::filesystem::path& path,
    ModelSourceFormat format) {
    try {
        nlohmann::json root;
        if (format == ModelSourceFormat::Gltf) {
            std::ifstream input(path);
            if (!input) return nlohmann::json::object();
            input >> root;
        } else if (format == ModelSourceFormat::Glb) {
            std::ifstream input(path, std::ios::binary);
            if (!input) return nlohmann::json::object();
            uint32_t header[3]{};
            input.read(reinterpret_cast<char*>(header), sizeof(header));
            if (!input || header[0] != 0x46546c67u)
                return nlohmann::json::object();
            while (input) {
                uint32_t chunk[2]{};
                input.read(reinterpret_cast<char*>(chunk), sizeof(chunk));
                if (!input) break;
                if (chunk[1] != 0x4e4f534au) break;
                if (chunk[0] > header[2])
                    return nlohmann::json::object();
                std::string bytes(chunk[0], '\0');
                input.read(bytes.data(), bytes.size());
                if (!input) return nlohmann::json::object();
                while (!bytes.empty() &&
                       (bytes.back() == '\0' || bytes.back() == ' '))
                    bytes.pop_back();
                root = nlohmann::json::parse(bytes);
                break;
            }
        }
        return root.is_object() ? root : nlohmann::json::object();
    } catch (...) {
        return nlohmann::json::object();
    }
}

std::string normalized_path_string(const std::filesystem::path& path) {
    std::error_code error;
    const std::filesystem::path canonical = std::filesystem::weakly_canonical(path, error);
    std::string value = sentwin::core::path_to_utf8(
        error ? path.lexically_normal() : canonical);
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return value;
}

uint64_t fnv1a64(std::string_view value, uint64_t seed) {
    uint64_t hash = seed;
    for (const unsigned char character : value) {
        hash ^= character;
        hash *= 1099511628211ull;
    }
    return hash;
}

std::string deterministic_uuid(
    const std::filesystem::path& source_path,
    std::string_view kind,
    std::string_view identity) {
    const std::string key = normalized_path_string(source_path) + "|" +
        std::string(kind) + "|" + std::string(identity);
    uint64_t high = fnv1a64(key, 14695981039346656037ull);
    uint64_t low = fnv1a64(key, high ^ 0x9e3779b97f4a7c15ull);
    high = (high & 0xffffffffffff0fffull) | 0x0000000000005000ull;
    low = (low & 0x3fffffffffffffffull) | 0x8000000000000000ull;

    std::ostringstream stream;
    stream << std::hex << std::setfill('0')
           << std::setw(8) << static_cast<uint32_t>(high >> 32) << '-'
           << std::setw(4) << static_cast<uint16_t>(high >> 16) << '-'
           << std::setw(4) << static_cast<uint16_t>(high) << '-'
           << std::setw(4) << static_cast<uint16_t>(low >> 48) << '-'
           << std::setw(12) << (low & 0x0000ffffffffffffull);
    return stream.str();
}

glm::vec3 to_glm(const aiVector3D& value, float scale = 1.0f) {
    return {value.x * scale, value.y * scale, value.z * scale};
}

glm::vec4 to_glm(const aiColor4D& value) {
    return {value.r, value.g, value.b, value.a};
}

bool finite(const glm::vec2& value) {
    return std::isfinite(value.x) && std::isfinite(value.y);
}

bool finite(const glm::vec3& value) {
    return std::isfinite(value.x) && std::isfinite(value.y) &&
        std::isfinite(value.z);
}

bool finite(const glm::vec4& value) {
    return std::isfinite(value.x) && std::isfinite(value.y) &&
        std::isfinite(value.z) && std::isfinite(value.w);
}

glm::vec3 safe_normalize(
    const glm::vec3& value,
    const glm::vec3& fallback,
    bool& repaired) {
    const float length_squared = glm::dot(value, value);
    if (!finite(value) || !std::isfinite(length_squared) ||
        length_squared <= 1.0e-20f) {
        repaired = true;
        return fallback;
    }
    return value / std::sqrt(length_squared);
}

glm::mat4 to_glm(const aiMatrix4x4& value, float translation_scale) {
    glm::mat4 result{
        value.a1, value.b1, value.c1, value.d1,
        value.a2, value.b2, value.c2, value.d2,
        value.a3, value.b3, value.c3, value.d3,
        value.a4, value.b4, value.c4, value.d4,
    };
    result[3][0] *= translation_scale;
    result[3][1] *= translation_scale;
    result[3][2] *= translation_scale;
    return result;
}

bool is_canonical_target(const AssetCoordinateSystem& target) {
    return target.handedness == CoordinateHandedness::RightHanded &&
        target.up_axis == CoordinateAxis::PositiveY &&
        target.forward_axis == CoordinateAxis::NegativeZ &&
        target.front_face == FrontFaceWinding::CounterClockwise &&
        target.meters_per_unit == 1.0f;
}

std::optional<double> numeric_metadata(
    const aiScene& scene,
    std::string_view key) {
    if (!scene.mMetaData) return std::nullopt;
    for (unsigned int index = 0;
         index < scene.mMetaData->mNumProperties;
         ++index) {
        if (scene.mMetaData->mKeys[index].C_Str() != key)
            continue;
        const aiMetadataEntry& entry =
            scene.mMetaData->mValues[index];
        if (!entry.mData) return std::nullopt;
        switch (entry.mType) {
        case AI_FLOAT:
            return static_cast<double>(
                *static_cast<const float*>(entry.mData));
        case AI_DOUBLE:
            return *static_cast<const double*>(entry.mData);
        case AI_INT32:
            return static_cast<double>(
                *static_cast<const int32_t*>(entry.mData));
        case AI_UINT32:
            return static_cast<double>(
                *static_cast<const uint32_t*>(entry.mData));
        case AI_INT64:
            return static_cast<double>(
                *static_cast<const int64_t*>(entry.mData));
        case AI_UINT64:
            return static_cast<double>(
                *static_cast<const uint64_t*>(entry.mData));
        default:
            return std::nullopt;
        }
    }
    return std::nullopt;
}

unsigned int postprocess_flags(
    const MeshImportSettings& settings,
    ModelSourceFormat source_format) {
    unsigned int flags = aiProcess_SortByPType;
    // Assimp exposes imported texture coordinates using its conventional
    // bottom-left image origin for FBX/OBJ and also for its glTF importer.
    // SenTwin uploads decoded image rows unchanged, so Vulkan samples them with
    // a top-left origin. Normalize every supported source format here.
    if (source_format == ModelSourceFormat::Fbx ||
        source_format == ModelSourceFormat::Obj ||
        source_format == ModelSourceFormat::Gltf ||
        source_format == ModelSourceFormat::Glb) {
        flags |= aiProcess_FlipUVs;
    }
    if (settings.triangulate) {
        flags |= aiProcess_Triangulate;
    }
    if (settings.join_identical_vertices) {
        flags |= aiProcess_JoinIdenticalVertices;
    }
    if (settings.generate_missing_normals) {
        flags |= aiProcess_GenSmoothNormals;
    }
    if (settings.generate_missing_tangents) {
        flags |= aiProcess_CalcTangentSpace;
    }
    if (settings.improve_vertex_cache_locality) {
        flags |= aiProcess_ImproveCacheLocality;
    }
    if (settings.validate_data_structure) {
        flags |= aiProcess_ValidateDataStructure;
    }
    if (settings.split_large_meshes) {
        flags |= aiProcess_SplitLargeMeshes;
    }
    if (settings.max_bone_influences <= kMaxSupportedBoneInfluences) {
        if (!settings.enable_skinning) flags |= aiProcess_LimitBoneWeights;
    }
    return flags;
}

float source_scale_in_meters(
    const aiScene& scene,
    const MeshImportSettings& settings,
    ModelImportResult& result) {
    if (settings.source_unit_scale > 0.0f) {
        return settings.source_unit_scale;
    }

    const std::optional<double> unit_scale_centimeters =
        numeric_metadata(scene, "UnitScaleFactor");
    if (unit_scale_centimeters &&
        std::isfinite(*unit_scale_centimeters) &&
        *unit_scale_centimeters > 0.0) {
        const float meters_per_unit =
            static_cast<float>(*unit_scale_centimeters * 0.01);
        result.add_message(
            ImportSeverity::Info,
            "Assimp.UnitScaleApplied",
            "Source UnitScaleFactor=" +
                std::to_string(*unit_scale_centimeters) +
                " centimeters per unit; SenTwin scale=" +
                std::to_string(meters_per_unit) +
                " meters per unit");
        return meters_per_unit;
    }

    result.add_message(
        ImportSeverity::Info,
        "Assimp.UnitScaleDefault",
        "Source unit metadata is absent; one source unit is treated as one meter");
    return 1.0f;
}

TextureUsage texture_usage(MaterialTextureSemantic semantic) {
    switch (semantic) {
    case MaterialTextureSemantic::BaseColor: return TextureUsage::Color;
    case MaterialTextureSemantic::Normal: return TextureUsage::Normal;
    case MaterialTextureSemantic::Metallic: return TextureUsage::Metallic;
    case MaterialTextureSemantic::Roughness: return TextureUsage::Roughness;
    case MaterialTextureSemantic::MetallicRoughness: return TextureUsage::MetallicRoughness;
    case MaterialTextureSemantic::Occlusion: return TextureUsage::Occlusion;
    case MaterialTextureSemantic::Emissive: return TextureUsage::Emissive;
    case MaterialTextureSemantic::Height: return TextureUsage::Height;
    }
    return TextureUsage::Unknown;
}

TextureAddressMode address_mode(aiTextureMapMode mode) {
    switch (mode) {
    case aiTextureMapMode_Clamp: return TextureAddressMode::ClampToEdge;
    case aiTextureMapMode_Mirror: return TextureAddressMode::MirroredRepeat;
    case aiTextureMapMode_Decal: return TextureAddressMode::ClampToBorder;
    case aiTextureMapMode_Wrap:
    default: return TextureAddressMode::Repeat;
    }
}

struct DecodedImage {
    int width = 0;
    int height = 0;
    std::vector<std::byte> rgba;
};

bool decode_image_memory(
    const stbi_uc* bytes,
    int byte_count,
    DecodedImage& output,
    std::string& error) {
    if (stbi_is_hdr_from_memory(bytes, byte_count)) {
        error = "HDR source requires a floating-point Texture Artifact; RGBA8 model texture import cannot preserve HDR radiance";
        return false;
    }
    int channels = 0;
    stbi_uc* decoded = stbi_load_from_memory(
        bytes, byte_count, &output.width, &output.height, &channels, STBI_rgb_alpha);
    if (!decoded) {
        error = stbi_failure_reason() ? stbi_failure_reason() : "unknown image decode error";
        return false;
    }
    const size_t size = static_cast<size_t>(output.width) * output.height * 4;
    output.rgba.resize(size);
    std::memcpy(output.rgba.data(), decoded, size);
    stbi_image_free(decoded);
    return true;
}

bool decode_texture(
    const aiScene& scene,
    const std::filesystem::path& model_path,
    const aiString& texture_path,
    DecodedImage& output,
    std::filesystem::path& resolved_path,
    std::string& error, ImportStatistics& statistics, const MeshImportSettings& settings) {
    ++statistics.texture_decode_calls;
    if (const aiTexture* embedded = scene.GetEmbeddedTexture(texture_path.C_Str())) {
        resolved_path = std::filesystem::u8path(texture_path.C_Str());
        if (embedded->mHeight == 0) {
            if (embedded->mWidth > static_cast<unsigned int>(std::numeric_limits<int>::max())) {
                error = "embedded compressed texture is too large";
                return false;
            }
            ImportTimingScope timing{statistics.texture_decode_milliseconds};
            return decode_image_memory(
                reinterpret_cast<const stbi_uc*>(embedded->pcData),
                static_cast<int>(embedded->mWidth), output, error);
        }

        ImportTimingScope timing{statistics.texture_decode_milliseconds};
        output.width = static_cast<int>(embedded->mWidth);
        output.height = static_cast<int>(embedded->mHeight);
        const size_t pixel_count = static_cast<size_t>(embedded->mWidth) * embedded->mHeight;
        output.rgba.resize(pixel_count * 4);
        for (size_t index = 0; index < pixel_count; ++index) {
            const aiTexel& pixel = embedded->pcData[index];
            output.rgba[index * 4 + 0] = static_cast<std::byte>(pixel.r);
            output.rgba[index * 4 + 1] = static_cast<std::byte>(pixel.g);
            output.rgba[index * 4 + 2] = static_cast<std::byte>(pixel.b);
            output.rgba[index * 4 + 3] = static_cast<std::byte>(pixel.a);
        }
        return true;
    }

    ImportTimingScope read_timing{statistics.texture_read_milliseconds};
    const std::filesystem::path referenced =
        std::filesystem::u8path(texture_path.C_Str());
    std::ifstream image_file;
    auto candidates = sentwin::assets::model_texture_dependency_candidates(model_path, referenced);
    if (const auto relocated = settings.texture_relocations.find(ai_string(texture_path));
        relocated != settings.texture_relocations.end()) {
        auto replacement = sentwin::core::path_from_utf8(relocated->second);
        candidates = {replacement.is_absolute() ? replacement : model_path.parent_path() / replacement};
    }
    for (const auto& candidate : candidates) {
        image_file.open(
            candidate, std::ios::binary | std::ios::ate);
        if (image_file) {
            resolved_path = candidate;
            break;
        }
        image_file.clear();
    }
    if (!image_file) {
        error = "cannot open texture file";
        return false;
    }
    const std::streamoff image_size = image_file.tellg();
    if (image_size <= 0 ||
        image_size > std::numeric_limits<int>::max()) {
        error = "texture file is empty or too large";
        return false;
    }
    image_file.seekg(0, std::ios::beg);
    std::vector<stbi_uc> encoded(static_cast<size_t>(image_size));
    if (!image_file.read(
            reinterpret_cast<char*>(encoded.data()),
            static_cast<std::streamsize>(encoded.size()))) {
        error = "cannot read texture file";
        return false;
    }
    read_timing.finish();
    ImportTimingScope timing{statistics.texture_decode_milliseconds};
    return decode_image_memory(
        encoded.data(),
        static_cast<int>(encoded.size()),
        output,
        error);
}

class ImportConverter {
public:
    ImportConverter(
        const aiScene& scene,
        const std::filesystem::path& source_path,
        const MeshImportSettings& settings,
        ModelImportResult& result,
        float unit_scale)
        : scene_(scene), source_path_(source_path), settings_(settings),
          result_(result), unit_scale_(unit_scale) {
        auto document = gltf_document(source_path, result.source_format);
        gltf_materials_ = document.value("materials", nlohmann::json::array());
        if (settings.enable_model_animation) gltf_ = std::move(document);
    }

    bool convert() {
        collect_texture_sources();
        // Display policy never deletes source material identities or dependencies.
        convert_materials();
        if (!convert_meshes()) {
            return false;
        }
        if (skipped_nontriangle_faces_ > 0) {
            result_.add_message(
                ImportSeverity::Warning,
                "Assimp.SkippedNonTrianglePrimitives",
                "Skipped " + std::to_string(skipped_nontriangle_faces_) +
                    " line/point face(s) and " +
                    std::to_string(skipped_nontriangle_meshes_) +
                    " non-renderable mesh(es); triangle geometry was preserved");
        }
        result_.model = std::make_shared<ModelAsset>();
        result_.model->use_imported_materials = settings_.import_materials;
        result_.model->material_remaps = settings_.material_remaps;
        result_.model->handle.uuid = deterministic_uuid(source_path_, "model", "root");
        result_.model->name =
            sentwin::core::path_to_utf8(source_path_.stem());
        if (result_.model->name.empty()) {
            result_.model->name = "Imported Model";
        }
        result_.model->source_path = source_path_;
        result_.model->mesh_refs.reserve(result_.meshes.size());
        for (const auto& mesh : result_.meshes) {
            result_.model->mesh_refs.push_back(mesh->handle);
        }
        result_.model->material_refs.reserve(result_.materials.size());
        for (const auto& material : result_.materials) {
            result_.model->material_refs.push_back(material->handle);
        }

        if (!scene_.mRootNode) {
            result_.add_message(ImportSeverity::Error, "Assimp.MissingRoot", "Scene has no root node");
            return false;
        }
        convert_node(*scene_.mRootNode, kInvalidModelNodeIndex, "");
        result_.model->root_node = 0;
        if (settings_.enable_skinning && !collect_skin_bindings()) return false;
        if (settings_.enable_model_animation && !collect_animation_clips()) return false;
        {
            ImportTimingScope bounds_timing{result_.statistics.bounds_milliseconds};
            result_.model->recalculate_hierarchy_bounds();
        }

        if (scene_.mNumAnimations > 0 && settings_.import_animations && !settings_.enable_model_animation) {
            result_.add_message(
                ImportSeverity::Warning,
                "Assimp.AnimationDeferred",
                "Animation was detected. Enable Model Prefab animation in Rig import settings to import supported Clips.");
        }
        if (has_bones_ && settings_.import_skeleton && !settings_.enable_skinning) {
            result_.add_message(
                ImportSeverity::Warning,
                "Assimp.SkeletonDeferred",
                "Skinning is disabled. The legacy import retains weight streams and displays the bind shape.");
        }
        return true;
    }

private:
    bool collect_animation_clips() {
        if (!settings_.enable_skinning || !settings_.import_animations)
            return skin_error("Animation Clips require the Model Prefab Rig importer");
        if (!scene_.HasAnimations()) return true;
        if (result_.skins.empty() || scene_.mNumAnimations > kModelClipLimit)
            return skin_error("Animation requires a verified glTF/GLB rig with at most 32 Clips");
        try {
            const auto& animations = gltf_.at("animations");
            const auto& gltf_nodes = gltf_.at("nodes");
            if (animations.size() != scene_.mNumAnimations)
                throw std::runtime_error("Source and Assimp Clip lists disagree");
            std::set<uint32_t> bones;
            std::size_t total_keys = 0;
            for (const auto& skin : result_.skins)
                bones.insert(skin.joint_nodes.begin(), skin.joint_nodes.end());
            for (unsigned i = 0; i < scene_.mNumAnimations; ++i) {
                const auto& raw = animations.at(i);
                const auto& src = *scene_.mAnimations[i];
                if (src.mNumMeshChannels || src.mNumMorphMeshChannels || !std::isfinite(src.mDuration) ||
                    !std::isfinite(src.mTicksPerSecond) || src.mTicksPerSecond <= 0 || src.mDuration <= 0)
                    throw std::runtime_error("Clip has unsupported channels, invalid duration or ticks-per-second");
                const auto name = raw.value("name", std::string{});
                if (!name.empty() && name != ai_string(src.mName))
                    throw std::runtime_error("Source and Assimp Clip names disagree");
                enum Channel { Translation, Rotation, Scale };
                std::map<std::string, std::map<Channel, std::size_t>> channels;
                for (const auto& channel : raw.at("channels")) {
                    const auto& sampler = raw.at("samplers").at(channel.at("sampler").get<std::size_t>());
                    if (sampler.value("interpolation", std::string("LINEAR")) != "LINEAR")
                        throw std::runtime_error("Only LINEAR glTF animation samplers are supported");
                    const auto& target = channel.at("target");
                    const auto node = gltf_nodes.at(target.at("node").get<std::size_t>()).at("name").get<std::string>();
                    const auto path = target.at("path").get<std::string>();
                    if (path != "translation" && path != "rotation" && path != "scale")
                        throw std::runtime_error("Only joint translation, rotation and scale tracks are supported");
                    const auto count = gltf_.at("accessors").at(sampler.at("input").get<std::size_t>()).at("count").get<std::size_t>();
                    const auto kind = path == "translation" ? Translation : path == "rotation" ? Rotation : Scale;
                    if (!count || count > kModelClipKeyLimit || !channels[node].emplace(kind, count).second)
                        throw std::runtime_error("Clip has an empty, oversized or repeated channel");
                    total_keys += count;
                    if (total_keys > kModelAnimationKeyLimit)
                        throw std::runtime_error("Model exceeds the animation key budget");
                }
                if (channels.size() != src.mNumChannels)
                    throw std::runtime_error("Source and Assimp animation channels disagree");
                auto& imported = result_.animations.emplace_back();
                imported.clip = std::make_shared<AnimationAsset>();
                if (const auto extras = raw.find("extras"); extras != raw.end() && extras->is_object()) {
                    imported.persistent_id = extras->value("persistent_id", std::string{});
                    if (imported.persistent_id.size() > 256)
                        throw std::runtime_error("Clip persistent identity exceeds the supported size");
                }
                auto& clip = *imported.clip;
                clip.name = name.empty() ? "Animation Clip" : name;
                clip.duration = src.mDuration / src.mTicksPerSecond;
                for (unsigned j = 0; j < src.mNumChannels; ++j) {
                    const auto& input = *src.mChannels[j];
                    const auto joint = ai_string(input.mNodeName);
                    const auto node = skin_nodes_.find(joint);
                    if (node == skin_nodes_.end() || node->second.size() != 1 || !bones.contains(node->second.front()))
                        throw std::runtime_error("Missing, ambiguous or non-joint animation target " + joint);
                    const uint32_t id = node->second.front();
                    for (const auto& skin : result_.skins)
                        for (auto p = skin.owner; p != kInvalidModelNodeIndex; p = result_.model->nodes.at(p).parent_index)
                            if (p == id) throw std::runtime_error("An animated joint contains a skinned renderer");
                    const auto definitions = channels.extract(joint);
                    if (definitions.empty()) throw std::runtime_error("Animation channel has no unique source binding");
                    imported.source_nodes.push_back(id);
                    auto& track = clip.tracks.emplace_back();
                    const auto add = [&](Channel kind, auto& dest, const auto* keys, unsigned count, const auto& convert) {
                        const auto expected = definitions.mapped().find(kind);
                        if (expected == definitions.mapped().end()) return;
                        if (!keys || count != expected->second)
                            throw std::runtime_error("Assimp animation keys differ from the source channel");
                        for (unsigned k = 0; k < count; ++k)
                            dest.push_back({keys[k].mTime / src.mTicksPerSecond, convert(keys[k].mValue)});
                    };
                    add(Translation, track.translations, input.mPositionKeys, input.mNumPositionKeys,
                        [&](const auto& v) { return to_glm(v, unit_scale_); });
                    add(Rotation, track.rotations, input.mRotationKeys, input.mNumRotationKeys, [](const auto& v) {
                        const glm::quat q{v.w, v.x, v.y, v.z};
                        if (std::abs(glm::dot(q, q) - 1.f) > 1e-3f)
                            throw std::runtime_error("Animation rotation is not normalized");
                        return glm::normalize(q);
                    });
                    add(Scale, track.scales, input.mScalingKeys, input.mNumScalingKeys,
                        [](const auto& v) { return to_glm(v); });
                }
            }
            return true;
        } catch (const std::exception& error) {
            result_.add_message(ImportSeverity::Error, "Assimp.InvalidAnimation", error.what());
            return false;
        }
    }

    bool texture_enabled(const aiString& path) const {
        return settings_.import_textures && (scene_.GetEmbeddedTexture(path.C_Str())
            ? settings_.import_embedded_textures : settings_.import_external_textures);
    }

    void collect_texture_sources() {
        std::set<std::string> seen;
        for (unsigned int m = 0; m < scene_.mNumMaterials; ++m) {
            if (!scene_.mMaterials[m]) continue;
            for (int type = 1; type <= AI_TEXTURE_TYPE_MAX; ++type) {
                const auto kind = static_cast<aiTextureType>(type);
                for (unsigned int i = 0; i < scene_.mMaterials[m]->GetTextureCount(kind); ++i) {
                    aiString path;
                    if (scene_.mMaterials[m]->GetTexture(kind, i, &path) != AI_SUCCESS) continue;
                    const auto reference = ai_string(path);
                    if (!seen.insert(reference).second) continue;
                    ModelTextureSource info;
                    info.reference = reference;
                    info.embedded = scene_.GetEmbeddedTexture(path.C_Str()) != nullptr;
                    info.enabled = texture_enabled(path);
                    if (!info.embedded) {
                        auto candidates = model_texture_dependency_candidates(source_path_,
                            sentwin::core::path_from_utf8(reference));
                        if (const auto replacement = settings_.texture_relocations.find(reference);
                            replacement != settings_.texture_relocations.end()) {
                            auto file = sentwin::core::path_from_utf8(replacement->second);
                            candidates = {file.is_absolute() ? file : source_path_.parent_path() / file};
                        }
                        info.missing = true;
                        if (!candidates.empty()) info.resolved_path = candidates.front();
                        for (const auto& file : candidates) {
                            std::error_code error;
                            result_.input.dependencies.push_back({file.lexically_normal(),
                                read_model_file_fingerprint(file), ModelDependencyKind::Texture});
                            if (std::filesystem::is_regular_file(file, error)) {
                                info.resolved_path = file; info.missing = false; break;
                            }
                        }
                    }
                    result_.texture_sources.push_back(std::move(info));
                }
            }
        }
    }

    void convert_materials() {
        ImportTimingScope timing{result_.statistics.material_conversion_milliseconds};
        material_handles_.resize(scene_.mNumMaterials);
        for (unsigned int material_index = 0; material_index < scene_.mNumMaterials; ++material_index) {
            const aiMaterial& source = *scene_.mMaterials[material_index];
            auto material = std::make_shared<MaterialAsset>();
            material->handle.uuid = deterministic_uuid(
                source_path_, "material", std::to_string(material_index));
            material_handles_[material_index] = material->handle;

            aiString source_name;
            source.Get(AI_MATKEY_NAME, source_name);
            material->name = asset_name(source_name, "Material " + std::to_string(material_index));

            aiColor4D color;
            if (source.Get(AI_MATKEY_BASE_COLOR, color) == AI_SUCCESS) {
                material->base_color = glm::clamp(to_glm(color), glm::vec4(0.0f), glm::vec4(1.0f));
            } else if (source.Get(AI_MATKEY_COLOR_DIFFUSE, color) == AI_SUCCESS) {
                material->base_color = glm::clamp(to_glm(color), glm::vec4(0.0f), glm::vec4(1.0f));
            }

            float value = 0.0f;
            if (source.Get(AI_MATKEY_OPACITY, value) == AI_SUCCESS) {
                material->base_color.a *= std::clamp(value, 0.0f, 1.0f);
            }
            if (source.Get(AI_MATKEY_METALLIC_FACTOR, value) == AI_SUCCESS) {
                material->metallic = std::clamp(value, 0.0f, 1.0f);
            }
            if (source.Get(AI_MATKEY_ROUGHNESS_FACTOR, value) == AI_SUCCESS) {
                material->roughness = std::clamp(value, 0.0f, 1.0f);
            } else if (source.Get(AI_MATKEY_SHININESS, value) == AI_SUCCESS && value >= 0.0f) {
                material->roughness = std::clamp(
                    std::sqrt(2.0f / (value + 2.0f)), 0.04f, 1.0f);
                result_.add_message(
                    ImportSeverity::Info,
                    "Assimp.ShininessToRoughness",
                    "Converted legacy shininess to roughness",
                    material->name);
            }

            if (source.Get(AI_MATKEY_COLOR_EMISSIVE, color) == AI_SUCCESS) {
                material->emissive = glm::max(glm::vec3(color.r, color.g, color.b), glm::vec3(0.0f));
            }
            if (source.Get(AI_MATKEY_EMISSIVE_INTENSITY, value) == AI_SUCCESS && value >= 0.0f) {
                material->emissive *= value;
            }

            int integer = 0;
            material->use_vertex_colors =
                settings_.import_vertex_colors && settings_.use_vertex_colors;
            if (source.Get(AI_MATKEY_TWOSIDED, integer) == AI_SUCCESS) {
                material->double_sided = integer != 0;
            }
            aiString alpha_mode;
            if (source.Get(AI_MATKEY_GLTF_ALPHAMODE, alpha_mode) == AI_SUCCESS) {
                const std::string mode = ai_string(alpha_mode);
                if (mode == "MASK") material->alpha_mode = AlphaMode::Mask;
                else if (mode == "BLEND") material->alpha_mode = AlphaMode::Blend;
                else material->alpha_mode = AlphaMode::Opaque;
            } else if (material->base_color.a < 0.999f) {
                material->alpha_mode = AlphaMode::Blend;
            }
            if (source.Get(AI_MATKEY_GLTF_ALPHACUTOFF, value) == AI_SUCCESS) {
                material->alpha_cutoff = std::clamp(value, 0.0f, 1.0f);
            }
            if (material_index < gltf_materials_.size()) {
                const auto& metadata = gltf_materials_[material_index];
                if (metadata.contains("normalTexture")) {
                    material->normal_scale = std::max(
                        0.0f,
                        metadata["normalTexture"].value(
                            "scale", material->normal_scale));
                }
                if (metadata.contains("occlusionTexture")) {
                    material->occlusion_strength = std::clamp(
                        metadata["occlusionTexture"].value(
                            "strength",
                            material->occlusion_strength),
                        0.0f, 1.0f);
                }
            }

            convert_material_textures(source, *material);

            std::string validation_error;
            if (!material->validate(&validation_error)) {
                result_.add_message(
                    ImportSeverity::Error, "Assimp.InvalidMaterial", validation_error, material->name);
                continue;
            }
            result_.materials.push_back(std::move(material));
        }
    }

    MaterialTextureBinding* find_binding(MaterialAsset& material, MaterialTextureSemantic semantic) {
        for (auto& binding : material.textures) {
            if (binding.semantic == semantic) return &binding;
        }
        return nullptr;
    }

    void erase_binding(MaterialAsset& material, MaterialTextureSemantic semantic) {
        std::erase_if(material.textures, [semantic](const MaterialTextureBinding& binding) {
            return binding.semantic == semantic;
        });
    }

    void convert_material_textures(
        const aiMaterial& source,
        MaterialAsset& material) {
        const ModelSourceFormat format = result_.source_format;
        if (format == ModelSourceFormat::Gltf ||
            format == ModelSourceFormat::Glb) {
            add_texture_binding(
                source, aiTextureType_BASE_COLOR,
                aiTextureType_DIFFUSE,
                MaterialTextureSemantic::BaseColor, material);
            add_texture_binding(
                source, aiTextureType_NORMAL_CAMERA,
                aiTextureType_NORMALS,
                MaterialTextureSemantic::Normal, material);
            add_texture_binding(
                source, aiTextureType_GLTF_METALLIC_ROUGHNESS,
                aiTextureType_NONE,
                MaterialTextureSemantic::MetallicRoughness, material);
            // Older Assimp builds may expose the same glTF image through the
            // two generic PBR slots instead of the dedicated slot.
            if (!material.texture(
                    MaterialTextureSemantic::MetallicRoughness)) {
                add_texture_binding(
                    source, aiTextureType_METALNESS,
                    aiTextureType_NONE,
                    MaterialTextureSemantic::Metallic, material);
                add_texture_binding(
                    source, aiTextureType_DIFFUSE_ROUGHNESS,
                    aiTextureType_NONE,
                    MaterialTextureSemantic::Roughness, material);
                combine_shared_metallic_roughness(material);
            }
            add_texture_binding(
                source, aiTextureType_AMBIENT_OCCLUSION,
                aiTextureType_LIGHTMAP,
                MaterialTextureSemantic::Occlusion, material);
            add_texture_binding(
                source, aiTextureType_EMISSION_COLOR,
                aiTextureType_EMISSIVE,
                MaterialTextureSemantic::Emissive, material);
        } else {
            const bool legacy_obj = format == ModelSourceFormat::Obj;
            add_texture_binding(
                source,
                legacy_obj
                    ? aiTextureType_DIFFUSE
                    : aiTextureType_BASE_COLOR,
                legacy_obj
                    ? aiTextureType_BASE_COLOR
                    : aiTextureType_DIFFUSE,
                MaterialTextureSemantic::BaseColor, material);
            add_texture_binding(
                source, aiTextureType_NORMALS,
                aiTextureType_NORMAL_CAMERA,
                MaterialTextureSemantic::Normal, material);
            if (!material.texture(MaterialTextureSemantic::Normal)) {
                add_texture_binding(
                    source, aiTextureType_HEIGHT,
                    aiTextureType_NONE,
                    MaterialTextureSemantic::Height, material);
            }
            add_texture_binding(
                source, aiTextureType_METALNESS,
                aiTextureType_NONE,
                MaterialTextureSemantic::Metallic, material);
            add_texture_binding(
                source, aiTextureType_DIFFUSE_ROUGHNESS,
                aiTextureType_NONE,
                MaterialTextureSemantic::Roughness, material);
            combine_shared_metallic_roughness(material);
            add_texture_binding(
                source, aiTextureType_AMBIENT_OCCLUSION,
                aiTextureType_LIGHTMAP,
                MaterialTextureSemantic::Occlusion, material);
            add_texture_binding(
                source, aiTextureType_EMISSION_COLOR,
                aiTextureType_EMISSIVE,
                MaterialTextureSemantic::Emissive, material);
            apply_legacy_opacity_texture(source, material);
        }
        result_.add_message(
            ImportSeverity::Info,
            "Assimp.MaterialTextureMapping",
            std::string("Mapped ") +
                std::to_string(material.textures.size()) +
                " texture semantic(s) using " +
                model_source_format_name(format) + " rules",
            material.name);
    }

    void combine_shared_metallic_roughness(MaterialAsset& material) {
        auto* metallic = find_binding(
            material, MaterialTextureSemantic::Metallic);
        auto* roughness = find_binding(
            material, MaterialTextureSemantic::Roughness);
        if (!metallic || !roughness ||
            metallic->texture_ref != roughness->texture_ref)
            return;
        MaterialTextureBinding packed = *metallic;
        packed.semantic = MaterialTextureSemantic::MetallicRoughness;
        packed.channels = {
            TextureComponent::One,
            TextureComponent::Green,
            TextureComponent::Blue,
            TextureComponent::One};
        erase_binding(material, MaterialTextureSemantic::Metallic);
        erase_binding(material, MaterialTextureSemantic::Roughness);
        material.textures.push_back(std::move(packed));
    }

    void apply_legacy_opacity_texture(
        const aiMaterial& source,
        MaterialAsset& material) {
        if (source.GetTextureCount(aiTextureType_OPACITY) == 0)
            return;
        aiString path;
        aiTextureMapping mapping = aiTextureMapping_UV;
        unsigned int uv_index = 0;
        float blend = 1.0f;
        aiTextureOp operation = aiTextureOp_Multiply;
        std::array<aiTextureMapMode, 3> modes{
            aiTextureMapMode_Wrap,
            aiTextureMapMode_Wrap,
            aiTextureMapMode_Wrap};
        if (source.GetTexture(
                aiTextureType_OPACITY, 0, &path, &mapping,
                &uv_index, &blend, &operation, modes.data()) !=
                AI_SUCCESS ||
            mapping != aiTextureMapping_UV)
            return;
        if (!texture_enabled(path)) return;
        DecodedImage opacity;
        std::filesystem::path resolved_path;
        std::string decode_error;
        if (!decode_texture(
                scene_, source_path_, path,
                opacity, resolved_path, decode_error, result_.statistics, settings_)) {
            result_.add_message(
                ImportSeverity::Warning,
                "Assimp.OpacityTextureDecodeFailed",
                "Cannot decode Opacity texture '" +
                    ai_string(path) + "': " + decode_error,
                material.name);
            return;
        }

        const MaterialTextureBinding* existing_binding =
            material.texture(MaterialTextureSemantic::BaseColor);
        std::shared_ptr<TextureAsset> existing_texture;
        if (existing_binding) {
            const auto found = std::find_if(
                result_.textures.begin(),
                result_.textures.end(),
                [&](const auto& texture) {
                    return texture &&
                        texture->handle ==
                            existing_binding->texture_ref;
                });
            if (found != result_.textures.end())
                existing_texture = *found;
        }
        auto combined = existing_texture
            ? std::make_shared<TextureAsset>(*existing_texture)
            : std::make_shared<TextureAsset>();
        combined->handle.uuid = deterministic_uuid(
            source_path_, "texture",
            material.handle.uuid + "|opacity|" + ai_string(path));
        result_.texture_source_keys[combined->handle.uuid] = "opacity:" + ai_string(path);
        combined->name = material.name + " BaseColor+Opacity";
        combined->usage = TextureUsage::Color;
        combined->color_space = ColorSpace::Srgb;
        combined->format = PixelFormat::Rgba8Srgb;
        if (!existing_texture) {
            combined->source_path = resolved_path;
            combined->width =
                static_cast<uint32_t>(opacity.width);
            combined->height =
                static_cast<uint32_t>(opacity.height);
            combined->data.assign(
                static_cast<size_t>(opacity.width) *
                    opacity.height * 4,
                std::byte{0xff});
            combined->sampler.address_u =
                address_mode(modes[0]);
            combined->sampler.address_v =
                address_mode(modes[1]);
            combined->sampler.address_w =
                address_mode(modes[2]);
        } else {
            combined->data.resize(
                static_cast<size_t>(combined->width) *
                combined->height * 4);
        }
        for (uint32_t y = 0; y < combined->height; ++y) {
            const uint32_t source_y = std::min(
                static_cast<uint32_t>(
                    static_cast<uint64_t>(y) *
                    opacity.height / combined->height),
                static_cast<uint32_t>(opacity.height - 1));
            for (uint32_t x = 0; x < combined->width; ++x) {
                const uint32_t source_x = std::min(
                    static_cast<uint32_t>(
                        static_cast<uint64_t>(x) *
                        opacity.width / combined->width),
                    static_cast<uint32_t>(opacity.width - 1));
                const size_t destination =
                    (static_cast<size_t>(y) * combined->width + x) * 4;
                const size_t source_pixel =
                    (static_cast<size_t>(source_y) *
                         opacity.width +
                     source_x) * 4;
                const uint32_t previous =
                    std::to_integer<uint8_t>(
                        combined->data[destination + 3]);
                const uint32_t mask =
                    std::to_integer<uint8_t>(
                        opacity.rgba[source_pixel]);
                combined->data[destination + 3] =
                    static_cast<std::byte>(
                        previous * mask / 255u);
            }
        }
        combined->mip_levels.clear();
        combined->mip_count = 1;
        combined->mip_levels.push_back({
            combined->width, combined->height,
            1, 0, 0, 0, combined->data.size()});
        std::string mip_error;
        generate_mips_profiled(*combined, &mip_error);

        MaterialTextureBinding replacement;
        if (existing_binding) replacement = *existing_binding;
        replacement.semantic =
            MaterialTextureSemantic::BaseColor;
        replacement.texture_ref = combined->handle;
        if (!existing_binding) replacement.texcoord_set = uv_index;
        erase_binding(
            material, MaterialTextureSemantic::BaseColor);
        material.textures.push_back(std::move(replacement));
        result_.textures.push_back(std::move(combined));
        material.alpha_mode = AlphaMode::Blend;
        result_.add_message(
            ImportSeverity::Info,
            "Assimp.OpacityTextureMerged",
            "Merged legacy Opacity texture into Base Color alpha",
            material.name);
    }

    std::optional<float> texture_scalar_property(
        const aiMaterial& source,
        const char* key,
        std::initializer_list<aiTextureType> preferred_types) const {
        for (unsigned int index = 0;
             index < source.mNumProperties;
             ++index) {
            const aiMaterialProperty* property =
                source.mProperties[index];
            if (!property || ai_string(property->mKey) != key)
                continue;
            const bool preferred = std::find(
                preferred_types.begin(),
                preferred_types.end(),
                static_cast<aiTextureType>(property->mSemantic)) !=
                preferred_types.end();
            if (!preferred ||
                property->mType != aiPTI_Float ||
                property->mDataLength < sizeof(float))
                continue;
            float value = 0.0f;
            std::memcpy(&value, property->mData, sizeof(float));
            if (std::isfinite(value)) return value;
        }
        return std::nullopt;
    }

    void add_texture_binding(
        const aiMaterial& source,
        aiTextureType primary,
        aiTextureType fallback,
        MaterialTextureSemantic semantic,
        MaterialAsset& material) {
        aiTextureType selected = primary;
        if (source.GetTextureCount(primary) == 0) {
            selected = fallback;
        }
        if (selected == aiTextureType_NONE || source.GetTextureCount(selected) == 0) {
            return;
        }

        aiString path;
        aiTextureMapping mapping = aiTextureMapping_UV;
        unsigned int uv_index = 0;
        float blend = 1.0f;
        aiTextureOp operation = aiTextureOp_Multiply;
        std::array<aiTextureMapMode, 3> modes{
            aiTextureMapMode_Wrap, aiTextureMapMode_Wrap, aiTextureMapMode_Wrap};
        if (source.GetTexture(selected, 0, &path, &mapping, &uv_index, &blend,
                &operation, modes.data()) != AI_SUCCESS) {
            return;
        }
        if (!texture_enabled(path)) return;
        if (mapping != aiTextureMapping_UV) {
            result_.add_message(
                ImportSeverity::Warning,
                "Assimp.UnsupportedTextureMapping",
                "Only UV texture mapping is currently supported",
                material.name);
            return;
        }
        if (uv_index > 7) {
            result_.add_message(
                ImportSeverity::Warning,
                "Assimp.UnsupportedUvSet",
                "Texture references UV set above SenTwin limit 7",
                material.name);
            return;
        }

        const bool srgb = material_texture_is_color(semantic);
        TextureFilter min_filter = TextureFilter::Linear;
        TextureFilter mag_filter = TextureFilter::Linear;
        if (result_.source_format == ModelSourceFormat::Gltf ||
            result_.source_format == ModelSourceFormat::Glb) {
            int filter = 0;
            if (source.Get(
                    AI_MATKEY_GLTF_MAPPINGFILTER_MAG(selected, 0),
                    filter) == AI_SUCCESS) {
                mag_filter = filter == 9728
                    ? TextureFilter::Nearest
                    : TextureFilter::Linear;
            }
            if (source.Get(
                    AI_MATKEY_GLTF_MAPPINGFILTER_MIN(selected, 0),
                    filter) == AI_SUCCESS) {
                min_filter =
                    filter == 9728 || filter == 9984 ||
                        filter == 9986
                    ? TextureFilter::Nearest
                    : TextureFilter::Linear;
            }
        }
        bool packed_metallic_roughness = false;
        if (semantic == MaterialTextureSemantic::Metallic ||
            semantic == MaterialTextureSemantic::Roughness) {
            const aiTextureType other_type = semantic == MaterialTextureSemantic::Metallic
                ? aiTextureType_DIFFUSE_ROUGHNESS : aiTextureType_METALNESS;
            aiString other_path;
            packed_metallic_roughness =
                source.GetTexture(other_type, 0, &other_path) == AI_SUCCESS &&
                ai_string(other_path) == ai_string(path);
        }
        const TextureUsage usage = packed_metallic_roughness
            ? TextureUsage::MetallicRoughness
            : texture_usage(semantic);
        const std::string cache_key = ai_string(path) + "|" +
            std::to_string(static_cast<int>(usage)) + "|" +
            (srgb ? "s" : "l") + "|sampler:" +
            std::to_string(static_cast<int>(modes[0])) + "," +
            std::to_string(static_cast<int>(modes[1])) + "," +
            std::to_string(static_cast<int>(modes[2])) + "," +
            std::to_string(static_cast<int>(min_filter)) + "," +
            std::to_string(static_cast<int>(mag_filter));
        AssetHandle texture_handle;
        if (const auto found = texture_cache_.find(cache_key); found != texture_cache_.end()) {
            ++result_.statistics.texture_cache_hits;
            texture_handle = found->second;
        } else {
            DecodedImage decoded;
            std::filesystem::path resolved_path;
            std::string decode_error;
            if (!decode_texture(scene_, source_path_, path, decoded, resolved_path, decode_error, result_.statistics, settings_)) {
                result_.add_message(
                    ImportSeverity::Warning,
                    "Assimp.TextureDecodeFailed",
                    "Cannot decode texture '" + ai_string(path) + "': " + decode_error,
                    material.name);
                return;
            }
            auto texture = std::make_shared<TextureAsset>();
            texture->handle.uuid = deterministic_uuid(source_path_, "texture", cache_key);
            result_.texture_source_keys[texture->handle.uuid] = cache_key;
            texture->name =
                sentwin::core::path_to_utf8(resolved_path.filename());
            if (texture->name.empty()) texture->name = ai_string(path);
            if (texture->name.empty()) texture->name = "Embedded Texture";
            texture->source_path = resolved_path;
            texture->usage = usage;
            texture->color_space = srgb ? ColorSpace::Srgb : ColorSpace::Linear;
            texture->format = srgb ? PixelFormat::Rgba8Srgb : PixelFormat::Rgba8Unorm;
            texture->width = static_cast<uint32_t>(decoded.width);
            texture->height = static_cast<uint32_t>(decoded.height);
            texture->sampler.address_u = address_mode(modes[0]);
            texture->sampler.address_v = address_mode(modes[1]);
            texture->sampler.address_w = address_mode(modes[2]);
            texture->sampler.min_filter = min_filter;
            texture->sampler.mag_filter = mag_filter;
            texture->data = std::move(decoded.rgba);
            texture->mip_levels.push_back(TextureMipLevel{
                texture->width, texture->height, 1, 0, 0, 0, texture->data.size()});
            std::string mip_error;
            if (!generate_mips_profiled(*texture, &mip_error)) {
                result_.add_message(
                    ImportSeverity::Warning,
                    "Assimp.TextureMipGenerationFailed",
                    mip_error,
                    material.name);
            }

            std::string validation_error;
            if (!texture->validate(&validation_error)) {
                result_.add_message(
                    ImportSeverity::Warning,
                    "Assimp.InvalidTexture",
                    validation_error,
                    material.name);
                return;
            }
            texture_handle = texture->handle;
            texture_cache_.emplace(cache_key, texture_handle);
            result_.textures.push_back(std::move(texture));
        }

        MaterialTextureBinding binding;
        binding.semantic = semantic;
        binding.texture_ref = texture_handle;
        binding.texcoord_set = uv_index;
        binding.strength = std::max(0.0f, blend);
        if (semantic == MaterialTextureSemantic::Normal)
            binding.strength = material.normal_scale;
        else if (semantic == MaterialTextureSemantic::Occlusion)
            binding.strength = material.occlusion_strength;
        aiUVTransform transform;
        if (source.Get(AI_MATKEY_UVTRANSFORM(selected, 0), transform) == AI_SUCCESS) {
            const float cosine = std::cos(transform.mRotation);
            const float sine = std::sin(transform.mRotation);
            binding.uv_transform = glm::mat3{
                transform.mScaling.x * cosine, transform.mScaling.x * sine, 0.0f,
                -transform.mScaling.y * sine, transform.mScaling.y * cosine, 0.0f,
                transform.mTranslation.x, transform.mTranslation.y, 1.0f,
            };
        }
        if (semantic == MaterialTextureSemantic::Metallic) {
            binding.channels.red = TextureComponent::Red;
        } else if (semantic == MaterialTextureSemantic::Roughness) {
            binding.channels.red = TextureComponent::Red;
        } else if (
            semantic == MaterialTextureSemantic::MetallicRoughness) {
            binding.channels = {
                TextureComponent::One,
                TextureComponent::Green,
                TextureComponent::Blue,
                TextureComponent::One};
        } else if (semantic == MaterialTextureSemantic::Occlusion) {
            binding.channels.red = TextureComponent::Red;
        }
        if (result_.source_format == ModelSourceFormat::Gltf ||
            result_.source_format == ModelSourceFormat::Glb) {
            float semantic_strength = 1.0f;
            bool found_strength = false;
            if (semantic == MaterialTextureSemantic::Normal) {
                for (const aiTextureType candidate : {
                         selected,
                         aiTextureType_NORMALS,
                         aiTextureType_NORMAL_CAMERA}) {
                    if (source.Get(
                            AI_MATKEY_GLTF_TEXTURE_SCALE(candidate, 0),
                            semantic_strength) == AI_SUCCESS) {
                        found_strength = true;
                        break;
                    }
                }
                if (!found_strength) {
                    if (const auto value = texture_scalar_property(
                            source, "$tex.scale",
                            {selected, aiTextureType_NORMALS,
                             aiTextureType_NORMAL_CAMERA})) {
                        semantic_strength = *value;
                        found_strength = true;
                    }
                }
            }
            if (semantic == MaterialTextureSemantic::Normal &&
                found_strength) {
                material.normal_scale =
                    std::max(0.0f, semantic_strength);
                binding.strength = material.normal_scale;
            } else if (semantic ==
                       MaterialTextureSemantic::Occlusion) {
                for (const aiTextureType candidate : {
                         selected,
                         aiTextureType_AMBIENT_OCCLUSION,
                         aiTextureType_LIGHTMAP}) {
                    if (source.Get(
                            AI_MATKEY_GLTF_TEXTURE_STRENGTH(candidate, 0),
                            semantic_strength) == AI_SUCCESS) {
                        found_strength = true;
                        break;
                    }
                }
                if (!found_strength) {
                    if (const auto value = texture_scalar_property(
                            source, "$tex.strength",
                            {selected,
                             aiTextureType_AMBIENT_OCCLUSION,
                             aiTextureType_LIGHTMAP})) {
                        semantic_strength = *value;
                        found_strength = true;
                    }
                }
            }
            if (semantic == MaterialTextureSemantic::Occlusion &&
                found_strength) {
                material.occlusion_strength =
                    std::clamp(semantic_strength, 0.0f, 1.0f);
                binding.strength = material.occlusion_strength;
            }
        }
        material.textures.push_back(binding);
    }

    bool convert_meshes() {
        ImportTimingScope timing{result_.statistics.mesh_conversion_milliseconds};
        result_.meshes.reserve(scene_.mNumMeshes);
        mesh_handles_.resize(scene_.mNumMeshes);
        mesh_result_indices_.assign(scene_.mNumMeshes, kInvalidModelNodeIndex);
        for (unsigned int mesh_index = 0; mesh_index < scene_.mNumMeshes; ++mesh_index) {
            const aiMesh& source = *scene_.mMeshes[mesh_index];
            unsigned int triangle_faces = 0;
            unsigned int nontriangle_faces = 0;
            for (unsigned int face_index = 0; face_index < source.mNumFaces; ++face_index) {
                const unsigned int index_count = source.mFaces[face_index].mNumIndices;
                if (index_count == 3) {
                    ++triangle_faces;
                } else if (index_count <= 2) {
                    ++nontriangle_faces;
                } else {
                    result_.add_message(
                        ImportSeverity::Error,
                        "Assimp.NonTriangleFace",
                        "Mesh " + std::to_string(mesh_index) + ", face " +
                            std::to_string(face_index) + " has " +
                            std::to_string(index_count) +
                            " indices after triangulation",
                        asset_name(source.mName, std::to_string(mesh_index)));
                    return false;
                }
            }
            skipped_nontriangle_faces_ += nontriangle_faces;
            if (triangle_faces == 0) {
                ++skipped_nontriangle_meshes_;
                continue;
            }
            if (!source.HasPositions()) {
                result_.add_message(
                    ImportSeverity::Error,
                    "Assimp.MeshMissingPositions",
                    "Mesh has no position stream",
                    asset_name(source.mName, std::to_string(mesh_index)));
                return false;
            }
            auto mesh = std::make_shared<MeshAsset>();
            mesh->handle.uuid = deterministic_uuid(source_path_, "mesh", std::to_string(mesh_index));
            mesh_handles_[mesh_index] = mesh->handle;
            mesh_result_indices_[mesh_index] = static_cast<uint32_t>(result_.meshes.size());
            mesh->name = asset_name(source.mName, "Mesh " + std::to_string(mesh_index));

            auto& vertices = mesh->geometry.vertices;
            vertices.positions.reserve(source.mNumVertices);
            if (source.HasNormals()) vertices.normals.reserve(source.mNumVertices);
            const bool has_source_frame=source.HasNormals() && source.HasTangentsAndBitangents();
            if (has_source_frame) vertices.tangents.reserve(source.mNumVertices);
            if (source.HasTextureCoords(0)) vertices.texcoord0.reserve(source.mNumVertices);
            if (source.HasTextureCoords(1)) vertices.texcoord1.reserve(source.mNumVertices);
            if (settings_.import_vertex_colors && source.HasVertexColors(0)) {
                vertices.colors0.reserve(source.mNumVertices);
            }
            bool repaired_vertex_attributes = false;
            if (source.mMaterialIndex < material_handles_.size()) {
                const AssetHandle& material_handle =
                    material_handles_[source.mMaterialIndex];
                const auto material = std::find_if(
                    result_.materials.begin(),
                    result_.materials.end(),
                    [&](const auto& candidate) {
                        return candidate &&
                            candidate->handle == material_handle;
                    });
                if (material != result_.materials.end()) {
                    for (const MaterialTextureBinding& binding :
                         (*material)->textures) {
                        const bool unsupported =
                            binding.texcoord_set > 1;
                        const bool missing_uv1 =
                            binding.texcoord_set == 1 &&
                            !source.HasTextureCoords(1);
                        if (!unsupported && !missing_uv1) continue;
                        const std::string warning_key =
                            mesh->handle.uuid + "|" +
                            std::to_string(binding.texcoord_set);
                        if (!uv_warnings_.insert(
                                warning_key).second)
                            continue;
                        result_.add_message(
                            ImportSeverity::Warning,
                            unsupported
                                ? "Assimp.UnsupportedMaterialUvSet"
                                : "Assimp.MissingMaterialUvSet",
                            "Material texture references UV set " +
                                std::to_string(binding.texcoord_set) +
                                (unsupported
                                    ? ", but SenTwin currently supports only "
                                      "UV0 and UV1; UV0 will be used"
                                    : ", but the Mesh does not provide UV1; "
                                      "UV0 will be used"),
                            mesh->name);
                    }
                }
            }
            for (unsigned int vertex = 0; vertex < source.mNumVertices; ++vertex) {
                const glm::vec3 position =
                    to_glm(source.mVertices[vertex], unit_scale_);
                if (!finite(position)) {
                    result_.add_message(
                        ImportSeverity::Error,
                        "Assimp.NonFinitePosition",
                        "Mesh contains a non-finite position at vertex " +
                            std::to_string(vertex),
                        mesh->name);
                    return false;
                }
                vertices.positions.push_back(position);
                const auto attributes_started = profile_attributes_ ? std::chrono::steady_clock::now()
                    : std::chrono::steady_clock::time_point{};
                if (source.HasNormals()) {
                    vertices.normals.push_back(safe_normalize(
                        to_glm(source.mNormals[vertex]),
                        glm::vec3(0.0f, 1.0f, 0.0f),
                        repaired_vertex_attributes));
                }
                if (has_source_frame) {
                    const auto normal=vertices.normals.back();
                    const auto reference = std::abs(normal.x)<.9f ? glm::vec3(1,0,0) : glm::vec3(0,1,0);
                    const auto orthogonal = glm::normalize(reference-normal*glm::dot(normal,reference));
                    const auto raw_tangent = safe_normalize(
                        to_glm(source.mTangents[vertex]),
                        orthogonal,
                        repaired_vertex_attributes);
                    const auto tangent=safe_normalize(raw_tangent-normal*glm::dot(normal,raw_tangent),
                        orthogonal,repaired_vertex_attributes);
                    const glm::vec3 bitangent = safe_normalize(
                        to_glm(source.mBitangents[vertex]),
                        glm::cross(normal,tangent),
                        repaired_vertex_attributes);
                    const float handedness = glm::dot(glm::cross(normal, tangent), bitangent) < 0.0f
                        ? -1.0f : 1.0f;
                    vertices.tangents.emplace_back(tangent, handedness);
                }
                if (profile_attributes_) result_.statistics.normal_tangent_milliseconds +=
                    elapsed_milliseconds(attributes_started, std::chrono::steady_clock::now());
                if (source.HasTextureCoords(0)) {
                    glm::vec2 uv(
                        source.mTextureCoords[0][vertex].x,
                        source.mTextureCoords[0][vertex].y);
                    if (!finite(uv)) { uv = glm::vec2(0.0f); repaired_vertex_attributes = true; }
                    vertices.texcoord0.push_back(uv);
                }
                if (source.HasTextureCoords(1)) {
                    glm::vec2 uv(
                        source.mTextureCoords[1][vertex].x, source.mTextureCoords[1][vertex].y);
                    if (!finite(uv)) { uv = glm::vec2(0.0f); repaired_vertex_attributes = true; }
                    vertices.texcoord1.push_back(uv);
                }
                if (settings_.import_vertex_colors && source.HasVertexColors(0)) {
                    glm::vec4 color = to_glm(source.mColors[0][vertex]);
                    if (!finite(color)) { color = glm::vec4(1.0f); repaired_vertex_attributes = true; }
                    vertices.colors0.push_back(color);
                }
            }
            if (repaired_vertex_attributes) {
                result_.add_message(
                    ImportSeverity::Warning,
                    "Assimp.RepairedVertexAttributes",
                    "Replaced non-finite or zero-length normals, tangents, "
                    "UVs, or vertex colors with safe defaults",
                    mesh->name);
            }

            mesh->geometry.indices.reserve(static_cast<size_t>(triangle_faces) * 3);
            uint32_t repaired_winding_faces = 0;
            for (unsigned int face_index = 0; face_index < source.mNumFaces; ++face_index) {
                const aiFace& face = source.mFaces[face_index];
                if (face.mNumIndices != 3) {
                    continue;
                }
                uint32_t i0 = face.mIndices[0];
                uint32_t i1 = face.mIndices[1];
                uint32_t i2 = face.mIndices[2];
                if (source.HasNormals() &&
                    i0 < vertices.positions.size() &&
                    i1 < vertices.positions.size() &&
                    i2 < vertices.positions.size()) {
                    const glm::vec3 geometric = glm::cross(
                        vertices.positions[i1] - vertices.positions[i0],
                        vertices.positions[i2] - vertices.positions[i0]);
                    const glm::vec3 expected =
                        vertices.normals[i0] +
                        vertices.normals[i1] +
                        vertices.normals[i2];
                    const float geometric_length2 =
                        glm::dot(geometric, geometric);
                    const float expected_length2 =
                        glm::dot(expected, expected);
                    if (geometric_length2 > 1.0e-20f &&
                        expected_length2 > 1.0e-12f &&
                        glm::dot(geometric, expected) < 0.0f) {
                        std::swap(i1, i2);
                        ++repaired_winding_faces;
                    }
                }
                mesh->geometry.indices.insert(
                    mesh->geometry.indices.end(), {i0, i1, i2});
            }
            if (repaired_winding_faces > 0) {
                result_.add_message(
                    ImportSeverity::Warning,
                    "Assimp.RepairedTriangleWinding",
                    "Repaired " +
                        std::to_string(repaired_winding_faces) +
                        " triangle(s) whose winding disagreed with imported normals",
                    mesh->name);
            }

            if (source.HasBones()) {
                has_bones_ = true;
                if (settings_.enable_skinning) {
                    if (!import_skin_weights(source, *mesh)) return false;
                } else import_bone_weights(source, *mesh);
            }
            {
                ImportTimingScope bounds_timing{result_.statistics.bounds_milliseconds};
                mesh->recalculate_bounds();
            }
            SubMesh submesh;
            submesh.index_count = static_cast<uint32_t>(mesh->geometry.indices.size());
            submesh.bounds = mesh->bounds;
            if (source.mMaterialIndex < material_handles_.size()) {
                submesh.material_ref = material_handles_[source.mMaterialIndex];
            }
            mesh->submeshes.push_back(submesh);

            MeshOptimizationStatistics optimization;
            std::string optimization_error;
            const auto optimization_started = std::chrono::steady_clock::now();
            auto mesh_settings = settings_;
            if (source.HasBones() && settings_.enable_skinning) {
                mesh_settings.generate_mesh_chunks = false;
                mesh_settings.generate_lods = false;
            }
            if (!optimize_mesh_and_build_chunks(
                    *mesh, mesh_settings, &optimization, &optimization_error)) {
                result_.add_message(
                    ImportSeverity::Error,
                    "MeshOptimizer.Failed",
                    optimization_error,
                    mesh->name);
                return false;
            }
            result_.statistics.optimization_milliseconds += elapsed_milliseconds(optimization_started, std::chrono::steady_clock::now());
            result_.statistics.bounds_milliseconds += optimization.bounds_milliseconds;
            result_.statistics.lod_milliseconds += optimization.lod_milliseconds;
            result_.statistics.meshlet_milliseconds += optimization.meshlet_milliseconds;
            result_.add_message(
                ImportSeverity::Info,
                "MeshOptimizer.Completed",
                "Optimized " + std::to_string(optimization.index_count) +
                    " indices and generated " +
                    std::to_string(optimization.chunk_count) +
                    " Mesh Chunk(s) with " +
                    std::to_string(optimization.lod_count) +
                    " LOD level(s) and " +
                    std::to_string(optimization.meshlet_count) +
                    " Meshlet(s)",
                mesh->name);

            std::string validation_error;
            if (!mesh->validate(&validation_error)) {
                result_.add_message(
                    ImportSeverity::Error, "Assimp.InvalidMesh", validation_error, mesh->name);
                return false;
            }
            result_.meshes.push_back(std::move(mesh));
        }
        if (result_.meshes.empty()) {
            result_.add_message(
                ImportSeverity::Error,
                "Assimp.NoTriangleGeometry",
                "Model contains no triangle geometry to render");
            return false;
        }
        return true;
    }

    bool skin_error(std::string reason, std::string object = {}) {
        result_.add_message(ImportSeverity::Error, "Assimp.InvalidSkin", std::move(reason), std::move(object));
        return false;
    }

    bool import_skin_weights(const aiMesh& source, MeshAsset& mesh) {
        const auto limit = std::min<unsigned>(settings_.max_bone_influences, 4u);
        if (!settings_.import_skeleton)
            return skin_error("Rig import requires skeleton import to be enabled", mesh.name);
        if (source.mNumBones > kSkinBoneLimit)
            return skin_error("Skinned mesh exceeds the 64-joint budget", mesh.name);
        if (source.mNumVertices > kSkinVertexLimit)
            return skin_error("Skinned mesh exceeds the 65,536-vertex budget", mesh.name);
        auto& vertices = mesh.geometry.vertices;
        vertices.bone_indices.assign(source.mNumVertices, glm::uvec4(0));
        vertices.bone_weights.assign(source.mNumVertices, glm::vec4(0.f));
        std::vector<unsigned> counts(source.mNumVertices);
        for (unsigned i = 0; i < source.mNumBones; ++i) {
            if (!source.mBones[i]) return skin_error("Null source bone", mesh.name);
            const auto& bone = *source.mBones[i];
            for (unsigned j = 0; j < bone.mNumWeights; ++j) {
                const auto& weight = bone.mWeights[j];
                if (weight.mVertexId >= source.mNumVertices || !std::isfinite(weight.mWeight) || weight.mWeight < 0.f)
                    return skin_error("Invalid bone weight or vertex index", mesh.name);
                if (weight.mWeight == 0.f) continue;
                const auto vertex = weight.mVertexId;
                const auto channel = counts[vertex]++;
                if (channel >= limit) return skin_error("Vertex exceeds the supported influence budget", mesh.name);
                for (unsigned existing = 0; existing < channel; ++existing)
                    if (vertices.bone_indices[vertex][existing] == i) return skin_error("Repeated bone influence", mesh.name);
                vertices.bone_indices[vertex][channel] = i;
                vertices.bone_weights[vertex][channel] = weight.mWeight;
            }
        }
        if (!valid_skin_weights(vertices, source.mNumBones))
            return skin_error("Vertex skin weights must be finite, present and sum to one", mesh.name);
        return true;
    }

    bool collect_skin_bindings() {
        std::set<uint32_t> distinct;
        for (unsigned i = 0; i < scene_.mNumMeshes; ++i) {
            const auto* mesh = scene_.mMeshes[i];
            if (mesh && has_bones_ && mesh->mNumAnimMeshes != 0)
                return skin_error("Rig import does not support morph targets", ai_string(mesh->mName));
            if (!mesh || !mesh->HasBones()) continue;
            if (result_.source_format != ModelSourceFormat::Gltf && result_.source_format != ModelSourceFormat::Glb)
                return skin_error("The controlled Rig import supports glTF and GLB");
            if (mesh_result_indices_[i] == kInvalidModelNodeIndex)
                return skin_error("Skinned Mesh geometry is unavailable");
            ModelImportResult::ImportedSkin skin{mesh_result_indices_[i], kInvalidModelNodeIndex};
            const auto& nodes = result_.model->nodes;
            for (uint32_t j = 0; j < nodes.size(); ++j) {
                if (std::ranges::find(nodes[j].mesh_refs, mesh_handles_[i]) == nodes[j].mesh_refs.end()) continue;
                if (skin.owner != kInvalidModelNodeIndex) return skin_error("A skinned Mesh must have one source owner");
                skin.owner = j;
            }
            if (skin.owner == kInvalidModelNodeIndex) return skin_error("Skinned Mesh owner is missing");
            std::set<uint32_t> mesh_joints;
            for (unsigned j = 0; j < mesh->mNumBones; ++j) {
                const auto& bone = *mesh->mBones[j];
                const auto found = skin_nodes_.find(ai_string(bone.mName));
                if (found == skin_nodes_.end() || found->second.size() != 1)
                    return skin_error("Missing or ambiguous source bone", ai_string(bone.mName));
                const auto node = found->second.front();
                if (!mesh_joints.insert(node).second) return skin_error("Repeated source bone", ai_string(bone.mName));
                for (auto p = node; p != kInvalidModelNodeIndex; p = nodes[p].parent_index)
                    if (p == skin.owner) return skin_error("A skinned renderer cannot own an ancestor of its joint");
                const auto inverse = to_glm(bone.mOffsetMatrix, unit_scale_);
                if (!valid_skin_matrix(inverse)) return skin_error("Non-finite or singular inverse bind", ai_string(bone.mName));
                skin.joint_nodes.push_back(node);
                skin.inverse_binds.push_back(inverse);
                distinct.insert(node);
            }
            result_.skins.push_back(std::move(skin));
        }
        if (distinct.size() > kSkinBoneLimit) return skin_error("Skeleton exceeds the total bone budget");
        result_.statistics.bone_count = static_cast<uint32_t>(distinct.size());
        return true;
    }

    void import_bone_weights(const aiMesh& source, MeshAsset& mesh) {
        auto& vertices = mesh.geometry.vertices;
        vertices.bone_indices.assign(source.mNumVertices, glm::uvec4(0));
        vertices.bone_weights.assign(source.mNumVertices, glm::vec4(0.0f));
        std::vector<uint8_t> influence_counts(source.mNumVertices, 0);
        bool truncated = false;
        for (unsigned int bone_index = 0; bone_index < source.mNumBones; ++bone_index) {
            const aiBone& bone = *source.mBones[bone_index];
            for (unsigned int weight_index = 0; weight_index < bone.mNumWeights; ++weight_index) {
                const aiVertexWeight& weight = bone.mWeights[weight_index];
                if (weight.mVertexId >= source.mNumVertices) continue;
                uint8_t& count = influence_counts[weight.mVertexId];
                if (count >= kMaxSupportedBoneInfluences) {
                    truncated = true;
                    continue;
                }
                vertices.bone_indices[weight.mVertexId][count] = bone_index;
                vertices.bone_weights[weight.mVertexId][count] = weight.mWeight;
                ++count;
            }
        }
        for (glm::vec4& weights : vertices.bone_weights) {
            const float total = weights.x + weights.y + weights.z + weights.w;
            if (total > 0.0f) weights /= total;
        }
        if (truncated) {
            result_.add_message(
                ImportSeverity::Warning,
                "Assimp.BoneWeightsTruncated",
                "Vertex bone influences were truncated to four",
                mesh.name);
        }
        result_.statistics.bone_count += source.mNumBones;
    }

    uint32_t convert_node(const aiNode& source, uint32_t parent, const std::string& parent_path) {
        const uint32_t index = static_cast<uint32_t>(result_.model->nodes.size());
        if (settings_.enable_skinning) skin_nodes_[ai_string(source.mName)].push_back(index);
        const std::string name = asset_name(source.mName, "Node " + std::to_string(index));
        const std::string path = parent_path.empty() ? name : parent_path + "/" + name;
        result_.model->nodes.emplace_back();
        ModelNode& node = result_.model->nodes.back();
        node.name = name;
        node.parent_index = parent;
        node.local_transform = to_glm(
            source.mTransformation, unit_scale_);
        node.source_node_path = path;
        // DCC-exported persistent IDs may arrive as custom Assimp metadata.
        // Assimp names, array indices and FBX helper paths are not such IDs.
        aiString persistent_id;
        uint64_t persistent_number = 0;
        if (source.mMetaData && source.mMetaData->Get("persistent_id", persistent_id))
            result_.persistent_node_keys.emplace_back(persistent_id.C_Str());
        else if (source.mMetaData && source.mMetaData->Get("persistent_id", persistent_number))
            result_.persistent_node_keys.push_back(std::to_string(persistent_number));
        else
            result_.persistent_node_keys.emplace_back();
        node.mesh_refs.reserve(source.mNumMeshes);
        for (unsigned int local_mesh = 0; local_mesh < source.mNumMeshes; ++local_mesh) {
            const unsigned int mesh_index = source.mMeshes[local_mesh];
            if (mesh_index >= mesh_result_indices_.size() ||
                mesh_result_indices_[mesh_index] == kInvalidModelNodeIndex) continue;
            node.mesh_refs.push_back(mesh_handles_[mesh_index]);
            node.local_bounds.expand(
                result_.meshes[mesh_result_indices_[mesh_index]]->bounds);
        }
        result_.model->nodes[index].children.reserve(source.mNumChildren);
        for (unsigned int child = 0; child < source.mNumChildren; ++child) {
            const uint32_t child_index = convert_node(*source.mChildren[child], index, path);
            result_.model->nodes[index].children.push_back(child_index);
        }
        return index;
    }

    const aiScene& scene_;
    const std::filesystem::path& source_path_;
    const MeshImportSettings& settings_;
    ModelImportResult& result_;
    float unit_scale_ = 1.0f;
    bool has_bones_ = false;
    nlohmann::json gltf_;
    nlohmann::json gltf_materials_ = nlohmann::json::array();
    std::vector<AssetHandle> mesh_handles_;
    std::vector<uint32_t> mesh_result_indices_;
    std::unordered_map<std::string, std::vector<uint32_t>> skin_nodes_;
    size_t skipped_nontriangle_faces_ = 0;
    bool generate_mips_profiled(TextureAsset& texture, std::string* error) {
        ImportTimingScope timing{result_.statistics.texture_mip_milliseconds};
        return generate_texture_mips(texture, error);
    }
    bool profile_attributes_ = std::getenv("SENTWIN_IMPORT_PROFILE_ATTRIBUTES") != nullptr;
    size_t skipped_nontriangle_meshes_ = 0;
    std::vector<AssetHandle> material_handles_;
    std::unordered_set<std::string> uv_warnings_;
    std::unordered_map<std::string, AssetHandle> texture_cache_;
};

} // namespace

namespace sentwin::assets {

const char* AssimpMeshImporter::name() const {
    return "AssimpMeshImporter";
}

bool AssimpMeshImporter::supports_extension(std::string_view extension) const {
    return model_source_format_from_extension(extension) != ModelSourceFormat::Unknown;
}

ModelSourceFormat AssimpMeshImporter::detect_format(
    const std::filesystem::path& source_path) const {
    return model_source_format_from_extension(
        sentwin::core::path_to_utf8(source_path.extension()));
}

ModelImportResult AssimpMeshImporter::import(
    const std::filesystem::path& source_path,
    const MeshImportSettings& settings) {
    ModelImportResult result;
    result.source_path = source_path;
    result.source_format = detect_format(source_path);
    const auto total_begin = std::chrono::steady_clock::now();

    std::string settings_error;
    if (!settings.validate(&settings_error)) {
        result.add_message(ImportSeverity::Error, "Assimp.InvalidSettings", settings_error);
        return result;
    }
    if (!is_canonical_target(settings.target_coordinate_system)) {
        result.add_message(
            ImportSeverity::Error,
            "Assimp.UnsupportedCoordinateSystem",
            "AssimpMeshImporter v1 currently outputs only the SenTwin canonical coordinate system");
        return result;
    }
    if (result.source_format == ModelSourceFormat::Unknown) {
        result.add_message(
            ImportSeverity::Error, "Assimp.UnsupportedFormat", "Unsupported model file extension");
        return result;
    }

    std::error_code filesystem_error;
    if (!std::filesystem::is_regular_file(source_path, filesystem_error)) {
        result.add_message(
            ImportSeverity::Error,
            "Assimp.SourceNotFound",
            "Model source file does not exist or is not a regular file: " +
                sentwin::core::path_to_utf8(source_path));
        return result;
    }
    result.statistics.source_file_bytes = std::filesystem::file_size(source_path, filesystem_error);
    result.input.source_hash = read_model_file_fingerprint(source_path);
    auto meta = source_path;
    meta += ".meta";
    result.input.meta_hash = read_model_file_fingerprint(meta);

    Assimp::Importer importer;
    const auto full_source = std::filesystem::absolute(source_path, filesystem_error).lexically_normal();
    importer.SetIOHandler(new ModelInputIO(full_source, result.input));
    if (settings.split_large_meshes) {
        if (settings.max_vertices_per_mesh > 0) {
            importer.SetPropertyInteger(
                AI_CONFIG_PP_SLM_VERTEX_LIMIT,
                static_cast<int>(settings.max_vertices_per_mesh));
        }
        if (settings.max_indices_per_mesh > 0) {
            importer.SetPropertyInteger(
                AI_CONFIG_PP_SLM_TRIANGLE_LIMIT,
                static_cast<int>(settings.max_indices_per_mesh / 3));
        }
    }
    importer.SetPropertyInteger(
        AI_CONFIG_PP_LBW_MAX_WEIGHTS,
        static_cast<int>(std::min(settings.max_bone_influences, kMaxSupportedBoneInfluences)));

    const auto parse_begin = std::chrono::steady_clock::now();
    const aiScene* scene = importer.ReadFile(
        sentwin::core::path_to_utf8(source_path),
        postprocess_flags(settings, result.source_format));
    const auto parse_end = std::chrono::steady_clock::now();
    result.statistics.parse_milliseconds = elapsed_milliseconds(parse_begin, parse_end);
    if (!scene) {
        result.add_message(
            ImportSeverity::Error,
            "Assimp.ParseFailed",
            importer.GetErrorString() ? importer.GetErrorString() : "Assimp returned no scene");
        result.statistics.total_milliseconds = elapsed_milliseconds(total_begin, parse_end);
        return result;
    }
    if (scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE) {
        result.add_message(
            ImportSeverity::Warning,
            "Assimp.IncompleteScene",
            "Assimp marked the imported scene as incomplete");
    }

    result.has_deformation = scene->mNumAnimations != 0 ||
        scene->mNumSkeletons != 0;
    for (unsigned int i = 0; i < scene->mNumMeshes; ++i)
        result.has_deformation |= scene->mMeshes[i]->HasBones() ||
            scene->mMeshes[i]->mNumAnimMeshes != 0;

    const float unit_scale =
        source_scale_in_meters(*scene, settings, result);
    const auto convert_begin = std::chrono::steady_clock::now();
    ImportConverter converter(
        *scene,
        source_path,
        settings,
        result,
        unit_scale);
    if (!converter.convert() || result.has_errors()) {
        const auto failed_at = std::chrono::steady_clock::now();
        result.statistics.convert_milliseconds = elapsed_milliseconds(convert_begin, failed_at);
        result.statistics.total_milliseconds = elapsed_milliseconds(total_begin, failed_at);
        if (!result.has_errors()) {
            result.add_message(
                ImportSeverity::Error, "Assimp.ConvertFailed", "Assimp scene conversion failed");
        }
        return result;
    }
    const auto convert_end = std::chrono::steady_clock::now();

    result.statistics.node_count = static_cast<uint32_t>(result.model->nodes.size());
    result.statistics.mesh_count = static_cast<uint32_t>(result.meshes.size());
    result.statistics.material_count = static_cast<uint32_t>(result.materials.size());
    result.statistics.texture_count = static_cast<uint32_t>(result.textures.size());
    result.statistics.animation_count = static_cast<uint32_t>(result.animations.size());
    for (const auto& mesh : result.meshes) {
        result.statistics.submesh_count += static_cast<uint32_t>(mesh->submeshes.size());
        result.statistics.chunk_count += static_cast<uint32_t>(mesh->chunks.size());
        for (const MeshChunk& chunk : mesh->chunks) {
            result.statistics.lod_count +=
                static_cast<uint32_t>(chunk.lods.size());
            for (const MeshChunk::Lod& lod : chunk.lods) {
                result.statistics.meshlet_count +=
                    static_cast<uint32_t>(lod.meshlets.size());
            }
        }
        result.statistics.vertex_count += mesh->geometry.vertices.vertex_count();
        result.statistics.index_count += mesh->geometry.indices.size();
    }
    result.statistics.convert_milliseconds = elapsed_milliseconds(convert_begin, convert_end);
    result.statistics.total_milliseconds = elapsed_milliseconds(total_begin, convert_end);
    result.success = true;

    std::string validation_error;
    if (!result.validate(&validation_error)) {
        result.success = false;
        result.add_message(
            ImportSeverity::Error, "Assimp.ResultValidationFailed", validation_error);
    }
    return result;
}

} // namespace sentwin::assets
