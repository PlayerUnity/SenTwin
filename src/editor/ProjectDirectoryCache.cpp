#include "ProjectDirectoryCache.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <deque>
#include <utility>

ProjectDirectoryCache::~ProjectDirectoryCache() {
    if (build_.valid()) build_.wait();
}

std::string ProjectDirectoryCache::key(
    const std::filesystem::path& path) {
    std::string result = path.lexically_normal().generic_string();
#ifdef _WIN32
    std::transform(
        result.begin(), result.end(), result.begin(),
        [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
#endif
    return result;
}

void ProjectDirectoryCache::sort_entries(
    std::vector<Entry>& entries) {
    std::sort(
        entries.begin(), entries.end(),
        [](const Entry& left, const Entry& right) {
            if (left.directory != right.directory)
                return left.directory;
            return left.path.filename().generic_string() <
                right.path.filename().generic_string();
        });
}

void ProjectDirectoryCache::set_root(
    std::filesystem::path root) {
    root_ = std::move(root);
    request_full_rebuild();
}

void ProjectDirectoryCache::request_full_rebuild() {
    inserted_entries_.clear();
    removed_paths_.clear();
    full_rebuild_requested_ = true;
    start_pending_work();
}

void ProjectDirectoryCache::mark_dirty(
    const std::filesystem::path& directory) {
    if (directory.empty()) return;
    dirty_directories_[key(directory)] = directory;
    start_pending_work();
}

void ProjectDirectoryCache::insert(
    const std::filesystem::path& path) {
    if (path.empty()) return;
    std::error_code error;
    Entry entry;
    entry.path = path;
    entry.directory = std::filesystem::is_directory(path, error);
    const bool is_directory = entry.directory;
    error.clear();
    entry.regular_file = std::filesystem::is_regular_file(path, error);
    removed_paths_.erase(key(path));
    inserted_entries_[key(path)] = entry;
    auto& siblings = directories_[key(path.parent_path())];
    const auto found = std::find_if(
        siblings.begin(), siblings.end(),
        [&path](const Entry& candidate) {
            return key(candidate.path) == key(path);
        });
    if (found == siblings.end())
        siblings.push_back(std::move(entry));
    else
        *found = std::move(entry);
    sort_entries(siblings);
    if (is_directory)
        directories_.try_emplace(key(path));
}

void ProjectDirectoryCache::remove(
    const std::filesystem::path& path) {
    if (path.empty()) return;
    const std::string removed_key = key(path);
    inserted_entries_.erase(removed_key);
    removed_paths_.insert(removed_key);
    if (auto parent = directories_.find(key(path.parent_path()));
        parent != directories_.end()) {
        std::erase_if(
            parent->second,
            [&removed_key](const Entry& entry) {
                return key(entry.path) == removed_key;
            });
    }
    for (auto iterator = directories_.begin();
         iterator != directories_.end();) {
        const bool subtree =
            iterator->first == removed_key ||
            iterator->first.starts_with(removed_key + "/");
        iterator = subtree ? directories_.erase(iterator)
                           : std::next(iterator);
    }
}

void ProjectDirectoryCache::move(
    const std::filesystem::path& source,
    const std::filesystem::path& destination) {
    remove(source);
    insert(destination);
    mark_dirty(source.parent_path());
    mark_dirty(destination.parent_path());
}

ProjectDirectoryCache::BuildResult
ProjectDirectoryCache::scan(
    const std::filesystem::path& root,
    bool full,
    std::map<std::string, std::filesystem::path> directories) {
    BuildResult result;
    result.full = full;
    std::deque<std::filesystem::path> pending;
    if (full) {
        pending.push_back(root);
    } else {
        for (const auto& [directory_key, directory] : directories) {
            (void)directory_key;
            pending.push_back(directory);
        }
    }
    std::set<std::string> visited;
    while (!pending.empty()) {
        const std::filesystem::path directory =
            std::move(pending.front());
        pending.pop_front();
        const std::string directory_key = key(directory);
        if (!visited.insert(directory_key).second) continue;
        result.refreshed_directories.insert(directory_key);
        std::vector<Entry> entries;
        std::error_code error;
        for (std::filesystem::directory_iterator iterator(directory, error);
             !error && iterator != std::filesystem::directory_iterator();
             iterator.increment(error)) {
            Entry entry;
            entry.path = iterator->path();
            entry.directory = iterator->is_directory(error);
            if (error) {
                error.clear();
                entry.directory = false;
            }
            entry.regular_file = iterator->is_regular_file(error);
            if (error) {
                error.clear();
                entry.regular_file = false;
            }
            if (entry.directory) pending.push_back(entry.path);
            entries.push_back(std::move(entry));
        }
        sort_entries(entries);
        result.directories[directory_key] = std::move(entries);
    }
    return result;
}

void ProjectDirectoryCache::start_pending_work() {
    if (root_.empty() || build_.valid()) return;
    const bool full = std::exchange(full_rebuild_requested_, false);
    std::map<std::string, std::filesystem::path> dirty;
    if (!full) dirty.swap(dirty_directories_);
    if (!full && dirty.empty()) return;
    const std::filesystem::path root = root_;
    build_ = std::async(
        std::launch::async,
        [root, full, dirty = std::move(dirty)]() mutable {
            return scan(root, full, std::move(dirty));
        });
}

bool ProjectDirectoryCache::update() {
    if (!build_.valid()) {
        start_pending_work();
        return false;
    }
    if (build_.wait_for(std::chrono::seconds(0)) !=
        std::future_status::ready)
        return false;
    BuildResult result = build_.get();
    if (result.full) directories_ = std::move(result.directories);
    else {
        for (const std::string& directory :
             result.refreshed_directories) {
            auto found = result.directories.find(directory);
            if (found == result.directories.end())
                directories_.erase(directory);
            else
                directories_[directory] = std::move(found->second);
        }
    }
    for (const auto& [path_key, entry] : inserted_entries_) {
        (void)path_key;
        auto& siblings = directories_[key(entry.path.parent_path())];
        const auto found = std::find_if(
            siblings.begin(), siblings.end(),
            [&entry](const Entry& candidate) {
                return key(candidate.path) == key(entry.path);
            });
        if (found == siblings.end()) siblings.push_back(entry);
        else *found = entry;
        sort_entries(siblings);
        if (entry.directory)
            directories_.try_emplace(key(entry.path));
    }
    for (const std::string& removed_key : removed_paths_) {
        const std::filesystem::path removed_path(removed_key);
        if (auto parent =
                directories_.find(key(removed_path.parent_path()));
            parent != directories_.end()) {
            std::erase_if(
                parent->second,
                [&removed_key](const Entry& entry) {
                    return key(entry.path) == removed_key;
                });
        }
        for (auto iterator = directories_.begin();
             iterator != directories_.end();) {
            const bool subtree =
                iterator->first == removed_key ||
                iterator->first.starts_with(removed_key + "/");
            iterator = subtree ? directories_.erase(iterator)
                               : std::next(iterator);
        }
    }
    start_pending_work();
    return true;
}

const std::vector<ProjectDirectoryCache::Entry>&
ProjectDirectoryCache::entries(
    const std::filesystem::path& directory) const {
    static const std::vector<Entry> empty;
    const auto found = directories_.find(key(directory));
    return found == directories_.end() ? empty : found->second;
}

bool ProjectDirectoryCache::rebuilding() const {
    return build_.valid() || full_rebuild_requested_ ||
        !dirty_directories_.empty();
}
