#pragma once
#include "AssetPreviewRegistry.h"
class AssetManager;
namespace sentwin::editor::preview {
// Copies resolution data on the editor thread; workers never access Manager,
// Registry entries, ProjectContext or Scene through retained pointers.
std::shared_ptr<AssetPreviewRegistry> create_project_preview_registry(
    const AssetManager& manager);
}
