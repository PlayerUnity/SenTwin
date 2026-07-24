#pragma once

#include "ArtifactHeader.h"
#include "../material/CpuMaterialAsset.h"
#include "../model/ModelAsset.h"
#include "../model/ModelMeshAsset.h"
#include "../texture/TextureAsset.h"

#include <filesystem>
#include <string>

namespace nexus::assets {

class ModelArtifactWriter {
public:
    static bool write(const ModelAsset& asset, const std::filesystem::path& path,
        std::string* error = nullptr);
    static bool write(const MeshAsset& asset, const std::filesystem::path& path,
        std::string* error = nullptr);
    static bool write(const MaterialAsset& asset, const std::filesystem::path& path,
        std::string* error = nullptr);
    static bool write(const TextureAsset& asset, const std::filesystem::path& path,
        std::string* error = nullptr);
};

class ModelArtifactReader {
public:
    static bool read(const std::filesystem::path& path, ModelAsset& asset,
        std::string* error = nullptr);
    static bool read(const std::filesystem::path& path, MeshAsset& asset,
        std::string* error = nullptr);
    static bool read(const std::filesystem::path& path, MaterialAsset& asset,
        std::string* error = nullptr);
    static bool read(const std::filesystem::path& path, TextureAsset& asset,
        std::string* error = nullptr);
};

class ModelArtifactVerifier {
public:
    static bool verify(
        const std::filesystem::path& path,
        AssetType expected_type,
        std::string* error = nullptr);
};

} // namespace nexus::assets
