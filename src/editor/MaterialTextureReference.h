#pragma once
#include "preview/TexturePreviewProvider.h"
#include "../assets/material/CpuMaterialAsset.h"
#include <optional>

namespace sentwin::editor {
struct MaterialTextureChoice {
    std::string uuid,name,path,project_uuid;
    uint64_t project_token=0;
    assets::AssetType type=assets::AssetType::Unknown;
    bool missing=false,runtime_artifact=false;
    std::optional<preview::AssetPreviewRequest> preview;
};
struct MaterialTextureDrag {
    std::string uuid,path,project_uuid;
    uint64_t project_token=0;
    uint32_t source_id=0;
};
enum class MaterialTextureState { None,Loading,Ready,Missing,Failed };
struct MaterialTextureStatus {
    MaterialTextureState state=MaterialTextureState::None;
    std::string diagnostic;
    bool assignable() const {return state==MaterialTextureState::Ready;}
};
MaterialTextureStatus material_texture_status(const std::string& project,uint64_t token,
    assets::MaterialTextureSemantic,const MaterialTextureChoice*,const std::optional<preview::AssetPreviewQueryResult>&);
std::optional<std::string> material_texture_drop(const void*,size_t,uint32_t source_id,
    const MaterialTextureDrag*,const std::string& project,uint64_t token);
}
