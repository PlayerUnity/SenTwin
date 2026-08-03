#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

enum class ProjectAssetEventType : uint8_t {
    Created,
    Modified,
    Deleted,
    Moved,
    MetaDeleted,
    ImportCompleted,
    DeleteCompleted,
    DeleteFailed,
};

struct ProjectAssetEvent {
    ProjectAssetEventType type = ProjectAssetEventType::Modified;
    std::filesystem::path path;
    std::filesystem::path destination;
    std::string guid_hint;
    std::chrono::steady_clock::time_point observed_at{};
    uint64_t sequence = 0;
};

struct ProjectAssetEventQueueOptions {
    std::chrono::milliseconds debounce{120};
    std::chrono::milliseconds delete_grace{750};
    std::chrono::milliseconds meta_delete_grace{600};
};

class ProjectAssetEventQueue {
public:
    using Clock = std::function<
        std::chrono::steady_clock::time_point()>;
    explicit ProjectAssetEventQueue(
        ProjectAssetEventQueueOptions options = {},
        Clock clock = {});

    bool submit(ProjectAssetEvent event);
    std::vector<ProjectAssetEvent> drain_ready(
        size_t maximum_events = 32,
        std::chrono::milliseconds time_budget =
            std::chrono::milliseconds(2),
        bool force = false);
    size_t pending_count() const;
    void clear();

    static bool temporary_path(const std::filesystem::path& path);

private:
    struct Pending {
        ProjectAssetEvent event;
        std::chrono::steady_clock::time_point ready_at;
    };

    static std::string path_key(const std::filesystem::path& path);
    static std::string event_key(const ProjectAssetEvent& event);
    std::chrono::milliseconds delay_for(
        ProjectAssetEventType type) const;
    void submit_locked(ProjectAssetEvent event);

    ProjectAssetEventQueueOptions options_;
    Clock clock_;
    mutable std::mutex mutex_;
    std::map<std::string, Pending> pending_;
    uint64_t next_sequence_ = 1;
};
