#pragma once
#include "ModelPreviewProvider.h"
#include <map>
#include <filesystem>
namespace sentwin::editor::preview {
std::shared_ptr<IModelPreviewAssetSource> create_model_preview_source(
    std::map<std::string,std::filesystem::path> models,
    std::map<std::string,std::filesystem::path> materials);
}
