#include "../../src/assets/MaterialAssetSerializer.h"
#include "../../src/assets/AssetUuid.h"
#include "../../src/editor/ProjectFileOperations.h"
#include "../../src/core/Utf8Path.h"
#include <fstream>

// Separate TU: authored and imported materials intentionally still have two
// existing MaterialAsset types. Do not rename the import tests to mask this.
bool material_project_move_test() {
    using namespace sentwin::editor;
    namespace fs=std::filesystem;
    const auto root=fs::temp_directory_path()/("SenTwinMaterialMove-"+generate_asset_uuid());
    struct Cleanup {fs::path path;~Cleanup(){std::error_code ec;fs::remove_all(path,ec);}} cleanup{root};
    const auto project=sentwin::core::ProjectContext::legacy_development(root,"Material Move","material-move");
    fs::create_directories(project.assets_root);fs::create_directories(project.library_root);
    const auto directory=project.assets_root/sentwin::core::path_from_utf8("移动 文件夹");fs::create_directory(directory);
    const auto source=project.assets_root/"Material.mat";
    ::MaterialAsset asset;asset.handle.uuid=generate_asset_uuid();asset.name="Material";
    if(!MaterialAssetSerializer::save(asset,source))return false;
    auto meta=source;meta+=".meta";{std::ofstream f(meta);f<<"legacy sidecar retained";}
    ProjectFileOperationRequest request{project,source,directory/source.filename(),ProjectFileOperation::Move,{}};
    auto moved=perform_project_file_operation(request);
    ::MaterialAsset loaded;
    auto moved_meta=request.destination;moved_meta+=".meta";
    if(!moved.success || fs::exists(source) || !fs::exists(moved_meta) ||
        !MaterialAssetSerializer::load(request.destination,loaded) || loaded.handle.uuid!=asset.handle.uuid)return false;
    request.source=request.destination;request.destination=directory/sentwin::core::path_from_utf8("改名 材质.mat");
    if(!perform_project_file_operation(request).success || !MaterialAssetSerializer::load(request.destination,loaded) ||
        loaded.handle.uuid!=asset.handle.uuid)return false;
    request.source=request.destination;request.destination=directory/"Existing.mat";
    ::MaterialAsset other=asset;other.handle.uuid=generate_asset_uuid();
    if(!MaterialAssetSerializer::save(other,request.destination))return false;
    if(perform_project_file_operation(request).success || !fs::exists(request.source))return false;
    request.destination=directory/"Cancelled.mat";request.cancelled=std::make_shared<std::atomic_bool>(true);
    const auto cancelled=perform_project_file_operation(request);
    return cancelled.cancelled && fs::exists(request.source) && !fs::exists(request.destination);
}
