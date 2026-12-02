#pragma once
#include "../core/Utf8Path.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>
#include <string_view>

namespace sentwin::editor {
inline bool valid_project_folder_name(const std::string& name) {
    if (name.empty() || name == "." || name == ".." ||
        name.back() == '.' || name.back() == ' ') return false;
    for (const unsigned char ch : name)
        if (ch < 32 || std::string_view("<>:\"/\\|?*").find(ch) != std::string_view::npos)
            return false;
    auto base = name.substr(0,name.find('.'));
    std::transform(base.begin(),base.end(),base.begin(),
        [](unsigned char ch) { return static_cast<char>(std::toupper(ch)); });
    return base != "CON" && base != "PRN" && base != "AUX" && base != "NUL" &&
        !(base.size()==4 && (base.starts_with("COM") || base.starts_with("LPT")) &&
            base[3]>='1' && base[3]<='9');
}

inline std::filesystem::path create_project_folder(const std::filesystem::path& root,
    const std::filesystem::path& parent, const std::string& name, std::string& error) {
    error.clear();
    if (!valid_project_folder_name(name)) {
        error = "文件夹名称无效（不能包含路径分隔符、保留名称或尾部空格/句点）";
        return {};
    }
    std::error_code ec;
    const auto canonical_root = std::filesystem::weakly_canonical(root,ec);
    if (ec) { error=ec.message(); return {}; }
    const auto canonical_parent = std::filesystem::weakly_canonical(parent,ec);
    if (ec) { error=ec.message(); return {}; }
    const auto relative = canonical_parent.lexically_relative(canonical_root);
    if (relative.empty() || relative.is_absolute() || *relative.begin()==".." ||
        !std::filesystem::is_directory(canonical_parent,ec) || ec) {
        error = "只能在当前项目 Assets 下的有效目录创建文件夹";
        return {};
    }
    const auto path = canonical_parent / sentwin::core::path_from_utf8(name);
    if (!std::filesystem::create_directory(path,ec)) {
        error = ec ? ec.message() : "同名文件或文件夹已经存在";
        return {};
    }
    return path;
}
} // namespace sentwin::editor
