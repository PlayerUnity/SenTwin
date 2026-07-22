#include "../../src/assets/import/AssimpMeshImporter.h"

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
                 "vt 0 0\n"
                 "vt 1 0\n"
                 "vt 0 1\n"
                 "usemtl RedMaterial\n"
                 "f 1/1 2/2 3/3\n";
    }

    nexus::assets::AssimpMeshImporter importer;
    nexus::assets::MeshImportSettings settings;
    const nexus::assets::ModelImportResult first = importer.import(model_path, settings);
    if (!first.success) {
        for (const auto& message : first.messages) {
            std::cerr << message.code << ": " << message.message << '\n';
        }
        return 1;
    }

    bool passed = true;
    passed &= require(first.model != nullptr, "Import did not produce a ModelAsset");
    passed &= require(first.meshes.size() == 1, "Expected exactly one MeshAsset");
    passed &= require(first.meshes[0]->geometry.vertices.positions.size() == 3,
        "Expected three positions");
    passed &= require(first.meshes[0]->geometry.indices.size() == 3,
        "Expected three indices");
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

    std::filesystem::remove_all(directory, error);
    return passed ? 0 : 1;
}
