#pragma once
#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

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
