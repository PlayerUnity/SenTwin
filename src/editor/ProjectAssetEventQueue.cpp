#include "ProjectAssetEventQueue.h"

#include <algorithm>
#include <cctype>
#include <regex>

namespace {

bool completion_event(ProjectAssetEventType type) {
    return type == ProjectAssetEventType::ImportCompleted ||
        type == ProjectAssetEventType::DeleteCompleted ||
        type == ProjectAssetEventType::DeleteFailed;
}

} // namespace

ProjectAssetEventQueue::ProjectAssetEventQueue(
    ProjectAssetEventQueueOptions options,
    Clock clock)
    : options_(options),
      clock_(clock ? std::move(clock) : [] {
          return std::chrono::steady_clock::now();
      }) {}

std::string ProjectAssetEventQueue::path_key(
    const std::filesystem::path& path) {
    if (path.empty()) return {};
    std::error_code error;
    std::filesystem::path absolute =
        std::filesystem::absolute(path, error);
    std::string result =
        (error ? path : absolute).lexically_normal().generic_string();
#ifdef _WIN32
    std::transform(
        result.begin(), result.end(), result.begin(),
        [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
#endif
    return result;
}

bool ProjectAssetEventQueue::temporary_path(
    const std::filesystem::path& path) {
    if (path.empty()) return false;
    std::string value = path.filename().generic_string();
    std::string lower = value;
    std::transform(
        lower.begin(), lower.end(), lower.begin(),
        [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
    static const std::regex atomic_suffix(
        R"(\.tmp\.\d+\.\d+$)",
        std::regex::ECMAScript | std::regex::icase);
    return std::regex_search(value, atomic_suffix) ||
        lower.ends_with(".tmp") ||
        lower.ends_with(".temp") ||
        lower.ends_with(".swp") ||
        lower.ends_with(".part") ||
        lower.ends_with(".bak") ||
        lower.starts_with("~$") ||
        lower == "thumbs.db" ||
        lower == ".ds_store";
}

std::chrono::milliseconds ProjectAssetEventQueue::delay_for(
    ProjectAssetEventType type) const {
    if (completion_event(type)) return std::chrono::milliseconds(0);
    if (type == ProjectAssetEventType::Deleted)
        return options_.delete_grace;
    if (type == ProjectAssetEventType::MetaDeleted)
        return options_.meta_delete_grace;
    return options_.debounce;
}

std::string ProjectAssetEventQueue::event_key(
    const ProjectAssetEvent& event) {
    if (event.type == ProjectAssetEventType::MetaDeleted)
        return "meta:" + path_key(event.path);
    if (completion_event(event.type))
        return "completion:" +
            std::to_string(static_cast<uint8_t>(event.type)) + ":" +
            path_key(event.path);
    return "asset:" + path_key(
        event.type == ProjectAssetEventType::Moved
            ? event.destination : event.path);
}

bool ProjectAssetEventQueue::submit(ProjectAssetEvent event) {
    if (event.path.empty()) return false;
    if (event.type == ProjectAssetEventType::Moved &&
        event.destination.empty())
        return false;
    if (event.type == ProjectAssetEventType::Moved &&
        temporary_path(event.path)) {
        if (temporary_path(event.destination)) return false;
        event.type = ProjectAssetEventType::Modified;
        event.path = event.destination;
        event.destination.clear();
    } else if (temporary_path(event.path) ||
               temporary_path(event.destination)) {
        return false;
    }
    event.path = event.path.lexically_normal();
    event.destination = event.destination.lexically_normal();
    if (event.observed_at.time_since_epoch().count() == 0)
        event.observed_at = clock_();
    std::scoped_lock lock(mutex_);
    event.sequence = next_sequence_++;
    submit_locked(std::move(event));
    return true;
}

void ProjectAssetEventQueue::submit_locked(
    ProjectAssetEvent event) {
    const auto now = clock_();
    if (!event.guid_hint.empty() &&
        (event.type == ProjectAssetEventType::Created ||
         event.type == ProjectAssetEventType::Deleted)) {
        const ProjectAssetEventType opposite =
            event.type == ProjectAssetEventType::Created
            ? ProjectAssetEventType::Deleted
            : ProjectAssetEventType::Created;
        for (auto iterator = pending_.begin();
             iterator != pending_.end(); ++iterator) {
            const ProjectAssetEvent& candidate = iterator->second.event;
            if (candidate.type != opposite ||
                candidate.guid_hint != event.guid_hint)
                continue;
            const ProjectAssetEvent deleted =
                event.type == ProjectAssetEventType::Deleted
                ? event : candidate;
            const ProjectAssetEvent created =
                event.type == ProjectAssetEventType::Created
                ? event : candidate;
            pending_.erase(iterator);
            event.type =
                path_key(deleted.path) == path_key(created.path)
                ? ProjectAssetEventType::Modified
                : ProjectAssetEventType::Moved;
            event.path = deleted.path;
            event.destination =
                event.type == ProjectAssetEventType::Moved
                ? created.path : std::filesystem::path{};
            break;
        }
    }

    if (event.type == ProjectAssetEventType::Moved) {
        for (auto iterator = pending_.begin();
             iterator != pending_.end();) {
            const ProjectAssetEvent& previous = iterator->second.event;
            if (previous.type == ProjectAssetEventType::Moved &&
                path_key(previous.destination) == path_key(event.path)) {
                event.path = previous.path;
                if (event.guid_hint.empty())
                    event.guid_hint = previous.guid_hint;
                iterator = pending_.erase(iterator);
                continue;
            }
            if (path_key(previous.path) == path_key(event.path) ||
                path_key(previous.path) ==
                    path_key(event.destination)) {
                iterator = pending_.erase(iterator);
                continue;
            }
            ++iterator;
        }
        pending_[event_key(event)] = {
            std::move(event), now + options_.debounce};
        return;
    }

    const std::string key = event_key(event);
    auto previous = pending_.find(key);
    if (previous == pending_.end()) {
        pending_[key] = {
            std::move(event), now + delay_for(event.type)};
        return;
    }

    ProjectAssetEvent& old = previous->second.event;
    if (old.type == ProjectAssetEventType::Created &&
        event.type == ProjectAssetEventType::Deleted) {
        pending_.erase(previous);
        return;
    }
    if (old.type == ProjectAssetEventType::Deleted &&
        event.type == ProjectAssetEventType::Created) {
        event.type = ProjectAssetEventType::Modified;
    } else if (old.type == ProjectAssetEventType::Created &&
               event.type == ProjectAssetEventType::Modified) {
        event.type = ProjectAssetEventType::Created;
    } else if (event.type == ProjectAssetEventType::Deleted ||
               completion_event(event.type) ||
               event.type == ProjectAssetEventType::MetaDeleted) {
        // The newest terminal event wins.
    } else if (old.type == ProjectAssetEventType::Deleted &&
               event.type == ProjectAssetEventType::Modified) {
        // Atomic replacement revived the target.
    } else if (old.type == ProjectAssetEventType::Created) {
        event.type = ProjectAssetEventType::Created;
    }
    previous->second = {
        std::move(event), now + delay_for(event.type)};
}

std::vector<ProjectAssetEvent>
ProjectAssetEventQueue::drain_ready(
    size_t maximum_events,
    std::chrono::milliseconds time_budget,
    bool force) {
    const auto started = std::chrono::steady_clock::now();
    std::vector<ProjectAssetEvent> result;
    std::scoped_lock lock(mutex_);
    const auto now = clock_();
    for (auto iterator = pending_.begin();
         iterator != pending_.end() &&
         result.size() < maximum_events;) {
        if (!force && iterator->second.ready_at > now) {
            ++iterator;
            continue;
        }
        result.push_back(std::move(iterator->second.event));
        iterator = pending_.erase(iterator);
        if (!force && std::chrono::steady_clock::now() - started >=
                time_budget)
            break;
    }
    std::sort(
        result.begin(), result.end(),
        [](const ProjectAssetEvent& left,
           const ProjectAssetEvent& right) {
            return left.sequence < right.sequence;
        });
    return result;
}

size_t ProjectAssetEventQueue::pending_count() const {
    std::scoped_lock lock(mutex_);
    return pending_.size();
}

void ProjectAssetEventQueue::clear() {
    std::scoped_lock lock(mutex_);
    pending_.clear();
}
