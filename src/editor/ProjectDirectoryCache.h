#pragma once

#include <filesystem>
#include <cstdint>
#include <future>
#include <map>
#include <set>
#include <string>
#include <vector>

class ProjectDirectoryCache {
public:
    struct Entry {
        std::filesystem::path path;
        bool directory = false;
        bool regular_file = false;
        bool operator==(const Entry&) const = default;
    };

    ProjectDirectoryCache() = default;
    ~ProjectDirectoryCache();
    ProjectDirectoryCache(const ProjectDirectoryCache&) = delete;
    ProjectDirectoryCache& operator=(const ProjectDirectoryCache&) = delete;

    void set_root(std::filesystem::path root);
    void request_full_rebuild();
    void mark_dirty(const std::filesystem::path& directory);
    void insert(const std::filesystem::path& path);
    void remove(const std::filesystem::path& path);
    void move(
        const std::filesystem::path& source,
        const std::filesystem::path& destination);
    bool update();

    const std::vector<Entry>& entries(
        const std::filesystem::path& directory) const;
    bool rebuilding() const;
    std::uint64_t generation(const std::filesystem::path& directory) const;
    void notify_content_changed(const std::filesystem::path& directory);

private:
    using DirectoryMap = std::map<std::string, std::vector<Entry>>;
    struct BuildResult {
        bool full = false;
        std::uint64_t root_generation = 0;
        DirectoryMap directories;
        std::set<std::string> refreshed_directories;
    };

    static std::string key(const std::filesystem::path& path);
    static void sort_entries(std::vector<Entry>& entries);
    static BuildResult scan(
        const std::filesystem::path& root,
        bool full,
        std::map<std::string, std::filesystem::path> directories);
    void start_pending_work();

    std::filesystem::path root_;
    DirectoryMap directories_;
    std::map<std::string, std::uint64_t> generations_;
    std::uint64_t next_generation_ = 0;
    std::uint64_t root_generation_ = 0;
    std::map<std::string, Entry> inserted_entries_;
    std::set<std::string> removed_paths_;
    std::map<std::string, std::filesystem::path> dirty_directories_;
    std::future<BuildResult> build_;
    bool full_rebuild_requested_ = false;
};
