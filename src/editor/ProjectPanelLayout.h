#pragma once
#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <cmath>
#include <filesystem>
#include <vector>
#include <optional>

struct ProjectPanelColumns {
    float content_width;
    float directory_width;
    float asset_width;
};

inline ProjectPanelColumns project_panel_columns(float available, float requested, float spacing) {
    const float gap = 6.f + spacing * 2.f;
    const float width = std::max(available, 120.f + 180.f + gap);
    const float left = std::clamp(requested, 120.f, width - gap - 180.f);
    return {width, left, width - left - gap};
}

inline bool project_panel_search_matches(std::string_view name, std::string_view search) {
    const auto lower = [](std::string_view input) {
        std::string result(input);
        for (char& c : result) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return result;
    };
    return search.empty() || lower(name).find(lower(search)) != std::string::npos;
}

inline unsigned project_thumbnail_size(int requested) {
    return static_cast<unsigned>(std::clamp(requested,16,128));
}
inline unsigned project_thumbnail_zoom(unsigned current,float wheel) {
    if(!std::isfinite(wheel)) return project_thumbnail_size(static_cast<int>(current));
    return project_thumbnail_size(static_cast<int>(current)+static_cast<int>(std::clamp(wheel,-16.f,16.f)*8.f));
}

// Value-only selection normalization. The existing worker still canonicalizes
// paths, rejects links/read-only files and checks ownership before each removal.
inline std::optional<std::vector<std::filesystem::path>> project_delete_roots(
    const std::filesystem::path& root,std::vector<std::filesystem::path> paths) {
    if(!root.is_absolute()||paths.empty()) return {};
    for(auto& path:paths) {
        path=path.lexically_normal();
        const auto relative=path.lexically_relative(root.lexically_normal());
        if(!path.is_absolute()||relative.empty()||relative=="."||relative.is_absolute()||
            *relative.begin()==".."||path.extension()==".meta") return {};
    }
    // Component ordering keeps every parent's descendants contiguous, unlike
    // raw string sorting ("a-b" can otherwise split "a" and "a/child").
    std::sort(paths.begin(),paths.end());
    std::vector<std::filesystem::path> roots;
    for(const auto& path:paths) {
        bool covered=false;
        if(!roots.empty()) {
            const auto& parent=roots.back();
            const auto relative=path.lexically_relative(parent);
            if(path==parent||(!relative.empty()&&!relative.is_absolute()&&*relative.begin()!="..")) covered=true;
        }
        if(!covered) roots.push_back(path);
    }
    return roots;
}
