#include "../../src/core/RecentProjectsStore.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>

namespace {

void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

void write_project(const std::filesystem::path& file,
                   const std::string& name,
                   const std::string& uuid) {
    std::filesystem::create_directories(file.parent_path());
    nlohmann::json document{
        {"format_version", 1},
        {"engine_version", "0.1.0"},
        {"project_name", name},
        {"project_uuid", uuid},
        {"assets_directory", "Assets"},
        {"library_directory", "Library"},
        {"logs_directory", "Logs"},
        {"temp_directory", "Temp"},
        {"project_settings_directory", "ProjectSettings"},
    };
    std::ofstream(file, std::ios::binary | std::ios::trunc)
        << document.dump(2) << '\n';
}

} // namespace

int main() {
    using namespace nexus::core;
    const auto root = std::filesystem::temp_directory_path() /
        std::filesystem::path(u8"NexusRecentProjects测试");
    std::filesystem::remove_all(root);

    const auto first_file = root / u8"中文项目/工厂.nproject";
    const auto second_file = root / "Second/Second.nproject";
    write_project(first_file, "Factory", "11111111-2222-4333-8444-555555555555");
    write_project(second_file, "Second", "aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee");
    const auto first = ProjectLoader::load(first_file);
    const auto second = ProjectLoader::load(second_file);
    require(first.success && second.success, "Test Projects must load");

    RecentProjectsStore store(2);
    ProjectLoadResult failed;
    require(!store.record_successful_load(failed) && store.entries().empty(),
        "Failed Project load must never enter Recent Projects");
    require(store.record_successful_load(first) &&
            store.record_successful_load(second),
        "Successful Project loads must be recorded");
    require(store.entries().size() == 2,
        "Recent Projects did not retain successful entries");

    // Same UUID at a new normalized path replaces the previous record.
    const auto moved_file = root / "Moved/Factory.nproject";
    write_project(moved_file, "Factory Moved",
        "11111111-2222-4333-8444-555555555555");
    const auto moved = ProjectLoader::load(moved_file);
    require(store.record_successful_load(moved), "Moved Project must record");
    require(store.entries().size() == 2 &&
            store.entries().front().project_name == "Factory Moved",
        "UUID deduplication or recency ordering failed");
    require(store.last_successful_project_uuid() == moved.context.project_uuid &&
            store.last_successful_project_file() == moved.context.project_file,
        "Moved Project did not update the last successful Project path");

    // Same normalized path with a new UUID also replaces the old identity.
    write_project(moved_file, "Factory Recreated",
        "99999999-8888-4777-8666-555555555555");
    const auto recreated = ProjectLoader::load(moved_file);
    require(store.record_successful_load(recreated),
        "Recreated Project must record");
    require(store.entries().size() == 2 &&
            store.entries().front().project_uuid ==
                "99999999-8888-4777-8666-555555555555",
        "Normalized path deduplication failed");

    const auto third_file = root / "Third/Third.nproject";
    write_project(third_file, "Third",
        "12345678-1234-4234-8234-123456789abc");
    require(store.record_successful_load(ProjectLoader::load(third_file)) &&
            store.entries().size() == 2,
        "Recent Projects maximum count was not enforced");

    const auto state_file = root / u8"用户配置/RecentProjects.json";
    std::string error;
    require(store.save(state_file, &error), error.c_str());
    require(!std::filesystem::exists(state_file.string() + ".tmp"),
        "Atomic save left a temporary file");
    auto loaded = RecentProjectsStore::load(state_file, 2);
    require(!loaded.damaged && loaded.store.entries().size() == 2,
        "UTF-8 Recent Projects roundtrip failed");
    const auto restored_file = loaded.store.last_successful_project_file();
    require(restored_file && ProjectLoader::load(*restored_file).success &&
            loaded.store.last_successful_project_uuid() ==
                "12345678-1234-4234-8234-123456789abc",
        "Last successful Project could not be restored through ProjectLoader");

    require(loaded.store.remove_uuid(
                "12345678-1234-4234-8234-123456789abc"),
        "Removing a Recent Project by UUID failed");
    require(loaded.store.remove_path(moved_file),
        "Removing a Recent Project by path failed");
    require(loaded.store.entries().empty(),
        "Recent Project removal left an entry");

    store.save(state_file, &error);
    std::filesystem::remove(moved_file);
    std::filesystem::remove(third_file);
    auto unavailable = RecentProjectsStore::load(state_file, 2);
    const bool found_unavailable = std::any_of(
        unavailable.store.entries().begin(), unavailable.store.entries().end(),
        [&](const RecentProjectEntry& entry) {
            return entry.project_file ==
                    std::filesystem::weakly_canonical(moved_file) &&
                !entry.path_available;
        });
    require(found_unavailable,
        "Missing Project path was not marked unavailable");
    require(unavailable.store.last_successful_project_file() &&
            *unavailable.store.last_successful_project_file() ==
                std::filesystem::weakly_canonical(third_file),
        "Unavailable last Project history must be preserved");

    std::ofstream(state_file, std::ios::binary | std::ios::trunc)
        << "{ damaged json";
    auto damaged = RecentProjectsStore::load(state_file);
    require(damaged.damaged && damaged.store.entries().empty(),
        "Damaged Recent Projects configuration must degrade to empty");
    require(ProjectLoader::load(second_file).success,
        "Damaged Recent Projects must not block explicit Project loading");

    std::filesystem::remove_all(root);
    std::cout << "RecentProjectsStore tests passed\n";
    return 0;
}
