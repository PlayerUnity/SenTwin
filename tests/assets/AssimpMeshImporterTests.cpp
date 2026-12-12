#include "../../src/assets/import/AssimpMeshImporter.h"
#include "../../src/assets/import/ModelImportService.h"
#include "../../src/assets/import/ModelTextureDependency.h"
#include "../../src/assets/texture/TextureMipGenerator.h"
#include "../../src/core/Utf8Path.h"

#include <assimp/Exporter.hpp>
#include <assimp/Importer.hpp>
#include <assimp/material.h>
#include <assimp/scene.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <regex>
#include <sstream>

namespace {

bool approximately_equal(float left, float right) {
    return std::abs(left - right) < 0.001f;
}

bool require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << message << '\n';
        return false;
    }
    return true;
}

const glm::vec2* uv_at_position(
    const sentwin::assets::MeshAsset& mesh,
    const glm::vec3& expected) {
    for (size_t index = 0;
         index < mesh.geometry.vertices.positions.size(); ++index) {
        const glm::vec3& position =
            mesh.geometry.vertices.positions[index];
        if (glm::length(position - expected) < 0.001f &&
            index < mesh.geometry.vertices.texcoord0.size()) {
            return &mesh.geometry.vertices.texcoord0[index];
        }
    }
    return nullptr;
}

bool write_fbx_unit_fixture(
    const std::filesystem::path& path,
    double unit_scale_factor) {
    aiScene scene;
    scene.mRootNode = new aiNode("Root");
    scene.mNumMaterials = 1;
    scene.mMaterials = new aiMaterial*[1];
    scene.mMaterials[0] = new aiMaterial();
    scene.mNumMeshes = 1;
    scene.mMeshes = new aiMesh*[1];
    scene.mMeshes[0] = new aiMesh();
    aiMesh& mesh = *scene.mMeshes[0];
    mesh.mName = aiString("OneUnitTriangle");
    mesh.mPrimitiveTypes = aiPrimitiveType_TRIANGLE;
    mesh.mMaterialIndex = 0;
    mesh.mNumVertices = 3;
    mesh.mVertices = new aiVector3D[3]{
        {0.0f, 0.0f, 0.0f},
        {1.0f, 0.0f, 0.0f},
        {0.0f, 1.0f, 0.0f}};
    mesh.mColors[0] = new aiColor4D[3]{
        {0, 0, 0, 1}, {1, 1, 1, 1}, {1, 0, 0, 1}};
    mesh.mNumFaces = 1;
    mesh.mFaces = new aiFace[1];
    mesh.mFaces[0].mNumIndices = 3;
    mesh.mFaces[0].mIndices =
        new unsigned int[3]{0, 1, 2};
    scene.mRootNode->mNumMeshes = 1;
    scene.mRootNode->mMeshes =
        new unsigned int[1]{0};

    Assimp::Exporter exporter;
    if (exporter.Export(
            &scene, "fbxa", path.string()) != AI_SUCCESS) {
        std::cerr << "Cannot export FBX unit fixture: "
                  << exporter.GetErrorString() << '\n';
        return false;
    }

    std::ifstream input(path, std::ios::binary);
    std::ostringstream stream;
    stream << input.rdbuf();
    std::string text = stream.str();
    const std::regex unit_scale_pattern(
        R"(P: "UnitScaleFactor", "double", "Number", "",[^\r\n]+)");
    const std::string replacement =
        "P: \"UnitScaleFactor\", \"double\", \"Number\", \"\"," +
        std::to_string(unit_scale_factor);
    const std::string patched =
        std::regex_replace(
            text, unit_scale_pattern, replacement);
    if (patched == text) {
        std::cerr << "Cannot patch FBX UnitScaleFactor fixture\n";
        return false;
    }
    std::ofstream output(
        path, std::ios::binary | std::ios::trunc);
    output.write(
        patched.data(),
        static_cast<std::streamsize>(patched.size()));
    return output.good();
}

float maximum_bounds_extent(
    const sentwin::assets::ModelImportResult& result) {
    if (!result.model || !result.model->bounds.valid())
        return 0.0f;
    const glm::vec3 extent = result.model->bounds.size();
    return std::max({extent.x, extent.y, extent.z});
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::strcmp(argv[1], "--source") == 0) {
        sentwin::assets::AssimpMeshImporter importer;
        Assimp::Importer raw_importer;
        const auto* raw_scene = raw_importer.ReadFile(argv[2], 0);
        if (raw_scene) {
            for (unsigned m = 0; m < raw_scene->mNumMeshes; ++m) {
                const auto* source = raw_scene->mMeshes[m];
                size_t black = 0;
                if (source->HasVertexColors(0)) {
                    for (unsigned i = 0; i < source->mNumVertices; ++i) {
                        const auto c = source->mColors[0][i];
                        if (std::max({c.r, c.g, c.b}) < 0.001f) ++black;
                    }
                }
                std::cout << "Raw FBX mesh '" << source->mName.C_Str()
                          << "' vertices=" << source->mNumVertices
                          << " hasColors=" << source->HasVertexColors(0)
                          << " black=" << black << '\n';
            }
        }
        const auto result = importer.import(
            std::filesystem::u8path(argv[2]),
            sentwin::assets::MeshImportSettings{});
        for (const auto& message : result.messages) {
            if (message.severity == sentwin::assets::ImportSeverity::Error ||
                message.code == "Assimp.SkippedNonTrianglePrimitives") {
                std::cerr << message.code << ": " << message.message << '\n';
            }
        }
        std::cout << "Source import: success=" << result.success
                  << " meshes=" << result.meshes.size()
                  << " nodes=" << (result.model ? result.model->nodes.size() : 0)
                  << '\n';
        // Read-only source diagnostics; never publishes artifacts or changes the project.
        for (const auto& mesh : result.meshes) {
            const auto& v = mesh->geometry.vertices;
            size_t black = 0, white = 0, black_triangles = 0;
            glm::vec3 black_min(1.0e30f), black_max(-1.0e30f);
            for (size_t i = 0; i < v.colors0.size(); ++i) {
                const auto c = v.colors0[i];
                if (std::max({c.r, c.g, c.b}) < 0.001f) {
                    ++black;
                    black_min = glm::min(black_min, v.positions[i]);
                    black_max = glm::max(black_max, v.positions[i]);
                }
                if (std::min({c.r, c.g, c.b}) > 0.999f) ++white;
            }
            for (size_t i = 0; i + 2 < mesh->geometry.indices.size(); i += 3) {
                bool all_black = !v.colors0.empty();
                for (size_t j = 0; all_black && j < 3; ++j) {
                    const auto c = v.colors0[mesh->geometry.indices[i + j]];
                    all_black = std::max({c.r, c.g, c.b}) < 0.001f;
                }
                if (all_black) ++black_triangles;
            }
            std::cout << "Mesh '" << mesh->name << "' colors=" << v.colors0.size()
                      << " black=" << black << " white=" << white
                      << " blackTriangles=" << black_triangles
                      << " blackBounds=" << black_min.x << ',' << black_min.y << ',' << black_min.z
                      << ".." << black_max.x << ',' << black_max.y << ',' << black_max.z << '\n';
        }
        return result.success ? 0 : 1;
    }
    const std::filesystem::path directory =
        std::filesystem::temp_directory_path() / "sentwin_assimp_import_test";
    std::error_code error;
    std::filesystem::remove_all(directory, error);
    std::filesystem::create_directories(directory, error);
    if (!require(!error, "Cannot create temporary test directory")) return 1;

    const std::filesystem::path material_path = directory / "triangle.mtl";
    const std::filesystem::path model_path = directory / "triangle.obj";
    const std::filesystem::path image_path = directory / "pixel.ppm";
    const std::filesystem::path opacity_path =
        directory / "opacity.ppm";
    {
        std::ofstream image(image_path, std::ios::binary);
        image << "P6\n1 1\n255\n";
        const char pixel[3] = {
            static_cast<char>(255),
            static_cast<char>(128),
            static_cast<char>(64)};
        image.write(pixel, sizeof(pixel));
    }
    {
        std::ofstream image(opacity_path, std::ios::binary);
        image << "P6\n1 1\n255\n";
        const char pixel[3] = {
            static_cast<char>(128),
            static_cast<char>(128),
            static_cast<char>(128)};
        image.write(pixel, sizeof(pixel));
    }
    {
        std::ofstream material(material_path);
        material << "newmtl RedMaterial\n"
                    "Kd 1.0 0.0 0.0\n"
                    "Ns 32.0\n"
                    "map_Kd pixel.ppm\n"
                    "map_Bump pixel.ppm\n"
                    "map_Ke pixel.ppm\n"
                    "map_d opacity.ppm\n";
    }
    {
        std::ofstream model(model_path);
        model << "mtllib triangle.mtl\n"
                 "o Triangle\n"
                 "v 0 0 0\n"
                 "v 1 0 0\n"
                 "v 0 1 0\n"
                 "v 1 1 0\n"
                 "vt 0 0\n"
                 "vt 1 0\n"
                 "vt 0 1\n"
                 "vt 1 1\n"
                 "usemtl RedMaterial\n"
                 "f 1/1 2/2 3/3\n"
                 "f 2/2 4/4 3/3\n";
    }

    sentwin::assets::AssimpMeshImporter importer;
    sentwin::assets::MeshImportSettings settings;
    settings.max_triangles_per_chunk = 1;

    const std::filesystem::path meter_fbx =
        directory / "meter-unit.fbx";
    const std::filesystem::path centimeter_fbx =
        directory / "centimeter-unit.fbx";
    if (!require(
            write_fbx_unit_fixture(meter_fbx, 100.0),
            "Cannot create meter FBX fixture") ||
        !require(
            write_fbx_unit_fixture(centimeter_fbx, 1.0),
            "Cannot create centimeter FBX fixture")) {
        return 1;
    }
    const sentwin::assets::ModelImportResult meter_result =
        importer.import(meter_fbx, settings);
    const sentwin::assets::ModelImportResult centimeter_result =
        importer.import(centimeter_fbx, settings);
    bool passed = true;
    passed &= require(meter_result.success && !meter_result.materials.empty() &&
        !meter_result.materials.front()->double_sided,
        "A single-sided FBX material was forced to render both sides");
    const auto mirrored_tangents=directory/"mirrored-tangents.obj";
    {std::ofstream file(mirrored_tangents);
        file<<"v 0 0 0\nv 1 0 0\nv 0 1 0\nv 2 0 0\nv 3 0 0\nv 2 1 0\n"
              "vn 0 0 1\nvt 0 0\nvt 1 0\nvt 0 1\nvt -1 0\n"
              "f 1/1/1 2/2/1 3/3/1\nf 4/1/1 5/4/1 6/3/1\n";}
    auto tangent_settings=settings;tangent_settings.import_textures=false;
    const auto tangent_result=importer.import(mirrored_tangents,tangent_settings);
    passed &= require(tangent_result.success&&!tangent_result.meshes.empty(),"Mirrored UV tangent fixture failed to import");
    bool positive_tangent=false,negative_tangent=false;
    for(const auto& mesh:tangent_result.meshes) {
        const auto& v=mesh->geometry.vertices;
        if(!require(v.tangents.size()==v.positions.size()&&v.normals.size()==v.positions.size(),
            "Generated tangent or normal stream missing")){passed=false;continue;}
        for(size_t i=0;i<v.tangents.size();++i) {
            const auto& packed=v.tangents[i];const glm::vec3 t(packed);
            passed &= require(approximately_equal(glm::length(t),1)&&approximately_equal(glm::dot(t,v.normals[i]),0),
                "Imported tangent is not a finite unit vector orthogonal to normal");
            positive_tangent|=packed.w==1;negative_tangent|=packed.w==-1;
        }
    }
    passed &= require(positive_tangent && negative_tangent,"Mirrored UV must preserve both bitangent signs");
    passed &= require(meter_result.success && !meter_result.materials.empty() &&
        !meter_result.materials[0]->use_vertex_colors &&
        !meter_result.meshes[0]->geometry.vertices.colors0.empty(),
        "Default material must ignore but retain FBX vertex colors");
    auto tinted_settings = settings;
    tinted_settings.use_vertex_colors = true;
    const auto tinted_result = importer.import(meter_fbx, tinted_settings);
    passed &= require(tinted_result.success && tinted_result.materials[0]->use_vertex_colors &&
        tinted_result.meshes[0]->geometry.vertices.colors0 ==
            meter_result.meshes[0]->geometry.vertices.colors0 &&
        tinted_result.model->handle == meter_result.model->handle &&
        tinted_result.materials[0]->handle == meter_result.materials[0]->handle,
        "Opt-in vertex tint must preserve source colors and resource identities");
    tinted_settings.import_vertex_colors = false;
    const auto stripped_result = importer.import(meter_fbx, tinted_settings);
    passed &= require(stripped_result.success && !stripped_result.materials[0]->use_vertex_colors &&
        stripped_result.meshes[0]->geometry.vertices.colors0.empty(),
        "Absent vertex colors cannot enable tinting");
    passed &= require(
        meter_result.success,
        "Meter-unit FBX import failed");
    passed &= require(
        centimeter_result.success,
        "Centimeter-unit FBX import failed");
    const float meter_extent =
        maximum_bounds_extent(meter_result);
    const float centimeter_extent =
        maximum_bounds_extent(centimeter_result);
    if (!approximately_equal(meter_extent, 1.0f) ||
        !approximately_equal(centimeter_extent, 0.01f)) {
        std::cerr << "FBX unit extents: meter=" << meter_extent
                  << " centimeter=" << centimeter_extent << '\n';
    }
    passed &= require(
        approximately_equal(meter_extent, 1.0f),
        "FBX meter UnitScaleFactor was applied more than once");
    passed &= require(
        approximately_equal(centimeter_extent, 0.01f),
        "FBX centimeter UnitScaleFactor was not converted to meters");

    const sentwin::assets::ModelImportResult first = importer.import(model_path, settings);
    if (!first.success) {
        for (const auto& message : first.messages) {
            std::cerr << message.code << ": " << message.message << '\n';
        }
        return 1;
    }

    const std::filesystem::path mixed_path = directory / "mixed-primitives.obj";
    {
        std::ofstream mixed(mixed_path);
        mixed << "o Factory\n"
                 "v 0 0 0\n"
                 "v 1 0 0\n"
                 "v 0 1 0\n"
                 "v 1 1 0\n"
                 "l 2 4\n"
                 "p 4\n"
                 "f 1 2 3\n";
    }
    const auto mixed_result = importer.import(mixed_path, settings);
    if (!mixed_result.success) {
        for (const auto& message : mixed_result.messages) {
            std::cerr << message.code << ": " << message.message << '\n';
        }
    }
    passed &= require(
        mixed_result.success && mixed_result.meshes.size() == 1 &&
            mixed_result.meshes[0]->geometry.indices.size() == 3,
        "Line/point primitives must not reject valid triangle geometry");
    if (mixed_result.model) {
        size_t node_mesh_refs = 0;
        bool correct_mesh_ref = false;
        for (const auto& node : mixed_result.model->nodes) {
            node_mesh_refs += node.mesh_refs.size();
            if (mixed_result.meshes.size() == 1 &&
                std::find(
                    node.mesh_refs.begin(), node.mesh_refs.end(),
                    mixed_result.meshes[0]->handle) != node.mesh_refs.end()) {
                correct_mesh_ref = true;
            }
        }
        passed &= require(
            node_mesh_refs == 1 && correct_mesh_ref,
            "Skipped primitive meshes must not leave dangling ModelNode mesh refs");
    }

    const std::filesystem::path lines_path = directory / "lines-only.obj";
    {
        std::ofstream lines(lines_path);
        lines << "o LinesOnly\n"
                 "v 0 0 0\n"
                 "v 1 0 0\n"
                 "l 1 2\n";
    }
    const auto lines_result = importer.import(lines_path, settings);
    passed &= require(
        !lines_result.success &&
            std::any_of(
                lines_result.messages.begin(), lines_result.messages.end(),
                [](const auto& message) {
                    return message.code == "Assimp.NoTriangleGeometry";
                }),
        "Line-only model must fail with an explicit no-triangle error");

    const std::filesystem::path project_model =
        directory / "assets/models/heart.fbx";
    const std::filesystem::path project_texture =
        sentwin::assets::project_model_texture_dependency_path(
            project_model,
            std::filesystem::path("../TEX/heart_Diffuse.tga"));
    passed &= require(
        project_texture ==
            directory /
                "assets/models/heart.fbm/TEX/heart_Diffuse.tga",
        "FBX Project texture dependency path is not stable");
    const auto texture_candidates =
        sentwin::assets::model_texture_dependency_candidates(
            project_model,
            std::filesystem::path("../TEX/heart_Diffuse.tga"));
    passed &= require(
        std::find(
            texture_candidates.begin(), texture_candidates.end(),
            project_texture) != texture_candidates.end(),
        "FBX Project .fbm fallback path is not searched");
    sentwin::assets::TextureAsset mip_texture;
    mip_texture.handle.uuid = "test-texture";
    mip_texture.name = "Mip Test";
    mip_texture.format = sentwin::assets::PixelFormat::Rgba8Srgb;
    mip_texture.color_space = sentwin::assets::ColorSpace::Srgb;
    mip_texture.width = 4;
    mip_texture.height = 2;
    mip_texture.data.assign(4 * 2 * 4, std::byte{0x80});
    mip_texture.mip_levels.push_back({4, 2, 1, 0, 0, 0, 32});
    std::string mip_error;
    passed &= require(
        sentwin::assets::generate_texture_mips(mip_texture, &mip_error),
        "RGBA8 mip generation failed");
    passed &= require(
        mip_texture.mip_count == 3 &&
            mip_texture.mip_levels.size() == 3 &&
            mip_texture.data.size() == 44,
        "Generated mip chain has unexpected dimensions or byte size");
    passed &= require(
        mip_texture.validate(&mip_error),
        "Generated mip chain does not pass TextureAsset validation");
    passed &= require(first.model != nullptr, "Import did not produce a ModelAsset");
    passed &= require(first.meshes.size() == 1, "Expected exactly one MeshAsset");
    passed &= require(first.meshes[0]->geometry.vertices.positions.size() == 4,
        "Expected four positions");
    passed &= require(first.meshes[0]->geometry.indices.size() == 6,
        "Expected six indices");
    if (const glm::vec2* uv = uv_at_position(
            *first.meshes[0], glm::vec3(0.0f))) {
        passed &= require(
            approximately_equal(uv->x, 0.0f) &&
                approximately_equal(uv->y, 1.0f),
            "OBJ UV origin was not converted to the Vulkan image convention");
    } else {
        passed &= require(false, "Cannot locate OBJ UV test vertex");
    }
    passed &= require(first.meshes[0]->chunks.size() == 2,
        "Expected one Mesh Chunk per triangle with the test threshold");
    if (first.meshes[0]->chunks.size() == 2) {
        passed &= require(
            first.meshes[0]->chunks[0].material_ref ==
                first.meshes[0]->submeshes[0].material_ref &&
            first.meshes[0]->chunks[1].material_ref ==
                first.meshes[0]->submeshes[0].material_ref,
            "Mesh Chunk did not preserve its SubMesh material");
        passed &= require(
            first.meshes[0]->chunks[0].bounds.valid() &&
            first.meshes[0]->chunks[1].bounds.valid(),
            "Mesh Chunk bounds are invalid");
        for (const auto& chunk : first.meshes[0]->chunks) {
            passed &= require(
                !chunk.lods.empty() &&
                    !chunk.lods[0].meshlets.empty() &&
                    !chunk.lods[0].meshlet_vertices.empty() &&
                    !chunk.lods[0].meshlet_primitives.empty(),
                "Each Chunk LOD must contain offline Meshlet data");
        }
    }
    passed &= require(!first.materials.empty(), "Expected an imported material");
    if (!first.materials.empty()) {
        const auto& color = first.materials.back()->base_color;
        passed &= require(
            approximately_equal(color.r, 1.0f) &&
            approximately_equal(color.g, 0.0f) &&
            approximately_equal(color.b, 0.0f),
            "OBJ diffuse color was not mapped to SenTwin base color");
        const auto& material = *first.materials.back();
        const auto* base = material.texture(
            sentwin::assets::MaterialTextureSemantic::BaseColor);
        const auto* normal = material.texture(
            sentwin::assets::MaterialTextureSemantic::Normal);
        const auto* height = material.texture(
            sentwin::assets::MaterialTextureSemantic::Height);
        const auto* emissive = material.texture(
            sentwin::assets::MaterialTextureSemantic::Emissive);
        passed &= require(
            base && (normal || height) && emissive &&
                material.alpha_mode ==
                    sentwin::assets::AlphaMode::Blend,
            "OBJ/MTL diffuse, bump or emissive texture mapping failed");
        if (base) {
            const auto combined = std::find_if(
                first.textures.begin(), first.textures.end(),
                [&](const auto& texture) {
                    return texture &&
                        texture->handle == base->texture_ref;
                });
            passed &= require(
                combined != first.textures.end() &&
                    (*combined)->data.size() >= 4 &&
                    std::to_integer<uint8_t>((*combined)->data[3]) ==
                        128,
                "OBJ/MTL map_d was not merged into Base Color alpha");
        }
    }

    const std::filesystem::path gltf_path = directory / "pbr.gltf";
    const std::filesystem::path gltf_buffer_path = directory / "pbr.bin";
    {
        const float positions[] = {
            0.0f, 0.0f, 0.0f,
            1.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f};
        const float texcoords[] = {
            0.0f, 0.0f,
            1.0f, 0.0f,
            0.0f, 1.0f};
        const uint16_t indices[] = {0, 1, 2};
        std::ofstream binary(gltf_buffer_path, std::ios::binary);
        binary.write(
            reinterpret_cast<const char*>(positions),
            sizeof(positions));
        binary.write(
            reinterpret_cast<const char*>(texcoords),
            sizeof(texcoords));
        binary.write(
            reinterpret_cast<const char*>(indices),
            sizeof(indices));
    }
    {
        std::ofstream gltf(gltf_path);
        gltf << R"({
  "asset":{"version":"2.0"},
  "scene":0,
  "scenes":[{"nodes":[0]}],
  "nodes":[{"mesh":0}],
  "buffers":[{"uri":"pbr.bin","byteLength":66}],
  "bufferViews":[
    {"buffer":0,"byteOffset":0,"byteLength":36,"target":34962},
    {"buffer":0,"byteOffset":36,"byteLength":24,"target":34962},
    {"buffer":0,"byteOffset":60,"byteLength":6,"target":34963}
  ],
  "accessors":[
    {"bufferView":0,"componentType":5126,"count":3,"type":"VEC3",
     "min":[0,0,0],"max":[1,1,0]},
    {"bufferView":1,"componentType":5126,"count":3,"type":"VEC2"},
    {"bufferView":2,"componentType":5123,"count":3,"type":"SCALAR"}
  ],
  "images":[{"uri":"data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAusB9Wl2nWQAAAAASUVORK5CYII="}],
  "samplers":[{"magFilter":9729,"minFilter":9987,"wrapS":10497,"wrapT":33071}],
  "textures":[{"sampler":0,"source":0}],
  "materials":[{
    "pbrMetallicRoughness":{
      "baseColorTexture":{"index":0},
      "metallicRoughnessTexture":{"index":0},
      "metallicFactor":0.8,
      "roughnessFactor":0.3
    },
    "normalTexture":{"index":0,"scale":0.5},
    "occlusionTexture":{"index":0,"strength":0.4},
    "emissiveTexture":{"index":0},
    "emissiveFactor":[1,1,1]
  }],
  "meshes":[{"primitives":[{
    "attributes":{"POSITION":0,"TEXCOORD_0":1},
    "indices":2,
    "material":0
  }]}]
})";
    }
    const sentwin::assets::ModelImportResult gltf_result =
        importer.import(gltf_path, settings);
    passed &= require(
        gltf_result.success && !gltf_result.materials.empty(),
        "glTF PBR material import failed");
    passed &= require(gltf_result.success && !gltf_result.materials.empty() &&
        !gltf_result.materials.front()->double_sided, "Default glTF material must remain single-sided");
    {
        std::ifstream input(gltf_path);
        std::string text((std::istreambuf_iterator<char>(input)), {});
        const auto position = text.find("\"pbrMetallicRoughness\"");
        if (require(position != std::string::npos, "Two-sided glTF fixture material missing")) {
            text.insert(position, "\"doubleSided\":true,\n");
            const auto path = directory / "two-sided.gltf";
            std::ofstream(path) << text;
            const auto imported = importer.import(path, settings);
            passed &= require(imported.success && !imported.materials.empty() &&
                imported.materials.front()->double_sided, "Authored two-sided source material was discarded");
        } else passed = false;
    }
    if (gltf_result.success && !gltf_result.materials.empty()) {
        const auto& material = *gltf_result.materials.front();
        const auto* base = material.texture(
            sentwin::assets::MaterialTextureSemantic::BaseColor);
        const auto* normal = material.texture(
            sentwin::assets::MaterialTextureSemantic::Normal);
        const auto* packed = material.texture(
            sentwin::assets::MaterialTextureSemantic::MetallicRoughness);
        const auto* occlusion = material.texture(
            sentwin::assets::MaterialTextureSemantic::Occlusion);
        const auto* emissive = material.texture(
            sentwin::assets::MaterialTextureSemantic::Emissive);
        passed &= require(
            base && normal && packed && occlusion && emissive,
            "glTF PBR texture semantics were not mapped completely");
        if (base && normal && packed) {
            passed &= require(base->texture_ref != normal->texture_ref && base->texture_ref != packed->texture_ref,
                "Same source image reused one identity for sRGB color and Linear data");
            const auto repeat = importer.import(gltf_path, settings);
            passed &= require(repeat.success && !repeat.materials.empty() &&
                repeat.materials.front()->texture(sentwin::assets::MaterialTextureSemantic::BaseColor)->texture_ref==base->texture_ref &&
                repeat.materials.front()->texture(sentwin::assets::MaterialTextureSemantic::MetallicRoughness)->texture_ref==packed->texture_ref,
                "Same source sampling interpretations did not retain stable UUIDs");
        }
        if (packed) {
            passed &= require(
                packed->channels.green ==
                    sentwin::assets::TextureComponent::Green &&
                packed->channels.blue ==
                    sentwin::assets::TextureComponent::Blue,
                "glTF Metallic-Roughness channel mapping is invalid");
        }
        const bool strength_mapped =
            approximately_equal(material.normal_scale, 0.5f) &&
            approximately_equal(material.occlusion_strength, 0.4f);
        if (!strength_mapped) {
            std::cerr << "normalScale=" << material.normal_scale
                      << " occlusionStrength="
                      << material.occlusion_strength << '\n';
        }
        passed &= require(
            strength_mapped,
            "glTF Normal scale or Occlusion strength was not mapped");
        for (const auto& texture : gltf_result.textures) {
            if (!texture) continue;
            const bool color =
                texture->usage ==
                    sentwin::assets::TextureUsage::Color ||
                texture->usage ==
                    sentwin::assets::TextureUsage::Emissive;
            passed &= require(
                color
                    ? texture->color_space ==
                        sentwin::assets::ColorSpace::Srgb
                    : texture->color_space ==
                        sentwin::assets::ColorSpace::Linear,
                "glTF texture color space does not match its semantic");
            passed &= require(
                texture->sampler.mag_filter ==
                    sentwin::assets::TextureFilter::Linear &&
                texture->sampler.min_filter ==
                    sentwin::assets::TextureFilter::Linear &&
                texture->sampler.mip_filter ==
                    sentwin::assets::TextureFilter::Linear &&
                texture->sampler.address_u ==
                    sentwin::assets::TextureAddressMode::Repeat &&
                texture->sampler.address_v ==
                    sentwin::assets::TextureAddressMode::ClampToEdge,
                "glTF sampler filter or wrap mode was not preserved");
        }
        if (!gltf_result.meshes.empty()) {
            if (const glm::vec2* uv = uv_at_position(
                    *gltf_result.meshes.front(), glm::vec3(0.0f))) {
                if (!approximately_equal(uv->x, 0.0f) ||
                    !approximately_equal(uv->y, 0.0f)) {
                    std::cerr << "glTF test UV=(" << uv->x << ", "
                              << uv->y << ")\n";
                }
                passed &= require(
                    approximately_equal(uv->x, 0.0f) &&
                        approximately_equal(uv->y, 0.0f),
                    "glTF UV was incorrectly flipped during import");
            } else {
                passed &= require(
                    false, "Cannot locate glTF UV test vertex");
            }
        }
    }

    const std::filesystem::path glb_path = directory / "pbr.glb";
    {
        std::ifstream json_input(gltf_path);
        std::string json_text(
            (std::istreambuf_iterator<char>(json_input)),
            std::istreambuf_iterator<char>());
        const std::string external_buffer =
            R"("buffers":[{"uri":"pbr.bin","byteLength":66}])";
        const std::string embedded_buffer =
            R"("buffers":[{"byteLength":66}])";
        const size_t buffer_position =
            json_text.find(external_buffer);
        if (buffer_position != std::string::npos) {
            json_text.replace(
                buffer_position,
                external_buffer.size(),
                embedded_buffer);
        }
        while (json_text.size() % 4 != 0) json_text.push_back(' ');
        std::ifstream binary_input(
            gltf_buffer_path, std::ios::binary);
        std::vector<char> binary(
            (std::istreambuf_iterator<char>(binary_input)),
            std::istreambuf_iterator<char>());
        while (binary.size() % 4 != 0) binary.push_back('\0');
        const uint32_t total_length = static_cast<uint32_t>(
            12 + 8 + json_text.size() + 8 + binary.size());
        const auto write_u32 = [](std::ofstream& output, uint32_t value) {
            output.write(
                reinterpret_cast<const char*>(&value),
                sizeof(value));
        };
        std::ofstream glb(glb_path, std::ios::binary);
        write_u32(glb, 0x46546c67u);
        write_u32(glb, 2);
        write_u32(glb, total_length);
        write_u32(glb, static_cast<uint32_t>(json_text.size()));
        write_u32(glb, 0x4e4f534au);
        glb.write(json_text.data(), json_text.size());
        write_u32(glb, static_cast<uint32_t>(binary.size()));
        write_u32(glb, 0x004e4942u);
        glb.write(binary.data(), binary.size());
    }
    const sentwin::assets::ModelImportResult glb_result =
        importer.import(glb_path, settings);
    passed &= require(
        glb_result.success &&
            glb_result.source_format ==
                sentwin::assets::ModelSourceFormat::Glb &&
            !glb_result.materials.empty() &&
            glb_result.materials.front()->texture(
                sentwin::assets::MaterialTextureSemantic::
                    MetallicRoughness) &&
            approximately_equal(
                glb_result.materials.front()->normal_scale,
                0.5f) &&
            approximately_equal(
                glb_result.materials.front()->occlusion_strength,
                0.4f),
        "GLB PBR texture semantics or metadata were not restored");

    const sentwin::assets::ModelImportResult second = importer.import(model_path, settings);
    passed &= require(second.success, "Repeated import failed");
    if (second.success) {
        passed &= require(first.model->handle == second.model->handle,
            "Model UUID is not stable across reimport");
        passed &= require(first.meshes[0]->handle == second.meshes[0]->handle,
            "Mesh UUID is not stable across reimport");
    }

    sentwin::assets::ModelImportService service;
    sentwin::assets::ModelImportRequest request;
    request.source_path = model_path;
    request.asset_root = directory / "ProjectAssets";
    const sentwin::assets::ModelImportServiceResult service_first =
        service.import_model(request);
    passed &= require(service_first.success(), "ModelImportService import failed");
    passed &= require(service_first.source_copied,
        "ModelImportService did not copy source into the project");
    passed &= require(
        service_first.project_source_path ==
            directory / "ProjectAssets/models/triangle.obj",
        "ModelImportService used an unexpected project source path");
    passed &= require(std::filesystem::exists(service_first.project_source_path),
        "Copied project model source does not exist");

    const sentwin::assets::ModelImportServiceResult service_second =
        service.import_model(request);
    passed &= require(service_second.success(),
        "ModelImportService failed to reuse an identical project source");
    passed &= require(!service_second.source_copied,
        "Identical project source should be reused without copying");
    if (service_first.success() && service_second.success()) {
        passed &= require(
            service_first.import_result.model->handle ==
                service_second.import_result.model->handle,
            "ModelImportService did not preserve UUID across repeated import");
    }

    auto custom_request = request;
    custom_request.destination_directory = request.asset_root / std::filesystem::path(u8"工业模型/变电站");
    const auto custom_import = service.import_model(custom_request);
    passed &= require(custom_import.success() && custom_import.project_source_path ==
        custom_request.destination_directory/model_path.filename(),
        "Custom model import directory was ignored");
    const auto repeated_custom = service.import_model(custom_request);
    passed &= require(repeated_custom.success() && !repeated_custom.source_copied,
        "Identical custom-directory import was not reused");
    auto internal_request = custom_request;
    internal_request.source_path = custom_import.project_source_path;
    internal_request.destination_directory = request.asset_root/"different";
    const auto internal_import = service.import_model(internal_request);
    passed &= require(internal_import.success() && internal_import.project_source_path ==
        internal_request.source_path && !std::filesystem::exists(internal_request.destination_directory),
        "Reimport moved an existing source to the selected directory");
    custom_request.destination_directory = directory/"ProjectAssets-outside";
    const auto escaped_import = service.import_model(custom_request);
    passed &= require(!escaped_import.success() &&
        !std::filesystem::exists(custom_request.destination_directory),
        "Import destination escaped Assets through a common prefix");
    custom_request.destination_directory = request.asset_root/".."/"outside";
    passed &= require(!service.import_model(custom_request).success() &&
        !std::filesystem::exists(directory/"outside"),"Parent traversal import was accepted");
    custom_request.destination_directory = request.asset_root/"blocked";
    { std::ofstream blocked(custom_request.destination_directory); blocked << "user file"; }
    passed &= require(!service.import_model(custom_request).success() &&
        std::filesystem::is_regular_file(custom_request.destination_directory),
        "Import replaced a non-directory target");

    const auto unicode_directory = directory / std::filesystem::path(u8"中文 模型");
    std::filesystem::create_directories(unicode_directory);
    const auto unicode_fbx = unicode_directory / std::filesystem::path(u8"地形1029.fbx");
    std::filesystem::copy_file(meter_fbx, unicode_fbx);
    const auto unicode_import = importer.import(unicode_fbx, settings);
    passed &= require(unicode_import.success && unicode_import.model &&
        unicode_import.model->name == sentwin::core::path_to_utf8(unicode_fbx.stem()) &&
        unicode_import.model->source_path == unicode_fbx,
        "Chinese FBX path or model name was not preserved");
    passed &= require(sentwin::assets::project_model_texture_dependency_root(unicode_fbx) ==
        unicode_directory / std::filesystem::path(u8"地形1029.fbm"),
        "Chinese texture dependency directory was corrupted");
    auto default_display = settings;
    default_display.import_materials = false;
    default_display.import_textures = false;
    const auto retained = importer.import(model_path, default_display);
    passed &= require(retained.success && retained.model && !retained.model->use_imported_materials &&
        !retained.materials.empty() && retained.textures.empty() && !retained.texture_sources.empty(),
        "Default display/disabled textures discarded source material identities or dependency references");
    auto embedded_off = settings;
    embedded_off.import_embedded_textures = false;
    const auto embedded = importer.import(gltf_path, embedded_off);
    passed &= require(embedded.success && embedded.textures.empty() && !embedded.texture_sources.empty() &&
        embedded.texture_sources.front().embedded && !embedded.texture_sources.front().enabled,
        "Embedded texture processing switch lost embedded source references");
    // A real RGBE source with radiance >1 must not silently enter RGBA8.
    const auto hdr_path=directory/"radiance.hdr";
    { std::ofstream hdr(hdr_path,std::ios::binary);
      hdr << "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 1 +X 1\n";
      const unsigned char rgbe[]{128,64,32,130}; hdr.write(reinterpret_cast<const char*>(rgbe),4); }
    { std::ofstream mtl(directory/"hdr.mtl"); mtl << "newmtl HDR\nmap_Kd radiance.hdr\n"; }
    const auto hdr_model=directory/"hdr.obj";
    { std::ofstream obj(hdr_model); obj << "mtllib hdr.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nusemtl HDR\nf 1 2 3\n"; }
    const auto hdr_result=importer.import(hdr_model,settings);
    passed &= require(hdr_result.success && hdr_result.textures.empty() &&
        std::any_of(hdr_result.messages.begin(),hdr_result.messages.end(),[](const auto& message) {
            return message.code=="Assimp.TextureDecodeFailed" && message.message.find("floating-point Texture Artifact")!=std::string::npos;
        }), "HDR radiance was silently quantized to an LDR Artifact");
    std::filesystem::remove_all(directory, error);
    return passed ? 0 : 1;
}
