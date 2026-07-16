#pragma once

#include <filesystem>

class EditorProjectPanel {
public:
    void draw();

private:
    void ensure_assets_directory();
    void draw_directory_tree(const std::filesystem::path& path);
    void draw_entry(const std::filesystem::directory_entry& entry);

private:
    std::filesystem::path root_path_ = "assets";
    bool initialized_ = false;
};
