#include "../../src/assets/import/AssimpMeshImporter.h"
#include "../../src/assets/import/ModelImportService.h"
#include "../../src/assets/texture/TextureMipGenerator.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>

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

} // namespace

int main() {
    const std::filesystem::path directory =
        std::filesystem::temp_directory_path() / "nexus_assimp_import_test";
    std::error_code error;
    std::filesystem::remove_all(directory, error);
    std::filesystem::create_directories(directory, error);
    if (!require(!error, "Cannot create temporary test directory")) return 1;

    const std::filesystem::path material_path = directory / "triangle.mtl";
    const std::filesystem::path model_path = directory / "triangle.obj";
    {
        std::ofstream material(material_path);
        material << "newmtl RedMaterial\nKd 1.0 0.0 0.0\nNs 32.0\n";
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

    nexus::assets::AssimpMeshImporter importer;
    nexus::assets::MeshImportSettings settings;
    settings.max_triangles_per_chunk = 1;
    const nexus::assets::ModelImportResult first = importer.import(model_path, settings);
    if (!first.success) {
        for (const auto& message : first.messages) {
            std::cerr << message.code << ": " << message.message << '\n';
        }
        return 1;
    }

    bool passed = true;
    nexus::assets::TextureAsset mip_texture;
    mip_texture.handle.uuid = "test-texture";
    mip_texture.name = "Mip Test";
    mip_texture.format = nexus::assets::PixelFormat::Rgba8Srgb;
    mip_texture.color_space = nexus::assets::ColorSpace::Srgb;
    mip_texture.width = 4;
    mip_texture.height = 2;
    mip_texture.data.assign(4 * 2 * 4, std::byte{0x80});
    mip_texture.mip_levels.push_back({4, 2, 1, 0, 0, 0, 32});
    std::string mip_error;
    passed &= require(
        nexus::assets::generate_texture_mips(mip_texture, &mip_error),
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
            "OBJ diffuse color was not mapped to Nexus base color");
    }

    const nexus::assets::ModelImportResult second = importer.import(model_path, settings);
    passed &= require(second.success, "Repeated import failed");
    if (second.success) {
        passed &= require(first.model->handle == second.model->handle,
            "Model UUID is not stable across reimport");
        passed &= require(first.meshes[0]->handle == second.meshes[0]->handle,
            "Mesh UUID is not stable across reimport");
    }

    nexus::assets::ModelImportService service;
    nexus::assets::ModelImportRequest request;
    request.source_path = model_path;
    request.asset_root = directory / "ProjectAssets";
    const nexus::assets::ModelImportServiceResult service_first =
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

    const nexus::assets::ModelImportServiceResult service_second =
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

    std::filesystem::remove_all(directory, error);
    return passed ? 0 : 1;
}
