#pragma once

#include <filesystem>
#include <string>

namespace sentwin::editor {

struct ProjectPrefabDropValidation {
    bool allowed = false;
    std::string reason;
};

inline ProjectPrefabDropValidation validate_project_prefab_drop_target(
    const std::filesystem::path& assets_root,
    const std::filesystem::path& target,
    bool target_is_directory,
    bool target_is_writable,
    bool virtual_item = false) {
    if (virtual_item)
        return {false, "虚拟搜索结果不能作为 Prefab 保存目录"};
    if (!target_is_directory)
        return {false, "请将 GameObject 拖到 Project 文件夹或资产网格空白区域"};
    if (!target_is_writable)
        return {false, "目标目录为只读，无法创建 Prefab"};
    const auto root = assets_root.lexically_normal();
    const auto candidate = target.lexically_normal();
    const auto relative = candidate.lexically_relative(root);
    if (relative.empty() || relative.is_absolute())
        return {false, "Prefab 只能保存到当前项目 Assets 目录"};
    for (const auto& part : relative)
        if (part == "..")
            return {false, "Prefab 只能保存到当前项目 Assets 目录"};
    return {true, {}};
}

inline bool should_dispatch_project_prefab_drop(
    bool delivered, bool target_allowed, int current_frame,
    int last_dispatched_frame) noexcept {
    return delivered && target_allowed && current_frame != last_dispatched_frame;
}

} // namespace sentwin::editor
