#include "../../src/core/EditorRuntimeContext.h"
#include "../../src/core/ProjectContext.h"

#include <filesystem>
#include <fstream>
#include <iostream>

namespace {
void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
}

int main() {
    const auto source_assets = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() / "assets/editor";
    for (const auto* name : {"Inter-Regular.otf", "Inter-Medium.otf", "Inter-OFL.txt"})
        require(std::filesystem::is_regular_file(source_assets / "fonts" / name),
            "Editor font/notice source resource missing");
    require(std::filesystem::is_regular_file(source_assets / "icons/asset-preview/README.md"),
        "icon provenance resource missing");
    const auto root = std::filesystem::temp_directory_path() /
        std::filesystem::path(u8"Nexus\u4e0a\u4e0b\u6587\u6d4b\u8bd5");
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / "Editor/assets/editor/fonts");
    std::filesystem::create_directories(root / "Editor/assets/editor/icons");
    std::filesystem::create_directories(root / "Editor/shaders");
    std::filesystem::create_directories(root / "Editor/Templates");
    std::filesystem::create_directories(root / "Editor/Templates/Empty");
    std::ofstream(root / "Editor/assets/editor/fonts/Inter-Regular.otf").put('\0');
    std::ofstream(root / "Editor/assets/editor/icons/nexus.ico").put('\0');
    for (const auto* shader : {"mesh.vert.spv", "mesh.frag.spv",
             "hiz_build.comp.spv", "occlusion_cull.comp.spv"})
        std::ofstream(root / "Editor/shaders" / shader).put('\0');
    std::ofstream(root / "Editor/Templates/Empty/Template.json") << "{}";

    const auto editor = nexus::core::EditorRuntimeContext::discover(
        root / "Editor/NexusEditor.exe");
    require(editor.valid(), "portable editor context must be valid");
    require(editor.required_resources_available(),
        "complete portable editor resources were not recognized");
    std::filesystem::remove(root / "Editor/shaders/mesh.vert.spv");
    require(!editor.required_resources_available(),
        "missing packaged shader was not detected");
    std::ofstream(root / "Editor/shaders/mesh.vert.spv").put('\0');
    require(editor.font_root == root / "Editor/assets/editor/fonts",
            "font root must be installation relative");
    require(editor.asset_icon_path(nexus::core::EditorAssetIcon::Folder) ==
        editor.icon_root / "asset-preview/folder.png", "icon must be installation relative");
    require(nexus::core::editor_asset_icon_for_extension(".nmat") ==
        nexus::core::EditorAssetIcon::Material, "material icon mapping");
    require(nexus::core::editor_asset_icon(nexus::core::EditorAssetIcon::Loading).placeholder ==
        "Loading", "missing artwork must have a text fallback");
    require(editor.icon_root == root / "Editor/assets/editor/icons" &&
            editor.theme_resource_root ==
                root / "Editor/assets/editor/themes" &&
            editor.builtin_resource_root ==
                root / "Editor/assets/editor/builtin" &&
            editor.template_root == root / "Editor/Templates",
        "all editor resource roots must come from EditorRuntimeContext");

    const auto packaged_missing =
        nexus::core::EditorRuntimeContext::discover(
            root / "Packaged/NexusEditor.exe");
    require(packaged_missing.editor_resources_root ==
                root / "Packaged/assets/editor" &&
            packaged_missing.shader_root == root / "Packaged/shaders" &&
            packaged_missing.template_root == root / "Packaged/Templates" &&
            !packaged_missing.valid(),
        "packaged runtime must not fall back to the current working directory");

    const auto project = nexus::core::ProjectContext::legacy_development(
        root / std::filesystem::path(u8"\u9879\u76ee\u7532"),
        "UnicodeProject", "project-a");
    std::string error;
    require(project.valid(&error), error.c_str());
    require(project.project_file == project.project_root / "NexusProject.project",
            "legacy project file must remain project-relative");
    require(project.ensure_writable_directories(&error), error.c_str());
    require(std::filesystem::is_directory(project.artifact_root()),
            "artifact directory must be created");
    require(project.editor_session_path().parent_path() == project.library_root,
            "session must belong to project library");

    auto invalid = project;
    invalid.logs_root = root / "outside";
    require(!invalid.valid(), "path outside project root must be rejected");

    auto blocked = nexus::core::ProjectContext::legacy_development(
        root / "Blocked", "Blocked", "blocked");
    std::filesystem::create_directories(blocked.project_root);
    std::ofstream(blocked.library_root) << "not a directory";
    require(!blocked.ensure_writable_directories(),
            "a file blocking a required directory must fail");

    std::filesystem::remove_all(root);
    std::cout << "Runtime context tests passed\n";
    return 0;
}
