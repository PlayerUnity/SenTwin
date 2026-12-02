#include "RecentProjectsStore.h"

#include "Utf8Path.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <nlohmann/json.hpp>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

namespace sentwin::core {
namespace {

std::filesystem::path normalized_absolute(const std::filesystem::path& path) {
    std::error_code error;
    const auto absolute = std::filesystem::absolute(path, error);
    if (error) return path.lexically_normal();
    const auto canonical = std::filesystem::weakly_canonical(absolute, error);
    return (error ? absolute : canonical).lexically_normal();
}

int64_t now_milliseconds() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

bool replace_file_atomically(
    const std::filesystem::path& temporary,
    const std::filesystem::path& destination,
    std::string* error) {
#ifdef _WIN32
    if (MoveFileExW(temporary.c_str(), destination.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE)
        return true;
    if (error) *error = std::system_category().message(GetLastError());
    return false;
#else
    std::error_code filesystem_error;
    std::filesystem::rename(temporary, destination, filesystem_error);
    if (!filesystem_error) return true;
    if (error) *error = filesystem_error.message();
    return false;
#endif
}

} // namespace

RecentProjectsStore::RecentProjectsStore(size_t maximum_count)
    : maximum_count_(std::max<size_t>(1, maximum_count)) {}

RecentProjectsLoadResult RecentProjectsStore::load(
    const std::filesystem::path& file,
    size_t maximum_count) {
    RecentProjectsLoadResult result{RecentProjectsStore(maximum_count)};
    std::ifstream stream(file, std::ios::binary);
    if (!stream) return result;
    try {
        const nlohmann::json document = nlohmann::json::parse(stream);
        if (!document.is_object() || !document.contains("projects") ||
            !document["projects"].is_array())
            throw std::runtime_error("Recent Projects root is invalid");
        if (document.value("format_version", 0) != 1)
            throw std::runtime_error("Recent Projects format version is unsupported");
        result.store.last_successful_project_uuid_ =
            document.value("last_successful_project_uuid", std::string{});
        const std::string last_file =
            document.value("last_successful_project_file", std::string{});
        if (!last_file.empty())
            result.store.last_successful_project_file_ =
                normalized_absolute(path_from_utf8(last_file));
        for (const auto& value : document["projects"]) {
            if (!value.is_object())
                throw std::runtime_error("Recent Project entry is invalid");
            RecentProjectEntry entry;
            entry.project_name = value.at("project_name").get<std::string>();
            entry.project_uuid = value.at("project_uuid").get<std::string>();
            entry.project_file = path_from_utf8(
                value.at("project_file").get<std::string>());
            entry.last_opened_time = value.at("last_opened_time").get<int64_t>();
            entry.engine_version = value.at("engine_version").get<std::string>();
            entry.path_available = value.value("path_available", false);
            if (entry.project_name.empty() ||
                !valid_project_uuid(entry.project_uuid) ||
                entry.project_file.empty())
                throw std::runtime_error("Recent Project identity is invalid");
            result.store.entries_.push_back(std::move(entry));
        }
        result.store.normalize_sort_and_limit();
        if (result.store.last_successful_project_file_.empty() &&
            !result.store.entries_.empty()) {
            result.store.last_successful_project_uuid_ =
                result.store.entries_.front().project_uuid;
            result.store.last_successful_project_file_ =
                result.store.entries_.front().project_file;
        }
        result.store.refresh_path_availability();
    } catch (const std::exception& exception) {
        result.store.entries_.clear();
        result.damaged = true;
        result.error = exception.what();
    }
    return result;
}

bool RecentProjectsStore::save(
    const std::filesystem::path& file,
    std::string* error) const {
    std::error_code filesystem_error;
    std::filesystem::create_directories(file.parent_path(), filesystem_error);
    if (filesystem_error) {
        if (error) *error = filesystem_error.message();
        return false;
    }
    nlohmann::json projects = nlohmann::json::array();
    for (const auto& entry : entries_) {
        projects.push_back({
            {"project_name", entry.project_name},
            {"project_uuid", entry.project_uuid},
            {"project_file", path_to_utf8(entry.project_file)},
            {"last_opened_time", entry.last_opened_time},
            {"engine_version", entry.engine_version},
            {"path_available", entry.path_available},
        });
    }
    const nlohmann::json document{
        {"format_version", 1},
        {"last_successful_project_uuid", last_successful_project_uuid_},
        {"last_successful_project_file",
            last_successful_project_file_.empty()
                ? std::string{}
                : path_to_utf8(last_successful_project_file_)},
        {"projects", projects}};
    const std::filesystem::path temporary = file.string() + ".tmp";
    {
        std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
        const std::string utf8 = document.dump(2) + "\n";
        stream.write(utf8.data(), static_cast<std::streamsize>(utf8.size()));
        if (!stream) {
            if (error) *error = "Cannot write Recent Projects temporary file";
            return false;
        }
    }
    if (replace_file_atomically(temporary, file, error)) return true;
    std::filesystem::remove(temporary, filesystem_error);
    return false;
}

bool RecentProjectsStore::record_successful_load(
    const ProjectLoadResult& loaded) {
    if (!loaded.success || loaded.context.project_file.empty()) return false;
    const auto path = normalized_absolute(loaded.context.project_file);
    entries_.erase(std::remove_if(entries_.begin(), entries_.end(),
        [&](const RecentProjectEntry& entry) {
            return entry.project_uuid == loaded.context.project_uuid ||
                normalized_absolute(entry.project_file) == path;
        }), entries_.end());
    entries_.push_back({
        loaded.context.project_name,
        loaded.context.project_uuid,
        path,
        now_milliseconds(),
        loaded.descriptor.engine_version,
        true});
    last_successful_project_uuid_ = loaded.context.project_uuid;
    last_successful_project_file_ = path;
    normalize_sort_and_limit();
    return true;
}

bool RecentProjectsStore::remove_uuid(std::string_view uuid) {
    const size_t before = entries_.size();
    entries_.erase(std::remove_if(entries_.begin(), entries_.end(),
        [&](const RecentProjectEntry& entry) {
            return entry.project_uuid == uuid;
        }), entries_.end());
    if (last_successful_project_uuid_ == uuid) {
        last_successful_project_uuid_.clear();
        last_successful_project_file_.clear();
    }
    return entries_.size() != before;
}

bool RecentProjectsStore::remove_path(const std::filesystem::path& path) {
    const auto normalized = normalized_absolute(path);
    const size_t before = entries_.size();
    entries_.erase(std::remove_if(entries_.begin(), entries_.end(),
        [&](const RecentProjectEntry& entry) {
            return normalized_absolute(entry.project_file) == normalized;
        }), entries_.end());
    if (!last_successful_project_file_.empty() &&
        normalized_absolute(last_successful_project_file_) == normalized) {
        last_successful_project_uuid_.clear();
        last_successful_project_file_.clear();
    }
    return entries_.size() != before;
}

bool RecentProjectsStore::relocate_uuid(
    std::string_view uuid,
    const std::filesystem::path& new_project_file) {
    const auto normalized = normalized_absolute(new_project_file);
    const auto target = std::find_if(entries_.begin(), entries_.end(),
        [&](const RecentProjectEntry& entry) {
            return entry.project_uuid == uuid;
        });
    if (target == entries_.end() || normalized.empty()) return false;
    entries_.erase(std::remove_if(entries_.begin(), entries_.end(),
        [&](const RecentProjectEntry& entry) {
            return entry.project_uuid != uuid &&
                normalized_absolute(entry.project_file) == normalized;
        }), entries_.end());
    const auto relocated = std::find_if(entries_.begin(), entries_.end(),
        [&](const RecentProjectEntry& entry) {
            return entry.project_uuid == uuid;
        });
    if (relocated == entries_.end()) return false;
    relocated->project_file = normalized;
    std::error_code error;
    relocated->path_available =
        std::filesystem::is_regular_file(normalized, error);
    if (last_successful_project_uuid_ == uuid)
        last_successful_project_file_ = normalized;
    normalize_sort_and_limit();
    return true;
}

std::optional<std::filesystem::path>
RecentProjectsStore::last_successful_project_file() const {
    if (last_successful_project_uuid_.empty() ||
        last_successful_project_file_.empty())
        return std::nullopt;
    return last_successful_project_file_;
}

void RecentProjectsStore::refresh_path_availability() {
    for (auto& entry : entries_) {
        std::error_code error;
        entry.path_available =
            std::filesystem::is_regular_file(entry.project_file, error);
    }
}

void RecentProjectsStore::normalize_sort_and_limit() {
    std::stable_sort(entries_.begin(), entries_.end(),
        [](const RecentProjectEntry& left, const RecentProjectEntry& right) {
            return left.last_opened_time > right.last_opened_time;
        });
    std::vector<RecentProjectEntry> unique;
    for (auto& entry : entries_) {
        const auto path = normalized_absolute(entry.project_file);
        const bool duplicate = std::any_of(unique.begin(), unique.end(),
            [&](const RecentProjectEntry& existing) {
                return existing.project_uuid == entry.project_uuid ||
                    normalized_absolute(existing.project_file) == path;
            });
        if (!duplicate) {
            entry.project_file = path;
            unique.push_back(std::move(entry));
        }
    }
    entries_ = std::move(unique);
    if (entries_.size() > maximum_count_) entries_.resize(maximum_count_);
}

} // namespace sentwin::core
