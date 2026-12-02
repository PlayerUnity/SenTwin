#pragma once

#include "ProjectLoader.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sentwin::core {

struct RecentProjectEntry {
    std::string project_name;
    std::string project_uuid;
    std::filesystem::path project_file;
    int64_t last_opened_time = 0;
    std::string engine_version;
    bool path_available = false;
};

struct RecentProjectsLoadResult;

class RecentProjectsStore {
public:
    explicit RecentProjectsStore(size_t maximum_count = 20);

    static RecentProjectsLoadResult load(
        const std::filesystem::path& file,
        size_t maximum_count = 20);
    bool save(const std::filesystem::path& file, std::string* error = nullptr) const;
    bool record_successful_load(const ProjectLoadResult& loaded);
    bool remove_uuid(std::string_view uuid);
    bool remove_path(const std::filesystem::path& path);
    bool relocate_uuid(
        std::string_view uuid,
        const std::filesystem::path& new_project_file);
    void refresh_path_availability();

    const std::vector<RecentProjectEntry>& entries() const { return entries_; }
    const std::string& last_successful_project_uuid() const {
        return last_successful_project_uuid_;
    }
    std::optional<std::filesystem::path> last_successful_project_file() const;
    size_t maximum_count() const { return maximum_count_; }

private:
    void normalize_sort_and_limit();
    size_t maximum_count_ = 20;
    std::vector<RecentProjectEntry> entries_;
    std::string last_successful_project_uuid_;
    std::filesystem::path last_successful_project_file_;
};

struct RecentProjectsLoadResult {
    RecentProjectsStore store;
    std::string error;
    bool damaged = false;
};

} // namespace sentwin::core
