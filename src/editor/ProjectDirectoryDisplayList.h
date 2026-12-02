#pragma once
#include "ProjectDirectoryCache.h"
#include "ProjectPanelState.h"
#include "ProjectPanelLayout.h"
#include <functional>
#include "../core/Utf8Path.h"

struct ProjectDirectoryDisplayEntry {
    ProjectAssetIdentity identity;
    std::filesystem::path path;
    std::string name;
    bool directory = false;
    bool regular_file = false;
};

class ProjectDirectoryDisplayList {
public:
    using IdentityResolver = std::function<std::string(const std::filesystem::path&)>;
    const std::vector<ProjectDirectoryDisplayEntry>& query(const ProjectDirectoryCache& cache,
        const std::filesystem::path& root, const std::filesystem::path& directory,
        const std::string& search, const IdentityResolver& resolve = {}) {
        const auto version = cache.generation(directory);
        if (valid_ && root_ == root && directory_ == directory && version_ == version && search_ == search) {
            ++cache_hit_count; return entries_;
        }
        root_ = root; directory_ = directory; version_ = version; search_ = search; valid_ = true;
        entries_.clear();
        for (const auto& entry : cache.entries(directory)) {
            if (!(entry.directory || entry.regular_file) || (entry.regular_file && entry.path.extension() == ".meta")) continue;
            auto name = sentwin::core::path_to_utf8(entry.path.filename());
            if (!project_panel_search_matches(name, search)) continue;
            const auto id = ProjectPanelState::identity(root, entry.path,
                !entry.directory && resolve ? resolve(entry.path) : std::string{});
            if (id) entries_.push_back({*id, entry.path, std::move(name), entry.directory, entry.regular_file});
        }
        std::sort(entries_.begin(), entries_.end(), [](const auto& a, const auto& b) {
            if (a.directory != b.directory) return a.directory;
            if (a.name != b.name) return a.name < b.name;
            return a.path.generic_string() < b.path.generic_string();
        });
        ++rebuild_count; return entries_;
    }
    void reset() { *this = {}; }
    std::uint64_t rebuild_count = 0;
    std::uint64_t cache_hit_count = 0;
private:
    bool valid_ = false;
    std::filesystem::path root_, directory_;
    std::uint64_t version_ = 0;
    std::string search_;
    std::vector<ProjectDirectoryDisplayEntry> entries_;
};
