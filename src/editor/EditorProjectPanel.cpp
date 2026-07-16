#include "EditorProjectPanel.h"

#include "../core/Log.h"

#include <imgui.h>

#include <algorithm>
#include <system_error>
#include <vector>

void EditorProjectPanel::draw() {
    ensure_assets_directory();

    ImGui::Begin("Project");

    if (ImGui::Button("Refresh")) {
        initialized_ = false;
        ensure_assets_directory();
    }

    ImGui::SameLine();
    ImGui::TextDisabled("%s", root_path_.string().c_str());
    ImGui::Separator();

    draw_directory_tree(root_path_);

    ImGui::End();
}

void EditorProjectPanel::ensure_assets_directory() {
    if (initialized_) {
        return;
    }

    std::error_code error;
    std::filesystem::create_directories(root_path_ / "scenes", error);
    std::filesystem::create_directories(root_path_ / "materials", error);
    std::filesystem::create_directories(root_path_ / "meshes", error);
    std::filesystem::create_directories(root_path_ / "textures", error);
    std::filesystem::create_directories(root_path_ / "shaders", error);

    if (error) {
        NEXUS_ERROR("Failed to create assets directory '{}': {}",
            root_path_.string(),
            error.message());
    }

    initialized_ = true;
}

void EditorProjectPanel::draw_directory_tree(const std::filesystem::path& path) {
    std::error_code error;
    if (!std::filesystem::exists(path, error)) {
        ImGui::TextDisabled("Assets directory does not exist");
        return;
    }

    std::vector<std::filesystem::directory_entry> entries;
    for (const std::filesystem::directory_entry& entry :
        std::filesystem::directory_iterator(path, error)) {
        entries.push_back(entry);
    }

    if (error) {
        ImGui::TextDisabled("Failed to read directory");
        return;
    }

    std::sort(entries.begin(), entries.end(),
        [](const std::filesystem::directory_entry& left,
           const std::filesystem::directory_entry& right) {
            if (left.is_directory() != right.is_directory()) {
                return left.is_directory();
            }

            return left.path().filename().string() < right.path().filename().string();
        });

    for (const std::filesystem::directory_entry& entry : entries) {
        draw_entry(entry);
    }
}

void EditorProjectPanel::draw_entry(const std::filesystem::directory_entry& entry) {
    const std::filesystem::path path = entry.path();
    const std::string name = path.filename().string();

    if (entry.is_directory()) {
        ImGuiTreeNodeFlags flags =
            ImGuiTreeNodeFlags_OpenOnArrow |
            ImGuiTreeNodeFlags_SpanAvailWidth;

        bool open = ImGui::TreeNodeEx(name.c_str(), flags);
        if (open) {
            draw_directory_tree(path);
            ImGui::TreePop();
        }

        return;
    }

    ImGui::Selectable(name.c_str(), false);
}
